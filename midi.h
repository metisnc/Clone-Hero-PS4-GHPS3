// ============================================================================
// midi.h - Clone Hero / Guitar Hero .mid, .chart, and song.ini Parser for PS4
// Supports Easy / Medium / Hard / Expert + Smart Difficulty Downsampling
// + Section / Setlist Chapter Parsing
// ============================================================================
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include "game.h"

inline std::string trimStr(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.erase(s.begin());
    return s;
}

inline std::string cleanDisplayText(const std::string& raw) {
    // Strip HTML/CloneHero color tags like <color=#...> and convert UTF-8 special colons
    std::string out;
    bool inTag = false;
    for (size_t i = 0; i < raw.size(); i++) {
        unsigned char c = (unsigned char)raw[i];
        if (c == '<') { inTag = true; continue; }
        if (c == '>') { inTag = false; continue; }
        if (inTag) continue;
        if (c >= 32 && c < 127) {
            out.push_back((char)c);
        } else if (c == 0xEA && i + 2 < raw.size() && (unsigned char)raw[i+1] == 0x9E && (unsigned char)raw[i+2] == 0x89) {
            out.push_back(':');
            i += 2;
        }
    }
    return trimStr(out);
}

inline std::map<std::string, std::string> loadSongIni(const std::string& path) {
    std::map<std::string, std::string> res;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return res;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        std::string k = trimStr(line);
        std::string v = cleanDisplayText(eq + 1);
        for (char& c : k) c = (char)tolower((unsigned char)c);
        if (!k.empty()) res[k] = v;
    }
    fclose(f);
    return res;
}

// Clean section name from MIDI/Chart event e.g. "[section Iron Man]" -> "IRON MAN"
inline std::string parseSectionEvent(const std::string& raw) {
    std::string s = trimStr(raw);
    if (s.empty()) return "";
    if (s.front() == '"' && s.back() == '"' && s.size() >= 2) s = s.substr(1, s.size() - 2);
    if (s.front() == '[' && s.back() == ']' && s.size() >= 2) s = s.substr(1, s.size() - 2);
    s = trimStr(s);
    if (s.compare(0, 8, "section ") == 0 || s.compare(0, 8, "Section ") == 0) {
        s = trimStr(s.substr(8));
    } else if (s.compare(0, 4, "prc_") == 0) {
        s = trimStr(s.substr(4));
    } else {
        return "";
    }
    for (char& c : s) {
        if (c == '_') c = ' ';
    }
    return cleanDisplayText(s);
}

// Ensures Easy (0), Medium (1), Hard (2), and Expert (3) have distinct, playable note density & fret limits
inline void applyDifficultyFilter(Chart& chart, int diffIdx, bool wasFallbackFromExpert) {
    if (diffIdx >= 3 || chart.notes.empty()) return;

    // Minimum spacing between notes when downsampling or smoothing lower difficulties
    double minGap = 0.0;
    if (diffIdx == 0) minGap = wasFallbackFromExpert ? 0.38 : 0.24;
    else if (diffIdx == 1) minGap = wasFallbackFromExpert ? 0.24 : 0.14;
    else if (diffIdx == 2) minGap = wasFallbackFromExpert ? 0.14 : 0.0;

    std::vector<Note> filtered;
    filtered.reserve(chart.notes.size());
    double lastTime = -10.0;

    for (size_t i = 0; i < chart.notes.size(); i++) {
        Note n = chart.notes[i];
        if (minGap > 0.0 && (n.time - lastTime) < minGap) {
            continue;
        }

        int mask = n.mask & 0x1F;
        if (mask == 0) {
            // Open note -> convert to Green on Easy/Medium
            if (diffIdx <= 1) n.mask = 1;
        } else if (diffIdx == 0) {
            // EASY: Single notes only, folded into Green (0), Red (1), Yellow (2)
            int lane = 0;
            for (int l = 0; l < 5; l++) {
                if (mask & (1 << l)) { lane = l; break; }
            }
            if (lane == 3) lane = 1;
            else if (lane == 4) lane = 2;
            n.mask = (1 << lane);
            n.isHopo = false;
        } else if (diffIdx == 1) {
            // MEDIUM: Max 4 frets (Green..Blue), fold Orange (4) into Blue (3), max 2-note chords
            if (mask & 16) {
                mask = (mask & ~16) | 8;
            }
            int activeCount = 0;
            int newMask = 0;
            for (int l = 0; l < 4; l++) {
                if (mask & (1 << l)) {
                    if (activeCount < (wasFallbackFromExpert ? 1 : 2)) {
                        newMask |= (1 << l);
                        activeCount++;
                    }
                }
            }
            n.mask = newMask ? newMask : 1;
        } else if (diffIdx == 2) {
            // HARD: All 5 frets, cap chords to at most 2 notes
            int activeCount = 0;
            int newMask = 0;
            for (int l = 0; l < 5; l++) {
                if (mask & (1 << l)) {
                    if (activeCount < 2) {
                        newMask |= (1 << l);
                        activeCount++;
                    }
                }
            }
            n.mask = newMask ? newMask : 1;
        }

        filtered.push_back(n);
        lastTime = n.time;
    }

    if (!filtered.empty()) {
        chart.notes.swap(filtered);
    }
}

// Assigns Clone Hero Star Power phrases (clusters of 6-8 notes every ~15s)
inline void assignStarPowerPhrases(Chart& chart) {
    if (chart.notes.empty()) return;
    int phraseId = 1;
    double nextPhraseStart = chart.notes.front().time + 8.0;
    size_t i = 0;
    while (i < chart.notes.size()) {
        if (chart.notes[i].time >= nextPhraseStart) {
            double phraseEnd = chart.notes[i].time + 3.2;
            int count = 0;
            size_t j = i;
            while (j < chart.notes.size() && chart.notes[j].time <= phraseEnd && count < 9) {
                chart.notes[j].isStarPower = true;
                chart.notes[j].spPhraseId = phraseId;
                count++;
                j++;
            }
            if (count > 0) {
                phraseId++;
                nextPhraseStart = chart.notes[j - 1].time + 14.0;
                i = j;
                continue;
            }
        }
        i++;
    }
}


inline bool loadChart(const std::string& path, int diffIdx, Chart& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz <= 16) {
        fclose(f);
        return false;
    }

    std::vector<uint8_t> rawBuf((size_t)fsz);
    size_t nRead = fread(rawBuf.data(), 1, (size_t)fsz, f);
    fclose(f);
    if (nRead <= 16) return false;

    // Decode UTF-16LE / UTF-16BE or strip UTF-8 BOM (\xEF\xBB\xBF)
    std::string text;
    text.reserve(nRead);
    if (nRead >= 2 && rawBuf[0] == 0xFF && rawBuf[1] == 0xFE) {
        for (size_t i = 2; i + 1 < nRead; i += 2) {
            uint16_t ch = (uint16_t)rawBuf[i] | ((uint16_t)rawBuf[i + 1] << 8);
            if (ch > 0 && ch < 128) text.push_back((char)ch);
            else if (ch >= 128) text.push_back('?');
        }
    } else if (nRead >= 2 && rawBuf[0] == 0xFE && rawBuf[1] == 0xFF) {
        for (size_t i = 2; i + 1 < nRead; i += 2) {
            uint16_t ch = ((uint16_t)rawBuf[i] << 8) | (uint16_t)rawBuf[i + 1];
            if (ch > 0 && ch < 128) text.push_back((char)ch);
            else if (ch >= 128) text.push_back('?');
        }
    } else {
        size_t startIdx = 0;
        if (nRead >= 3 && rawBuf[0] == 0xEF && rawBuf[1] == 0xBB && rawBuf[2] == 0xBF) {
            startIdx = 3;
        }
        for (size_t i = startIdx; i < nRead; i++) {
            if (rawBuf[i] != 0) text.push_back((char)rawBuf[i]);
        }
    }

    // Support all 7 Clone Hero instrument families in priority order so every chart plays!
    static const int NUM_FAMILIES = 7;
    const char* secFamilies[NUM_FAMILIES][4] = {
        { "EasySingle",       "MediumSingle",       "HardSingle",       "ExpertSingle"       },
        { "EasyDoubleGuitar", "MediumDoubleGuitar", "HardDoubleGuitar", "ExpertDoubleGuitar" },
        { "EasyDoubleRhythm", "MediumDoubleRhythm", "HardDoubleRhythm", "ExpertDoubleRhythm" },
        { "EasyDoubleBass",   "MediumDoubleBass",   "HardDoubleBass",   "ExpertDoubleBass"   },
        { "EasyKeyboard",     "MediumKeyboard",     "HardKeyboard",     "ExpertKeyboard"     },
        { "EasyGHLGuitar",    "MediumGHLGuitar",    "HardGHLGuitar",    "ExpertGHLGuitar"    },
        { "EasyDrums",        "MediumDrums",        "HardDrums",        "ExpertDrums"        }
    };
    int clampedDiff = std::max(0, std::min(3, diffIdx));

    double res = 192.0, bpm = 120.0, offset = 0.0;
    struct Tempo { int tick; double bpm; double time; };
    std::vector<Tempo> tempos = {{0, 120.0, 0.0}};
    // Bits 6 et 7 du masque : drapeaux .chart (forcee / tap), retires avant de creer la note
    const int CHART_FLAG_FORCED = 1 << 6, CHART_FLAG_TAP = 1 << 7;
    std::map<int, std::pair<int, int>> famDiffNotes[NUM_FAMILIES][4];
    std::vector<std::pair<int, std::string>> rawSections;
    struct RawLyricEv { int tick; std::string text; bool isStart; bool isEnd; };
    std::vector<RawLyricEv> rawLyrics;
    std::string curSec;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string lineStr = text.substr(pos, nl - pos);
        pos = nl + 1;

        while (!lineStr.empty() && ((unsigned char)lineStr.back() <= ' ')) lineStr.pop_back();
        size_t firstChar = 0;
        while (firstChar < lineStr.size() && ((unsigned char)lineStr[firstChar] <= ' ' || (unsigned char)lineStr[firstChar] >= 128)) {
            firstChar++;
        }
        if (firstChar >= lineStr.size()) continue;
        const char* s = lineStr.c_str() + firstChar;

        if (*s == '{' || *s == '}') continue;
        const char* lb = strchr(s, '[');
        if (lb && (lb == s || lb - s <= 4)) {
            const char* rb = strchr(lb, ']');
            if (rb && rb > lb + 1) {
                curSec.assign(lb + 1, rb - lb - 1);
                continue;
            }
        }

        if (curSec == "Song" || curSec == "song") {
            int r = 0; double off = 0;
            if (sscanf(s, "Resolution = %d", &r) == 1 && r > 0) res = r;
            else if (sscanf(s, "resolution = %d", &r) == 1 && r > 0) res = r;
            if (sscanf(s, "Offset = %lf", &off) == 1) offset = off;
            else if (sscanf(s, "offset = %lf", &off) == 1) offset = off;
        } else if (curSec == "SyncTrack" || curSec == "synctrack") {
            int tick = 0, bval = 0;
            if (sscanf(s, "%d = B %d", &tick, &bval) == 2 && bval > 0) {
                double nbpm = bval / 1000.0;
                if (tick == 0) { tempos[0].bpm = nbpm; bpm = nbpm; }
                else {
                    Tempo& prev = tempos.back();
                    double dt = (tick - prev.tick) * (60.0 / (res * prev.bpm));
                    tempos.push_back({tick, nbpm, prev.time + dt});
                }
            }
        } else if (curSec == "Events" || curSec == "events") {
            int tick = 0;
            char evBuf[256] = {0};
            if (sscanf(s, "%d = E %255[^\r\n]", &tick, evBuf) == 2) {
                std::string secName = parseSectionEvent(evBuf);
                if (!secName.empty()) {
                    rawSections.push_back({tick, secName});
                } else {
                    std::string evStr = trimStr(evBuf);
                    if (evStr.size() >= 2 && evStr.front() == '"' && evStr.back() == '"') {
                        evStr = evStr.substr(1, evStr.size() - 2);
                    }
                    if (evStr == "phrase_start" || evStr == "[phrase_start]") {
                        rawLyrics.push_back({tick, "", true, false});
                    } else if (evStr == "phrase_end" || evStr == "[phrase_end]") {
                        rawLyrics.push_back({tick, "", false, true});
                    } else if (evStr.compare(0, 6, "lyric ") == 0 || evStr.compare(0, 6, "Lyric ") == 0) {
                        rawLyrics.push_back({tick, evStr.substr(6), false, false});
                    }
                }
            }
        } else {
            for (int fam = 0; fam < NUM_FAMILIES; fam++) {
                for (int d = 0; d < 4; d++) {
                    if (curSec == secFamilies[fam][d]) {
                        int tick = 0, lane = 0, sus = 0;
                        if (sscanf(s, "%d = N %d %d", &tick, &lane, &sus) == 3) {
                            if (lane >= 0 && lane <= 4) {
                                famDiffNotes[fam][d][tick].first |= (1 << lane);
                                if (sus > famDiffNotes[fam][d][tick].second) famDiffNotes[fam][d][tick].second = sus;
                            } else if (lane == 7) {
                                famDiffNotes[fam][d][tick].first |= (1 << 5);
                            } else if (lane == 5) {
                                famDiffNotes[fam][d][tick].first |= CHART_FLAG_FORCED; // inverse la HOPO naturelle
                            } else if (lane == 6) {
                                famDiffNotes[fam][d][tick].first |= CHART_FLAG_TAP;    // note tap : jouee comme une HOPO
                            } else if (fam == 5 && lane == 8) {
                                // GHL White 3 -> map to lane 4
                                famDiffNotes[fam][d][tick].first |= (1 << 4);
                            }
                        }
                    }
                }
            }
        }
    }

    int chosenFam = -1;
    int chosenDiff = clampedDiff;
    bool wasFallback = false;

    for (int fam = 0; fam < NUM_FAMILIES; fam++) {
        if (!famDiffNotes[fam][clampedDiff].empty()) {
            chosenFam = fam;
            chosenDiff = clampedDiff;
            wasFallback = false;
            break;
        }
        for (int d = 3; d >= 0; d--) {
            if (!famDiffNotes[fam][d].empty()) {
                chosenFam = fam;
                chosenDiff = d;
                wasFallback = (d != clampedDiff);
                break;
            }
        }
        if (chosenFam >= 0) break;
    }

    if (chosenFam < 0 || famDiffNotes[chosenFam][chosenDiff].empty()) return false;

    auto tickToSec = [&](int t) {
        for (int i = (int)tempos.size() - 1; i >= 0; i--) {
            if (tempos[i].tick <= t) {
                return tempos[i].time + (t - tempos[i].tick) * (60.0 / (res * tempos[i].bpm)) + offset;
            }
        }
        return offset;
    };

    out.bpm = bpm;
    out.notes.clear();
    // Meme regle que les .mid : note simple, differente de la precedente, hors de l'accord precedent,
    // a moins de 65/192 de temps ; "N 5" inverse le resultat, "N 6" (tap) force la HOPO.
    const int hopoThreshold = std::max(1, (65 * std::max(1, (int)res)) / 192);
    int prevTick = 0, prevMask = 0;
    for (auto& kv : famDiffNotes[chosenFam][chosenDiff]) {
        int lanes = kv.second.first & 0x3F;
        if (lanes == 0) continue;
        Note n;
        n.time = std::max(0.0, tickToSec(kv.first));
        n.mask = lanes;
        bool single = (lanes & (lanes - 1)) == 0;
        bool prevChord = (prevMask & (prevMask - 1)) != 0;
        bool hopo = prevMask != 0 && single && lanes != prevMask && !(prevChord && (prevMask & lanes)) &&
                    (kv.first - prevTick <= hopoThreshold);
        if (kv.second.first & CHART_FLAG_FORCED) hopo = !hopo;
        if (kv.second.first & CHART_FLAG_TAP) hopo = true;
        n.isHopo = hopo;
        prevTick = kv.first;
        prevMask = lanes;
        double endSec = std::max(n.time, tickToSec(kv.first + kv.second.second));
        n.sustain = endSec - n.time;
        if (n.sustain < 0.08) n.sustain = 0.0;
        out.notes.push_back(n);
    }

    out.sections.clear();
    for (auto& rs : rawSections) {
        double secTime = std::max(0.0, tickToSec(rs.first));
        if (out.sections.empty() || std::fabs(out.sections.back().time - secTime) > 1.0) {
            out.sections.push_back({secTime, rs.second});
        }
    }

    out.lyrics.clear();
    LyricLine curLine;
    bool prevHyphen = false;
    for (const auto& ev : rawLyrics) {
        double t = std::max(0.0, tickToSec(ev.tick));
        if (ev.isStart) {
            if (!curLine.text.empty()) {
                if (curLine.endTime <= curLine.time) curLine.endTime = curLine.time + 2.5;
                out.lyrics.push_back(curLine);
                curLine = LyricLine();
            }
            curLine.time = t;
            prevHyphen = false;
            continue;
        }
        if (ev.isEnd) {
            if (!curLine.text.empty()) {
                curLine.endTime = std::max(curLine.endTime, t + 0.8);
                out.lyrics.push_back(curLine);
                curLine = LyricLine();
            }
            prevHyphen = false;
            continue;
        }
        if (!ev.text.empty()) {
            std::string syllable = ev.text;
            while (!syllable.empty() && (syllable.back() == '#' || syllable.back() == '+' || syllable.back() == '=')) {
                syllable.pop_back();
            }
            if (syllable.empty()) continue;

            bool isHyphen = (syllable.back() == '-' || syllable.back() == '=');
            std::string cleanSyl = isHyphen ? syllable.substr(0, syllable.size() - 1) : syllable;
            if (!cleanSyl.empty() && (cleanSyl.front() == '-' || cleanSyl.front() == '=')) {
                cleanSyl = cleanSyl.substr(1);
            }

            if (cleanSyl.size() >= 2 && cleanSyl.front() == '"' && cleanSyl.back() == '"') {
                cleanSyl = cleanSyl.substr(1, cleanSyl.size() - 2);
            }
            if (curLine.text.empty()) {
                curLine.time = t;
            } else if (t - curLine.endTime > 2.2 || curLine.words.size() >= 12) {
                if (curLine.endTime <= curLine.time) curLine.endTime = curLine.time + 2.2;
                out.lyrics.push_back(curLine);
                curLine = LyricLine();
                curLine.time = t;
                prevHyphen = false;
            }

            curLine.endTime = t + 0.6;

            // Recombine syllables into whole words without breaks or stray hyphens
            if (prevHyphen && !curLine.words.empty()) {
                curLine.words.back().text += cleanSyl;
                curLine.text += cleanSyl;
            } else {
                if (!curLine.text.empty()) {
                    curLine.text += " ";
                }
                curLine.text += cleanSyl;
                LyricWord lw;
                lw.time = t;
                lw.text = cleanSyl;
                curLine.words.push_back(lw);
            }
            prevHyphen = isHyphen;
        }
    }
    if (!curLine.text.empty()) {
        if (curLine.endTime <= curLine.time) curLine.endTime = curLine.time + 2.5;
        out.lyrics.push_back(curLine);
    }
    for (size_t li = 0; li + 1 < out.lyrics.size(); li++) {
        if (out.lyrics[li].endTime > out.lyrics[li + 1].time - 0.12) {
            out.lyrics[li].endTime = std::max(out.lyrics[li].time + 0.05, out.lyrics[li + 1].time - 0.12);
        }
    }

    applyDifficultyFilter(out, clampedDiff, wasFallback);
    assignStarPowerPhrases(out);
    return !out.notes.empty();
}

inline uint32_t readBE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
inline uint16_t readBE16(const uint8_t* p) {
    return ((uint16_t)p[0] << 8) | p[1];
}
inline uint32_t readVLQ(const uint8_t*& p, const uint8_t* end) {
    uint32_t v = 0;
    while (p < end) {
        uint8_t b = *p++;
        v = (v << 7) | (b & 0x7F);
        if (!(b & 0x80)) break;
    }
    return v;
}

inline bool loadMidi(const std::string& path, int diffIdx, Chart& out, std::string* usedTrack = nullptr) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 18) { fclose(f); return false; }
    std::vector<uint8_t> buf(sz);
    if (fread(buf.data(), 1, sz, f) != (size_t)sz) { fclose(f); return false; }
    fclose(f);

    const uint8_t* data = buf.data();
    if (memcmp(data, "MThd", 4) != 0) return false;
    uint16_t numTracks = readBE16(data + 10);
    uint16_t division = readBE16(data + 12);
    if (division == 0 || (division & 0x8000)) division = 480;

    struct TrackSlice { const uint8_t* start; const uint8_t* end; std::string name; std::string upperName; };
    std::vector<TrackSlice> tracks;
    const uint8_t* scan = data + 14;
    const uint8_t* fileEnd = data + sz;

    for (int t = 0; t < numTracks && scan + 8 <= fileEnd; t++) {
        uint32_t tlen = readBE32(scan + 4);
        const uint8_t* tstart = scan + 8;
        const uint8_t* tend = (tstart + tlen <= fileEnd) ? (tstart + tlen) : fileEnd;
        std::string tname = "Track";
        for (const uint8_t* p = tstart; p + 4 < tend; p++) {
            if (p[0] == 0xFF && p[1] == 0x03) {
                uint8_t nlen = p[2];
                if (p + 3 + nlen <= tend) tname.assign((const char*)(p + 3), nlen);
                break;
            }
        }
        std::string up = tname;
        for (char& c : up) c = (char)std::toupper((unsigned char)c);
        tracks.push_back({tstart, tend, tname, up});
        scan = tend;
    }
    if (tracks.empty()) return false;

    // Pass 1: Tempo Map from Track 0 (and fallback scan across all tracks if Track 0 has no tempo events)
    struct Tempo { uint32_t tick; double bpm; double time; };
    std::vector<Tempo> tempos = {{0, 120.0, 0.0}};
    {
        const uint8_t* p = tracks[0].start;
        const uint8_t* end = tracks[0].end;
        uint32_t curTick = 0;
        double curTime = 0.0, curBpm = 120.0;
        uint8_t runSt = 0;
        while (p < end) {
            uint32_t delta = readVLQ(p, end);
            curTick += delta;
            curTime += delta * (60.0 / (division * curBpm));
            if (p >= end) break;
            uint8_t st = *p;
            if (st >= 0x80) { runSt = st; p++; } else st = runSt;
            uint8_t ev = st & 0xF0;
            if (st == 0xFF) {
                if (p >= end) break;
                uint8_t meta = *p++;
                uint32_t mlen = readVLQ(p, end);
                if (meta == 0x51 && mlen == 3 && p + 3 <= end) {
                    uint32_t us = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
                    if (us > 0) curBpm = 60000000.0 / us;
                    if (curTick == 0) tempos[0] = {0, curBpm, 0.0};
                    else tempos.push_back({curTick, curBpm, curTime});
                }
                p += mlen;
            } else if (st == 0xF0 || st == 0xF7) {
                uint32_t slen = readVLQ(p, end);
                p += slen;
            } else if (ev == 0x80 || ev == 0x90 || ev == 0xA0 || ev == 0xB0 || ev == 0xE0) p += 2;
            else if (ev == 0xC0 || ev == 0xD0) p += 1;
            else p += 1;
        }
    }

    auto tickToSec = [&](uint32_t t) {
        for (int i = (int)tempos.size() - 1; i >= 0; i--) {
            if (tempos[i].tick <= t) {
                return tempos[i].time + (t - tempos[i].tick) * (60.0 / (division * tempos[i].bpm));
            }
        }
        return 0.0;
    };

    // Pass 1.5: Extract Section / Setlist Markers & Vocal Lyrics from EVENTS / VOCALS / Track 0
    out.sections.clear();
    out.lyrics.clear();
    struct RawMidLyric { uint32_t tick; std::string text; bool isStart; bool isEnd; };
    std::vector<RawMidLyric> rawMidLyrics;

    for (size_t ti = 0; ti < tracks.size(); ti++) {
        const uint8_t* p = tracks[ti].start;
        const uint8_t* end = tracks[ti].end;
        uint32_t curTick = 0;
        uint8_t runSt = 0;
        bool isVocalOrLyricTrack = (tracks[ti].upperName.find("VOCAL") != std::string::npos ||
                                   tracks[ti].upperName.find("LYRIC") != std::string::npos ||
                                   tracks[ti].upperName.find("EVENTS") != std::string::npos);
        while (p < end) {
            curTick += readVLQ(p, end);
            if (p >= end) break;
            uint8_t st = *p;
            if (st >= 0x80) { runSt = st; p++; } else st = runSt;
            uint8_t ev = st & 0xF0;
            if (st == 0xFF) {
                if (p >= end) break;
                uint8_t meta = *p++;
                uint32_t mlen = readVLQ(p, end);
                if ((meta == 0x01 || meta == 0x05 || meta == 0x06) && mlen > 0 && p + mlen <= end) {
                    std::string raw((const char*)p, mlen);
                    std::string secName = parseSectionEvent(raw);
                    if (!secName.empty()) {
                        double stime = tickToSec(curTick);
                        if (out.sections.empty() || std::fabs(out.sections.back().time - stime) > 1.0) {
                            out.sections.push_back({stime, secName});
                        }
                    } else if (meta == 0x05 || (meta == 0x01 && isVocalOrLyricTrack)) {
                        std::string evStr = trimStr(raw);
                        if (evStr == "[phrase_start]" || evStr == "phrase_start") {
                            rawMidLyrics.push_back({curTick, "", true, false});
                        } else if (evStr == "[phrase_end]" || evStr == "phrase_end") {
                            rawMidLyrics.push_back({curTick, "", false, true});
                        } else if (!evStr.empty() && (evStr.front() != '[' || evStr.back() != ']')) {
                            rawMidLyrics.push_back({curTick, evStr, false, false});
                        }
                    }
                }
                p += mlen;
            } else if (st == 0xF0 || st == 0xF7) {
                uint32_t slen = readVLQ(p, end);
                p += slen;
            } else if (ev == 0x80 || ev == 0x90 || ev == 0xA0 || ev == 0xB0 || ev == 0xE0) p += 2;
            else if (ev == 0xC0 || ev == 0xD0) p += 1;
            else p += 1;
        }
    }
    std::sort(out.sections.begin(), out.sections.end(), [](const Section& a, const Section& b) {
        return a.time < b.time;
    });

    if (!rawMidLyrics.empty()) {
        std::sort(rawMidLyrics.begin(), rawMidLyrics.end(), [](const RawMidLyric& a, const RawMidLyric& b) {
            return a.tick < b.tick;
        });
        LyricLine curLine;
        bool prevHyphen = false;
        for (const auto& ev : rawMidLyrics) {
            double t = std::max(0.0, tickToSec(ev.tick));
            if (ev.isStart) {
                if (!curLine.text.empty()) {
                    if (curLine.endTime <= curLine.time) curLine.endTime = curLine.time + 2.5;
                    out.lyrics.push_back(curLine);
                    curLine = LyricLine();
                }
                curLine.time = t;
                prevHyphen = false;
                continue;
            }
            if (ev.isEnd) {
                if (!curLine.text.empty()) {
                    curLine.endTime = std::max(curLine.endTime, t + 0.8);
                    out.lyrics.push_back(curLine);
                    curLine = LyricLine();
                }
                prevHyphen = false;
                continue;
            }
            if (!ev.text.empty()) {
                std::string syllable = ev.text;
                while (!syllable.empty() && (syllable.back() == '#' || syllable.back() == '+' || syllable.back() == '=')) {
                    syllable.pop_back();
                }
                if (syllable.empty()) continue;

                bool isHyphen = (syllable.back() == '-');
                std::string cleanSyl = isHyphen ? syllable.substr(0, syllable.size() - 1) : syllable;

                if (curLine.text.empty()) {
                    curLine.time = t;
                } else if (t - curLine.endTime > 2.2 || curLine.words.size() >= 12) {
                    if (curLine.endTime <= curLine.time) curLine.endTime = curLine.time + 2.2;
                    out.lyrics.push_back(curLine);
                    curLine = LyricLine();
                    curLine.time = t;
                    prevHyphen = false;
                }

                curLine.endTime = t + 0.6;

                // Recombine syllables so words are whole and NOT broken up with spaces or hyphens
                if (prevHyphen && !curLine.words.empty()) {
                    curLine.words.back().text += cleanSyl;
                    curLine.text += cleanSyl;
                } else {
                    if (!curLine.text.empty()) {
                        curLine.text += " ";
                    }
                    curLine.text += cleanSyl;
                    LyricWord lw;
                    lw.time = t;
                    lw.text = cleanSyl;
                    curLine.words.push_back(lw);
                }
                prevHyphen = isHyphen;
            }
        }
        if (!curLine.text.empty()) {
            if (curLine.endTime <= curLine.time) curLine.endTime = curLine.time + 2.5;
            out.lyrics.push_back(curLine);
        }
        for (size_t li = 0; li + 1 < out.lyrics.size(); li++) {
            if (out.lyrics[li].endTime > out.lyrics[li + 1].time - 0.12) {
                out.lyrics[li].endTime = std::max(out.lyrics[li].time + 0.05, out.lyrics[li + 1].time - 0.12);
            }
        }
    }

    // Build ordered candidate track list: prioritize guitar/lead/rhythm/bass/keys/drums, then all remaining tracks
    std::vector<int> candTracks;
    const char* prioNames[] = {
        "PART GUITAR", "T1 GEMS", "PART LEAD", "PART GUITAR COOP",
        "PART RHYTHM", "PART BASS", "PART KEYS", "PART DRUMS", "PART REAL_GUITAR"
    };
    for (const char* pn : prioNames) {
        for (size_t i = 0; i < tracks.size(); i++) {
            if (tracks[i].upperName.find(pn) != std::string::npos) {
                if (std::find(candTracks.begin(), candTracks.end(), (int)i) == candTracks.end()) {
                    candTracks.push_back((int)i);
                }
            }
        }
    }
    for (size_t i = 0; i < tracks.size(); i++) {
        if (std::find(candTracks.begin(), candTracks.end(), (int)i) == candTracks.end()) {
            candTracks.push_back((int)i);
        }
    }

    int clampedDiff = std::max(0, std::min(3, diffIdx));
    const int bases[4] = {60, 72, 84, 96};

    for (int gIdx : candTracks) {
        for (int attempt = 0; attempt < 5; attempt++) {
            bool foldAnyPitch = (attempt == 4);
            int d = (attempt == 0) ? clampedDiff : (attempt < 4 ? (3 - (attempt - 1)) : clampedDiff);
            int basePitch = bases[d];
            std::map<uint32_t, std::pair<int, uint32_t>> grouped;
            // Marqueurs de la difficulte : note+5 = HOPO force, note+6 = strum force (intervalles de ticks)
            std::vector<std::pair<uint32_t, uint32_t>> forceHopo, forceStrum;
            std::map<int, uint32_t> activePitches;

            const uint8_t* p = tracks[gIdx].start;
            const uint8_t* end = tracks[gIdx].end;
            uint32_t curTick = 0;
            uint8_t runSt = 0;

            while (p < end) {
                curTick += readVLQ(p, end);
                if (p >= end) break;
                uint8_t st = *p;
                if (st >= 0x80) { runSt = st; p++; } else st = runSt;
                uint8_t ev = st & 0xF0;

                if (st == 0xFF) {
                    if (p >= end) break;
                    p++;
                    uint32_t mlen = readVLQ(p, end);
                    p += mlen;
                } else if (st == 0xF0 || st == 0xF7) {
                    uint32_t slen = readVLQ(p, end);
                    p += slen;
                } else if (ev == 0x90 && p + 2 <= end) {
                    int pitch = *p++;
                    int vel = *p++;
                    if (vel > 0) {
                        activePitches[pitch] = curTick;
                    } else if (activePitches.count(pitch)) {
                        uint32_t sTick = activePitches[pitch];
                        activePitches.erase(pitch);
                        if (!foldAnyPitch && pitch == basePitch + 5) forceHopo.push_back({sTick, curTick});
                        if (!foldAnyPitch && pitch == basePitch + 6) forceStrum.push_back({sTick, curTick});
                        if (!foldAnyPitch) {
                            if (pitch >= basePitch && pitch <= basePitch + 4) {
                                grouped[sTick].first |= (1 << (pitch - basePitch));
                                grouped[sTick].second = std::max(grouped[sTick].second, curTick - sTick);
                            }
                        } else if (pitch >= 36 && pitch <= 108) {
                            grouped[sTick].first |= (1 << (pitch % 5));
                            grouped[sTick].second = std::max(grouped[sTick].second, curTick - sTick);
                        }
                    }
                } else if (ev == 0x80 && p + 2 <= end) {
                    int pitch = *p++;
                    p++;
                    if (activePitches.count(pitch)) {
                        uint32_t sTick = activePitches[pitch];
                        activePitches.erase(pitch);
                        if (!foldAnyPitch && pitch == basePitch + 5) forceHopo.push_back({sTick, curTick});
                        if (!foldAnyPitch && pitch == basePitch + 6) forceStrum.push_back({sTick, curTick});
                        if (!foldAnyPitch) {
                            if (pitch >= basePitch && pitch <= basePitch + 4) {
                                grouped[sTick].first |= (1 << (pitch - basePitch));
                                grouped[sTick].second = std::max(grouped[sTick].second, curTick - sTick);
                            }
                        } else if (pitch >= 36 && pitch <= 108) {
                            grouped[sTick].first |= (1 << (pitch % 5));
                            grouped[sTick].second = std::max(grouped[sTick].second, curTick - sTick);
                        }
                    }
                } else if (ev == 0xA0 || ev == 0xB0 || ev == 0xE0) p += 2;
                else if (ev == 0xC0 || ev == 0xD0) p += 1;
                else p += 1;
            }

            if (grouped.size() >= 12 || (attempt >= 3 && grouped.size() >= 4)) {
                if (usedTrack) *usedTrack = tracks[gIdx].name;
                bool wasFallback = (d != clampedDiff) || foldAnyPitch;
                out.bpm = tempos[0].bpm;
                out.notes.clear();
                uint32_t prevTick = 0;
                int prevMask = 0;
                for (auto& kv : grouped) {
                    Note n;
                    n.time = tickToSec(kv.first);
                    n.mask = kv.second.first;
                    double susSec = tickToSec(kv.first + kv.second.second) - n.time;
                    n.sustain = (susSec > 0.12) ? susSec : 0.0;
                    // Regle Guitar Hero / Clone Hero : note simple, differente de la precedente, hors de
                    // l'accord precedent, a moins de 65/192 de temps (~1/3 de temps). Avant : 1/2 temps,
                    // ce qui transformait toutes les croches en HOPO.
                    bool single = (n.mask & (n.mask - 1)) == 0;
                    bool prevChord = (prevMask & (prevMask - 1)) != 0;
                    uint32_t hopoThreshold = (uint32_t)((65LL * std::max(1, (int)division)) / 192);
                    bool hopo = prevMask != 0 && single && n.mask != prevMask && !(prevChord && (prevMask & n.mask)) &&
                                (kv.first - prevTick <= hopoThreshold);
                    auto inRange = [&](const std::vector<std::pair<uint32_t, uint32_t>>& v) {
                        for (const auto& r : v)
                            if (kv.first >= r.first && (kv.first < r.second || kv.first == r.first)) return true;
                        return false;
                    };
                    if (inRange(forceStrum)) hopo = false;
                    else if (inRange(forceHopo)) hopo = true;
                    n.isHopo = hopo;
                    out.notes.push_back(n);
                    prevTick = kv.first;
                    prevMask = n.mask;
                }
                applyDifficultyFilter(out, clampedDiff, wasFallback);
                assignStarPowerPhrases(out);
                return !out.notes.empty();
            }
        }
    }
    return false;
}

// Procedural Fallback Chart Generator: if a song directory has audio stems but a 0-byte or damaged
// chart file (e.g. from an interrupted download), synthesize a rhythmic 5-fret chart synced to the song
// so selecting a difficulty in the Song Browser ALWAYS launches and plays!
inline void generateProceduralFallbackChart(double durationSec, int diffIdx, const std::string& seedStr, Chart& out) {
    out.bpm = 140.0;
    out.notes.clear();
    out.sections.clear();

    double totalDur = std::clamp(durationSec, 45.0, 900.0);
    uint32_t seed = 2166136261u;
    for (unsigned char c : seedStr) {
        seed ^= c;
        seed *= 16777619u;
    }

    int clampedDiff = std::max(0, std::min(3, diffIdx));
    double stepSec = (clampedDiff == 3) ? 0.214 : (clampedDiff == 2 ? 0.285 : (clampedDiff == 1 ? 0.428 : 0.571));
    int maxLanes = (clampedDiff == 0) ? 3 : (clampedDiff == 1 ? 4 : 5);

    const char* secLabels[] = { "Intro", "Verse 1", "Chorus 1", "Verse 2", "Guitar Solo", "Bridge", "Final Chorus", "Outro" };
    for (int s = 0; s < 8; s++) {
        double st = 2.0 + (totalDur - 6.0) * (double)s / 8.0;
        out.sections.push_back({st, secLabels[s]});
    }

    int curLane = 0;
    int idx = 0;
    for (double t = 2.2; t < totalDur - 3.5; t += stepSec, idx++) {
        seed = seed * 1664525u + 1013904223u;
        if ((idx % 16) == 15) continue; // breathing phrasing gap at end of bar

        int dir = ((seed >> 16) & 1) ? 1 : -1;
        if (((seed >> 20) & 3) == 0) dir = 0;
        curLane = (curLane + dir + maxLanes) % maxLanes;

        Note n;
        n.time = t;
        n.mask = (1 << curLane);
        if (clampedDiff >= 2 && (idx % 8 == 0)) {
            int chordLane = (curLane + 2) % maxLanes;
            n.mask |= (1 << chordLane);
        }
        n.sustain = ((idx % 16) == 14) ? (stepSec * 1.6) : 0.0;
        n.isHopo = (clampedDiff >= 2 && (n.mask & (n.mask - 1)) == 0 && (idx % 3 == 1));
        out.notes.push_back(n);
    }

    assignStarPowerPhrases(out);
}

// Fallback lyric reader: parses standard .lrc or lyrics.txt if chart has no embedded lyric events
inline void loadSongLyricsFile(const std::string& songDir, std::vector<LyricLine>& outLyrics) {
    if (!outLyrics.empty()) return;
    std::string base = songDir;
    if (!base.empty() && base.back() != '/') base += "/";
    const char* candFiles[] = {"lyrics.txt", "Lyrics.txt", "song.lrc", "notes.lrc"};
    FILE* f = nullptr;
    for (const char* cf : candFiles) {
        std::string p = base + cf;
        f = fopen(p.c_str(), "r");
        if (f) break;
    }
    if (!f) return;

    char line[512];
    LyricLine curLine;
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '[') {
            int m = 0; double s = 0;
            if (sscanf(p, "[%d:%lf]", &m, &s) == 2) {
                const char* cb = strchr(p, ']');
                if (cb) {
                    std::string txt = trimStr(cb + 1);
                    if (!txt.empty()) {
                        double t = m * 60.0 + s;
                        if (!curLine.text.empty()) {
                            curLine.endTime = std::min(t - 0.2, curLine.time + 4.5);
                            outLyrics.push_back(curLine);
                        }
                        curLine.time = t;
                        curLine.endTime = t + 3.0;
                        curLine.text = txt;
                        curLine.words.clear();
                    }
                }
            }
        }
    }
    if (!curLine.text.empty()) {
        outLyrics.push_back(curLine);
    }
    fclose(f);
}

