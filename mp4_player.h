#pragma once
// ============================================================================
// PS4 Native 1080p MP4 (ISO BMFF) Direct Video Streamer & Background Decoder
// Streams and decodes Full HD 1920x1080 .mp4 files directly from
// /data/GH/<song>/*.mp4, /data/GH_backgrounds/*.mp4, or USB at locked 60 FPS!
//   - Native 1920x1080 Full HD frame buffers (zero 640x360 / 480x270 pixelation!)
//   - Supports both 1080p MJPEG MP4 streams and uncompressed raw 1080p frames
//   - Pre-allocated packet buffer & 256KB I/O read cache (zero per-frame malloc)
//   - Dedicated background pthread decoder (keeps main render loop & audio locked)
// ============================================================================

#include <chrono>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/mman.h>
#include <atomic>
#include <vector>
#include <string>
#include <algorithm>
#include <math.h>

#ifdef HAVE_OPENH264
#include "codec_api.h"
#include "codec_app_def.h"
#include "codec_def.h"
#endif

#define MP4_DEC_W 1920
#define MP4_DEC_H 1080
#define MP4_MAX_PACKET_BYTES (16 * 1024 * 1024)

struct Mp4StscEntry {
    uint32_t firstChunk;
    uint32_t samplesPerChunk;
    uint32_t sampleDescIdx;
};

// ============================================================================
// 20 BUILT-IN SPACE & GALAXY 1080P BACKGROUND VIDEOS (45s - 60s EACH)
// Stored in separate folder (/data/GH/space_backgrounds & /app0/assets/space_backgrounds)
// from User-Installed MP4s (/data/GH_backgrounds & /data/GH/backgrounds)
// ============================================================================
struct SpaceGalaxyBgDef {
    const char* fileName;
    const char* displayName;
    int durationSec;
};

#define NUM_SPACE_BACKGROUNDS 20

static const SpaceGalaxyBgDef g_spaceGalaxyCatalog[NUM_SPACE_BACKGROUNDS] = {
    {"01_Spiraling_Black_Holes_1080p60.mp4",    "01. NASA Spiraling Supermassive Black Holes", 52},
    {"02_Bubble_Nebula_3D_Flight_1080p60.mp4",  "02. Hubble Bubble Nebula 3D Flight (NGC 7635)", 48},
    {"03_Lagoon_Nebula_3D_Flight_1080p60.mp4",  "03. Hubble Lagoon Nebula 3D Flight (M8)", 55},
    {"04_Southern_Crab_Nebula_1080p60.mp4",     "04. Southern Crab Nebula Outflow (Hen 2-104)", 50},
    {"05_Cosmic_Reef_Nebula_1080p60.mp4",       "05. Cosmic Reef Nebula (NGC 2014 & 2020)", 54},
    {"06_Veil_Supernova_Remnant_1080p60.mp4",   "06. Veil Supernova Remnant Shockwave", 46},
    {"07_Trumpler14_Star_Cluster_1080p60.mp4",  "07. Trumpler 14 Diamond Star Cluster", 50},
    {"08_Black_Hole_Lensing_1080p60.mp4",       "08. Isolated Black Hole Gravitational Lensing", 48},
    {"09_AG_Carinae_Hypergiant_1080p60.mp4",    "09. AG Carinae Luminous Hypergiant Nebula", 52},
    {"10_Hubble_Ultra_Deep_Field_1080p60.mp4",  "10. Hubble Ultra Deep Field 3D Galaxies", 45},
    {"11_Triangulum_Galaxy_M33_1080p60.mp4",    "11. Triangulum Spiral Galaxy Pan (M33)", 54},
    {"12_Saturn_Aurora_Rings_1080p60.mp4",      "12. Saturn Ultraviolet Aurora & Rings", 46},
    {"13_Kilonova_Neutron_Merger_1080p60.mp4",  "13. Kilonova Neutron Star Merger Burst", 50},
    {"14_Frontier_Galaxy_Cluster_1080p60.mp4",  "14. Hubble Frontier Fields Galaxy Cluster", 56},
    {"15_Hubble_Legacy_265k_Galaxies_1080p60.mp4","15. Hubble Legacy Field 265,000 Galaxies", 48},
    {"16_Supernova_Expanding_Shell_1080p60.mp4","16. NASA Supernova Expanding Blast Shell", 52},
    {"17_Fermi_Pulsar_Magnetosphere_1080p60.mp4","17. Fermi Gamma-Ray Pulsar Magnetosphere", 50},
    {"18_Cannonball_Millisecond_Pulsar_1080p60.mp4","18. NASA Cannonball Supersonic Pulsar Jet", 54},
    {"19_Evolution_Of_Galaxies_1080p60.mp4",    "19. NASA Evolution of Spiral Galaxies", 58},
    {"20_Large_Scale_Cosmic_Web_1080p60.mp4",   "20. Large-Scale Cosmic Structure of Universe", 55}
};

enum BgPoolMode {
    BG_POOL_BUILTIN_SPACE = 0,   // Real 1080p60 Space & Galaxy MP4s (/data/GH/space_backgrounds)
    BG_POOL_USER_INSTALLED = 1,  // User-Installed MP4s (/data/GH_backgrounds, /data/GH/backgrounds)
    BG_POOL_COMBINED_ALL = 2     // Both Space & User-Installed MP4s
};

static const char* const g_bgPoolModeNames[3] = {
    "REAL SPACE & GALAXIES (/data/GH/space_backgrounds)",
    "USER INSTALLED (/data/GH_backgrounds)",
    "COMBINED (SPACE + USER MP4s)"
};

// Global Background Video Configuration (controlled via Settings menu)
static int  g_bgPoolMode = BG_POOL_COMBINED_ALL;
static bool g_songSpecificMp4Priority = true; // Top priority for song-specific .mp4 in /data/GH/<song>/
static int  g_selectedBgDropdownIdx = 0;      // 0 = RANDOMIZE (Auto-Switch), 1..N = Specific background from active pool
static std::string g_selectedBgUserPath = ""; // Direct path lock for selected user/Pexels MP4 so index shifts never duplicate/swap videos
static bool g_menuBgVideoEnabled = true;      // Master switch for 1080p MP4 live backdrop in menus & highway
static bool g_bgDropdownOpen = false;         // True when the dropdown list modal is expanded in STATE_SETTINGS
static int  g_bgDropdownScroll = 0;           // Scroll offset inside the dropdown list
static std::vector<std::string> g_userBgMp4Paths;

class Mp4VideoPlayer {
public:
    FILE* fp = nullptr;
    std::string filePath;
    std::string statusMsg = "MP4: No video loaded";
    char codecFourCC[5] = {0, 0, 0, 0, 0};
    int width = 0;
    int height = 0;
    double fps = 60.0;
    double durationSec = 0.0;
    bool isDecodable = false;
    bool hasFile = false;
    bool isH264Stream = false;
    uint8_t avcNalLenSize = 4;
    std::vector<uint8_t> avcCAnnexBHeader;
    std::vector<uint8_t> h264AnnexBScratch;
    int h264NextPacketIdx = 0;
    uint64_t h264LoopEpoch = 0;
#ifdef HAVE_OPENH264
    ISVCDecoder* h264Decoder = nullptr;
#endif

    std::vector<uint64_t> frameOffsets;
    std::vector<uint32_t> frameSizes;
    std::vector<uint32_t> sampleDisplayRank;

    // Double-buffered Full HD 1920x1080 0xFFRRGGBB frames decoded on background thread
    uint32_t* frameBuf[2] = {nullptr, nullptr};
    std::vector<uint8_t> packetScratch;
    std::atomic<int> readyBufIdx{-1};
    std::atomic<int> decodedFrameIdx{-1};
    std::atomic<int> targetFrameIdx{0};
    uint64_t lastDecodedFileOffset = UINT64_MAX;
    std::atomic<bool> threadRunning{false};
    std::atomic<bool> stopRequested{false};
    pthread_t decodeThread;
    pthread_mutex_t fileMutex = PTHREAD_MUTEX_INITIALIZER;

    static uint32_t* allocFrame1080p() {
        size_t bytes = (size_t)MP4_DEC_W * MP4_DEC_H * 4;
        size_t aligned = ((bytes + 0xFFFF) / 0x10000) * 0x10000;
        off_t dOff = 0;
        void* dMem = nullptr;
        if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), aligned, 0x10000, 0, &dOff) == 0) {
            if (sceKernelMapDirectMemory(&dMem, aligned, 0x33, 0, dOff, 0x10000) == 0 && dMem) {
                return (uint32_t*)dMem;
            }
        }
        void* p = mmap(NULL, aligned, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (p && p != MAP_FAILED) return (uint32_t*)p;
        return (uint32_t*)malloc(bytes);
    }

    void initBuffers() {
        if (!frameBuf[0]) frameBuf[0] = allocFrame1080p();
        if (!frameBuf[1]) frameBuf[1] = allocFrame1080p();
        if (packetScratch.capacity() < 2 * 1024 * 1024) {
            packetScratch.reserve(2 * 1024 * 1024);
        }
    }

    static inline uint32_t readBE32(const uint8_t* p) {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
    }

    static inline uint16_t readBE16(const uint8_t* p) {
        return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
    }

    static inline uint64_t readBE64(const uint8_t* p) {
        return ((uint64_t)readBE32(p) << 32) | (uint64_t)readBE32(p + 4);
    }

    static inline uint32_t makeDarkenedPixel(uint8_t r, uint8_t g, uint8_t b) {
        // Pure unmodified RGB pixel so decoded video displays with 100% original color & brightness
        return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    void destroyH264Decoder() {
#ifdef HAVE_OPENH264
        if (h264Decoder) {
            h264Decoder->Uninitialize();
            WelsDestroyDecoder(h264Decoder);
            h264Decoder = nullptr;
        }
#endif
        h264NextPacketIdx = 0;
        h264LoopEpoch = 0;
    }

    bool initH264Decoder() {
#ifdef HAVE_OPENH264
        destroyH264Decoder();
        if (WelsCreateDecoder(&h264Decoder) != 0 || !h264Decoder) {
            h264Decoder = nullptr;
            return false;
        }
        SDecodingParam sDecParam;
        memset(&sDecParam, 0, sizeof(sDecParam));
        sDecParam.sVideoProperty.size = sizeof(sDecParam.sVideoProperty);
        sDecParam.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_DEFAULT;
        sDecParam.eEcActiveIdc = ERROR_CON_SLICE_COPY;
        if (h264Decoder->Initialize(&sDecParam) != 0) {
            h264Decoder->Uninitialize();
            WelsDestroyDecoder(h264Decoder);
            h264Decoder = nullptr;
            return false;
        }
        if (!avcCAnnexBHeader.empty()) {
            unsigned char* yuvDst[3] = {nullptr, nullptr, nullptr};
            SBufferInfo sDstBufInfo;
            memset(&sDstBufInfo, 0, sizeof(sDstBufInfo));
            h264Decoder->DecodeFrame2(avcCAnnexBHeader.data(), (int)avcCAnnexBHeader.size(), yuvDst, &sDstBufInfo);
        }
        h264NextPacketIdx = 0;
        h264LoopEpoch = 0;
        return true;
#else
        return false;
#endif
    }

    void close() {
        if (threadRunning.load()) {
            stopRequested.store(true);
            pthread_join(decodeThread, nullptr);
            threadRunning.store(false);
        }
        pthread_mutex_lock(&fileMutex);
        destroyH264Decoder();
        if (fp) {
            fclose(fp);
            fp = nullptr;
        }
        filePath.clear();
        frameOffsets.clear();
        frameSizes.clear();
        sampleDisplayRank.clear();
        avcCAnnexBHeader.clear();
        isH264Stream = false;
        avcNalLenSize = 4;
        isDecodable = false;
        hasFile = false;
        lastDecodedFileOffset = UINT64_MAX;
        readyBufIdx.store(-1);
        decodedFrameIdx.store(-1);
        pthread_mutex_unlock(&fileMutex);
    }

    struct TrakParseState {
        bool isVideo = false;
        uint32_t timescale = 0;
        uint64_t durationTicks = 0;
        char fourcc[5] = {0, 0, 0, 0, 0};
        int w = 0, h = 0;
        uint8_t avcNalLenSize = 4;
        std::vector<uint8_t> avcCAnnexB;
        uint64_t sttsTotalSamples = 0;
        uint64_t sttsTotalDelta = 0;
        std::vector<uint32_t> sampleSizes;
        uint32_t fixedSampleSize = 0;
        uint32_t sampleCount = 0;
        std::vector<Mp4StscEntry> stsc;
        std::vector<uint64_t> chunkOffsets;
        std::vector<std::pair<uint32_t, int32_t>> cttsEntries;
    };

    void parseBoxes(uint64_t startOff, uint64_t endOff, TrakParseState* curTrak) {
        uint64_t pos = startOff;
        while (pos + 8 <= endOff) {
            if (fseek(fp, (long)pos, SEEK_SET) != 0) break;
            uint8_t hdr[16];
            if (fread(hdr, 1, 8, fp) != 8) break;

            uint64_t boxSize = readBE32(hdr);
            char type[5] = {(char)hdr[4], (char)hdr[5], (char)hdr[6], (char)hdr[7], 0};
            uint64_t hdrLen = 8;

            if (boxSize == 1) {
                if (fread(hdr + 8, 1, 8, fp) != 8) break;
                boxSize = readBE64(hdr + 8);
                hdrLen = 16;
            } else if (boxSize == 0) {
                boxSize = endOff - pos;
            }

            if (boxSize < hdrLen || pos + boxSize > endOff) break;
            uint64_t payloadOff = pos + hdrLen;
            uint64_t payloadSize = boxSize - hdrLen;

            if (strcmp(type, "moov") == 0 || strcmp(type, "mdia") == 0 ||
                strcmp(type, "minf") == 0 || strcmp(type, "stbl") == 0) {
                parseBoxes(payloadOff, pos + boxSize, curTrak);
            } else if (strcmp(type, "trak") == 0) {
                TrakParseState trakState;
                parseBoxes(payloadOff, pos + boxSize, &trakState);
                if (trakState.isVideo && trakState.sampleCount > 0 && !trakState.chunkOffsets.empty()) {
                    // Never allow a secondary 1-frame cover-art / thumbnail video track to overwrite the main video track!
                    if (frameOffsets.empty() || trakState.sampleCount > frameOffsets.size()) {
                        buildSampleTable(trakState);
                    }
                }
            } else if (curTrak) {
                if (strcmp(type, "hdlr") == 0 && payloadSize >= 12) {
                    uint8_t buf[12];
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(buf, 1, 12, fp) == 12) {
                        if (memcmp(buf + 8, "vide", 4) == 0) {
                            curTrak->isVideo = true;
                        }
                    }
                } else if (strcmp(type, "mdhd") == 0 && payloadSize >= 20) {
                    uint8_t buf[32];
                    size_t toRead = std::min((size_t)payloadSize, sizeof(buf));
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(buf, 1, toRead, fp) == toRead) {
                        uint8_t ver = buf[0];
                        if (ver == 0 && toRead >= 20) {
                            curTrak->timescale = readBE32(buf + 12);
                            curTrak->durationTicks = readBE32(buf + 16);
                        } else if (ver == 1 && toRead >= 32) {
                            curTrak->timescale = readBE32(buf + 20);
                            curTrak->durationTicks = readBE64(buf + 24);
                        }
                    }
                } else if (strcmp(type, "stsd") == 0 && payloadSize >= 44) {
                    std::vector<uint8_t> buf((size_t)std::min<uint64_t>(payloadSize, 16384));
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(buf.data(), 1, buf.size(), fp) == buf.size() && buf.size() >= 44) {
                        memcpy(curTrak->fourcc, buf.data() + 12, 4);
                        curTrak->fourcc[4] = '\0';
                        curTrak->w = readBE16(buf.data() + 40);
                        curTrak->h = readBE16(buf.data() + 42);
                        // Parse 'avcC' box if present inside 'avc1'/'avc3' sample description
                        for (size_t k = 44; k + 15 < buf.size(); k++) {
                            if (buf[k + 4] == 'a' && buf[k + 5] == 'v' && buf[k + 6] == 'c' && buf[k + 7] == 'C') {
                                uint32_t avccSize = readBE32(buf.data() + k);
                                if (avccSize >= 15 && k + avccSize <= buf.size()) {
                                    const uint8_t* p = buf.data() + k + 8;
                                    size_t pLen = avccSize - 8;
                                    curTrak->avcNalLenSize = (uint8_t)((p[4] & 0x03) + 1);
                                    uint8_t numSps = p[5] & 0x1F;
                                    size_t idx = 6;
                                    curTrak->avcCAnnexB.clear();
                                    const uint8_t sc[4] = {0, 0, 0, 1};
                                    for (uint8_t s = 0; s < numSps && idx + 2 <= pLen; s++) {
                                        uint16_t spsLen = readBE16(p + idx);
                                        idx += 2;
                                        if (idx + spsLen <= pLen) {
                                            curTrak->avcCAnnexB.insert(curTrak->avcCAnnexB.end(), sc, sc + 4);
                                            curTrak->avcCAnnexB.insert(curTrak->avcCAnnexB.end(), p + idx, p + idx + spsLen);
                                            idx += spsLen;
                                        }
                                    }
                                    if (idx < pLen) {
                                        uint8_t numPps = p[idx++];
                                        for (uint8_t s = 0; s < numPps && idx + 2 <= pLen; s++) {
                                            uint16_t ppsLen = readBE16(p + idx);
                                            idx += 2;
                                            if (idx + ppsLen <= pLen) {
                                                curTrak->avcCAnnexB.insert(curTrak->avcCAnnexB.end(), sc, sc + 4);
                                                curTrak->avcCAnnexB.insert(curTrak->avcCAnnexB.end(), p + idx, p + idx + ppsLen);
                                                idx += ppsLen;
                                            }
                                        }
                                    }
                                }
                                break;
                            }
                        }
                    }
                } else if (strcmp(type, "stts") == 0 && payloadSize >= 8) {
                    uint8_t hdrBuf[8];
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(hdrBuf, 1, 8, fp) == 8) {
                        uint32_t count = readBE32(hdrBuf + 4);
                        for (uint32_t i = 0; i < count && (8 + (uint64_t)i * 8 + 8) <= payloadSize; i++) {
                            uint8_t eb[8];
                            if (fread(eb, 1, 8, fp) != 8) break;
                            uint32_t sc = readBE32(eb);
                            uint32_t sd = readBE32(eb + 4);
                            curTrak->sttsTotalSamples += sc;
                            curTrak->sttsTotalDelta += (uint64_t)sc * (uint64_t)sd;
                        }
                    }
                } else if (strcmp(type, "ctts") == 0 && payloadSize >= 8) {
                    uint8_t hdrBuf[8];
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(hdrBuf, 1, 8, fp) == 8) {
                        uint32_t count = readBE32(hdrBuf + 4);
                        if (count > 0 && count < 2000000) {
                            curTrak->cttsEntries.reserve(count);
                            for (uint32_t i = 0; i < count && (8 + (uint64_t)i * 8 + 8) <= payloadSize; i++) {
                                uint8_t eb[8];
                                if (fread(eb, 1, 8, fp) != 8) break;
                                uint32_t sc = readBE32(eb);
                                int32_t so = (int32_t)readBE32(eb + 4);
                                curTrak->cttsEntries.push_back({sc, so});
                            }
                        }
                    }
                } else if (strcmp(type, "stsc") == 0 && payloadSize >= 8) {
                    uint8_t hdrBuf[8];
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(hdrBuf, 1, 8, fp) == 8) {
                        uint32_t count = readBE32(hdrBuf + 4);
                        if (count < 2000000) {
                            curTrak->stsc.reserve(count);
                            for (uint32_t i = 0; i < count && (8 + (uint64_t)i * 12 + 12) <= payloadSize; i++) {
                                uint8_t eb[12];
                                if (fread(eb, 1, 12, fp) != 12) break;
                                curTrak->stsc.push_back({readBE32(eb), readBE32(eb + 4), readBE32(eb + 8)});
                            }
                        }
                    }
                } else if (strcmp(type, "stsz") == 0 && payloadSize >= 12) {
                    uint8_t hdrBuf[12];
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(hdrBuf, 1, 12, fp) == 12) {
                        curTrak->fixedSampleSize = readBE32(hdrBuf + 4);
                        curTrak->sampleCount = readBE32(hdrBuf + 8);
                        if (curTrak->fixedSampleSize == 0 && curTrak->sampleCount > 0 && curTrak->sampleCount < 2000000) {
                            curTrak->sampleSizes.resize(curTrak->sampleCount);
                            std::vector<uint8_t> raw(curTrak->sampleCount * 4);
                            if (fread(raw.data(), 1, raw.size(), fp) == raw.size()) {
                                for (uint32_t i = 0; i < curTrak->sampleCount; i++) {
                                    curTrak->sampleSizes[i] = readBE32(raw.data() + (size_t)i * 4);
                                }
                            }
                        }
                    }
                } else if (strcmp(type, "stco") == 0 && payloadSize >= 8) {
                    uint8_t hdrBuf[8];
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(hdrBuf, 1, 8, fp) == 8) {
                        uint32_t count = readBE32(hdrBuf + 4);
                        if (count > 0 && count < 2000000) {
                            curTrak->chunkOffsets.resize(count);
                            std::vector<uint8_t> raw(count * 4);
                            if (fread(raw.data(), 1, raw.size(), fp) == raw.size()) {
                                for (uint32_t i = 0; i < count; i++) {
                                    curTrak->chunkOffsets[i] = readBE32(raw.data() + (size_t)i * 4);
                                }
                            }
                        }
                    }
                } else if (strcmp(type, "co64") == 0 && payloadSize >= 8) {
                    uint8_t hdrBuf[8];
                    fseek(fp, (long)payloadOff, SEEK_SET);
                    if (fread(hdrBuf, 1, 8, fp) == 8) {
                        uint32_t count = readBE32(hdrBuf + 4);
                        if (count > 0 && count < 2000000) {
                            curTrak->chunkOffsets.resize(count);
                            std::vector<uint8_t> raw(count * 8);
                            if (fread(raw.data(), 1, raw.size(), fp) == raw.size()) {
                                for (uint32_t i = 0; i < count; i++) {
                                    curTrak->chunkOffsets[i] = readBE64(raw.data() + (size_t)i * 8);
                                }
                            }
                        }
                    }
                }
            }

            pos += boxSize;
        }
    }

    void buildSampleTable(const TrakParseState& t) {
        memcpy(codecFourCC, t.fourcc, 5);
        width = t.w > 0 ? t.w : 1920;
        height = t.h > 0 ? t.h : 1080;
        avcNalLenSize = t.avcNalLenSize;
        avcCAnnexBHeader = t.avcCAnnexB;
        isH264Stream = (strcmp(codecFourCC, "h264") == 0 || strcmp(codecFourCC, "avc1") == 0 ||
                        strcmp(codecFourCC, "avc3") == 0 || strcmp(codecFourCC, "H264") == 0 ||
                        strcmp(codecFourCC, "AVC1") == 0 || strcmp(codecFourCC, "AVC3") == 0 ||
                        !avcCAnnexBHeader.empty());

        if (t.timescale > 0 && t.sttsTotalDelta > 0 && t.sttsTotalSamples > 0) {
            fps = ((double)t.sttsTotalSamples * (double)t.timescale) / (double)t.sttsTotalDelta;
        }
        if (fps < 1.0 || fps > 120.0) fps = 30.0;

        frameOffsets.clear();
        frameSizes.clear();
        frameOffsets.reserve(t.sampleCount);
        frameSizes.reserve(t.sampleCount);

        size_t stscIdx = 0;
        uint32_t sampleIdx = 0;

        for (size_t c = 0; c < t.chunkOffsets.size() && sampleIdx < t.sampleCount; c++) {
            uint32_t chunkNum1Based = (uint32_t)(c + 1);
            while (stscIdx + 1 < t.stsc.size() && t.stsc[stscIdx + 1].firstChunk <= chunkNum1Based) {
                stscIdx++;
            }
            uint32_t samplesInChunk = t.stsc.empty() ? 1 : t.stsc[stscIdx].samplesPerChunk;
            uint64_t curOff = t.chunkOffsets[c];

            for (uint32_t s = 0; s < samplesInChunk && sampleIdx < t.sampleCount; s++) {
                uint32_t sz = (t.fixedSampleSize != 0)
                    ? t.fixedSampleSize
                    : (sampleIdx < t.sampleSizes.size() ? t.sampleSizes[sampleIdx] : 0);
                if (sz > 0) {
                    frameOffsets.push_back(curOff);
                    frameSizes.push_back(sz);
                    curOff += sz;
                }
                sampleIdx++;
            }
        }

        size_t nSamples = frameOffsets.size();
        sampleDisplayRank.resize(nSamples);
        if (!t.cttsEntries.empty() && nSamples > 0) {
            int64_t avgDelta = (t.sttsTotalSamples > 0 && t.sttsTotalDelta > 0)
                ? (int64_t)(t.sttsTotalDelta / t.sttsTotalSamples)
                : 1000LL;
            if (avgDelta <= 0) avgDelta = 1000LL;
            std::vector<std::pair<int64_t, uint32_t>> ptsWithIdx(nSamples);
            size_t cIdx = 0;
            uint32_t cRem = t.cttsEntries[0].first;
            int32_t curCto = t.cttsEntries[0].second;
            for (uint32_t i = 0; i < (uint32_t)nSamples; i++) {
                while (cRem == 0 && cIdx + 1 < t.cttsEntries.size()) {
                    cIdx++;
                    cRem = t.cttsEntries[cIdx].first;
                    curCto = t.cttsEntries[cIdx].second;
                }
                int32_t cto = (cRem > 0) ? curCto : 0;
                if (cRem > 0) cRem--;
                int64_t pts = (int64_t)i * avgDelta + (int64_t)cto;
                ptsWithIdx[i] = {pts, i};
            }
            std::stable_sort(ptsWithIdx.begin(), ptsWithIdx.end(),
                             [](const std::pair<int64_t, uint32_t>& a, const std::pair<int64_t, uint32_t>& b) {
                                 return a.first < b.first;
                             });
            for (uint32_t rank = 0; rank < (uint32_t)nSamples; rank++) {
                sampleDisplayRank[ptsWithIdx[rank].second] = rank;
            }
        } else {
            for (uint32_t i = 0; i < (uint32_t)nSamples; i++) {
                sampleDisplayRank[i] = i;
            }
        }

        durationSec = frameOffsets.empty() ? 0.0 : ((double)frameOffsets.size() / fps);
    }

    static void convertYuv420pTo1080p(const uint8_t* yPlane, const uint8_t* uPlane, const uint8_t* vPlane,
                                      int srcW, int srcH, int strideY, int strideUV, uint32_t* dst1080p) {
        if (!yPlane || !uPlane || !vPlane || !dst1080p || srcW <= 0 || srcH <= 0) return;

        // Native 1920x1080 Full-HD Path with smooth horizontal 4:2:0 chroma interpolation & crisp luma micro-contrast
        if (srcW == MP4_DEC_W && srcH == MP4_DEC_H) {
            int uvMaxW = (MP4_DEC_W >> 1) - 1;
            for (int y = 0; y < MP4_DEC_H; y++) {
                const uint8_t* yRow = yPlane + (size_t)y * strideY;
                const uint8_t* uRow = uPlane + (size_t)(y >> 1) * strideUV;
                const uint8_t* vRow = vPlane + (size_t)(y >> 1) * strideUV;
                uint32_t* dstRow = dst1080p + (size_t)y * MP4_DEC_W;
                for (int x = 0; x < MP4_DEC_W; x += 2) {
                    int cx = x >> 1;
                    int cxNext = (cx < uvMaxW) ? (cx + 1) : cx;
                    int u0 = (int)uRow[cx] - 128;
                    int v0 = (int)vRow[cx] - 128;
                    int u1 = ((u0 + ((int)uRow[cxNext] - 128)) >> 1);
                    int v1 = ((v0 + ((int)vRow[cxNext] - 128)) >> 1);

                    int y0 = (int)yRow[x];
                    int y1 = (int)yRow[x + 1];

                    int r0 = std::clamp(y0 + ((359 * v0) >> 8), 0, 255);
                    int g0 = std::clamp(y0 - ((88 * u0 + 183 * v0) >> 8), 0, 255);
                    int b0 = std::clamp(y0 + ((454 * u0) >> 8), 0, 255);
                    dstRow[x] = makeDarkenedPixel((uint8_t)r0, (uint8_t)g0, (uint8_t)b0);

                    int r1 = std::clamp(y1 + ((359 * v1) >> 8), 0, 255);
                    int g1 = std::clamp(y1 - ((88 * u1 + 183 * v1) >> 8), 0, 255);
                    int b1 = std::clamp(y1 + ((454 * u1) >> 8), 0, 255);
                    dstRow[x + 1] = makeDarkenedPixel((uint8_t)r1, (uint8_t)g1, (uint8_t)b1);
                }
            }
            return;
        }

        // Exact 4K (3840x2160 YUV420p) -> 1080p (1920x1080 RGB) 2x2 Box-Filter Downscaler
        if (srcW == 3840 && srcH == 2160) {
            for (int y = 0; y < MP4_DEC_H; y++) {
                const uint8_t* yRow0 = yPlane + (size_t)(y * 2) * strideY;
                const uint8_t* yRow1 = yRow0 + strideY;
                const uint8_t* uRow  = uPlane + (size_t)y * strideUV;
                const uint8_t* vRow  = vPlane + (size_t)y * strideUV;
                uint32_t* dstRow     = dst1080p + (size_t)y * MP4_DEC_W;
                for (int x = 0; x < MP4_DEC_W; x++) {
                    int sx = x * 2;
                    int yVal = ((int)yRow0[sx] + (int)yRow0[sx + 1] + (int)yRow1[sx] + (int)yRow1[sx + 1] + 2) >> 2;
                    int u = (int)uRow[x] - 128;
                    int v = (int)vRow[x] - 128;
                    int r = std::clamp(yVal + ((359 * v) >> 8), 0, 255);
                    int g = std::clamp(yVal - ((88 * u + 183 * v) >> 8), 0, 255);
                    int b = std::clamp(yVal + ((454 * u) >> 8), 0, 255);
                    dstRow[x] = makeDarkenedPixel((uint8_t)r, (uint8_t)g, (uint8_t)b);
                }
            }
            return;
        }

        // High-Clarity 1080p Bilinear + Luma Detail-Sharpened Upscaler (Eliminates blocky/grainy 720p/540p scaling!)
        int x0Tab[MP4_DEC_W], x1Tab[MP4_DEC_W], wxTab[MP4_DEC_W], uvXTab[MP4_DEC_W];
        int maxSrcX = std::max(0, srcW - 1);
        int uvMaxW  = std::max(0, (srcW >> 1) - 1);
        for (int x = 0; x < MP4_DEC_W; x++) {
            int fpX = (int)(((int64_t)x * (srcW - 1) << 8) / std::max(1, MP4_DEC_W - 1));
            int ix0 = std::clamp(fpX >> 8, 0, maxSrcX);
            x0Tab[x]  = ix0;
            x1Tab[x]  = std::min(ix0 + 1, maxSrcX);
            wxTab[x]  = fpX & 0xFF;
            uvXTab[x] = std::clamp((x * (srcW >> 1)) / MP4_DEC_W, 0, uvMaxW);
        }

        int maxSrcY = std::max(0, srcH - 1);
        int uvMaxH  = std::max(0, (srcH >> 1) - 1);
        for (int y = 0; y < MP4_DEC_H; y++) {
            int fpY = (int)(((int64_t)y * (srcH - 1) << 8) / std::max(1, MP4_DEC_H - 1));
            int sy0 = std::clamp(fpY >> 8, 0, maxSrcY);
            int sy1 = std::min(sy0 + 1, maxSrcY);
            int wy  = fpY & 0xFF;
            int invWy = 256 - wy;

            const uint8_t* yRow0 = yPlane + (size_t)sy0 * strideY;
            const uint8_t* yRow1 = yPlane + (size_t)sy1 * strideY;
            int uvy = std::clamp((y * (srcH >> 1)) / MP4_DEC_H, 0, uvMaxH);
            const uint8_t* uRow = uPlane + (size_t)uvy * strideUV;
            const uint8_t* vRow = vPlane + (size_t)uvy * strideUV;
            uint32_t* dstRow = dst1080p + (size_t)y * MP4_DEC_W;

            for (int x = 0; x < MP4_DEC_W; x++) {
                int ix0 = x0Tab[x];
                int ix1 = x1Tab[x];
                int wx  = wxTab[x];
                int invWx = 256 - wx;

                int topY = ((int)yRow0[ix0] * invWx + (int)yRow0[ix1] * wx) >> 8;
                int botY = ((int)yRow1[ix0] * invWx + (int)yRow1[ix1] * wx) >> 8;
                int biY  = (topY * invWy + botY * wy) >> 8;

                // Subtle luma edge detail boost so upscaled streams look razor-sharp at 1080p
                int centerY = (int)yRow0[ix0];
                int yVal = std::clamp(biY + ((centerY - biY) >> 2), 0, 255);

                int uvx = uvXTab[x];
                int u = (int)uRow[uvx] - 128;
                int v = (int)vRow[uvx] - 128;
                int r = std::clamp(yVal + ((359 * v) >> 8), 0, 255);
                int g = std::clamp(yVal - ((88 * u + 183 * v) >> 8), 0, 255);
                int b = std::clamp(yVal + ((454 * u) >> 8), 0, 255);
                dstRow[x] = makeDarkenedPixel((uint8_t)r, (uint8_t)g, (uint8_t)b);
            }
        }
    }

    bool decodeNextH264DisplayFrameToBuffer(uint32_t* dst1080p) {
#ifdef HAVE_OPENH264
        if (!fp || !dst1080p || !h264Decoder || frameOffsets.empty()) return false;

        int numFrames = (int)frameOffsets.size();
        const uint8_t trailingAud[6] = {0x00, 0x00, 0x00, 0x01, 0x09, 0xF0};

        for (int attempt = 0; attempt < 32; attempt++) {
            int pktIdx = h264NextPacketIdx;
            if (pktIdx < 0 || pktIdx >= numFrames) pktIdx = 0;

            uint32_t dispRank = ((size_t)pktIdx < sampleDisplayRank.size())
                ? sampleDisplayRank[pktIdx]
                : (uint32_t)pktIdx;
            uint64_t monotonicPoc = (h264LoopEpoch * (uint64_t)numFrames + (uint64_t)dispRank + 1ULL) * 2ULL;

            if (pktIdx + 1 >= numFrames) {
                h264NextPacketIdx = 0;
                h264LoopEpoch++;
            } else {
                h264NextPacketIdx = pktIdx + 1;
            }

            uint64_t off = frameOffsets[pktIdx];
            uint32_t sz = frameSizes[pktIdx];
            if (sz == 0 || sz > MP4_MAX_PACKET_BYTES) continue;

            if (packetScratch.size() < sz + 32) {
                packetScratch.resize(sz + 32);
            }
            pthread_mutex_lock(&fileMutex);
            bool okRead = (fseek(fp, (long)off, SEEK_SET) == 0) && (fread(packetScratch.data(), 1, sz, fp) == sz);
            pthread_mutex_unlock(&fileMutex);
            if (!okRead) continue;

            // Re-feed SPS/PPS header at start of every loop so custom song MP4s and 4K loops never lose parameter sets
            if (pktIdx == 0 && !avcCAnnexBHeader.empty()) {
                unsigned char* hdrYuv[3] = {nullptr, nullptr, nullptr};
                SBufferInfo hdrInfo;
                memset(&hdrInfo, 0, sizeof(hdrInfo));
                h264Decoder->DecodeFrame2(avcCAnnexBHeader.data(), (int)avcCAnnexBHeader.size(), hdrYuv, &hdrInfo);
            }

            const uint8_t* auPtr = nullptr;
            int auLen = 0;

            bool isAnnexB = (sz >= 4 && packetScratch[0] == 0 && packetScratch[1] == 0 &&
                             ((packetScratch[2] == 0 && packetScratch[3] == 1) || packetScratch[2] == 1));
            if (isAnnexB) {
                memcpy(packetScratch.data() + sz, trailingAud, 6);
                auPtr = packetScratch.data();
                auLen = (int)sz + 6;
            } else if (avcNalLenSize == 4) {
                size_t pos = 0;
                while (pos + 4 <= sz) {
                    uint32_t nalLen = readBE32(packetScratch.data() + pos);
                    packetScratch[pos + 0] = 0;
                    packetScratch[pos + 1] = 0;
                    packetScratch[pos + 2] = 0;
                    packetScratch[pos + 3] = 1;
                    if (nalLen == 0 || pos + 4 + nalLen > sz) break;
                    pos += 4 + nalLen;
                }
                // Append trailing AUD (00 00 00 01 09 F0) so OpenH264 marks bAuReadyFlag=true on the current packet immediately!
                memcpy(packetScratch.data() + sz, trailingAud, 6);
                auPtr = packetScratch.data();
                auLen = (int)sz + 6;
            } else {
                h264AnnexBScratch.clear();
                size_t pos = 0;
                const uint8_t sc[4] = {0, 0, 0, 1};
                while (pos + avcNalLenSize <= sz) {
                    uint32_t nalLen = 0;
                    for (uint8_t b = 0; b < avcNalLenSize; b++) {
                        nalLen = (nalLen << 8) | packetScratch[pos + b];
                    }
                    pos += avcNalLenSize;
                    if (nalLen == 0 || pos + nalLen > sz) break;
                    h264AnnexBScratch.insert(h264AnnexBScratch.end(), sc, sc + 4);
                    h264AnnexBScratch.insert(h264AnnexBScratch.end(),
                                             packetScratch.data() + pos,
                                             packetScratch.data() + pos + nalLen);
                    pos += nalLen;
                }
                h264AnnexBScratch.insert(h264AnnexBScratch.end(), trailingAud, trailingAud + 6);
                auPtr = h264AnnexBScratch.data();
                auLen = (int)h264AnnexBScratch.size();
            }

            unsigned char* yuvDst[3] = {nullptr, nullptr, nullptr};
            SBufferInfo sDstBufInfo;
            memset(&sDstBufInfo, 0, sizeof(sDstBufInfo));
            sDstBufInfo.uiInBsTimeStamp = monotonicPoc;
            h264Decoder->DecodeFrame2(auPtr, auLen, yuvDst, &sDstBufInfo);

            if (sDstBufInfo.iBufferStatus == 1 &&
                sDstBufInfo.pDst[0] && sDstBufInfo.pDst[1] && sDstBufInfo.pDst[2]) {
                int decW = sDstBufInfo.UsrData.sSystemBuffer.iWidth;
                int decH = sDstBufInfo.UsrData.sSystemBuffer.iHeight;
                int strideY = sDstBufInfo.UsrData.sSystemBuffer.iStride[0];
                int strideUV = sDstBufInfo.UsrData.sSystemBuffer.iStride[1];
                if (decW > 0 && decH > 0) {
                    width = decW;
                    height = decH;
                    convertYuv420pTo1080p(sDstBufInfo.pDst[0], sDstBufInfo.pDst[1], sDstBufInfo.pDst[2],
                                          decW, decH, strideY, strideUV, dst1080p);
                    return true;
                }
            }
        }
#else
        (void)dst1080p;
#endif
        return false;
    }

    bool decodeSingleFrameToBuffer(int frameIdx, uint32_t* dst1080p) {
        if (isH264Stream) {
            return decodeNextH264DisplayFrameToBuffer(dst1080p);
        }
        if (!fp || !dst1080p || frameIdx < 0 || (size_t)frameIdx >= frameOffsets.size()) return false;
        uint64_t off = frameOffsets[frameIdx];
        uint32_t sz = frameSizes[frameIdx];
        if (sz == 0 || sz > MP4_MAX_PACKET_BYTES) return false;

        if (packetScratch.size() < sz) {
            packetScratch.resize(sz);
        }
        pthread_mutex_lock(&fileMutex);
        bool okRead = (fseek(fp, (long)off, SEEK_SET) == 0) && (fread(packetScratch.data(), 1, sz, fp) == sz);
        pthread_mutex_unlock(&fileMutex);
        if (!okRead) return false;

        // Support uncompressed 1080p raw RGB24 or RGBA32 frames inside MP4 container if present
        if (sz == (uint32_t)(MP4_DEC_W * MP4_DEC_H * 3)) {
            const uint8_t* src = packetScratch.data();
            for (int i = 0; i < MP4_DEC_W * MP4_DEC_H; i++) {
                dst1080p[i] = makeDarkenedPixel(src[0], src[1], src[2]);
                src += 3;
            }
            return true;
        } else if (sz == (uint32_t)(MP4_DEC_W * MP4_DEC_H * 4)) {
            const uint8_t* src = packetScratch.data();
            for (int i = 0; i < MP4_DEC_W * MP4_DEC_H; i++) {
                dst1080p[i] = makeDarkenedPixel(src[0], src[1], src[2]);
                src += 4;
            }
            return true;
        } else if (sz == (uint32_t)(1280 * 720 * 3)) {
            // Direct 720p HD frame fast path (1280x720 -> 1920x1080 via fixed-point scaling)
            const uint8_t* src = packetScratch.data();
            uint32_t stepX = ((uint32_t)1280 << 16) / (uint32_t)MP4_DEC_W;
            uint32_t stepY = ((uint32_t)720 << 16) / (uint32_t)MP4_DEC_H;
            for (int y = 0; y < MP4_DEC_H; y++) {
                int sy = (int)(((uint32_t)y * stepY) >> 16);
                const uint8_t* srcRow = src + (size_t)sy * 1280 * 3;
                uint32_t* dstRow = dst1080p + (size_t)y * MP4_DEC_W;
                uint32_t accX = 0;
                for (int x = 0; x < MP4_DEC_W; x++) {
                    int sx = (int)(accX >> 16);
                    accX += stepX;
                    const uint8_t* p = srcRow + sx * 3;
                    dstRow[x] = makeDarkenedPixel(p[0], p[1], p[2]);
                }
            }
            return true;
        } else if (sz > 32 && packetScratch[0] == 'P' && packetScratch[1] == '6' && packetScratch[2] == '\n') {
            // Fast PPM bypass: find 3rd newline to extract RGB data with zero stb_image allocation
            int nl = 0;
            size_t dataOff = 0;
            for (size_t i = 0; i < 64 && i < sz; i++) {
                if (packetScratch[i] == '\n') {
                    nl++;
                    if (nl == 3) { dataOff = i + 1; break; }
                }
            }
            if (dataOff > 0 && sz >= dataOff + MP4_DEC_W * MP4_DEC_H * 3) {
                const uint8_t* src = packetScratch.data() + dataOff;
                for (int i = 0; i < MP4_DEC_W * MP4_DEC_H; i++) {
                    dst1080p[i] = makeDarkenedPixel(src[0], src[1], src[2]);
                    src += 3;
                }
                return true;
            } else if (dataOff > 0 && sz >= dataOff + 1280 * 720 * 3) {
                const uint8_t* src = packetScratch.data() + dataOff;
                uint32_t stepX = ((uint32_t)1280 << 16) / (uint32_t)MP4_DEC_W;
                uint32_t stepY = ((uint32_t)720 << 16) / (uint32_t)MP4_DEC_H;
                for (int y = 0; y < MP4_DEC_H; y++) {
                    int sy = (int)(((uint32_t)y * stepY) >> 16);
                    const uint8_t* srcRow = src + (size_t)sy * 1280 * 3;
                    uint32_t* dstRow = dst1080p + (size_t)y * MP4_DEC_W;
                    uint32_t accX = 0;
                    for (int x = 0; x < MP4_DEC_W; x++) {
                        int sx = (int)(accX >> 16);
                        accX += stepX;
                        const uint8_t* p = srcRow + sx * 3;
                        dstRow[x] = makeDarkenedPixel(p[0], p[1], p[2]);
                    }
                }
                return true;
            }
        }

        int imgW = 0, imgH = 0, imgCh = 0;
        unsigned char* rgb = stbi_load_from_memory(packetScratch.data(), (int)sz, &imgW, &imgH, &imgCh, 3);
        if (!rgb || imgW <= 0 || imgH <= 0) {
            if (rgb) stbi_image_free(rgb);
            return false;
        }

        if (imgW == MP4_DEC_W && imgH == MP4_DEC_H) {
            // 1:1 Native Full HD 1920x1080 pixel path (Zero downscaling, zero pixelation!)
            const uint8_t* src = rgb;
            int totalPx = MP4_DEC_W * MP4_DEC_H;
            for (int i = 0; i < totalPx; i++) {
                dst1080p[i] = makeDarkenedPixel(src[0], src[1], src[2]);
                src += 3;
            }
        } else {
            // Fast 16.16 fixed-point scaling into 1920x1080 target buffer (eliminates 2M 64-bit divisions per frame!)
            uint32_t stepX = ((uint32_t)imgW << 16) / (uint32_t)MP4_DEC_W;
            uint32_t stepY = ((uint32_t)imgH << 16) / (uint32_t)MP4_DEC_H;
            for (int y = 0; y < MP4_DEC_H; y++) {
                int sy = (int)(((uint32_t)y * stepY) >> 16);
                const uint8_t* srcRow = rgb + (size_t)sy * imgW * 3;
                uint32_t* dstRow = dst1080p + (size_t)y * MP4_DEC_W;
                uint32_t accX = 0;
                for (int x = 0; x < MP4_DEC_W; x++) {
                    int sx = (int)(accX >> 16);
                    accX += stepX;
                    const uint8_t* p = srcRow + sx * 3;
                    dstRow[x] = makeDarkenedPixel(p[0], p[1], p[2]);
                }
            }
        }

        stbi_image_free(rgb);
        return true;
    }

    static void* decodeThreadFunc(void* arg) {
        Mp4VideoPlayer* self = (Mp4VideoPlayer*)arg;
        int writeSlot = 1;
        while (!self->stopRequested.load()) {
            int want = self->targetFrameIdx.load();
            int cur = self->decodedFrameIdx.load();
            if (want != cur && !self->frameOffsets.empty()) {
                int activeSlot = self->readyBufIdx.load();
                writeSlot = (activeSlot == 0) ? 1 : 0;
                if (self->isH264Stream) {
                    if (self->decodeNextH264DisplayFrameToBuffer(self->frameBuf[writeSlot])) {
                        self->readyBufIdx.store(writeSlot);
                        self->decodedFrameIdx.store(want);
                    } else {
                        sceKernelUsleep(1000);
                    }
                } else {
                    int clamped = want % (int)self->frameOffsets.size();
                    if (clamped < 0) clamped = 0;
                    uint64_t wantOff = self->frameOffsets[clamped];
                    if (wantOff == self->lastDecodedFileOffset && self->readyBufIdx.load() >= 0) {
                        self->decodedFrameIdx.store(want);
                        sceKernelUsleep(800);
                    } else if (self->decodeSingleFrameToBuffer(clamped, self->frameBuf[writeSlot])) {
                        self->lastDecodedFileOffset = wantOff;
                        self->readyBufIdx.store(writeSlot);
                        self->decodedFrameIdx.store(want);
                    } else {
                        sceKernelUsleep(1000);
                    }
                }
            } else {
                sceKernelUsleep(800);
            }
        }
        return nullptr;
    }

    bool open(const std::string& path) {
        close();
        initBuffers();
        if (!frameBuf[0] || !frameBuf[1]) {
            statusMsg = "MP4 ERR: Out of memory allocating 1080p framebuffers";
            return false;
        }

        fp = fopen(path.c_str(), "rb");
        if (!fp) return false;
        setvbuf(fp, NULL, _IOFBF, 262144); // 262KB read-ahead cache for smooth 1080p streaming
        filePath = path;
        hasFile = true;

        fseek(fp, 0, SEEK_END);
        uint64_t fileSize = (uint64_t)ftell(fp);
        fseek(fp, 0, SEEK_SET);

        parseBoxes(0, fileSize, nullptr);

        size_t slashPos = path.find_last_of('/');
        std::string shortName = (slashPos != std::string::npos) ? path.substr(slashPos + 1) : path;

        if (frameOffsets.empty()) {
            statusMsg = "MP4 ERR: No video track in " + shortName;
            fclose(fp);
            fp = nullptr;
            filePath.clear();
            hasFile = false;
            return false;
        }

        if (isH264Stream) {
            if (initH264Decoder() && decodeNextH264DisplayFrameToBuffer(frameBuf[0])) {
                isDecodable = true;
                lastDecodedFileOffset = frameOffsets[0];
                readyBufIdx.store(0);
                decodedFrameIdx.store(0);
                targetFrameIdx.store(0);
                stopRequested.store(false);
                char buf[256];
                snprintf(buf, sizeof(buf), "MP4 H264: %s (%dx%d @ %dfps)",
                         shortName.c_str(), width, height, (int)(fps + 0.5));
                statusMsg = buf;
                if (pthread_create(&decodeThread, nullptr, decodeThreadFunc, this) == 0) {
                    threadRunning.store(true);
                }
                return true;
            }
        } else {
            // Verify frame 0 decodes cleanly (or probe a middle frame in case frame 0 is empty)
            int probeIdx = std::min((int)frameOffsets.size() - 1, (int)(fps * 1.0));
            if (decodeSingleFrameToBuffer(0, frameBuf[0]) ||
                (probeIdx > 0 && decodeSingleFrameToBuffer(probeIdx, frameBuf[0]))) {
                isDecodable = true;
                lastDecodedFileOffset = frameOffsets[0];
                readyBufIdx.store(0);
                decodedFrameIdx.store(0);
                targetFrameIdx.store(0);
                stopRequested.store(false);
                char buf[256];
                snprintf(buf, sizeof(buf), "MP4 1080P: %s (%dx%d @ %dfps)",
                         shortName.c_str(), width, height, (int)(fps + 0.5));
                statusMsg = buf;
                if (pthread_create(&decodeThread, nullptr, decodeThreadFunc, this) == 0) {
                    threadRunning.store(true);
                }
                return true;
            }
        }

        char errBuf[256];
        snprintf(errBuf, sizeof(errBuf),
                 "MP4 CODEC [%s] IN %s NEEDS H.264 OR MJPEG-IN-MP4",
                 codecFourCC[0] ? codecFourCC : "RAW", shortName.c_str());
        statusMsg = errBuf;
        destroyH264Decoder();
        isDecodable = false;
        fclose(fp);
        fp = nullptr;
        filePath.clear();
        hasFile = false;
        return false;
    }

    // Request decoding for current song timestamp; blits native 1920x1080 frame in one burst
    bool updateAndBlitFullStage(double songNowSec, uint32_t* dst1080p, const uint32_t* stageCache1080p,
                                int horizonY, int hitY, int topW, int botW,
                                int hudX, int hudY, int hudW, int odoY, int odoH,
                                bool transparentHighway = false) {
        if (!isDecodable || frameOffsets.empty()) return false;

        int fIdx = (int)(songNowSec * fps);
        if (fIdx < 0) fIdx = 0;
        if (fIdx >= (int)frameOffsets.size()) {
            fIdx = fIdx % (int)frameOffsets.size();
        }
        targetFrameIdx.store(fIdx);

        int rSlot = readyBufIdx.load();
        if (rSlot < 0 || !frameBuf[rSlot]) return false;
        const uint32_t* src1080p = frameBuf[rSlot];

        // 1. Top sky region above horizonY: direct burst copy from 1080p video frame
        if (horizonY > 0) {
            memcpy(dst1080p, src1080p, (size_t)horizonY * 1920 * 4);
        }

        // 2. Scanlines horizonY..1079: copy left/right stage video wings and 3D highway in one single pass (zero double-writes!)
        for (int y = horizonY; y < 1080; y++) {
            double p = (double)(y - horizonY) / (double)(hitY - horizonY);
            int curW = topW + (int)((botW - topW) * p);
            int curX0 = (1920 - curW) / 2;
            int railW = std::max(8, (int)(7 + 18 * p));
            int hwyLeft = std::max(0, curX0 - railW);
            int hwyRight = std::min(1920, curX0 + curW + railW);

            uint32_t* dstRow = dst1080p + (size_t)y * 1920;
            const uint32_t* vidRow = src1080p + (size_t)y * 1920;
            const uint32_t* cacheRow = stageCache1080p + (size_t)y * 1920;

            if (!transparentHighway || (y >= hitY - 6 && y <= hitY + 6)) {
                if (hwyLeft > 0) {
                    memcpy(dstRow, vidRow, (size_t)hwyLeft * 4);
                }
                if (hwyRight > hwyLeft) {
                    memcpy(dstRow + hwyLeft, cacheRow + hwyLeft, (size_t)(hwyRight - hwyLeft) * 4);
                }
                if (hwyRight < 1920) {
                    memcpy(dstRow + hwyRight, vidRow + hwyRight, (size_t)(1920 - hwyRight) * 4);
                }
            } else {
                // Transparent highway: copy full video row, then overlay 3D side rails & string lines
                memcpy(dstRow, vidRow, 1920 * 4);
                int leftRailEnd = std::min(1920, curX0);
                if (leftRailEnd > hwyLeft) {
                    memcpy(dstRow + hwyLeft, cacheRow + hwyLeft, (size_t)(leftRailEnd - hwyLeft) * 4);
                }
                int rightRailStart = std::max(0, curX0 + curW);
                if (hwyRight > rightRailStart) {
                    memcpy(dstRow + rightRailStart, cacheRow + rightRailStart, (size_t)(hwyRight - rightRailStart) * 4);
                }
                float laneW = (float)curW / 5.0f;
                for (int div = 1; div < 5; div++) {
                    int ix = curX0 + (int)(div * laneW);
                    if ((unsigned)ix < 1920u) dstRow[ix] = cacheRow[ix];
                }
                for (int l = 0; l < 5; l++) {
                    int sx = curX0 + (int)((l + 0.5f) * laneW);
                    if ((unsigned)sx < 1920u) dstRow[sx] = cacheRow[sx];
                }
            }
        }

        (void)hudX; (void)hudY; (void)hudW; (void)odoY; (void)odoH;
        return true;
    }

    // Stream live 1920x1080 MP4 video behind Title Screen / Song Selector with fast SWAR 2-channel tinting
    bool updateAndBlitMenuBackdrop(double menuTimeSec, uint32_t* dst1080p,
                                   uint32_t tintTopCol, uint32_t tintBotCol, int tintAlpha256 = 136) {
        if (!isDecodable || !dst1080p || frameOffsets.empty()) return false;

        int fIdx = (int)(menuTimeSec * fps);
        if (fIdx < 0) fIdx = 0;
        fIdx = fIdx % (int)frameOffsets.size();
        targetFrameIdx.store(fIdx);

        int rSlot = readyBufIdx.load();
        if (rSlot < 0 || !frameBuf[rSlot]) return false;
        const uint32_t* src1080p = frameBuf[rSlot];

        if (tintAlpha256 <= 0) {
            memcpy(dst1080p, src1080p, (size_t)MP4_DEC_W * MP4_DEC_H * 4);
            return true;
        }

        uint32_t invA = (uint32_t)(256 - tintAlpha256);
        int topR = (tintTopCol >> 16) & 0xFF, topG = (tintTopCol >> 8) & 0xFF, topB = tintTopCol & 0xFF;
        int botR = (tintBotCol >> 16) & 0xFF, botG = (tintBotCol >> 8) & 0xFF, botB = tintBotCol & 0xFF;

        for (int y = 0; y < 1080; y++) {
            uint32_t tR = (uint32_t)(topR + ((botR - topR) * y) / 1080);
            uint32_t tG = (uint32_t)(topG + ((botG - topG) * y) / 1080);
            uint32_t tB = (uint32_t)(topB + ((botB - topB) * y) / 1080);
            uint32_t preRB = ((tR << 16) | tB) * (uint32_t)tintAlpha256;
            uint32_t preG  = (tG << 8) * (uint32_t)tintAlpha256;

            const uint32_t* sRow = src1080p + (size_t)y * 1920;
            uint32_t* dRow = dst1080p + (size_t)y * 1920;
            for (int x = 0; x < 1920; x++) {
                uint32_t sc = sRow[x];
                uint32_t rb = (((sc & 0x00FF00FFu) * invA + preRB) >> 8) & 0x00FF00FFu;
                uint32_t g  = (((sc & 0x0000FF00u) * invA + preG)  >> 8) & 0x0000FF00u;
                dRow[x] = 0xFF000000u | rb | g;
            }
        }
        return true;
    }

    const char* getActiveBackdropName() const {
        if (!filePath.empty()) {
            size_t slash = filePath.find_last_of("/\\");
            return (slash != std::string::npos) ? filePath.c_str() + slash + 1 : filePath.c_str();
        }
        return "CONCERT 1080P";
    }

    void switchRandomBackdropFromPool();
};

// Fast MP4 header validator that keeps real H.264 ('h264'/'avc1') Pexels MP4 videos
// and automatically purges legacy still-image pan/zoom ('mjpa') or corrupted Pexels MP4 files!
static inline bool isValidDecodableMp4OnDisk(const std::string& path, bool autoDeleteCorruptPexels = true) {
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    int64_t fsz = (int64_t)ftell(fp);
    if (fsz <= 8192) {
        fclose(fp);
        return false;
    }

    size_t slash = path.find_last_of("/\\");
    std::string fname = (slash != std::string::npos) ? path.substr(slash + 1) : path;
    if (fname.rfind("Pexels_", 0) == 0) {
        bool validPexelsMp4 = false;
        if (fsz >= 100000LL) {
            fseek(fp, 0, SEEK_SET);
            uint8_t hdr[32];
            if (fread(hdr, 1, 32, fp) == 32 &&
                memcmp(hdr + 4, "ftyp", 4) == 0 &&
                memcmp(hdr + 28, "mdat", 4) == 0) {
                uint64_t mdatSz = Mp4VideoPlayer::readBE32(hdr + 24);
                uint64_t moovOff = 24ULL + mdatSz;
                if (mdatSz > 32768 && moovOff + 32ULL <= (uint64_t)fsz) {
                    if (fseek(fp, (long)moovOff, SEEK_SET) == 0) {
                        size_t moovScanLen = (size_t)std::min<uint64_t>((uint64_t)fsz - moovOff, 65536ULL);
                        std::vector<uint8_t> moovBuf(moovScanLen);
                        if (fread(moovBuf.data(), 1, moovScanLen, fp) == moovScanLen &&
                            moovScanLen >= 16 && memcmp(moovBuf.data() + 4, "moov", 4) == 0) {
                            for (size_t k = 8; k + 4 <= moovScanLen; k++) {
                                if (memcmp(moovBuf.data() + k, "h264", 4) == 0 ||
                                    memcmp(moovBuf.data() + k, "avc1", 4) == 0) {
                                    validPexelsMp4 = true;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }
        fclose(fp);
        if (!validPexelsMp4 && autoDeleteCorruptPexels) {
            unlink(path.c_str());
        }
        return validPexelsMp4;
    }

    fclose(fp);
    return true;
}

// Collect all .mp4 files inside a directory (plus 1 subfolder level deep)
static void collectMp4FilesInDir(const std::string& dirPath, std::vector<std::string>& outList, int depth = 0) {
    DIR* d = opendir(dirPath.c_str());
    if (!d) return;
    std::string base = dirPath;
    if (!base.empty() && base.back() != '/') base += "/";
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        std::string fname = ent->d_name;
        std::string full = base + fname;
        if (fname.size() >= 4) {
            std::string ext = fname.substr(fname.size() - 4);
            for (char& c : ext) c = (char)tolower((unsigned char)c);
            if (ext == ".mp4") {
                if (isValidDecodableMp4OnDisk(full, true)) {
                    outList.push_back(full);
                }
                continue;
            }
        }
        if (depth < 1) {
            DIR* sub = opendir(full.c_str());
            if (sub) {
                closedir(sub);
                collectMp4FilesInDir(full, outList, depth + 1);
            }
        }
    }
    closedir(d);
}

// Helper: Deduplicate MP4 path vector by lowercase filename so mirrored files never appear twice in Viewer/Dropdown
static void deduplicateMp4ListByBasename(std::vector<std::string>& list) {
    std::vector<std::string> uniqueList;
    std::vector<std::string> seenNames;
    for (const auto& p : list) {
        size_t slash = p.find_last_of("/\\");
        std::string base = (slash != std::string::npos) ? p.substr(slash + 1) : p;
        for (char& c : base) c = (char)tolower((unsigned char)c);
        bool exists = false;
        for (const auto& s : seenNames) {
            if (s == base) { exists = true; break; }
        }
        if (!exists) {
            seenNames.push_back(base);
            uniqueList.push_back(p);
        }
    }
    list.swap(uniqueList);
}

// Separate Folder #1: Built-In Space & Galaxy 1080p MP4 folder (/data/GH/space_backgrounds & /app0/assets/space_backgrounds)
static void collectBuiltInSpaceMp4Files(std::vector<std::string>& outList) {
    const char* spaceDirs[] = {
        "/data/GH/space_backgrounds",
        "/data/GH/Space_Backgrounds",
        "/data/space_backgrounds",
        "/mnt/usb0/GH/space_backgrounds",
        "/mnt/usb1/GH/space_backgrounds",
        "/app0/assets/space_backgrounds"
    };
    for (const char* dir : spaceDirs) {
        collectMp4FilesInDir(dir, outList, 0);
    }
    deduplicateMp4ListByBasename(outList);
    std::sort(outList.begin(), outList.end());
}

// Separate Folder #2: User-Installed 1080p MP4 folder (/data/GH_backgrounds & /data/GH/backgrounds)
static void collectUserInstalledMp4Files(std::vector<std::string>& outList) {
    const char* userDirs[] = {
        "/data/GH_backgrounds",
        "/data/GH/backgrounds",
        "/data/GH/Backgrounds",
        "/data/GH/background",
        "/data/backgrounds",
        "/mnt/usb0/GH_backgrounds",
        "/mnt/usb0/GH/backgrounds",
        "/mnt/usb0/backgrounds",
        "/mnt/usb1/GH_backgrounds",
        "/mnt/usb1/GH/backgrounds"
    };
    for (const char* dir : userDirs) {
        collectMp4FilesInDir(dir, outList, 0);
    }
    deduplicateMp4ListByBasename(outList);
    std::sort(outList.begin(), outList.end());
    g_userBgMp4Paths = outList;
}

static inline void discoverUserBgMp4s() {
    std::vector<std::string> userMp4s;
    collectUserInstalledMp4Files(userMp4s);
}

// Open a specific real Space & Galaxy 1080p60 MP4 (#0..#19) from /data/GH/space_backgrounds
// (or any real .mp4 file present in /data/GH/space_backgrounds if custom named)
static bool openSpaceGalaxyByIndex(Mp4VideoPlayer& player, int spaceIdx) {
    if (spaceIdx < 0 || spaceIdx >= NUM_SPACE_BACKGROUNDS) spaceIdx = 0;
    const char* spaceDirs[] = {
        "/data/GH/space_backgrounds/",
        "/mnt/usb0/GH/space_backgrounds/",
        "/app0/assets/space_backgrounds/"
    };
    for (const char* dir : spaceDirs) {
        std::string fullPath = std::string(dir) + g_spaceGalaxyCatalog[spaceIdx].fileName;
        if (FILE* f = fopen(fullPath.c_str(), "rb")) {
            fclose(f);
            if (player.open(fullPath)) {
                return true;
            }
        }
    }
    // Also check if any .mp4 files exist in /data/GH/space_backgrounds/
    std::vector<std::string> spaceFiles;
    collectBuiltInSpaceMp4Files(spaceFiles);
    if (!spaceFiles.empty()) {
        const std::string& pick = spaceFiles[(size_t)spaceIdx % spaceFiles.size()];
        if (player.open(pick)) return true;
    }
    player.statusMsg = "RUN ./download_space_backgrounds.sh & FTP TO /data/GH/space_backgrounds";
    return false;
}

// Build the human-readable list of dropdown items for Settings -> Background MP4 Selector
struct BgDropdownItem {
    std::string label;
    bool isBuiltInSpace;
    int spaceIdx;
    std::string userFilePath;
};

static void buildBgDropdownList(std::vector<BgDropdownItem>& outItems) {
    outItems.clear();
    // Index 0 is always RANDOMIZE (AUTO-SWITCH)
    BgDropdownItem rndItem;
    if (g_bgPoolMode == BG_POOL_BUILTIN_SPACE) {
        rndItem.label = "RANDOMIZE (20 REAL 1080P60 SPACE MP4S)";
    } else if (g_bgPoolMode == BG_POOL_USER_INSTALLED) {
        rndItem.label = "RANDOMIZE (USER INSTALLED MP4 FOLDER)";
    } else {
        rndItem.label = "RANDOMIZE (ALL SPACE + USER MP4S)";
    }
    rndItem.isBuiltInSpace = true;
    rndItem.spaceIdx = -1;
    outItems.push_back(rndItem);

    // Include the 20 Real Space & Galaxy 1080p60 backgrounds when Pool is SPACE or COMBINED
    if (g_bgPoolMode == BG_POOL_BUILTIN_SPACE || g_bgPoolMode == BG_POOL_COMBINED_ALL) {
        for (int i = 0; i < NUM_SPACE_BACKGROUNDS; i++) {
            BgDropdownItem item;
            char buf[160];
            snprintf(buf, sizeof(buf), "[SPACE 60FPS] %s (%ds)",
                     g_spaceGalaxyCatalog[i].displayName, g_spaceGalaxyCatalog[i].durationSec);
            item.label = buf;
            item.isBuiltInSpace = true;
            item.spaceIdx = i;
            outItems.push_back(item);
        }
    }

    // Include User-Installed MP4s from /data/GH_backgrounds & /data/GH/backgrounds when Pool is USER or COMBINED
    if (g_bgPoolMode == BG_POOL_USER_INSTALLED || g_bgPoolMode == BG_POOL_COMBINED_ALL) {
        std::vector<std::string> userFiles;
        collectUserInstalledMp4Files(userFiles);
        for (const std::string& uf : userFiles) {
            BgDropdownItem item;
            size_t slash = uf.find_last_of("/\\");
            std::string shortFn = (slash != std::string::npos) ? uf.substr(slash + 1) : uf;
            item.label = std::string("[USER] ") + shortFn;
            item.isBuiltInSpace = false;
            item.spaceIdx = -1;
            item.userFilePath = uf;
            outItems.push_back(item);
        }
    }
}

// Listes de videos mises en cache : l ecran des reglages les demandait a chaque image, ce qui
// relisait les dossiers et ouvrait chaque MP4 (chute d images). Reconstruites quand le mode change,
// apres invalidateBgLists() (suppression, telechargement, actualisation) et au plus tard toutes les 2 s.
static int g_bgListGen = 0;
static inline void invalidateBgLists() { g_bgListGen++; }

static bool bgCacheStale(int& gen, int& pool, std::chrono::steady_clock::time_point& at) {
    auto now = std::chrono::steady_clock::now();
    if (gen == g_bgListGen && pool == (int)g_bgPoolMode && now - at < std::chrono::seconds(2)) return false;
    gen = g_bgListGen; pool = (int)g_bgPoolMode; at = now;
    return true;
}

static const std::vector<BgDropdownItem>& cachedBgDropdownList() {
    static std::vector<BgDropdownItem> s_items;
    static int s_gen = -1, s_pool = -1;
    static std::chrono::steady_clock::time_point s_at;
    if (bgCacheStale(s_gen, s_pool, s_at)) buildBgDropdownList(s_items);
    return s_items;
}

// Videos de la visionneuse (integrees + installees), meme cache
static void cachedViewerVideos(std::vector<std::string>& out) {
    static std::vector<std::string> s_list;
    static int s_gen = -1, s_pool = -1;
    static std::chrono::steady_clock::time_point s_at;
    if (bgCacheStale(s_gen, s_pool, s_at)) {
        s_list.clear();
        collectBuiltInSpaceMp4Files(s_list);
        collectUserInstalledMp4Files(s_list);
    }
    out = s_list;
}

static int getBackgroundDropdownCount() {
    return std::max(1, (int)cachedBgDropdownList().size());
}

static std::string getBackgroundDropdownLabel(int idx) {
    const std::vector<BgDropdownItem>& items = cachedBgDropdownList();
    if (items.empty()) return "RANDOMIZE (20 REAL 1080P60 SPACE MP4S)";
    int clamped = std::clamp(idx, 0, (int)items.size() - 1);
    return items[clamped].label;
}

inline void Mp4VideoPlayer::switchRandomBackdropFromPool() {
    int nextSpace = rand() % NUM_SPACE_BACKGROUNDS;
    if (g_bgPoolMode == BG_POOL_USER_INSTALLED) {
        std::vector<std::string> userPool;
        collectUserInstalledMp4Files(userPool);
        if (!userPool.empty()) {
            const std::string& cand = userPool[rand() % userPool.size()];
            if (open(cand)) return;
        }
    }
    openSpaceGalaxyByIndex(*this, nextSpace);
}

// 1. If songDir is non-empty, check the playing song's folder first for any custom .mp4 file!
// 2. Otherwise (or if no song-specific .mp4 exists), open the user's selected Background MP4 from the Settings
//    dropdown or randomize from the active pool (Built-In 20 Space & Galaxies vs User-Installed folder)!
static bool openSongOrDefaultVideo(Mp4VideoPlayer& player, const std::string& songDir) {
    std::string lastFailedStatus;

    static bool seeded = false;
    if (!seeded) {
        srand((unsigned int)time(nullptr) ^ (unsigned int)clock());
        seeded = true;
    }

    // STEP 1: Always check the song's folder for any custom .mp4 video when launching a song
    if (!songDir.empty() && g_songSpecificMp4Priority) {
        std::string normDir = songDir;
        if (normDir.back() != '/') normDir += "/";

        std::vector<std::string> songCandidates;
        const char* preferred[] = {
            "video_1080p.mp4", "Video_1080p.mp4", "VIDEO_1080P.MP4",
            "background_1080p.mp4", "Background_1080p.mp4",
            "video.mp4", "Video.mp4", "VIDEO.mp4", "VIDEO.MP4", "video.MP4",
            "background.mp4", "Background.mp4", "BACKGROUND.MP4",
            "bg.mp4", "BG.mp4", "Bg.mp4", "video_ps4.mp4", "song.mp4", "Song.mp4"
        };
        for (const char* name : preferred) {
            std::string cand = normDir + name;
            if (FILE* f = fopen(cand.c_str(), "rb")) {
                fclose(f);
                if (std::find(songCandidates.begin(), songCandidates.end(), cand) == songCandidates.end()) {
                    songCandidates.push_back(cand);
                }
            }
        }

        // Also scan folder directly for ANY other file ending with .mp4 (case-insensitive)
        DIR* sd = opendir(normDir.c_str());
        if (sd) {
            struct dirent* ent;
            while ((ent = readdir(sd)) != nullptr) {
                if (ent->d_name[0] == '.') continue;
                std::string fn = ent->d_name;
                if (fn.size() >= 4) {
                    std::string ext = fn.substr(fn.size() - 4);
                    for (char& c : ext) c = (char)tolower((unsigned char)c);
                    if (ext == ".mp4") {
                        std::string full = normDir + fn;
                        if (std::find(songCandidates.begin(), songCandidates.end(), full) == songCandidates.end()) {
                            songCandidates.push_back(full);
                        }
                    }
                }
            }
            closedir(sd);
        }

        for (const std::string& cand : songCandidates) {
            if (player.open(cand)) {
                return true;
            }
            if (!player.statusMsg.empty()) lastFailedStatus = player.statusMsg;
        }
    }

    // STEP 2A: If a specific user/MLW/Pexels MP4 path is locked (g_selectedBgUserPath), open it directly
    if (g_selectedBgDropdownIdx > 0 && !g_selectedBgUserPath.empty()) {
        if (isValidDecodableMp4OnDisk(g_selectedBgUserPath, true) && player.open(g_selectedBgUserPath)) {
            return true;
        }
    }

    // STEP 2B: Check if a specific item is selected in the Settings Background Dropdown List
    std::vector<BgDropdownItem> items;
    buildBgDropdownList(items);
    if (g_selectedBgDropdownIdx > 0 && g_selectedBgDropdownIdx < (int)items.size()) {
        const BgDropdownItem& chosen = items[g_selectedBgDropdownIdx];
        if (chosen.isBuiltInSpace && chosen.spaceIdx >= 0) {
            if (openSpaceGalaxyByIndex(player, chosen.spaceIdx)) {
                return true;
            }
        } else if (!chosen.userFilePath.empty()) {
            if (player.open(chosen.userFilePath)) {
                g_selectedBgUserPath = chosen.userFilePath;
                return true;
            }
            if (!player.statusMsg.empty()) lastFailedStatus = player.statusMsg;
        }
    }

    // STEP 3: Randomize from the active Background Pool (Built-In Space vs User-Installed vs Combined)
    if (g_bgPoolMode == BG_POOL_USER_INSTALLED) {
        std::vector<std::string> userPool;
        collectUserInstalledMp4Files(userPool);
        if (!userPool.empty()) {
            for (size_t i = userPool.size() - 1; i > 0; --i) {
                size_t j = (size_t)rand() % (i + 1);
                std::swap(userPool[i], userPool[j]);
            }
            for (const std::string& cand : userPool) {
                if (player.open(cand)) return true;
                if (!player.statusMsg.empty()) lastFailedStatus = player.statusMsg;
            }
        }
        int rndSpace = rand() % 20;
        openSpaceGalaxyByIndex(player, rndSpace);
        if (!lastFailedStatus.empty()) {
            player.statusMsg = lastFailedStatus;
        } else {
            player.statusMsg = "USER FOLDER EMPTY (/data/GH_backgrounds) -> USING SPACE MP4";
        }
        return true;
    }

    if (g_bgPoolMode == BG_POOL_COMBINED_ALL) {
        std::vector<std::string> spacePool;
        collectBuiltInSpaceMp4Files(spacePool);
        std::vector<std::string> userPool;
        collectUserInstalledMp4Files(userPool);

        if (spacePool.empty() && !userPool.empty()) {
            for (size_t i = userPool.size() - 1; i > 0; --i) {
                size_t j = (size_t)rand() % (i + 1);
                std::swap(userPool[i], userPool[j]);
            }
            for (const std::string& cand : userPool) {
                if (player.open(cand)) return true;
            }
        } else if (!userPool.empty()) {
            int totalChoices = (int)spacePool.size() + (int)userPool.size();
            int pick = rand() % std::max(1, totalChoices);
            if (pick >= (int)spacePool.size()) {
                std::string cand = userPool[pick - (int)spacePool.size()];
                if (player.open(cand)) return true;
            }
        }
    }

    // Default / Built-In Space & Galaxy pool: pick one of the 20 Space & Galaxy 1080p backgrounds!
    int rndSpace = rand() % 20;
    return openSpaceGalaxyByIndex(player, rndSpace);
}

static std::string findSongMp4File(const std::string& songDir) {
    if (songDir.empty()) return "";
    std::string normDir = songDir;
    if (normDir.back() != '/') normDir += "/";

    const char* preferred[] = {
        "video_1080p.mp4", "background_1080p.mp4", "video.mp4",
        "background.mp4", "bg.mp4", "video_ps4.mp4", "song.mp4"
    };
    for (const char* name : preferred) {
        std::string cand = normDir + name;
        if (FILE* f = fopen(cand.c_str(), "rb")) {
            fclose(f);
            return cand;
        }
    }

    std::vector<std::string> songMp4s;
    collectMp4FilesInDir(normDir, songMp4s, 1);
    if (!songMp4s.empty()) {
        return songMp4s[0];
    }
    return "";
}

