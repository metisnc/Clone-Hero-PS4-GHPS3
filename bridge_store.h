#pragma once
// ============================================================================
// Clone Hero PS4 — Native Bridge / Chorus Encore (enchor.us) Song Store Client
// & Native SNGPKG (.sng) Binary Package Unpacker (Build v1.36)
// ============================================================================
// Features:
//   1. Full Live Enchor.us Website Search (HTTPS TLS 1.2 via BearSSL):
//      - Queries https://api.enchor.us/search directly from the PS4 for any
//        song, artist, album, or charter across the entire Chorus Encore database!
//      - Supports pagination (40 results per page + [R2] Load Next Page).
//   2. Non-Blocking / Large-Stack Worker Pthreads (Fixes 96% Unpack Crash):
//      - Uses 1 MB pthread stack size + heap-allocated I/O buffers so the PS4's
//        default 64 KB pthread stack never overflows at 96%-99% when unpacking!
//   3. Duplicate Download Prevention & Clean Re-Install After Delete:
//      - Tracks installed songs on disk (/data/GH/<Artist - Song>/ and MD5 tag).
//      - Prevents downloading an already-installed song twice in a row, while
//        automatically unlocking re-download if the song is deleted from Tracklist.
// ============================================================================

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <cctype>
#include <atomic>

#ifdef HAVE_BEARSSL
#include "bearssl.h"
#endif

static std::string downloadHost = "files.enchor.us";

static inline bool queryUdpDnsARecord(const std::string& host, const char* dnsServerIp, struct in_addr* outAddr) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return false;

    struct timeval tv;
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    struct sockaddr_in dnsAddr;
    memset(&dnsAddr, 0, sizeof(dnsAddr));
    dnsAddr.sin_family = AF_INET;
    dnsAddr.sin_port = htons(53);
    inet_pton(AF_INET, dnsServerIp, &dnsAddr.sin_addr);

    uint8_t pkt[512];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x42; pkt[1] = 0x37; // Transaction ID
    pkt[2] = 0x01; pkt[3] = 0x00; // Standard query, recursion desired
    pkt[4] = 0x00; pkt[5] = 0x01; // 1 question

    size_t pos = 12;
    size_t start = 0;
    while (start < host.size()) {
        size_t dot = host.find('.', start);
        if (dot == std::string::npos) dot = host.size();
        size_t len = dot - start;
        if (len == 0 || len > 63 || pos + len + 8 >= sizeof(pkt)) {
            close(s);
            return false;
        }
        pkt[pos++] = (uint8_t)len;
        for (size_t i = 0; i < len; i++) pkt[pos++] = (uint8_t)host[start + i];
        start = dot + 1;
    }
    pkt[pos++] = 0x00; // End of QNAME
    pkt[pos++] = 0x00; pkt[pos++] = 0x01; // QTYPE = A (1)
    pkt[pos++] = 0x00; pkt[pos++] = 0x01; // QCLASS = IN (1)

    if (sendto(s, pkt, pos, 0, (struct sockaddr*)&dnsAddr, sizeof(dnsAddr)) < 0) {
        close(s);
        return false;
    }

    uint8_t resp[512];
    ssize_t rlen = recvfrom(s, resp, sizeof(resp), 0, nullptr, nullptr);
    close(s);
    if (rlen < 28) return false;

    int ansCount = ((int)resp[6] << 8) | (int)resp[7];
    if (ansCount <= 0) return false;

    // Skip question section
    size_t rpos = 12;
    while (rpos < (size_t)rlen && resp[rpos] != 0) {
        if ((resp[rpos] & 0xC0) == 0xC0) { rpos += 2; break; }
        rpos += 1 + resp[rpos];
    }
    if (rpos < (size_t)rlen && resp[rpos] == 0) rpos++;
    rpos += 4; // skip QTYPE + QCLASS

    for (int a = 0; a < ansCount && rpos + 12 <= (size_t)rlen; a++) {
        if ((resp[rpos] & 0xC0) == 0xC0) {
            rpos += 2;
        } else {
            while (rpos < (size_t)rlen && resp[rpos] != 0) rpos += 1 + resp[rpos];
            if (rpos < (size_t)rlen) rpos++;
        }
        if (rpos + 10 > (size_t)rlen) break;
        uint16_t rtype = ((uint16_t)resp[rpos] << 8) | resp[rpos + 1];
        uint16_t rdlen = ((uint16_t)resp[rpos + 8] << 8) | resp[rpos + 9];
        rpos += 10;
        if (rtype == 1 && rdlen == 4 && rpos + 4 <= (size_t)rlen) {
            memcpy(&outAddr->s_addr, resp + rpos, 4);
            return true;
        }
        rpos += rdlen;
    }
    return false;
}

static inline bool resolveHostIPv4(const std::string& host, struct in_addr* outAddr) {
    if (host.empty() || !outAddr) return false;
    if (inet_pton(AF_INET, host.c_str(), outAddr) > 0) return true;
    if (host == "files.enchor.us") return inet_pton(AF_INET, "172.67.169.186", outAddr) > 0;
    if (host == "api.enchor.us" || host == "enchor.us") return inet_pton(AF_INET, "5.161.71.77", outAddr) > 0;
    if (host == "rhythmverse.co" || host == "www.rhythmverse.co") return inet_pton(AF_INET, "65.109.20.141", outAddr) > 0;
    if (host == "mylivewallpapers.com" || host == "www.mylivewallpapers.com") {
        return inet_pton(AF_INET, "192.124.249.110", outAddr) > 0;
    }
    if (host == "api.dailymotion.com") return inet_pton(AF_INET, "18.64.236.68", outAddr) > 0;
    if (host == "s1.dmcdn.net" || host == "s2.dmcdn.net") return inet_pton(AF_INET, "99.84.132.98", outAddr) > 0;
    if (host == "archive.org" || host == "www.archive.org") return inet_pton(AF_INET, "207.241.224.2", outAddr) > 0;
    if (host == "commons.wikimedia.org") return inet_pton(AF_INET, "208.80.153.224", outAddr) > 0;
    if (host == "api.pexels.com" || host == "www.pexels.com" || host == "pexels.com" ||
        host == "images.pexels.com" || host == "videos.pexels.com") {
        return inet_pton(AF_INET, "104.18.66.220", outAddr) > 0;
    }
    if (host == "localhost") return inet_pton(AF_INET, "127.0.0.1", outAddr) > 0;
    if (queryUdpDnsARecord(host, "8.8.8.8", outAddr)) return true;
    if (queryUdpDnsARecord(host, "1.1.1.1", outAddr)) return true;
    return false;
}

struct BridgeSongItem {
    std::string md5;
    std::string name;
    std::string artist;
    std::string album;
    std::string genre;
    std::string year;
    std::string charter;
    int lengthSec = 210;
    int songLengthMs = 210000;
    int diffGuitar = 4;
    bool downloaded = false;
    bool installed = false;

    BridgeSongItem() = default;
    BridgeSongItem(const std::string& m, const std::string& n, const std::string& a,
                   const std::string& al, const std::string& g, const std::string& y,
                   const std::string& c, int lSec, int diff, bool down = false)
        : md5(m), name(n), artist(a), album(al), genre(g), year(y), charter(c),
          lengthSec(lSec), songLengthMs(lSec * 1000), diffGuitar(diff),
          downloaded(down), installed(down) {}
};

// ---------------------------------------------------------------- Direct Enchor Network Config & Status
static pthread_mutex_t g_bridgeMutex = PTHREAD_MUTEX_INITIALIZER;
static std::string g_bridgeRelayHost = "api.enchor.us";
static int         g_bridgeRelayPort = 80;
static std::string g_bridgeSearchQuery = "";
static int         g_bridgeSearchPage  = 1;
static int         g_bridgeTotalFound  = 0;
static int         g_bridgeActiveTab   = 0; // 0=Live Search, 1=All Featured, 2=Metal/Shred, 3=Rock/Grunge, 4=Prog/Alt, 5=Installed
static char        g_bridgeStatusBanner[256] = "ENCHOR.US LIVE STORE: Press [SQUARE] to search any song on Enchor.us, or [X] to download!";

static std::vector<BridgeSongItem> g_bridgeSongs;
static std::vector<BridgeSongItem> g_bridgeMasterCatalog;
static std::vector<BridgeSongItem> g_bridgeLiveSearchResults;
static int         g_bridgeCursor = 0;

static const int NUM_BRIDGE_SEARCH_PRESETS = 16;
static const char* const g_bridgeSearchPresets[NUM_BRIDGE_SEARCH_PRESETS] = {
    "All Charts",
    "Metallica",
    "DragonForce",
    "System of a Down",
    "Muse",
    "Iron Maiden",
    "Avenged Sevenfold",
    "Megadeth",
    "Slipknot",
    "Tool",
    "Green Day",
    "Foo Fighters",
    "Nirvana",
    "Blink-182",
    "Polyphia",
    "Queen"
};
static int g_bridgeSearchPresetIdx = 0;

enum BridgeStoreCategory {
    BRIDGE_CAT_FEATURED  = 0,
    BRIDGE_CAT_LIVE      = 1,
    BRIDGE_CAT_INSTALLED = 2,
    NUM_BRIDGE_CATEGORIES = 3,
    BRIDGE_CAT_METAL     = 0,
    BRIDGE_CAT_ROCK      = 0,
    BRIDGE_CAT_PROG      = 0
};

enum BridgeStoreTab {
    BRIDGE_TAB_FEATURED  = 0,
    BRIDGE_TAB_SEARCH    = 1,
    BRIDGE_TAB_ALL       = 1,
    BRIDGE_TAB_INSTALLED = 2,
    NUM_BRIDGE_TABS      = 3,
    BRIDGE_TAB_METAL     = 0,
    BRIDGE_TAB_ROCK      = 0,
    BRIDGE_TAB_PROG      = 0
};

static const int NUM_BRIDGE_STORE_TABS = NUM_BRIDGE_TABS;
static const char* const g_bridgeCategoryNames[NUM_BRIDGE_CATEGORIES] = {
    "1. FEATURED HOME",
    "2. SEARCH RESULTS",
    "3. INSTALLED SONGS"
};

static const char* const* const g_bridgeStoreTabNames = g_bridgeCategoryNames;
static const char* const* const g_bridgeTabNames = g_bridgeCategoryNames;
static const int NUM_BRIDGE_QUICK_QUERIES = NUM_BRIDGE_SEARCH_PRESETS;
static const char* const* const g_bridgeQuickQueries = g_bridgeSearchPresets;
static int& g_bridgeQuickQueryIdx = g_bridgeSearchPresetIdx;
static std::vector<BridgeSongItem>& g_bridgeResults = g_bridgeSongs;
static bool g_bridgeCategoryDropdownOpen = false;
static int  g_bridgeCategoryDropdownCursor = 0;

// ---------------------------------------------------------------- Threading & Async State
static std::atomic<bool>   g_bridgeIsSearching{false};
static std::atomic<bool>   g_bridgeIsDownloading{false};
static std::atomic<int>    g_bridgeDownloadProgress{0}; // 0..100
static std::atomic<size_t> g_bridgeDownloadedBytes{0};
static std::atomic<size_t> g_bridgeTotalBytes{0};
static std::atomic<bool>   g_bridgeNeedsCatalogRefresh{false};
static std::string         g_bridgeDownloadingSongName = "";

// ---------------------------------------------------------------- Virtual Keyboard State
static bool        g_bridgeKeyboardOpen = false;
static std::string g_bridgeSearchInput = "";
static int         g_vkRow = 1; // start on QWERTY row
static int         g_vkCol = 0;

static const char* const g_vkKeyGrid[4][10] = {
    { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" },
    { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P" },
    { "A", "S", "D", "F", "G", "H", "J", "K", "L", "'" },
    { "Z", "X", "C", "V", "B", "N", "M", "-", ".", "/" }
};

static const char* const g_vkBottomLabels[4] = {
    "SPACE [TRIANGLE]", "BACKSPACE [SQUARE]", "CLEAR & HOME [O]", "SEARCH ENCHOR.US"
};

// ---------------------------------------------------------------- Helper Utilities
static inline std::string sanitizeFolderChars(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        unsigned char uc = (unsigned char)c;
        if (uc < 32 || c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            out.push_back('_');
        } else {
            out.push_back(c);
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    if (out.empty()) out = "Downloaded_Song";
    if (out.size() > 96) out.resize(96);
    return out;
}

static inline std::string sanitizeBridgeFolderName(const std::string& raw) {
    return sanitizeFolderChars(raw);
}

static inline std::string formatBridgeLengthMMSS(int msOrSec) {
    int sec = (msOrSec > 10000) ? (msOrSec / 1000) : msOrSec;
    if (sec < 0) sec = 0;
    int m = sec / 60;
    int s = sec % 60;
    char b[32];
    snprintf(b, sizeof(b), "%d:%02d", m, s);
    return std::string(b);
}

static inline uint32_t readLE32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t readLE64(const uint8_t* p) {
    return (uint64_t)readLE32(p) | ((uint64_t)readLE32(p + 4) << 32);
}

// ---------------------------------------------------------------- Non-Blocking Socket Connect
static int connectWithTimeout(int sock, const struct sockaddr* addr, socklen_t addrlen, int timeoutMs) {
    int flags = fcntl(sock, F_GETFL, 0);
    if (flags < 0) flags = 0;
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);

    int res = connect(sock, addr, addrlen);
    if (res < 0) {
        if (errno == EINPROGRESS) {
            fd_set wrfds;
            FD_ZERO(&wrfds);
            FD_SET(sock, &wrfds);

            struct timeval tv;
            tv.tv_sec = timeoutMs / 1000;
            tv.tv_usec = (timeoutMs % 1000) * 1000;

            res = select(sock + 1, nullptr, &wrfds, nullptr, &tv);
            if (res > 0) {
                int optVal = 0;
                socklen_t optLen = sizeof(optVal);
                if (getsockopt(sock, SOL_SOCKET, SO_ERROR, (void*)&optVal, &optLen) == 0 && optVal == 0) {
                    fcntl(sock, F_SETFL, flags & ~O_NONBLOCK);
                    struct timeval rtv;
                    rtv.tv_sec = 15;
                    rtv.tv_usec = 0;
                    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&rtv, sizeof(rtv));
                    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&rtv, sizeof(rtv));
                    return 0;
                }
            }
        }
        fcntl(sock, F_SETFL, flags & ~O_NONBLOCK);
        return -1;
    }
    fcntl(sock, F_SETFL, flags & ~O_NONBLOCK);
    struct timeval rtv;
    rtv.tv_sec = 15;
    rtv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&rtv, sizeof(rtv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&rtv, sizeof(rtv));
    return 0;
}

static inline bool hasValidExtractedChart(const std::string& songDir) {
    std::string base = songDir;
    if (!base.empty() && base.back() != '/') base += "/";
    const char* cands[] = { "notes.chart", "notes.mid", "Notes.chart", "Notes.mid" };
    for (const char* c : cands) {
        std::string p = base + c;
        FILE* fp = fopen(p.c_str(), "rb");
        if (fp) {
            fseek(fp, 0, SEEK_END);
            long sz = ftell(fp);
            fclose(fp);
            if (sz > 64) return true;
        }
    }
    return false;
}

// Check if a song is currently installed in /data/GH or /mnt/usb0/GH by artist and title
static inline bool isBridgeSongInstalledOnDisk(const std::string& artist, const std::string& name) {
    std::string folderName = sanitizeBridgeFolderName(artist + " - " + name);
    std::string dirData = "/data/GH/" + folderName;
    if (hasValidExtractedChart(dirData)) return true;
    std::string dirUsb = "/mnt/usb0/GH/" + folderName;
    if (hasValidExtractedChart(dirUsb)) return true;
    return false;
}

// Check if a BridgeSongItem is currently installed in /data/GH
static inline bool isBridgeSongInstalledOnDisk(const BridgeSongItem& s) {
    if (s.installed) return true;
    return isBridgeSongInstalledOnDisk(s.artist, s.name);
}

// ---------------------------------------------------------------- Relay Host Config Persistence
static void loadBridgeRelayConfig() {
    FILE* fp = fopen("/data/GH/bridge_relay_ip.txt", "r");
    if (!fp) fp = fopen("/mnt/usb0/GH/bridge_relay_ip.txt", "r");
    if (fp) {
        char buf[128];
        if (fgets(buf, sizeof(buf), fp)) {
            std::string s = buf;
            while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
            if (s.size() >= 7) {
                g_bridgeRelayHost = s;
            }
        }
        fclose(fp);
    }
}

static void saveBridgeRelayConfig(const std::string& ip) {
    g_bridgeRelayHost = ip;
    mkdir("/data/GH", 0777);
    FILE* fp = fopen("/data/GH/bridge_relay_ip.txt", "w");
    if (fp) {
        fprintf(fp, "%s\n", ip.c_str());
        fclose(fp);
    }
}

// ---------------------------------------------------------------- Native SNGPKG v1 Unpacker (Heap-Buffered)
static bool unpackSngFileToDirectory(const std::string& sngPath,
                                     const std::string& targetBaseDir,
                                     std::string& outCreatedDir,
                                     std::string& outStatus,
                                     const std::string& fallbackArtist = "",
                                     const std::string& fallbackSong = "",
                                     const std::string& md5Hash = "") {
    FILE* fp = fopen(sngPath.c_str(), "rb");
    if (!fp) {
        outStatus = "ERR: Cannot open " + sngPath;
        return false;
    }

    fseek(fp, 0, SEEK_END);
    long fsize = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    if (fsize < 42) {
        fclose(fp);
        outStatus = "ERR: File too small for SNG package (" + std::to_string(fsize) + " bytes)";
        return false;
    }

    // Bytes 0..25: Magic (6), Version (4), XOR Mask (16)
    uint8_t header[26];
    if (fread(header, 1, 26, fp) != 26) {
        fclose(fp);
        outStatus = "ERR: Header read failed";
        return false;
    }

    if (memcmp(header, "SNGPKG", 6) != 0) {
        fclose(fp);
        outStatus = "ERR: Invalid SNGPKG signature in " + sngPath;
        return false;
    }

    uint32_t version = readLE32(header + 6);
    (void)version;
    uint8_t xorMask[16];
    memcpy(xorMask, header + 10, 16);

    // Bytes 26..33: metaLen (uint64_t LE)
    uint8_t metaLenBuf[8];
    if (fread(metaLenBuf, 1, 8, fp) != 8) {
        fclose(fp);
        outStatus = "ERR: Metadata length read failed";
        return false;
    }
    uint64_t metaLen = readLE64(metaLenBuf);

    // Bytes 34..41: metaCount (uint64_t LE)
    uint8_t metaCountBuf[8];
    if (fread(metaCountBuf, 1, 8, fp) != 8) {
        fclose(fp);
        outStatus = "ERR: Metadata count read error";
        return false;
    }
    uint64_t metaCount = readLE64(metaCountBuf);
    if (metaCount > 1000) metaCount = 1000;

    std::map<std::string, std::string> metadata;
    for (uint64_t i = 0; i < metaCount; i++) {
        uint8_t klenBuf[4];
        if (fread(klenBuf, 1, 4, fp) != 4) break;
        uint32_t klen = readLE32(klenBuf);
        if (klen > 256) break;
        std::string key(klen, '\0');
        if (fread(&key[0], 1, klen, fp) != klen) break;

        uint8_t vlenBuf[4];
        if (fread(vlenBuf, 1, 4, fp) != 4) break;
        uint32_t vlen = readLE32(vlenBuf);
        if (vlen > 65536) break;
        std::string val(vlen, '\0');
        if (fread(&val[0], 1, vlen, fp) != vlen) break;

        metadata[key] = val;
    }

    std::string songName = fallbackSong.empty() ? "Unknown Song" : fallbackSong;
    std::string artist   = fallbackArtist.empty() ? "Unknown Artist" : fallbackArtist;
    if (metadata.count("name") && !metadata["name"].empty()) songName = metadata["name"];
    else if (metadata.count("Name") && !metadata["Name"].empty()) songName = metadata["Name"];

    if (metadata.count("artist") && !metadata["artist"].empty()) artist = metadata["artist"];
    else if (metadata.count("Artist") && !metadata["Artist"].empty()) artist = metadata["Artist"];

    // Seek directly to File Table at offset 34 + metaLen
    uint64_t fileTableOffset = 34 + metaLen;
    if (fileTableOffset + 16 > (uint64_t)fsize || fseek(fp, (long)fileTableOffset, SEEK_SET) != 0) {
        fclose(fp);
        outStatus = "ERR: File table seek failed";
        return false;
    }

    uint8_t fileTableHdr[16];
    if (fread(fileTableHdr, 1, 16, fp) != 16) {
        fclose(fp);
        outStatus = "ERR: File table header read failed";
        return false;
    }
    uint64_t fileMetaLen = readLE64(fileTableHdr);
    uint64_t fileCount   = readLE64(fileTableHdr + 8);
    (void)fileMetaLen;
    if (fileCount > 200) fileCount = 200;

    struct SngFileEntry {
        std::string filename;
        uint64_t length;
        uint64_t offset;
    };
    std::vector<SngFileEntry> fileEntries;

    for (uint64_t i = 0; i < fileCount; i++) {
        uint8_t flen = 0;
        if (fread(&flen, 1, 1, fp) != 1) break;
        std::string fname((size_t)flen, '\0');
        if (fread(&fname[0], 1, (size_t)flen, fp) != (size_t)flen) break;

        uint8_t lenBuf[8], offBuf[8];
        if (fread(lenBuf, 1, 8, fp) != 8) break;
        if (fread(offBuf, 1, 8, fp) != 8) break;

        SngFileEntry fe;
        fe.filename = fname;
        fe.length   = readLE64(lenBuf);
        fe.offset   = readLE64(offBuf);
        if (fe.offset >= (uint64_t)fsize) continue;
        if (fe.offset + fe.length > (uint64_t)fsize) {
            fe.length = (uint64_t)fsize - fe.offset;
        }
        fileEntries.push_back(fe);
    }

    if (fileEntries.empty()) {
        fclose(fp);
        outStatus = "ERR: SNG package contains 0 valid files";
        return false;
    }

    // Use fallbackArtist/fallbackSong if provided so folder name matches Bridge Store item
    std::string folderArtist = !fallbackArtist.empty() ? fallbackArtist : artist;
    std::string folderSong   = !fallbackSong.empty()   ? fallbackSong   : songName;
    std::string folderName = sanitizeFolderChars(folderArtist + " - " + folderSong);
    std::string songDir = targetBaseDir + "/" + folderName;
    mkdir(targetBaseDir.c_str(), 0777);
    mkdir(songDir.c_str(), 0777);

    // CRITICAL: Allocate 32 KB XOR buffer on the HEAP (never on the 64 KB PS4 pthread stack!)
    std::vector<uint8_t> chunkBuf(32768);
    uint8_t* chunk = chunkBuf.data();

    int extractedCount = 0;
    bool hasIni = false;
    for (const auto& fe : fileEntries) {
        std::string cleanName;
        for (char c : fe.filename) {
            if (c != '/' && c != '\\' && c != ':' && c != '\"') cleanName.push_back(c);
            else cleanName.push_back('_');
        }
        if (cleanName.empty()) continue;

        // Normalize standard Clone Hero filenames to lowercase for case-sensitive PS4 Orbis OS filesystem
        std::string lowerName = cleanName;
        for (char& c : lowerName) c = (char)std::tolower((unsigned char)c);
        if (lowerName == "notes.chart" || lowerName == "notes.mid" || lowerName == "song.ini" ||
            lowerName == "song.opus" || lowerName == "song.ogg" || lowerName == "song.mp3" ||
            lowerName == "song.flac" || lowerName == "song.wav" ||
            lowerName == "guitar.opus" || lowerName == "guitar.ogg" || lowerName == "guitar.mp3" ||
            lowerName == "rhythm.opus" || lowerName == "rhythm.ogg" || lowerName == "rhythm.mp3" ||
            lowerName == "bass.opus" || lowerName == "bass.ogg" || lowerName == "bass.mp3" ||
            lowerName == "drums.opus" || lowerName == "drums.ogg" || lowerName == "drums_1.opus" ||
            lowerName == "drums_2.opus" || lowerName == "drums_3.opus" || lowerName == "drums_4.opus" ||
            lowerName == "drums_1.ogg" || lowerName == "drums_2.ogg" || lowerName == "drums_3.ogg" || lowerName == "drums_4.ogg" ||
            lowerName == "vocals.opus" || lowerName == "vocals.ogg" ||
            lowerName == "keys.opus" || lowerName == "keys.ogg" ||
            lowerName == "crowd.opus" || lowerName == "crowd.ogg" ||
            lowerName == "album.jpg" || lowerName == "album.png" || lowerName == "album.jpeg" ||
            lowerName == "background.jpg" || lowerName == "background.png") {
            cleanName = lowerName;
        }
        if (cleanName == "song.ini") hasIni = true;

        std::string outPath = songDir + "/" + cleanName;
        FILE* outFp = fopen(outPath.c_str(), "wb");
        if (!outFp) continue;

        if (fseek(fp, (long)fe.offset, SEEK_SET) != 0) {
            fclose(outFp);
            unlink(outPath.c_str());
            continue;
        }

        uint64_t rem = fe.length;
        uint64_t byteIdx = 0;
        while (rem > 0) {
            size_t toRead = (size_t)std::min<uint64_t>(rem, chunkBuf.size());
            size_t nRead = fread(chunk, 1, toRead, fp);
            if (nRead == 0) break;

            for (size_t i = 0; i < nRead; i++) {
                uint8_t maskByte = xorMask[(byteIdx + i) & 15] ^ (uint8_t)((byteIdx + i) & 0xFF);
                chunk[i] ^= maskByte;
            }

            fwrite(chunk, 1, nRead, outFp);
            rem -= nRead;
            byteIdx += nRead;
        }
        fclose(outFp);
        if (byteIdx > 0) {
            extractedCount++;
        }
    }

    // Always write authentic song.ini with folderSong & folderArtist + chart metadata + downloaded_at timestamp
    // so discoverSongs() indexes and sorts Recently Downloaded songs newest-first!
    (void)hasIni;
    {
        static int64_t s_dlSeq = 0;
        int64_t nowTs = (int64_t)time(nullptr) * 1000LL + (++s_dlSeq);
        std::string iniPath = songDir + "/song.ini";
        FILE* iniFp = fopen(iniPath.c_str(), "w");
        if (iniFp) {
            fprintf(iniFp, "[song]\n");
            fprintf(iniFp, "name = %s\n", folderSong.c_str());
            fprintf(iniFp, "artist = %s\n", folderArtist.c_str());
            fprintf(iniFp, "downloaded_at = %lld\n", (long long)nowTs);
            for (const auto& kv : metadata) {
                if (kv.first != "name" && kv.first != "Name" && kv.first != "artist" && kv.first != "Artist" &&
                    kv.first != "downloaded_at") {
                    fprintf(iniFp, "%s = %s\n", kv.first.c_str(), kv.second.c_str());
                }
            }
            fclose(iniFp);
        }
    }

    // Write optional MD5 marker so Bridge Store can track installation even if metadata names differ
    if (!md5Hash.empty()) {
        std::string markerPath = songDir + "/.md5_" + md5Hash;
        FILE* mf = fopen(markerPath.c_str(), "wb");
        if (mf) {
            fprintf(mf, "%s\n", md5Hash.c_str());
            fclose(mf);
        }
    }

    fclose(fp);
    outCreatedDir = songDir;
    outStatus = "INSTALLED TO /data/GH: " + folderArtist + " - " + folderSong;
    return (extractedCount > 0 && hasValidExtractedChart(songDir));
}

// Automatically scan /data/GH/ and /mnt/usb0/GH/ for any standalone .sng files and unpack them in-place!
static int scanAndUnpackStandaloneSngFiles(const char* targetDir = nullptr) {
    std::vector<const char*> scanDirs;
    if (targetDir && targetDir[0] != '\0') {
        scanDirs.push_back(targetDir);
    } else {
        scanDirs.push_back("/data/GH");
        scanDirs.push_back("/data/songs");
        scanDirs.push_back("/mnt/usb0/GH");
        scanDirs.push_back("/mnt/usb0/songs");
    }

    int unpacked = 0;
    for (const char* dPath : scanDirs) {
        DIR* d = opendir(dPath);
        if (!d) continue;
        struct dirent* ent;
        while ((ent = readdir(d)) != nullptr) {
            if (ent->d_name[0] == '.') continue;
            std::string fn = ent->d_name;
            if (fn.size() > 4) {
                std::string ext = fn.substr(fn.size() - 4);
                for (char& c : ext) c = (char)std::tolower((unsigned char)c);
                if (ext == ".sng") {
                    std::string fullSng = std::string(dPath) + "/" + fn;
                    std::string createdDir, status;
                    if (unpackSngFileToDirectory(fullSng, "/data/GH", createdDir, status)) {
                        unlink(fullSng.c_str());
                        unpacked++;
                    }
                }
            }
        }
        closedir(d);
    }
    return unpacked;
}

static void refreshBridgeInstalledFlags() {
    pthread_mutex_lock(&g_bridgeMutex);
    std::vector<std::string> diskFolders;
    std::vector<std::string> diskMd5s;

    auto collectFrom = [&](const char* base) {
        DIR* d = opendir(base);
        if (!d) return;
        struct dirent* ent;
        while ((ent = readdir(d)) != nullptr) {
            if (ent->d_name[0] == '.') continue;
            std::string sub = std::string(base) + "/" + ent->d_name;
            if (hasValidExtractedChart(sub)) {
                diskFolders.push_back(ent->d_name);
                DIR* sd = opendir(sub.c_str());
                if (sd) {
                    struct dirent* sent;
                    while ((sent = readdir(sd)) != nullptr) {
                        if (strncmp(sent->d_name, ".md5_", 5) == 0) {
                            diskMd5s.push_back(sent->d_name + 5);
                        }
                    }
                    closedir(sd);
                }
            }
        }
        closedir(d);
    };
    collectFrom("/data/GH");
    collectFrom("/mnt/usb0/GH");

    auto checkSong = [&](BridgeSongItem& s) {
        std::string expected = sanitizeBridgeFolderName(s.artist + " - " + s.name);
        bool found = false;
        for (const auto& f : diskFolders) {
            if (f == expected) { found = true; break; }
        }
        if (!found && !s.md5.empty()) {
            for (const auto& m : diskMd5s) {
                if (m == s.md5) { found = true; break; }
            }
        }
        s.installed = found;
        s.downloaded = found;
    };

    for (auto& s : g_bridgeMasterCatalog) checkSong(s);
    for (auto& s : g_bridgeLiveSearchResults) checkSong(s);
    for (auto& s : g_bridgeSongs) checkSong(s);
    pthread_mutex_unlock(&g_bridgeMutex);
}

// ---------------------------------------------------------------- Built-in Showcase Master Catalog
static void initBridgeDefaultCatalog() {
    static bool s_loadedRelayConfig = false;
    if (!s_loadedRelayConfig) {
        s_loadedRelayConfig = true;
        loadBridgeRelayConfig();
    }
    if (!g_bridgeMasterCatalog.empty()) return;

    g_bridgeMasterCatalog = {
        BridgeSongItem("932a0fc9ae33b3f9408f05d93f82cfdd", "Enter Sandman (Metallica cover)", "Ghost", "The Metallica Blacklist", "Rock", "2021", "AlexFrets", 232, 3, false),
        BridgeSongItem("d95f58c338b27afc02f4531a171d8468", "Enter Sandman (Metallica cover)", "Alessia Cara, The Warning", "The Metallica Blacklist", "Rock", "2021", "AlexFrets", 265, 2, false),
        BridgeSongItem("7e2a9dc2e735c540fe21d7319c107ff7", "Enter Sandman (Metallica cover)", "Weezer", "The Metallica Blacklist", "Rock", "2021", "Deltarak", 334, 2, false),
        BridgeSongItem("f930af571db810608f14849ef352bd48", "Dragonforce Strumming Challenge", "Dragonforce", "Dragonforce Medleys Pack", "Extreme Power Metal", "2019", "GHX", 336, 6, false),
        BridgeSongItem("521d930ff1a1799d6deca514beca6080", "Dragonforce", "Symphonia Melonia", "A New Beginning", "Neoclassical Metal", "2003", "Sygenysis", 221, 3, false),
        BridgeSongItem("c3c2a165306f48514ae6cada5119c249", "Dragonforce", "Symphonia Melonia", "A New Beginning", "Neoclassical Metal", "2003", "Sygenysis", 221, 5, false),
        BridgeSongItem("bb30c78addfff12a67027a3c07258fd9", "Dragonforce Likes Fire", "Dragonforce (Arranged by GHX)", "Single", "Fire Metal", "2014", "GHX", 112, 5, false),
        BridgeSongItem("7566b949acef06a21f5356688a313896", "Lounge Act (Nirvana Cover)", "Evile", "Nevermind Forever", "Thrash Metal", "2011", "SamLittlehorns", 234, 4, false),
        BridgeSongItem("4802c46444c82ce21f8650792d8dfd2a", "Nirvana", "The Motion Mosaic", "Avant-Garbage", "Mathcore", "2020", "tomato", 284, 4, false),
        BridgeSongItem("434c892b34f3f36511cb252b65901512", "Nirvana", "Juliana Hatfield", "Hey Babe", "Indie Rock", "1992", "Harmonix", 250, 3, false),
        BridgeSongItem("41ba468314267a4038dd482d431ed05f", "You Know You're Right", "Nirvana", "Nirvana", "Grunge", "2002", "highfine", 222, 3, false),
        BridgeSongItem("6985674e0f84dbef49047f7b7793f2a0", "(sic)", "Slipknot", "Slipknot", "Nu Metal", "1999", "Xict18", 201, 6, false),
        BridgeSongItem("8f63b0bfe272c1b021ab994369fd471e", "Spit It Out", "Slipknot", "Slipknot", "Nu Metal", "1999", "Zantor", 161, 3, false),
        BridgeSongItem("2ec09aac29c69e9240d84e371ad50b9d", "Get This", "Slipknot", "Slipknot", "Nu Metal", "1999", "Miscellany", 125, 5, false),
        BridgeSongItem("3ebfcf4e5368642e028f64ccb0226f30", "Green Day", "Green Day", "1,039/Smoothed Out Slappy Hours", "Punk", "1991", "OldWhatsHisFace", 209, 2, false),
        BridgeSongItem("d91ca82bf0a8ca62afb343ec1a0c78fe", "Green Day Live, Woodstock '94", "Green Day", "Live", "Rock", "1994", "metalli3212", 2171, 6, false),
        BridgeSongItem("e876bf52d11ebc72445e812f8385c167", "Macy's Day Parade", "Green Day", "Warning", "Punk Rock", "2000", "OldWhatsHisFace", 215, 2, false),
        BridgeSongItem("32567ab5e5663a136f4c749e74edd55e", "Avenged Sevenfold Solo Medley", "Avenged Sevenfold", "Various Albums", "Metal", "2022", "OrangeHat", 573, 6, false),
        BridgeSongItem("8fd95928fc6123411a9c10878c7a87b7", "Remenissions (A7X cover)", "Upon a Burning Body", "Remenissions", "Metalcore", "2018", "Akazu", 366, 4, false),
        BridgeSongItem("f1600904374faa82e43cf4c2a26dc811", "Megadeth (Full Album)", "Megadeth", "Megadeth", "Thrash Metal", "2026", "K4JK0", 2836, 4, false),
        BridgeSongItem("c364fcf1f4ab7b9e2ef70f0663b163ea", "Megadeth Solo Medley", "Megadeth", "Various Albums", "Thrash Metal", "2016", "Rek3dge", 210, 5, false),
        BridgeSongItem("b24e692380255d610aad5270be97e6cd", "The Last Note", "Megadeth", "Megadeth", "Thrash Metal", "2026", "K4JK0", 329, 3, false),
        BridgeSongItem("b7840b869e3c5312148fc10c669b2ac3", "Iron Maiden", "Iron Maiden", "Iron Maiden", "Heavy Metal", "1980", "Sygenysis + Nunchuck", 220, 3, false),
        BridgeSongItem("3dee5918d75ee361122937095cba25cd", "Iron Maiden (Live)", "Iron Maiden", "Flight 666", "Metal", "2008", "Harmonix", 322, 5, false),
        BridgeSongItem("25e300e57662c5d6791942e5d502a9a9", "Iron Maiden (Cover)", "Trivium", "Shogun", "Metalcore", "2008", "Miscellany", 225, 3, false),
        BridgeSongItem("865e7d4d2ea74a9fe6206f83622e6433", "Animals (Muse Cover)", "Muse Argentina", "Single", "Alternative Rock", "2022", "Darkatness", 257, 3, false),
        BridgeSongItem("d490335065acc66a2fc89538c77a2e88", "Sick Muse", "Metric", "Fantasies", "Alternative Rock", "2009", "Spachi", 258, 2, false),
        BridgeSongItem("897a803e5cc7f1030c7b217c51d0c01f", "Uprising (Muse Cover)", "Mors Principium Est", "Seven", "Melodic Death Metal", "2020", "K4JK0", 245, 3, false),
        BridgeSongItem("5b2e24b794755f83800dc3ae29454432", "Floaty", "Foo Fighters", "Foo Fighters", "Post-Grunge", "1995", "highfine", 271, 3, false),
        BridgeSongItem("1f149cf8a94085b8e211e378ac7c29e7", "Good Grief", "Foo Fighters", "Foo Fighters", "Post-Grunge", "1995", "highfine", 243, 2, false),
        BridgeSongItem("481ef22155bbd19ddba251f5d8e6424b", "Butterflies", "Foo Fighters", "Foo Fighters", "Post-Grunge", "1995", "highfine", 195, 2, false),
        BridgeSongItem("bd34405bf87c8c68a6d7ea26a9a0dc1d", "The March Of The Black Queen", "Queen", "Queen II", "Progressive Rock", "1974", "metalli3212", 397, 4, false),
        BridgeSongItem("465cc2b614e356df3a292b3d910ba1f3", "Killer Queen", "Queen", "Sheer Heart Attack", "Classic Rock", "1974", "Harmonix", 182, 3, false),
        BridgeSongItem("04d1c71e4c4c61b86f0044ba64c04f05", "blink-182 (Album)", "blink-182", "blink-182", "Pop Punk", "2003", "Hoph2o, Nat Resi", 3235, 4, false),
        BridgeSongItem("5060b35c145e5d5f184463b73d07ccde", "Fuck the System", "System of a Down", "Steal This Album!", "Nu Metal", "2002", "Tris255", 134, 3, false),
        BridgeSongItem("f9c6ea361a16b3db7b70ceca6835eb69", "Spiders", "System of a Down", "System of a Down", "Nu-Metal", "1998", "Harmonix", 222, 2, false),
        BridgeSongItem("f2cba201c19a31cf20e5ac5f1dd5dfe2", "Lalala (Polyphia Remix)", "Y2K, bbno$", "Lalala (Polyphia Remix)", "Progressive Rock", "2019", "Mintorment", 159, 3, false),
        BridgeSongItem("5dce3a1dadabdda4bef834a30c6aaa0d", "Real (ft. Polyphia)", "Unprocessed", "Real (Single)", "Alternative", "2020", "sgvSplit", 220, 4, false),
        BridgeSongItem("28d0cff57e502f58f73401bec0ccd804", "Sunset Kiss ft Polyphia", "BABYMETAL", "METAL FORTH", "Progressive Rock", "2025", "KupatMen", 216, 4, false),
        BridgeSongItem("21f75ba4d2e1bce468d28105390be49d", "Heir to the Throne (ft. Polyphia)", "I Am Abomination", "Passion of the Heist II", "Metalcore", "2019", "XEntombmentX", 333, 4, false),
        BridgeSongItem("a90ec83ede79a29e30a02d9324953d08", "Stinkfist Together", "Tool", "Red Aenima", "Prog Metal", "2024", "Wagsii", 209, 3, false),
        BridgeSongItem("218868a77cfa4a2841940ec99ce20066", "Tool of the Devil", "Thunderstone", "Tools of Destruction", "Power Metal", "2005", "Finngon", 247, 2, false),
        BridgeSongItem("c88f0439a2d5eda557819dada12110fd", "Judas Priest Solo Medley", "Judas Priest", "Various Albums", "Heavy Metal", "2018", "xX760Xx", 944, 6, false),
        BridgeSongItem("a4f8e38e5c9e17bc910d9b5d4991e654", "Exciter (Judas Priest cover)", "Holy Grail", "Season's Bleedings", "Speed Metal", "2011", "Jackie", 253, 5, false),
        BridgeSongItem("22b23abf9be69f5165906f84d1da092f", "Freewheel Burning", "ShadowQuest", "Armoured IV Pain", "Power Metal", "2014", "Rahkshi Boi", 268, 4, false),
        BridgeSongItem("3337bbf6ac2e57f2d21f024a25ba07d0", "Rush A", "Sheet Music Boss", "Rush Collection", "Piano", "2020", "SucreMondes", 146, 5, false),
        BridgeSongItem("1a06eebd77c2ef485419b63acd51811a", "Sugar Rush", "Virtual Riot", "Sugar Rush", "Electro House", "2013", "Xeno", 230, 4, false),
        BridgeSongItem("4b5e217350ff5ed40891237c8e035edf", "Doom Slayer", "Alex Terrible", "Doom Slayer", "Deathcore", "2023", "TheAssman", 226, 4, false),
        BridgeSongItem("edeedb57c681b064aed6955d4fc8e401", "Seal Slayer", "Deadlock", "Manifesto", "Melodic Death Metal", "2008", "Naonemeu", 340, 5, false),
        BridgeSongItem("36f5594d20cae03f5b0a72107ef13dc5", "Buckethead Lesson", "Buckethead", "Single", "Guitar Shred", "2007", "GHX", 223, 6, false),
        BridgeSongItem("e32512531072f138a299fef7af32f870", "Buckethead Solo Medley", "Buckethead", "Various Albums", "Solo Medley", "2023", "CTH3DLC Team", 1346, 6, false),
        BridgeSongItem("d0d441eef437beed1e713d574e4e7009", "Serpentine", "Disturbed", "Asylum", "Metal", "2010", "amsmerwe", 250, 3, false),
        BridgeSongItem("7dfdc3de0c20acec8cdc76bde8cf7e37", "Numb", "Disturbed", "The Sickness", "Metal", "2000", "FrostByte", 226, 4, false),
        BridgeSongItem("7361b892730ed65d779621573723e60a", "Numb (Linkin Park Cover)", "Cole Rolland", "Numb Single", "Nu Metal", "2018", "R.Bayu.F", 185, 3, false),
        BridgeSongItem("f085332961b2262a3d4fb9f9cc0558f0", "Points of Authority (Cover)", "Kadinja", "DNA", "Progressive Metal", "2019", "Deltarak", 200, 4, false)
    };

    refreshBridgeInstalledFlags();
    pthread_mutex_lock(&g_bridgeMutex);
    if (g_bridgeSongs.empty()) {
        g_bridgeSongs = g_bridgeMasterCatalog;
    }
    pthread_mutex_unlock(&g_bridgeMutex);
}

// ---------------------------------------------------------------- Instant Local & Tab Filtering
static void filterBridgeLocalCatalog(const std::string& query) {
    initBridgeDefaultCatalog();
    refreshBridgeInstalledFlags();

    pthread_mutex_lock(&g_bridgeMutex);

    if (g_bridgeActiveTab == BRIDGE_CAT_INSTALLED) {
        std::vector<BridgeSongItem> installedList;
        std::vector<std::string> seenMd5;
        auto addIfInst = [&](const BridgeSongItem& it) {
            if (!it.installed) return;
            for (const auto& m : seenMd5) {
                if (m == it.md5) return;
            }
            for (const auto& ex : installedList) {
                if (ex.artist == it.artist && ex.name == it.name) return;
            }
            seenMd5.push_back(it.md5);
            installedList.push_back(it);
        };
        for (const auto& it : g_bridgeMasterCatalog) addIfInst(it);
        for (const auto& it : g_bridgeLiveSearchResults) addIfInst(it);

        const char* roots[2] = { "/data/GH", "/mnt/usb0/GH" };
        for (const char* root : roots) {
            DIR* d = opendir(root);
            if (!d) continue;
            struct dirent* ent;
            while ((ent = readdir(d)) != nullptr) {
                if (ent->d_name[0] == '.') continue;
                std::string dirPath = std::string(root) + "/" + ent->d_name;
                if (!hasValidExtractedChart(dirPath)) continue;

                std::string songName = ent->d_name;
                std::string artistName = "Custom Artist";
                std::string albumName = "Single";
                std::string genreName = "Rock";
                std::string yearStr = "2024";
                std::string charterName = "Community";
                int lenSec = 210;
                int diffG = 4;

                size_t dashPos = songName.find(" - ");
                if (dashPos != std::string::npos) {
                    artistName = songName.substr(0, dashPos);
                    songName   = songName.substr(dashPos + 3);
                }

                FILE* iniFp = fopen((dirPath + "/song.ini").c_str(), "r");
                if (iniFp) {
                    char line[512];
                    while (fgets(line, sizeof(line), iniFp)) {
                        char* eq = strchr(line, '=');
                        if (!eq) continue;
                        *eq = '\0';
                        std::string k = line;
                        std::string v = eq + 1;
                        while (!k.empty() && (k.front() == ' ' || k.front() == '\t')) k.erase(k.begin());
                        while (!k.empty() && (k.back() == ' ' || k.back() == '\t' || k.back() == '\r' || k.back() == '\n')) k.pop_back();
                        while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(v.begin());
                        while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r' || v.back() == '\n')) v.pop_back();
                        for (char& c : k) c = (char)std::tolower((unsigned char)c);
                        if (k == "name" && !v.empty()) songName = v;
                        else if (k == "artist" && !v.empty()) artistName = v;
                        else if (k == "album" && !v.empty()) albumName = v;
                        else if (k == "genre" && !v.empty()) genreName = v;
                        else if (k == "year" && !v.empty()) yearStr = v;
                        else if ((k == "charter" || k == "frets") && !v.empty()) charterName = v;
                        else if (k == "song_length" && atoi(v.c_str()) > 1000) lenSec = atoi(v.c_str()) / 1000;
                        else if (k == "diff_guitar" && atoi(v.c_str()) > 0) diffG = std::clamp(atoi(v.c_str()), 1, 6);
                    }
                    fclose(iniFp);
                }

                BridgeSongItem diskItem("disk_" + sanitizeFolderChars(artistName + "_" + songName),
                                        songName, artistName, albumName, genreName, yearStr,
                                        charterName, lenSec, diffG, true);
                addIfInst(diskItem);
            }
            closedir(d);
        }

        g_bridgeSongs = installedList;
        if (g_bridgeCursor >= (int)g_bridgeSongs.size()) {
            g_bridgeCursor = std::max(0, (int)g_bridgeSongs.size() - 1);
        }
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                 "INSTALLED SONGS: %d CHARTS IN /DATA/GH", (int)g_bridgeSongs.size());
        pthread_mutex_unlock(&g_bridgeMutex);
        return;
    }

    if (g_bridgeActiveTab == BRIDGE_CAT_LIVE && !g_bridgeLiveSearchResults.empty()) {
        g_bridgeSongs = g_bridgeLiveSearchResults;
        g_bridgeCursor = 0;
        pthread_mutex_unlock(&g_bridgeMutex);
        return;
    }

    std::string lowerQ;
    lowerQ.reserve(query.size());
    for (char c : query) lowerQ.push_back((char)std::tolower((unsigned char)c));

    std::vector<BridgeSongItem> filtered;
    for (const auto& item : g_bridgeMasterCatalog) {
        std::string n = item.name, a = item.artist, alb = item.album, g = item.genre, ch = item.charter;
        for (char& c : n) c = (char)std::tolower((unsigned char)c);
        for (char& c : a) c = (char)std::tolower((unsigned char)c);
        for (char& c : alb) c = (char)std::tolower((unsigned char)c);
        for (char& c : g) c = (char)std::tolower((unsigned char)c);
        for (char& c : ch) c = (char)std::tolower((unsigned char)c);

        if (lowerQ.empty() || lowerQ == "all charts" ||
            n.find(lowerQ) != std::string::npos ||
            a.find(lowerQ) != std::string::npos ||
            alb.find(lowerQ) != std::string::npos ||
            g.find(lowerQ) != std::string::npos ||
            ch.find(lowerQ) != std::string::npos) {
            filtered.push_back(item);
        }
    }

    g_bridgeSongs = filtered;
    g_bridgeCursor = 0;
    snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
             "FEATURED HOME: %d CHARTS READY ([SQUARE] Search Enchor.us, [X] Download)",
             (int)g_bridgeSongs.size());
    pthread_mutex_unlock(&g_bridgeMutex);
}

static void resetBridgeStoreToFeaturedHome() {
    initBridgeDefaultCatalog();
    refreshBridgeInstalledFlags();
    pthread_mutex_lock(&g_bridgeMutex);
    g_bridgeSearchInput.clear();
    g_bridgeSearchQuery.clear();
    g_bridgeLiveSearchResults.clear();
    g_bridgeSearchPage = 1;
    g_bridgeTotalFound = 0;
    g_bridgeActiveTab = BRIDGE_CAT_FEATURED;
    g_bridgeSongs = g_bridgeMasterCatalog;
    g_bridgeCursor = 0;
    snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
             "STORE HOME: Showing %d Featured Songs (Previous search cleared)",
             (int)g_bridgeSongs.size());
    pthread_mutex_unlock(&g_bridgeMutex);
}

// ============================================================================
// BEARSSL TLS 1.2 CLIENT & ENCHOR.US JSON PARSER (FULL WEBSITE LIVE SEARCH)
// ============================================================================
#ifdef HAVE_BEARSSL
struct BridgeNoVerifyX509Context {
    const br_x509_class* vtable;
    br_x509_minimal_context minimalBacking;
    br_x509_decoder_context decoder;
    bool isFirstCert;
    br_x509_pkey pkey;
};

static void bnv_start_chain(const br_x509_class** ctx, const char* server_name) {
    (void)server_name;
    BridgeNoVerifyX509Context* xc = (BridgeNoVerifyX509Context*)ctx;
    xc->isFirstCert = true;
}

static void bnv_start_cert(const br_x509_class** ctx, uint32_t length) {
    (void)length;
    BridgeNoVerifyX509Context* xc = (BridgeNoVerifyX509Context*)ctx;
    if (xc->isFirstCert) {
        br_x509_decoder_init(&xc->decoder, nullptr, nullptr);
    }
}

static void bnv_append(const br_x509_class** ctx, const unsigned char* buf, size_t len) {
    BridgeNoVerifyX509Context* xc = (BridgeNoVerifyX509Context*)ctx;
    if (xc->isFirstCert) {
        br_x509_decoder_push(&xc->decoder, buf, len);
    }
}

static void bnv_end_cert(const br_x509_class** ctx) {
    BridgeNoVerifyX509Context* xc = (BridgeNoVerifyX509Context*)ctx;
    if (xc->isFirstCert) {
        br_x509_pkey* pk = br_x509_decoder_get_pkey(&xc->decoder);
        if (pk) xc->pkey = *pk;
        xc->isFirstCert = false;
    }
}

static unsigned bnv_end_chain(const br_x509_class** ctx) {
    (void)ctx;
    return 0;
}

static const br_x509_pkey* bnv_get_pkey(const br_x509_class* const* ctx, unsigned* usages) {
    const BridgeNoVerifyX509Context* xc = (const BridgeNoVerifyX509Context*)ctx;
    if (usages) *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return &xc->pkey;
}

static const br_x509_class g_bridgeNoVerifyX509Vtable = {
    sizeof(BridgeNoVerifyX509Context),
    bnv_start_chain,
    bnv_start_cert,
    bnv_append,
    bnv_end_cert,
    bnv_end_chain,
    bnv_get_pkey
};

static int bridge_tls_sock_read(void* ctx, unsigned char* buf, size_t len) {
    int fd = *(int*)ctx;
    for (;;) {
        ssize_t r = recv(fd, buf, len, 0);
        if (r < 0 && errno == EINTR) continue;
        return (r <= 0) ? -1 : (int)r;
    }
}

static int bridge_tls_sock_write(void* ctx, const unsigned char* buf, size_t len) {
    int fd = *(int*)ctx;
    for (;;) {
        ssize_t w = send(fd, buf, len, 0);
        if (w < 0 && errno == EINTR) continue;
        return (w <= 0) ? -1 : (int)w;
    }
}
#endif

static inline std::string escapeJsonString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if ((unsigned char)c >= 32) out.push_back(c);
    }
    return out;
}

static inline std::string extractJsonStringField(const std::string& obj, const char* key) {
    std::string pat = std::string("\"") + key + "\":";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return "";
    pos += pat.size();
    while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t')) pos++;
    if (pos >= obj.size() || obj[pos] != '"') return "";
    pos++;
    std::string out;
    while (pos < obj.size()) {
        char c = obj[pos++];
        if (c == '\\' && pos < obj.size()) {
            char esc = obj[pos++];
            if (esc == '"' || esc == '\\' || esc == '/') out.push_back(esc);
            else if (esc == 'n' || esc == 'r' || esc == 't') out.push_back(' ');
            else if (esc == 'u' && pos + 4 <= obj.size()) {
                pos += 4; // skip \uXXXX
            }
        } else if (c == '"') {
            break;
        } else if ((unsigned char)c >= 32 && (unsigned char)c < 127) {
            out.push_back(c);
        }
    }
    return out;
}

static inline int64_t extractJsonIntField(const std::string& obj, const char* key, int64_t defVal) {
    std::string pat = std::string("\"") + key + "\":";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return defVal;
    pos += pat.size();
    while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t')) pos++;
    if (pos >= obj.size()) return defVal;
    if (obj[pos] == '"' && pos + 1 < obj.size()) pos++; // handle string-encoded int like "2021"
    if (obj[pos] != '-' && (obj[pos] < '0' || obj[pos] > '9')) return defVal;
    return atoll(obj.c_str() + pos);
}

#ifndef EXTRACT_AND_DECHUNK_HTTP_BODY_DEFINED
#define EXTRACT_AND_DECHUNK_HTTP_BODY_DEFINED
static inline std::string extractAndDechunkHttpBody(const std::string& rawHttp) {
    size_t hdrEnd = rawHttp.find("\r\n\r\n");
    if (hdrEnd == std::string::npos) return rawHttp;
    std::string headers = rawHttp.substr(0, hdrEnd);
    std::string body    = rawHttp.substr(hdrEnd + 4);

    std::string lowerHdr = headers;
    for (char& c : lowerHdr) c = (char)std::tolower((unsigned char)c);
    if (lowerHdr.find("transfer-encoding: chunked") == std::string::npos) {
        return body;
    }

    std::string out;
    out.reserve(body.size());
    size_t pos = 0;
    while (pos < body.size()) {
        while (pos < body.size() && (body[pos] == '\r' || body[pos] == '\n' || body[pos] == ' ')) pos++;
        if (pos >= body.size()) break;
        size_t lineEnd = body.find("\r\n", pos);
        if (lineEnd == std::string::npos) {
            out.append(body.substr(pos));
            break;
        }
        std::string hexStr = body.substr(pos, lineEnd - pos);
        size_t semi = hexStr.find(';');
        if (semi != std::string::npos) hexStr.resize(semi);
        unsigned long chunkLen = strtoul(hexStr.c_str(), nullptr, 16);
        if (chunkLen == 0) break;
        pos = lineEnd + 2;
        if (pos + chunkLen > body.size()) {
            out.append(body.substr(pos));
            break;
        }
        out.append(body, pos, chunkLen);
        pos += chunkLen + 2;
    }
    return out.empty() ? body : out;
}
#endif

static bool parseEnchorSearchJson(const std::string& rawHttpOrJson,
                                  std::vector<BridgeSongItem>& outItems,
                                  int& outTotalFound) {
    outItems.clear();
    outTotalFound = 0;

    std::string cleanJson = extractAndDechunkHttpBody(rawHttpOrJson);
    size_t jsonStart = cleanJson.find("{\"found\":");
    if (jsonStart == std::string::npos) jsonStart = cleanJson.find("\"data\":[");
    if (jsonStart == std::string::npos) return false;

    std::string json = cleanJson.substr(jsonStart);
    outTotalFound = (int)extractJsonIntField(json, "found", 0);

    size_t dataPos = json.find("\"data\":[");
    if (dataPos == std::string::npos) return false;

    std::vector<std::string> seenMd5s;
    // Parse each chart object in the "data" array
    size_t cur = dataPos + 8;
    while (cur < json.size()) {
        size_t ordPos = json.find("\"ordering\":", cur);
        if (ordPos == std::string::npos) break;
        size_t itemStart = json.rfind('{', ordPos);
        if (itemStart == std::string::npos) itemStart = ordPos;

        size_t nextOrd = json.find("\"ordering\":", ordPos + 11);
        size_t itemEnd = json.size();
        if (nextOrd != std::string::npos) {
            size_t nextBrace = json.rfind('{', nextOrd);
            if (nextBrace != std::string::npos && nextBrace > itemStart) {
                itemEnd = nextBrace;
            }
        }

        // Only inspect the header portion of the item before "notesData":{ to avoid nested fields
        size_t notesDataPos = json.find("\"notesData\":", itemStart);
        size_t sliceEnd = (notesDataPos != std::string::npos && notesDataPos < itemEnd) ? notesDataPos : itemEnd;
        std::string slice = json.substr(itemStart, sliceEnd - itemStart);

        std::string md5 = extractJsonStringField(slice, "md5");
        if (md5.size() == 32) {
            bool alreadyInPage = false;
            for (const auto& prevMd5 : seenMd5s) {
                if (prevMd5 == md5) { alreadyInPage = true; break; }
            }
            if (!alreadyInPage) {
                seenMd5s.push_back(md5);
                std::string name    = extractJsonStringField(slice, "name");
                std::string artist  = extractJsonStringField(slice, "artist");
                std::string album   = extractJsonStringField(slice, "album");
                std::string genre   = extractJsonStringField(slice, "genre");
                std::string year    = extractJsonStringField(slice, "year");
                std::string charter = extractJsonStringField(slice, "charter");
                int64_t songLenMs   = extractJsonIntField(slice, "song_length", 210000);
                int64_t diffGuitar  = extractJsonIntField(slice, "diff_guitar", 4);

                if (name.empty()) name = "Unknown Song";
                if (artist.empty()) artist = "Unknown Artist";
                if (album.empty()) album = "Single";
                if (genre.empty()) genre = "Rock";
                if (year.empty()) {
                    int64_t yrInt = extractJsonIntField(slice, "year", 2024);
                    year = std::to_string(yrInt);
                }
                if (charter.empty()) charter = "Community";
                if (songLenMs < 5000) songLenMs = 210000;
                if (diffGuitar < 1) diffGuitar = 3;

                BridgeSongItem item(md5, name, artist, album, genre, year, charter,
                                    (int)(songLenMs / 1000), (int)diffGuitar, false);
                item.songLengthMs = (int)songLenMs;
                bool inst = isBridgeSongInstalledOnDisk(item);
                item.installed = inst;
                item.downloaded = inst;
                outItems.push_back(item);
            }
        }

        cur = itemEnd;
        if (outItems.size() >= 120) break;
    }

    if (outTotalFound < (int)outItems.size()) outTotalFound = (int)outItems.size();
    return !outItems.empty();
}

static bool queryEnchorLiveHttps(const std::string& query, int page,
                                 std::vector<BridgeSongItem>& outItems,
                                 int& outTotalFound) {
#ifdef HAVE_BEARSSL
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return false;

    struct sockaddr_in servAddr;
    memset(&servAddr, 0, sizeof(servAddr));
    servAddr.sin_family = AF_INET;
    servAddr.sin_port = htons(443);

    if (!resolveHostIPv4("api.enchor.us", &servAddr.sin_addr)) {
        close(sock);
        return false;
    }

    if (connectWithTimeout(sock, (struct sockaddr*)&servAddr, sizeof(servAddr), 4000) < 0) {
        close(sock);
        return false;
    }

    // Allocate BearSSL contexts and 32KB TLS buffer on the HEAP
    auto* sc = new br_ssl_client_context();
    auto* xc = new BridgeNoVerifyX509Context();
    memset(xc, 0, sizeof(BridgeNoVerifyX509Context));
    std::vector<unsigned char> iobuf(BR_SSL_BUFSIZE_BIDI);

    br_ssl_client_init_full(sc, &xc->minimalBacking, nullptr, 0);
    xc->vtable = &g_bridgeNoVerifyX509Vtable;
    br_ssl_engine_set_x509(&sc->eng, &xc->vtable);
    br_ssl_engine_set_buffer(&sc->eng, iobuf.data(), iobuf.size(), 1);

    // Inject deterministic + clock entropy so BearSSL never blocks on /dev/urandom on PS4
    unsigned char seed[32];
    uint64_t clk = (uint64_t)clock() ^ (uint64_t)time(nullptr) ^ 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < 32; i++) {
        clk ^= clk << 13; clk ^= clk >> 7; clk ^= clk << 17;
        seed[i] = (unsigned char)((clk >> ((i & 7) * 8)) & 0xFF);
    }
    br_ssl_engine_inject_entropy(&sc->eng, seed, sizeof(seed));
    br_ssl_client_reset(sc, "api.enchor.us", 0);

    br_sslio_context ioc;
    br_sslio_init(&ioc, &sc->eng, bridge_tls_sock_read, &sock, bridge_tls_sock_write, &sock);

    std::string cleanQ = (query == "All Charts") ? "" : escapeJsonString(query);
    std::string jsonBody = "{\"search\":\"" + cleanQ + "\",\"page\":" + std::to_string(std::max(1, page)) + ",\"per_page\":100}";
    std::string httpReq =
        "POST /search HTTP/1.0\r\n"
        "Host: api.enchor.us\r\n"
        "Content-Type: application/json\r\n"
        "User-Agent: CloneHeroPS4/1.49\r\n"
        "Content-Length: " + std::to_string(jsonBody.size()) + "\r\n"
        "Connection: close\r\n\r\n" + jsonBody;

    int wRes = br_sslio_write_all(&ioc, httpReq.data(), httpReq.size());
    if (wRes == 0) {
        br_sslio_flush(&ioc);
    }

    std::string resp;
    resp.reserve(524288);
    std::vector<char> rbuf(8192);
    if (wRes == 0) {
        for (;;) {
            int n = br_sslio_read(&ioc, rbuf.data(), rbuf.size());
            if (n <= 0) break;
            resp.append(rbuf.data(), (size_t)n);
            if (resp.size() > 1200000) break;
        }
    }

    delete xc;
    delete sc;
    close(sock);

    if (resp.size() > 64 && parseEnchorSearchJson(resp, outItems, outTotalFound)) {
        return true;
    }
#else
    (void)query; (void)page; (void)outItems; (void)outTotalFound;
#endif
    return false;
}

// ---------------------------------------------------------------- Background Async Search Worker (Single-Page Continuous Scroll)
static std::atomic<uint32_t> g_bridgeSearchGen{0};

struct BridgeSearchTaskArgs {
    std::string query;
    int page;
    uint32_t gen;
};

static void* bridgeSearchThreadFunc(void* arg) {
    BridgeSearchTaskArgs* task = (BridgeSearchTaskArgs*)arg;
    std::string query = task ? task->query : "";
    uint32_t myGen = task ? task->gen : 0;
    delete task;

    std::vector<BridgeSongItem> firstBatch;
    int totalFound = 0;
    bool ok = queryEnchorLiveHttps(query, 1, firstBatch, totalFound);
    if (g_bridgeSearchGen.load() != myGen) {
        return nullptr;
    }

    if (ok && !firstBatch.empty()) {
        pthread_mutex_lock(&g_bridgeMutex);
        g_bridgeLiveSearchResults = firstBatch;
        g_bridgeSongs = g_bridgeLiveSearchResults;
        g_bridgeCursor = 0;
        g_bridgeTotalFound = totalFound;
        g_bridgeSearchPage = 1;
        g_bridgeActiveTab = BRIDGE_CAT_LIVE;
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                 "ENCHOR.US LIVE: %d / %d CHARTS LOADED FOR \"%s\" (SCROLL DOWN TO END)",
                 (int)g_bridgeSongs.size(), totalFound,
                 (query.empty() || query == "All Charts") ? "All Enchor.us" : query.c_str());
        pthread_mutex_unlock(&g_bridgeMutex);

        // Automatically stream & append remaining batches onto the same single page so user can scroll to the very end!
        int maxBatches = std::clamp((totalFound + 99) / 100, 1, 8);
        for (int b = 2; b <= maxBatches; b++) {
            if (g_bridgeSearchGen.load() != myGen) break;
            std::vector<BridgeSongItem> nextBatch;
            int dummyTotal = 0;
            if (!queryEnchorLiveHttps(query, b, nextBatch, dummyTotal) || nextBatch.empty()) {
                break;
            }
            if (g_bridgeSearchGen.load() != myGen) break;

            pthread_mutex_lock(&g_bridgeMutex);
            int added = 0;
            for (const auto& item : nextBatch) {
                bool dup = false;
                for (const auto& ex : g_bridgeLiveSearchResults) {
                    if (ex.md5 == item.md5) { dup = true; break; }
                }
                if (!dup) {
                    g_bridgeLiveSearchResults.push_back(item);
                    added++;
                }
            }
            if (g_bridgeActiveTab == BRIDGE_CAT_LIVE) {
                g_bridgeSongs = g_bridgeLiveSearchResults;
            }
            snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                     "ENCHOR.US LIVE: %d CHARTS LOADED FOR \"%s\" (SINGLE-PAGE CONTINUOUS SCROLL)",
                     (int)g_bridgeLiveSearchResults.size(),
                     (query.empty() || query == "All Charts") ? "All Enchor.us" : query.c_str());
            pthread_mutex_unlock(&g_bridgeMutex);
            if (added == 0) break;
        }
    } else {
        filterBridgeLocalCatalog(query);
        pthread_mutex_lock(&g_bridgeMutex);
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                 "OFFLINE / LOCAL MATCH \"%s\": %d CHARTS READY",
                 query.empty() ? "Featured" : query.c_str(), (int)g_bridgeSongs.size());
        pthread_mutex_unlock(&g_bridgeMutex);
    }

    if (g_bridgeSearchGen.load() == myGen) {
        g_bridgeIsSearching = false;
    }
    return nullptr;
}

static void startBridgeAsyncSearch(const std::string& query, int page = 1) {
    (void)page;
    uint32_t gen = g_bridgeSearchGen.fetch_add(1) + 1;
    g_bridgeIsSearching.store(true);

    pthread_mutex_lock(&g_bridgeMutex);
    g_bridgeSearchQuery = query;
    g_bridgeSearchPage = 1;
    g_bridgeActiveTab = BRIDGE_CAT_LIVE;
    snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
             "LOADING ALL ENCHOR.US RESULTS FOR \"%s\" ONTO 1 PAGE...",
             query.empty() ? "All Charts" : query.c_str());
    pthread_mutex_unlock(&g_bridgeMutex);

    auto* task = new BridgeSearchTaskArgs{query, 1, gen};
    pthread_t th = 0;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    // CRITICAL FOR PS4: 1 MB stack size (default Orbis OS pthread stack is only 64 KB!)
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, bridgeSearchThreadFunc, task) != 0) {
        delete task;
        g_bridgeIsSearching = false;
    }
    pthread_attr_destroy(&attr);
}

// ---------------------------------------------------------------- Background Async Download Worker
static BridgeSongItem g_downloadTargetItem;

static void* bridgeDownloadThreadFunc(void* arg) {
    (void)arg;
    BridgeSongItem item = g_downloadTargetItem;

    // Double check if already installed to prevent duplicate downloads
    if (isBridgeSongInstalledOnDisk(item)) {
        pthread_mutex_lock(&g_bridgeMutex);
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                 "ALREADY INSTALLED IN /DATA/GH! (Delete in Tracklist [OPTIONS] to reinstall)");
        pthread_mutex_unlock(&g_bridgeMutex);
        refreshBridgeInstalledFlags();
        g_bridgeIsDownloading = false;
        return nullptr;
    }

    mkdir("/data/GH", 0777);
    std::string tmpSng = "/data/GH/.bridge_" + item.md5 + ".sng";

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        pthread_mutex_lock(&g_bridgeMutex);
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner), "ERR: Socket creation failed");
        pthread_mutex_unlock(&g_bridgeMutex);
        g_bridgeIsDownloading = false;
        return nullptr;
    }

    struct sockaddr_in servAddr;
    memset(&servAddr, 0, sizeof(servAddr));
    servAddr.sin_family = AF_INET;

    std::string dlHost = "files.enchor.us";
    int dlPort = 80;
    if (g_bridgeRelayHost != "api.enchor.us" && g_bridgeRelayHost != "files.enchor.us" &&
        g_bridgeRelayHost != "5.161.71.77" && !g_bridgeRelayHost.empty()) {
        dlHost = g_bridgeRelayHost;
        dlPort = g_bridgeRelayPort;
    }
    servAddr.sin_port = htons((uint16_t)dlPort);

    bool resolved = resolveHostIPv4(dlHost, &servAddr.sin_addr);

    if (!resolved || connectWithTimeout(sock, (struct sockaddr*)&servAddr, sizeof(servAddr), 3500) < 0) {
        close(sock);
        int unpacked = scanAndUnpackStandaloneSngFiles("/data/GH") + scanAndUnpackStandaloneSngFiles("/mnt/usb0/GH");
        pthread_mutex_lock(&g_bridgeMutex);
        if (unpacked > 0) {
            g_bridgeNeedsCatalogRefresh = true;
            snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                     "UNPACKED %d LOCAL .SNG PACKAGES TO /DATA/GH!", unpacked);
        } else {
            snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                     "ERR: Connection timed out — press [X] to retry download");
        }
        pthread_mutex_unlock(&g_bridgeMutex);
        g_bridgeIsDownloading = false;
        return nullptr;
    }

    // Use HTTP/1.0 so CDN never uses chunked transfer encoding and sends raw binary payload
    std::string getReq;
    if (dlHost == "files.enchor.us") {
        getReq = "GET /" + item.md5 + ".sng HTTP/1.0\r\nHost: files.enchor.us\r\nUser-Agent: CloneHeroPS4/1.36\r\nConnection: close\r\n\r\n";
    } else {
        getReq = "GET /download?md5=" + item.md5 + " HTTP/1.0\r\nHost: " + dlHost + "\r\nConnection: close\r\n\r\n";
    }
    send(sock, getReq.c_str(), getReq.size(), 0);

    FILE* fp = fopen(tmpSng.c_str(), "wb");
    if (!fp) {
        close(sock);
        pthread_mutex_lock(&g_bridgeMutex);
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner), "ERR: Cannot write to /data/GH/");
        pthread_mutex_unlock(&g_bridgeMutex);
        g_bridgeIsDownloading = false;
        return nullptr;
    }

    // CRITICAL FOR PS4 PTHREAD: Allocate 32 KB download buffer on the HEAP, never on the stack!
    std::vector<uint8_t> heapBuf(32768);
    uint8_t* buf = heapBuf.data();
    bool headerStripped = false;
    std::vector<uint8_t> hdrAccum;
    size_t totalBytes = 0;
    size_t expectedLen = 0;

    for (;;) {
        ssize_t n = recv(sock, buf, heapBuf.size(), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                fd_set rdfds;
                FD_ZERO(&rdfds);
                FD_SET(sock, &rdfds);
                struct timeval tv;
                tv.tv_sec = 8;
                tv.tv_usec = 0;
                int sres = select(sock + 1, &rdfds, nullptr, nullptr, &tv);
                if (sres > 0) continue;
            }
            break;
        }
        if (n == 0) break; // Clean TCP EOF

        if (!headerStripped) {
            hdrAccum.insert(hdrAccum.end(), buf, buf + n);
            for (size_t i = 0; i + 3 < hdrAccum.size(); i++) {
                if (hdrAccum[i] == '\r' && hdrAccum[i + 1] == '\n' &&
                    hdrAccum[i + 2] == '\r' && hdrAccum[i + 3] == '\n') {
                    headerStripped = true;
                    std::string hdrStr(hdrAccum.begin(), hdrAccum.begin() + i);
                    for (char& hc : hdrStr) hc = (char)std::tolower((unsigned char)hc);
                    size_t clPos = hdrStr.find("content-length:");
                    if (clPos != std::string::npos) {
                        const char* pLen = hdrStr.c_str() + clPos + 15;
                        while (*pLen == ' ' || *pLen == '\t') pLen++;
                        expectedLen = (size_t)atoll(pLen);
                        if (expectedLen > 0) g_bridgeTotalBytes = expectedLen;
                    }
                    size_t bodyStart = i + 4;
                    if (bodyStart < hdrAccum.size()) {
                        size_t rem = hdrAccum.size() - bodyStart;
                        fwrite(hdrAccum.data() + bodyStart, 1, rem, fp);
                        totalBytes += rem;
                        g_bridgeDownloadedBytes = totalBytes;
                    }
                    hdrAccum.clear();
                    break;
                }
            }
        } else {
            fwrite(buf, 1, (size_t)n, fp);
            totalBytes += (size_t)n;
            g_bridgeDownloadedBytes = totalBytes;
            if (expectedLen > 0) {
                int pct = (int)((totalBytes * 95ULL) / expectedLen);
                if (pct > 95) pct = 95;
                g_bridgeDownloadProgress = pct;
                if (totalBytes >= expectedLen) break;
            }
        }
    }

    fflush(fp);
    fclose(fp);
    close(sock);

    // Release download buffer memory before unpacking
    heapBuf.clear();
    heapBuf.shrink_to_fit();

    // Telechargement coupe (delai depasse) : la taille annoncee par le serveur n est pas atteinte
    if (totalBytes < 64 || (expectedLen > 0 && totalBytes < expectedLen)) {
        unlink(tmpSng.c_str());
        pthread_mutex_lock(&g_bridgeMutex);
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                 "ERR: Incomplete download (%zu KB) - press [X] to retry",
                 totalBytes / 1024);
        pthread_mutex_unlock(&g_bridgeMutex);
        g_bridgeIsDownloading = false;
        return nullptr;
    }

    g_bridgeDownloadProgress = 97;
    pthread_mutex_lock(&g_bridgeMutex);
    snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
             "UNPACKING %s - %s -> /DATA/GH/...",
             item.artist.c_str(), item.name.c_str());
    pthread_mutex_unlock(&g_bridgeMutex);

    std::string createdDir, unpackStatus;
    bool ok = unpackSngFileToDirectory(tmpSng, "/data/GH", createdDir, unpackStatus, item.artist, item.name, item.md5);
    unlink(tmpSng.c_str());

    if (ok) {
        g_bridgeDownloadProgress = 100;
        refreshBridgeInstalledFlags();
        g_bridgeNeedsCatalogRefresh = true;
        pthread_mutex_lock(&g_bridgeMutex);
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                 "INSTALLED TO /DATA/GH: %s - %s!",
                 item.artist.c_str(), item.name.c_str());
        pthread_mutex_unlock(&g_bridgeMutex);
    } else {
        pthread_mutex_lock(&g_bridgeMutex);
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner), "%s", unpackStatus.c_str());
        pthread_mutex_unlock(&g_bridgeMutex);
    }

    g_bridgeIsDownloading = false;
    return nullptr;
}

static void startBridgeAsyncDownload(BridgeSongItem& item) {
    if (g_bridgeIsDownloading) return;

    // Prevent downloading the same song twice if already installed on disk!
    if (isBridgeSongInstalledOnDisk(item)) {
        item.installed = true;
        item.downloaded = true;
        refreshBridgeInstalledFlags();
        pthread_mutex_lock(&g_bridgeMutex);
        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                 "ALREADY INSTALLED IN LIBRARY! (Hold [OPTIONS] in Tracklist to delete & reinstall)");
        pthread_mutex_unlock(&g_bridgeMutex);
        return;
    }

    g_downloadTargetItem = item;
    g_bridgeIsDownloading = true;
    g_bridgeDownloadProgress = 0;
    g_bridgeDownloadedBytes = 0;
    g_bridgeTotalBytes = (size_t)std::max(60, item.lengthSec) * 18000;
    g_bridgeDownloadingSongName = item.name;

    pthread_t th = 0;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    // CRITICAL FOR PS4: 1 MB stack size prevents stack overflow crash at 96% when unpacking!
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, bridgeDownloadThreadFunc, nullptr) != 0) {
        g_bridgeIsDownloading = false;
    }
    pthread_attr_destroy(&attr);
}

// ---------------------------------------------------------------- Synchronous Bridge Fallback Wrappers
static bool bridgeSearchSongsLAN(const std::string& query, std::vector<BridgeSongItem>& outResults, std::string& outErrMsg) {
    (void)outErrMsg;
    startBridgeAsyncSearch(query, 1);
    pthread_mutex_lock(&g_bridgeMutex);
    outResults = g_bridgeSongs;
    pthread_mutex_unlock(&g_bridgeMutex);
    return true;
}

static bool bridgeSearchSongsLAN(const std::string& query) {
    std::string err;
    return bridgeSearchSongsLAN(query, g_bridgeSongs, err);
}

static bool bridgeDownloadSongToPs4(BridgeSongItem& item, std::string& outStatus) {
    startBridgeAsyncDownload(item);
    outStatus = "DOWNLOADING & UNPACKING '" + item.name + "' TO /DATA/GH/...";
    return true;
}
