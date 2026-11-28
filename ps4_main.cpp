// ============================================================================
// PS4 (OpenOrbis) Guitar Hero: Overdrive - 1920x1080P 60FPS Clone Hero Edition
// Modeled after Clone Hero 1080p60 UI & Gameplay (rWa7DXocU7E):
//   - Locked 60 FPS Software Rasterizer: CPU-Cached RAM Backbuffer + Pre-Baked
//     1080p Stage Templates + 1D Scanline-Span AA Ellipses + Pre-Baked Star LUTs
//     (Eliminates all uncached video-memory reads & per-pixel trig/polygon loops)
//   - 3D Elliptical Fret Receptors with Dark Center Pistons & Hit Flame Plumes
//   - 3D Beveled Strum Gems (Black Collar + White Cap), HOPO White Domes,
//     & Cyan-Outlined Star Power Star Gems
//   - Iconic Clone Hero Gunmetal Score Box (Comma-Formatted Score, Top Indigo
//     Song Progress Bar, Bottom Star Power Bar, Overlapping 5-Pointed Gold
//     Star Rating Emblem, & Attached 4-Digit Amber Combo Odometer)
//   - Interactive Tracklist, Difficulty Selector (Easy/Medium/Hard/Expert),
//     & OPTIONS Pause Menu with Section/Chapter Jump
// ============================================================================
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include <time.h>
extern "C" int nanosleep(const struct timespec*, struct timespec*);
#include <pthread.h>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>
#include <set>
#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/UserService.h>
#include <orbis/Pad.h>
#include <orbis/AudioOut.h>
extern "C" int sceSystemServiceHideSplashScreen(void);
extern "C" int sceSystemServiceLoadExec(const char* path, char* const argv[]);
#include "game.h"
#include "midi.h"
#include "font8x16.h"
#include "font_hd.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "mp4_player.h"
#include "ps4_audio_decoder.h"
#include "bridge_store.h"
#include "rhythmverse_store.h"
#include "mylivewallpapers_store.h"
#include "gh_guitar.h"
#include "lang.h"

// CRITICAL FOR 1080P MP4 & MULTI-STEM OPUS DECODING ON PS4 ORBIS OS:
// Unlock unlimited dynamic libc.prx heap growth (default PS4 libc heap is capped at 64MB!)
extern "C" {
    unsigned int sceLibcHeapExtendedAlloc = 1;
    size_t sceLibcHeapSize = (size_t)-1;
}

static const int W = 1920, H = 1080, RATE = 48000, GRAIN = 512;
static const double LEAD = 2.0;

#ifndef ORBIS_PAD_BUTTON_OPTIONS
#define ORBIS_PAD_BUTTON_OPTIONS 0x00000008
#endif
#ifndef ORBIS_PAD_BUTTON_R2
#define ORBIS_PAD_BUTTON_R2 0x00000200
#endif

// ---------------------------------------------------------------- Video & 1080p60 Fast Cached Rasterizer
static int g_video;
static OrbisKernelEqueue g_flipQ;
static uint32_t* g_fb[2] = {nullptr, nullptr};
// Fast CPU L1/L2-cached backbuffer & pre-baked 1080p stage templates (0=Normal, 1=StarPower, 2=Overstrum)
// Drawing into CPU-cached RAM avoids expensive uncached GPU memory reads during alpha blending!
static uint32_t* g_workFb = nullptr;
static uint32_t* g_stageCacheFb[3] = {nullptr, nullptr, nullptr};
static int g_cur = 0, g_frameId = 1;

static bool videoInit() {
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (g_video < 0) return false;
    if (sceKernelCreateEqueue(&g_flipQ, "hero flip queue") < 0) return false;
    sceVideoOutAddFlipEvent(g_flipQ, g_video, 0);
    size_t fbBytes = (size_t)W * H * 4;
    size_t total = ((2 * fbBytes + 0x1FFFFF) / 0x200000) * 0x200000;
    off_t off = 0; void* mem = nullptr;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), total, 0x200000, 3, &off) < 0) return false;
    if (sceKernelMapDirectMemory(&mem, total, 0x33, 0, off, 0x200000) < 0) return false;
    g_fb[0] = (uint32_t*)mem;
    g_fb[1] = (uint32_t*)((char*)mem + fbBytes);

    // Allocate CPU-cached working backbuffer & 3 static stage caches via DirectMemory/mmap (saves 33.2MB of libc heap!)
    g_workFb = Mp4VideoPlayer::allocFrame1080p();
    for (int i = 0; i < 3; i++) {
        g_stageCacheFb[i] = Mp4VideoPlayer::allocFrame1080p();
    }
    if (!g_workFb || !g_stageCacheFb[0] || !g_stageCacheFb[1] || !g_stageCacheFb[2]) return false;

    OrbisVideoOutBufferAttribute attr;
    // CRITICAL: tilingMode must be 1 (TILED) as required by PS4 Orbis OS Display Compositor!
    // (tilingMode 0 causes a scrambled 'graphics mess' artifact on scanout)
    // 0x80000000 = ORBIS_VIDEO_OUT_PIXEL_FORMAT_A8R8G8B8_SRGB, 1 = TILED, 0 = 16:9
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, W, H, W);
    if (sceVideoOutRegisterBuffers(g_video, 0, (void**)g_fb, 2, &attr) != 0) return false;
    sceVideoOutSetFlipRate(g_video, 0); // 0 = Full 60 Hz VSync

    // Clear framebuffers to solid black
    memset(g_fb[0], 0, fbBytes);
    memset(g_fb[1], 0, fbBytes);
    memset(g_workFb, 0, fbBytes);
    return true;
}

static void flip() {
    // Single burst write from CPU-cached RAM to Write-Combined GPU memory
    memcpy(g_fb[g_cur], g_workFb, (size_t)W * H * 4);
    asm volatile("sfence" ::: "memory"); // Flush CPU Write-Combining write buffers to GDDR5
    sceVideoOutSubmitFlip(g_video, g_cur, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_frameId);
    for (;;) {
        OrbisVideoOutFlipStatus st;
        sceVideoOutGetFlipStatus(g_video, &st);
        if (st.flipArg == g_frameId) break;
        OrbisKernelEvent evt; int cnt = 0;
        unsigned int timeoutUs = 25000; // 25ms timeout pointer
        if (sceKernelWaitEqueue(g_flipQ, &evt, 1, &cnt, &timeoutUs) != 0) {
            if (sceVideoOutGetFlipStatus(g_video, &st) == 0 && st.flipArg >= g_frameId) break;
            break; // Safe timeout fallback if hardware drops event
        }
    }
    g_frameId++; g_cur ^= 1;

    // CRITICAL: Dismiss PS4 OS startup loading / blue splash screen so rendered frame is displayed!
    static bool s_splashHidden = false;
    if (!s_splashHidden) {
        sceSystemServiceHideSplashScreen();
        s_splashHidden = true;
    }
}

static inline uint32_t C(int r, int g, int b) {
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline uint32_t lerpCol(uint32_t c0, uint32_t c1, int t256) {
    if (t256 <= 0) return c0;
    if (t256 >= 256) return c1;
    uint32_t rb0 = c0 & 0x00FF00FFu;
    uint32_t g0  = c0 & 0x0000FF00u;
    uint32_t rb1 = c1 & 0x00FF00FFu;
    uint32_t g1  = c1 & 0x0000FF00u;
    uint32_t rb = rb0 + (((rb1 - rb0) * (uint32_t)t256) >> 8);
    uint32_t g  = g0  + (((g1  - g0)  * (uint32_t)t256) >> 8);
    return 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
}

static inline void blendPx(uint32_t* fb, int x, int y, uint32_t col, int alpha256) {
    if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H || alpha256 <= 0) return;
    uint32_t& dst = fb[(size_t)y * W + x];
    if (alpha256 >= 255) { dst = col; return; }
    dst = lerpCol(dst, col, alpha256);
}

static void rect(uint32_t* fb, int x, int y, int w, int h, uint32_t c) {
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(W, x + w), y1 = std::min(H, y + h);
    if (x0 >= x1 || y0 >= y1) return;
    for (int py = y0; py < y1; py++) {
        uint32_t* row = fb + (size_t)py * W;
        for (int px = x0; px < x1; px++) row[px] = c;
    }
}

static void rectAlpha(uint32_t* fb, int x, int y, int w, int h, uint32_t c, int alpha256) {
    if (alpha256 <= 0) return;
    if (alpha256 >= 255) { rect(fb, x, y, w, h, c); return; }
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(W, x + w), y1 = std::min(H, y + h);
    if (x0 >= x1 || y0 >= y1) return;
    for (int py = y0; py < y1; py++) {
        uint32_t* row = fb + (size_t)py * W;
        for (int px = x0; px < x1; px++) {
            row[px] = lerpCol(row[px], c, alpha256);
        }
    }
}

static void gradRectV(uint32_t* fb, int x, int y, int w, int h, uint32_t topCol, uint32_t botCol) {
    if (h <= 0 || w <= 0) return;
    int x0 = std::max(0, x), x1 = std::min(W, x + w);
    int y0 = std::max(0, y), y1 = std::min(H, y + h);
    for (int py = y0; py < y1; py++) {
        int t = ((py - y) * 256) / std::max(1, h - 1);
        uint32_t c = lerpCol(topCol, botCol, t);
        uint32_t* row = fb + (size_t)py * W;
        for (int px = x0; px < x1; px++) row[px] = c;
    }
}

// ============================================================================
// MACOS 26 / 27 "LIQUID GLASS" SPATIAL UI RASTERIZER PRIMITIVES (1080P60)
// ============================================================================
// Renders true see-through rounded glass cards, capsules, specular top sheens,
// and colorful iridescent borders over the live 1080p60 background video.
static void drawLiquidGlassBox(uint32_t* fb, int x, int y, int w, int h, int rad, uint32_t arg7,
                               uint32_t arg8, uint32_t arg9, int arg10) {
    if (h <= 0 || w <= 0) return;
    int thick = (arg7 <= 32u) ? (int)arg7 : arg10;
    uint32_t fillCol = (arg7 <= 32u) ? arg8 : arg7;
    uint32_t borderCol = (arg7 <= 32u) ? arg9 : arg8;
    int glassAlpha256 = (arg7 <= 32u) ? arg10 : (int)arg9;
    rad = std::clamp(rad, 0, std::min(w / 2, h / 2));
    int y0 = std::max(0, y), y1 = std::min(H, y + h);
    int x0 = std::max(0, x), x1 = std::min(W, x + w);
    if (x0 >= x1 || y0 >= y1) return;

    bool isBrightSel = (((fillCol >> 16) & 0xFF) > 195 && ((fillCol >> 8) & 0xFF) > 195 && (fillCol & 0xFF) > 195);
    uint32_t topTint = isBrightSel
        ? C(255, 255, 255)
        : lerpCol(fillCol, borderCol, 36);
    uint32_t botTint = isBrightSel
        ? lerpCol(C(236, 244, 255), borderCol, 48)
        : lerpCol(fillCol, C(4, 8, 18), 72);

    float rF = (float)std::max(1, rad);
    float bThick = (float)std::max(1, thick);

    for (int py = y0; py < y1; py++) {
        int ly = py - y;
        int v256 = (ly * 256) / std::max(1, h - 1);
        uint32_t rowGlassCol = lerpCol(topTint, botTint, v256);

        // macOS 26/27 top glass specular sheen (top 36% of surface)
        int sheen256 = (!isBrightSel && ly < (h * 36) / 100)
            ? ((100 - (ly * 100) / std::max(1, (h * 36) / 100)) * 42) / 100
            : 0;
        if (sheen256 > 0) {
            rowGlassCol = lerpCol(rowGlassCol, C(255, 255, 255), sheen256);
        }

        // Specular rim catchlight (brighter white-infused top rim, saturated colorful bottom rim)
        uint32_t rowBorderCol = lerpCol(lerpCol(borderCol, C(255, 255, 255), 115), borderCol, v256);

        float dy = 0.0f;
        if (ly < rad) dy = (float)(rad - 1 - ly);
        else if (ly >= h - rad) dy = (float)(ly - (h - rad));

        uint32_t* row = fb + (size_t)py * W;

        if (dy == 0.0f) {
            if (ly < thick || ly >= h - thick) {
                for (int px = x0; px < x1; px++) {
                    row[px] = lerpCol(row[px], rowBorderCol, 238);
                }
            } else {
                int leftBrdEnd = std::min(x1, x + thick);
                int rightBrdStart = std::max(x0, x + w - thick);
                for (int px = x0; px < leftBrdEnd; px++) {
                    row[px] = lerpCol(row[px], rowBorderCol, 238);
                }
                int midStart = std::max(x0, leftBrdEnd);
                int midEnd   = std::min(x1, rightBrdStart);
                if (glassAlpha256 >= 254) {
                    for (int px = midStart; px < midEnd; px++) {
                        row[px] = rowGlassCol;
                    }
                } else {
                    for (int px = midStart; px < midEnd; px++) {
                        row[px] = lerpCol(row[px], rowGlassCol, glassAlpha256);
                    }
                }
                for (int px = std::max(midEnd, rightBrdStart); px < x1; px++) {
                    row[px] = lerpCol(row[px], rowBorderCol, 238);
                }
            }
        } else {
            float dy2 = dy * dy;
            int leftCornerEnd = std::min(x1, x + rad);
            int rightCornerStart = std::max(x0, x + w - rad);

            // Left rounded corner
            for (int px = x0; px < leftCornerEnd; px++) {
                float dx = (float)(rad - 1 - (px - x));
                float dist = std::sqrt(dx * dx + dy2);
                if (dist > rF + 0.6f) continue;
                float edgeAA = std::clamp(rF + 0.6f - dist, 0.0f, 1.0f);
                if (dist >= rF - bThick) {
                    row[px] = lerpCol(row[px], rowBorderCol, (int)(edgeAA * 242.0f));
                } else {
                    row[px] = lerpCol(row[px], rowGlassCol, (int)(edgeAA * (float)glassAlpha256));
                }
            }

            // Fast branchless middle span between left and right corners
            int midStart = std::max(x0, leftCornerEnd);
            int midEnd   = std::min(x1, rightCornerStart);
            if (ly < thick || ly >= h - thick) {
                for (int px = midStart; px < midEnd; px++) {
                    row[px] = lerpCol(row[px], rowBorderCol, 238);
                }
            } else if (glassAlpha256 >= 254) {
                for (int px = midStart; px < midEnd; px++) {
                    row[px] = rowGlassCol;
                }
            } else {
                for (int px = midStart; px < midEnd; px++) {
                    row[px] = lerpCol(row[px], rowGlassCol, glassAlpha256);
                }
            }

            // Right rounded corner
            for (int px = std::max(midEnd, rightCornerStart); px < x1; px++) {
                float dx = (float)((px - x) - (w - rad));
                float dist = std::sqrt(dx * dx + dy2);
                if (dist > rF + 0.6f) continue;
                float edgeAA = std::clamp(rF + 0.6f - dist, 0.0f, 1.0f);
                if (dist >= rF - bThick) {
                    row[px] = lerpCol(row[px], rowBorderCol, (int)(edgeAA * 242.0f));
                } else {
                    row[px] = lerpCol(row[px], rowGlassCol, (int)(edgeAA * (float)glassAlpha256));
                }
            }
        }
    }
}

static void borderRect(uint32_t* fb, int x, int y, int w, int h, int thick, uint32_t fillCol, uint32_t borderCol) {
    if (w <= 22 || h <= 18) {
        rect(fb, x, y, w, h, borderCol);
        rect(fb, x + thick, y + thick, w - 2 * thick, h - 2 * thick, fillCol);
        return;
    }
    int rad = std::min({14, w / 4, h / 3});
    bool isBrightSel = (((fillCol >> 16) & 0xFF) > 195 && ((fillCol >> 8) & 0xFF) > 195 && (fillCol & 0xFF) > 195);
    int glassAlpha = isBrightSel ? 236 : 148; // 148/256 (~58%) lets live 1080p video shine through!
    drawLiquidGlassBox(fb, x, y, w, h, rad, thick, fillCol, borderCol, glassAlpha);
}

static void drawSlantedButton(uint32_t* fb, int x0, int y0, int w, int h, float slantSlope, uint32_t bgCol, uint32_t borderCol, int borderThick) {
    (void)slantSlope; // Upgraded from 2010 slanted parallelogram to macOS 26/27 Rounded Liquid Glass Capsule
    if (h <= 0 || w <= 0) return;
    if (w <= 20) {
        int rad = std::min(w / 2, h / 2);
        drawLiquidGlassBox(fb, x0, y0, w, h, rad, 1, bgCol, borderCol, 245);
        return;
    }
    int rad = std::min(14, h / 2);
    bool isBrightSel = (((bgCol >> 16) & 0xFF) > 195 && ((bgCol >> 8) & 0xFF) > 195 && (bgCol & 0xFF) > 195);
    if (isBrightSel) {
        // Outer luminous neon aura behind selected capsule
        rectAlpha(fb, x0 - 3, y0 - 2, w + 6, h + 4, borderCol, 54);
    }
    int glassAlpha = isBrightSel ? 238 : 142;
    drawLiquidGlassBox(fb, x0, y0, w, h, rad, borderThick, bgCol, borderCol, glassAlpha);
}

static void drawSlantedBox(uint32_t* fb, int x0, int y0, int w, int h, float slantSlope, uint32_t bgCol, uint32_t borderCol, int alpha = 200, int borderThick = 2) {
    (void)slantSlope;
    if (h <= 0 || w <= 0) return;
    int rad = std::min(16, h / 2);
    drawLiquidGlassBox(fb, x0, y0, w, h, rad, bgCol, borderCol, (uint32_t)alpha, borderThick);
}

static void hline(uint32_t* fb, int x0, int x1, int y, int thick, uint32_t c) {
    rect(fb, x0, y - thick / 2, x1 - x0, thick, c);
}

static void vline(uint32_t* fb, int x, int y0, int y1, int thick, uint32_t c) {
    rect(fb, x - thick / 2, y0, thick, y1 - y0, c);
}

static void hlineAlpha(uint32_t* fb, int x0, int x1, int y, int thick, uint32_t c, int alpha256) {
    rectAlpha(fb, x0, y - thick / 2, x1 - x0, thick, c, alpha256);
}

static void vlineAlpha(uint32_t* fb, int x, int y0, int y1, int thick, uint32_t c, int alpha256) {
    rectAlpha(fb, x - thick / 2, y0, thick, y1 - y0, c, alpha256);
}

static void drawLiquidGlassModal(uint32_t* fb, int x, int y, int w, int h, uint32_t accentPrimary, uint32_t accentSecondary, uint32_t glassTint = C(10, 18, 34)) {
    // Soft ambient outer bloom & spatial depth shadow
    rectAlpha(fb, x - 10, y - 8, w + 20, h + 20, C(2, 5, 14), 125);
    rectAlpha(fb, x - 4, y - 4, w + 8, h + 8, accentPrimary, 52);
    uint32_t bodyCol = lerpCol(glassTint, C(10, 18, 36), 115);
    drawLiquidGlassBox(fb, x, y, w, h, 22, 2, bodyCol, accentPrimary, 178);
    // Inner frost rim + iridescent top & bottom specular catchlight bars (macOS 26/27 Liquid Glass)
    hlineAlpha(fb, x + 18, x + w - 18, y + 5, 1, lerpCol(accentPrimary, C(255, 255, 255), 140), 95);
    rectAlpha(fb, x + 24, y + 2, w - 48, 2, C(255, 255, 255), 205);
    rectAlpha(fb, x + 48, y + h - 3, w - 96, 2, accentSecondary, 165);
}

// ---------------------------------------------------------------- 1D Scanline-Span Anti-Aliased Ellipse (25x Faster)
// Computes horizontal span once per scanline row instead of per-pixel 2D sqrt!
static void fillEllipseAA(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t col, int maxAlpha = 256) {
    if (rx <= 0.5f || ry <= 0.5f || maxAlpha <= 0) return;
    int y0 = std::max(0, (int)std::floor(cy - ry));
    int y1 = std::min(H - 1, (int)std::ceil(cy + ry));
    float invRy = 1.0f / ry;

    for (int py = y0; py <= y1; py++) {
        float dy = (py + 0.5f - cy) * invRy;
        float dy2 = dy * dy;
        if (dy2 >= 1.0f) continue;

        float halfSpan = rx * std::sqrt(1.0f - dy2);
        float xf0 = cx - halfSpan;
        float xf1 = cx + halfSpan;

        int xL = (int)std::floor(xf0);
        int xR = (int)std::floor(xf1);
        uint32_t* row = fb + (size_t)py * W;

        if (xL == xR) {
            if ((unsigned)xL < (unsigned)W) {
                int a = (int)((xf1 - xf0) * maxAlpha);
                row[xL] = lerpCol(row[xL], col, a);
            }
            continue;
        }

        // Anti-aliased left endpoint
        if ((unsigned)xL < (unsigned)W) {
            float covL = 1.0f - (xf0 - (float)xL);
            int aL = (int)(std::clamp(covL, 0.0f, 1.0f) * maxAlpha);
            row[xL] = lerpCol(row[xL], col, aL);
        }
        // Anti-aliased right endpoint
        if ((unsigned)xR < (unsigned)W) {
            float covR = xf1 - (float)xR;
            int aR = (int)(std::clamp(covR, 0.0f, 1.0f) * maxAlpha);
            row[xR] = lerpCol(row[xR], col, aR);
        }

        // Contiguous SIMD-friendly solid interior span
        int span0 = std::max(0, xL + 1);
        int span1 = std::min(W - 1, xR - 1);
        if (maxAlpha >= 255) {
            for (int px = span0; px <= span1; px++) {
                row[px] = col;
            }
        } else {
            for (int px = span0; px <= span1; px++) {
                row[px] = lerpCol(row[px], col, maxAlpha);
            }
        }
    }
}

// ---------------------------------------------------------------- Pre-Baked Star & Trig LUTs (Zero Per-Pixel Trig at Runtime)
// 0. 256-entry fast Sine / Cosine LUT for 60fps wave, flame, and plasma animations
static float g_fastSinLut[256];
static inline float fastSin(float rad) {
    int idx = ((int)(rad * 40.7436654f)) & 255;
    return g_fastSinLut[idx];
}
static inline float fastCos(float rad) {
    int idx = (((int)(rad * 40.7436654f)) + 64) & 255;
    return g_fastSinLut[idx];
}

// 1. 64x64 LUT for Star Power Gem Wings (0=outside, 1=fillCol, 2=cyanOutline)
static uint8_t g_spWingLut[64][64];
// 2. 128x128 LUT for 3D 10-Facet 5-Pointed Gold Star Emblem (radius=55, center=64,64)
//    0=outside, 1=outerAura, 2=darkOuterContour, 3=beveledGoldRim, 4=facetedStarBody, 5=innerMedallionRing
static uint8_t g_goldStarLut[128][128];
static uint8_t g_goldStarShadeLut[128][128];
static bool    g_starLutsInitialized = false;

static void initStarLookups() {
    if (g_starLutsInitialized) return;
    g_starLutsInitialized = true;
    for (int i = 0; i < 256; i++) {
        g_fastSinLut[i] = std::sin((float)i * (6.283185307f / 256.0f));
    }

    // Precompute 64x64 Star Power Gem Wing LUT
    for (int iy = 0; iy < 64; iy++) {
        float ny = ((iy + 0.5f) - 32.0f) / 30.0f;
        for (int ix = 0; ix < 64; ix++) {
            float nx = ((ix + 0.5f) - 32.0f) / 30.0f;
            float r = std::sqrt(nx * nx + ny * ny);
            if (r > 1.05f) {
                g_spWingLut[iy][ix] = 0;
                continue;
            }
            float ang = std::atan2(ny, nx);
            float wave = 0.72f + 0.28f * std::cos(ang * 6.0f);
            if (r <= wave) {
                g_spWingLut[iy][ix] = (r >= wave - 0.14f) ? 2 : 1;
            } else {
                g_spWingLut[iy][ix] = 0;
            }
        }
    }

    // Precompute 128x128 3D 10-Facet 5-Pointed Gold Star Emblem LUT
    const float outerR = 55.0f;
    const float innerR = outerR * 0.40f; // Crisp, sharp 5-pointed star proportions
    float vx[10], vy[10];
    for (int i = 0; i < 10; i++) {
        float a = -1.5707963f + i * 0.6283185f;
        float rad = (i & 1) ? innerR : outerR;
        vx[i] = std::cos(a) * rad;
        vy[i] = std::sin(a) * rad;
    }

    auto insideStar = [&](float px, float py, float scale) -> bool {
        float sx = px / scale, sy = py / scale;
        bool c = false;
        for (int i = 0, j = 9; i < 10; j = i++) {
            if (((vy[i] > sy) != (vy[j] > sy)) &&
                (sx < (vx[j] - vx[i]) * (sy - vy[i]) / (vy[j] - vy[i] + 1e-6f) + vx[i])) {
                c = !c;
            }
        }
        return c;
    };

    // 10 distinct 3D facet lighting levels (alternating sunlit vs shaded half-arms around the 5 points)
    const int facetBaseShade[10] = {
        235, 92,   // Point 1 (Top): right-half sunlit, left-inner shaded
        248, 108,  // Point 2 (Upper-Right): upper-half blazing, lower-half deep gold
        122, 198,  // Point 3 (Lower-Right)
        88,  218,  // Point 4 (Lower-Left)
        135, 252   // Point 5 (Upper-Left): upper-half gleaming white-gold
    };

    for (int iy = 0; iy < 128; iy++) {
        float dy = (float)iy - 64.0f;
        for (int ix = 0; ix < 128; ix++) {
            float dx = (float)ix - 64.0f;
            float dist = std::sqrt(dx * dx + dy * dy);
            g_goldStarShadeLut[iy][ix] = 128;
            if (dist > outerR + 8.0f) {
                g_goldStarLut[iy][ix] = 0;
                continue;
            }

            // Compute polar sector (0..9) for 3D split-facet pentagram shading
            float ang = std::atan2(dy, dx);
            float relAng = std::fmod(ang + 1.5707963f + 6.2831853f, 6.2831853f);
            float sectorF = relAng / 0.6283185f; // 0.0 .. 10.0
            int facetIdx = ((int)std::floor(sectorF)) % 10;
            float fracInFacet = sectorF - std::floor(sectorF); // 0..1 within this 36-deg half-arm
            float distToRidge = (facetIdx & 1) ? (1.0f - fracInFacet) : fracInFacet;
            float distToValley = (facetIdx & 1) ? fracInFacet : (1.0f - fracInFacet);

            int shade = facetBaseShade[facetIdx];
            // Center apex highlight + sharp specular ridge along each of the 5 star points
            float apexBoost = std::max(0.0f, 1.0f - dist / (outerR * 0.65f)) * 42.0f;
            float ridgeSpec = (distToRidge < 0.09f && dist > 4.0f) ? ((1.0f - distToRidge / 0.09f) * 85.0f) : 0.0f;
            float valleyCrease = (distToValley < 0.07f && dist > 6.0f) ? ((1.0f - distToValley / 0.07f) * 55.0f) : 0.0f;
            int finalShade = std::clamp((int)(shade + apexBoost + ridgeSpec - valleyCrease), 28, 255);
            g_goldStarShadeLut[iy][ix] = (uint8_t)finalShade;

            if (insideStar(dx, dy, 1.0f)) {
                if (!insideStar(dx, dy, 0.87f)) {
                    g_goldStarLut[iy][ix] = 3; // Outer 3D beveled gold rim
                } else if (dist >= 16.5f && dist <= 19.0f) {
                    g_goldStarLut[iy][ix] = 5; // Crisp inner medallion ring around the star digit
                } else {
                    g_goldStarLut[iy][ix] = 4; // 3D 10-facet star body & center
                }
            } else if (insideStar(dx, dy, 1.08f)) {
                g_goldStarLut[iy][ix] = 2; // Crisp dark obsidian outer contour bevel
            } else if (insideStar(dx, dy, 1.20f)) {
                g_goldStarLut[iy][ix] = 1; // Outer golden glow aura
            } else {
                g_goldStarLut[iy][ix] = 0;
            }
        }
    }
}

// Fast LUT-driven Star Power Gem Wings (Zero trig/sqrt at runtime)
static void drawStarPowerWingsAA(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t fillCol, uint32_t cyanOutline) {
    float wingRx = rx * 1.42f;
    float wingRy = ry * 1.35f;
    if (wingRx < 2.0f || wingRy < 2.0f) return;

    int x0 = std::max(0, (int)(cx - wingRx));
    int x1 = std::min(W - 1, (int)(cx + wingRx));
    int y0 = std::max(0, (int)(cy - wingRy));
    int y1 = std::min(H - 1, (int)(cy + wingRy));

    int stepX_fp = (int)((30.0f * 65536.0f) / wingRx);
    int stepY_fp = (int)((30.0f * 65536.0f) / wingRy);
    int startX_fp = (int)(((x0 - cx) / wingRx * 30.0f + 32.0f) * 65536.0f);
    int curY_fp   = (int)(((y0 - cy) / wingRy * 30.0f + 32.0f) * 65536.0f);

    for (int py = y0; py <= y1; py++, curY_fp += stepY_fp) {
        int iy = curY_fp >> 16;
        if ((unsigned)iy >= 64u) continue;
        const uint8_t* lutRow = g_spWingLut[iy];
        uint32_t* row = fb + (size_t)py * W;
        int curX_fp = startX_fp;
        for (int px = x0; px <= x1; px++, curX_fp += stepX_fp) {
            int ix = curX_fp >> 16;
            if ((unsigned)ix >= 64u) continue;
            uint8_t v = lutRow[ix];
            if (v == 1) row[px] = fillCol;
            else if (v == 2) row[px] = cyanOutline;
        }
    }
}

// Fast LUT-driven 3D 10-Facet 5-Pointed Gold Star Badge (Precomputes 32-shade palette per call for O(1) pixel writes)
static void drawGoldStarEmblem(uint32_t* fb, int cx, int cy, double fillPct, uint32_t goldCol, uint32_t brightGold, uint32_t innerDark) {
    if (!g_starLutsInitialized) initStarLookups();
    uint32_t deepBronze = lerpCol(C(28, 16, 4), goldCol, 125);
    uint32_t specularWhiteGold = lerpCol(brightGold, C(255, 255, 255), 185);
    uint32_t contourDark = C(10, 12, 18);
    int fillThresholdY = 64 + 42 - (int)(std::clamp(fillPct, 0.0, 1.0) * 84.0);

    // Precompute 32-entry lit & unlit facet color tables once per call (eliminates per-pixel divisions!)
    uint32_t litPal[32], unlitPal[32], rimTopPal[32], rimBotPal[32];
    for (int s = 0; s < 32; s++) {
        int sh = s * 8 + 4;
        uint32_t fg;
        if (sh >= 210) fg = lerpCol(brightGold, specularWhiteGold, std::min(256, (sh - 210) * 5));
        else if (sh >= 120) fg = lerpCol(goldCol, brightGold, ((sh - 120) * 255) / 90);
        else fg = lerpCol(deepBronze, goldCol, (sh * 255) / 120);
        litPal[s]    = fg;
        unlitPal[s]  = lerpCol(innerDark, fg, 72);
        rimTopPal[s] = lerpCol(fg, specularWhiteGold, 115);
        rimBotPal[s] = lerpCol(fg, specularWhiteGold, 35);
    }
    uint32_t medLitCol   = lerpCol(contourDark, brightGold, 165);
    uint32_t medUnlitCol = lerpCol(contourDark, brightGold, 70);

    for (int iy = 0; iy < 128; iy++) {
        int py = cy + iy - 64;
        if ((unsigned)py >= (unsigned)H) continue;
        const uint8_t* lutRow = g_goldStarLut[iy];
        const uint8_t* shadeRow = g_goldStarShadeLut[iy];
        uint32_t* row = fb + (size_t)py * W;
        bool isFilledScan = (iy >= fillThresholdY);
        bool isMeniscus = (std::abs(iy - fillThresholdY) <= 1 && fillPct > 0.04 && fillPct < 0.98);
        const uint32_t* rimPal = (iy < 64) ? rimTopPal : rimBotPal;

        for (int ix = 0; ix < 128; ix++) {
            uint8_t code = lutRow[ix];
            if (!code) continue;
            int px = cx + ix - 64;
            if ((unsigned)px >= (unsigned)W) continue;
            uint8_t sIdx = shadeRow[ix] >> 3;

            switch (code) {
                case 1:
                    row[px] = lerpCol(row[px], brightGold, 95);
                    break;
                case 2:
                    row[px] = contourDark;
                    break;
                case 3:
                    row[px] = rimPal[sIdx];
                    break;
                case 4:
                    row[px] = isMeniscus ? C(255, 255, 255) : (isFilledScan ? litPal[sIdx] : unlitPal[sIdx]);
                    break;
                case 5:
                    row[px] = isFilledScan ? medLitCol : medUnlitCol;
                    break;
            }
        }
    }
}

// Scaled 3D 10-Facet 5-Pointed Gold Star Badge (Supports any scale factor without overlapping adjacent UI!)
static void drawGoldStarEmblemScaled(uint32_t* fb, int cx, int cy, float scale, double fillPct, uint32_t goldCol, uint32_t brightGold, uint32_t innerDark) {
    if (!g_starLutsInitialized) initStarLookups();
    if (scale <= 0.05f) return;
    uint32_t deepBronze = lerpCol(C(28, 16, 4), goldCol, 125);
    uint32_t specularWhiteGold = lerpCol(brightGold, C(255, 255, 255), 185);
    uint32_t contourDark = C(10, 12, 18);
    int fillThresholdY = 64 + 42 - (int)(std::clamp(fillPct, 0.0, 1.0) * 84.0);

    uint32_t litPal[32], unlitPal[32], rimTopPal[32], rimBotPal[32];
    for (int s = 0; s < 32; s++) {
        int sh = s * 8 + 4;
        uint32_t fg;
        if (sh >= 210) fg = lerpCol(brightGold, specularWhiteGold, std::min(256, (sh - 210) * 5));
        else if (sh >= 120) fg = lerpCol(goldCol, brightGold, ((sh - 120) * 255) / 90);
        else fg = lerpCol(deepBronze, goldCol, (sh * 255) / 120);
        litPal[s]    = fg;
        unlitPal[s]  = lerpCol(innerDark, fg, 72);
        rimTopPal[s] = lerpCol(fg, specularWhiteGold, 115);
        rimBotPal[s] = lerpCol(fg, specularWhiteGold, 35);
    }
    uint32_t medLitCol   = lerpCol(contourDark, brightGold, 165);
    uint32_t medUnlitCol = lerpCol(contourDark, brightGold, 70);

    int radPx = std::max(4, (int)std::ceil(64.0f * scale));
    float invScale = 1.0f / scale;
    for (int dy = -radPx; dy <= radPx; dy++) {
        int py = cy + dy;
        if ((unsigned)py >= (unsigned)H) continue;
        int iy = (int)(64.0f + (float)dy * invScale);
        if ((unsigned)iy >= 128u) continue;
        const uint8_t* lutRow = g_goldStarLut[iy];
        const uint8_t* shadeRow = g_goldStarShadeLut[iy];
        uint32_t* row = fb + (size_t)py * W;
        bool isFilledScan = (iy >= fillThresholdY);
        bool isMeniscus = (std::abs(iy - fillThresholdY) <= 1 && fillPct > 0.04 && fillPct < 0.98);
        const uint32_t* rimPal = (iy < 64) ? rimTopPal : rimBotPal;

        for (int dx = -radPx; dx <= radPx; dx++) {
            int px = cx + dx;
            if ((unsigned)px >= (unsigned)W) continue;
            int ix = (int)(64.0f + (float)dx * invScale);
            if ((unsigned)ix >= 128u) continue;
            uint8_t code = lutRow[ix];
            if (!code) continue;
            uint8_t sIdx = shadeRow[ix] >> 3;
            switch (code) {
                case 1:
                    row[px] = lerpCol(row[px], brightGold, 95);
                    break;
                case 2:
                    row[px] = contourDark;
                    break;
                case 3:
                    row[px] = rimPal[sIdx];
                    break;
                case 4:
                    row[px] = isMeniscus ? C(255, 255, 255) : (isFilledScan ? litPal[sIdx] : unlitPal[sIdx]);
                    break;
                case 5:
                    row[px] = isFilledScan ? medLitCol : medUnlitCol;
                    break;
            }
        }
    }
}

// ---------------------------------------------------------------- High-Resolution 8x16 Proportional Anti-Aliased Font Engine
static inline int getGlyphAdvance(char ch) {
    uint8_t idx = (uint8_t)ch;
    return (int)g_font8x16_adv[idx];
}

static inline int getTextWidth(const char* str, int scale = 1, int maxChars = 999) {
    if (!str) return 0;
    if (scale < 1) scale = 1;
    int w = 0;
    int count = 0;
    for (const char* p = str; *p && count < maxChars; p++, count++) {
        uint8_t idx = (uint8_t)*p;
        w += (int)g_font8x16_adv[idx] * scale;
    }
    return w;
}

// Draw string with optional pixel width limit (auto-truncates with "..." if text exceeds maxPxWidth)
static void drawTextRaw(uint32_t* fb, int x, int y, int scale, const char* str, uint32_t col, int maxPxWidth = 99999) {
    if (!str) return;
    if (scale < 1) scale = 1;

    // Check if string exceeds maxPxWidth; if so, find cutoff for "..."
    int totalW = getTextWidth(str, scale);
    char buf[256];
    const char* renderStr = str;
    if (totalW > maxPxWidth && maxPxWidth > 28) {
        int dotW = getTextWidth("...", scale);
        int curW = 0;
        int i = 0;
        for (; str[i] && i < 250; i++) {
            int cw = (int)g_font8x16_adv[(uint8_t)str[i]] * scale;
            if (curW + cw + dotW > maxPxWidth) break;
            buf[i] = str[i];
            curW += cw;
        }
        buf[i++] = '.'; buf[i++] = '.'; buf[i++] = '.'; buf[i] = '\0';
        renderStr = buf;
    }

    int curX = x;
    for (const char* p = renderStr; *p; p++) {
        uint8_t idx = (uint8_t)*p;
        const uint8_t* glyph = g_font8x16[idx];
        int adv = (int)g_font8x16_adv[idx];

        if (scale == 1) {
            // Native 1:1 pixel rendering: razor sharp, zero pixelation!
            for (int r = 0; r < 16; r++) {
                int py = y + r;
                if ((unsigned)py >= (unsigned)H) continue;
                uint8_t bits = glyph[r];
                if (!bits) continue;
                uint32_t* row = fb + (size_t)py * W;
                for (int c = 0; c < 8; c++) {
                    if (bits & (128 >> c)) {
                        int px = curX + c;
                        if ((unsigned)px < (unsigned)W) row[px] = col;
                    }
                }
            }
        } else {
            // Crisp integer-scaled pixel rendering (zero blurry edge smearing!)
            for (int r = 0; r < 16; r++) {
                uint8_t bits = glyph[r];
                if (!bits) continue;
                for (int c = 0; c < 8; c++) {
                    if (bits & (128 >> c)) {
                        int px0 = curX + c * scale;
                        int py0 = y + r * scale;
                        rect(fb, px0, py0, scale, scale, col);
                    }
                }
            }
        }
        curX += adv * scale;
        if (curX >= W) break;
    }
}

static void drawText(uint32_t* fb, int x, int y, int scale, const char* str, uint32_t col, int maxPxWidth = 99999) {
    if (!str) return;
    if (scale >= 2) {
        int sh = scale / 2;
        drawTextRaw(fb, x + sh, y + sh, scale, str, C(4, 8, 16), maxPxWidth);
    }
    drawTextRaw(fb, x, y, scale, str, col, maxPxWidth);
}

static void drawTextCentered(uint32_t* fb, int cx, int y, int scale, const char* str, uint32_t col, int maxPxWidth = 99999) {
    if (!str) return;
    int totalW = getTextWidth(str, scale);
    if (totalW > maxPxWidth) totalW = maxPxWidth;
    drawText(fb, cx - totalW / 2, y, scale, str, col, maxPxWidth);
}

static void drawTextRight(uint32_t* fb, int rightX, int y, int scale, const char* str, uint32_t col, int maxPxWidth = 99999) {
    if (!str) return;
    int totalW = getTextWidth(str, scale);
    if (totalW > maxPxWidth) totalW = maxPxWidth;
    drawText(fb, rightX - totalW, y, scale, str, col, maxPxWidth);
}

static std::string formatTimeMMSS(double sec) {
    if (sec < 0) sec = 0;
    int total = (int)sec;
    char buf[32];
    snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return std::string(buf);
}

static void formatCommaScoreBuf(int val, char* outBuf, size_t outSize) {
    char raw[32];
    int len = snprintf(raw, sizeof(raw), "%d", std::max(0, val));
    size_t pos = 0;
    for (int i = 0; i < len && pos + 2 < outSize; i++) {
        if (i > 0 && (len - i) % 3 == 0) outBuf[pos++] = ',';
        outBuf[pos++] = raw[i];
    }
    outBuf[pos] = '\0';
}

// ---------------------------------------------------------------- Build Version & 21 Custom Clone Hero Highway Skins
#ifndef BUILD_VERSION_STR
#define BUILD_VERSION_STR "v1.63"
#endif
#ifndef BUILD_FULL_STR
#define BUILD_FULL_STR    "BUILD v1.63"
#endif

// ============================================================================
// High-Resolution Pre-Baked Official-Style "CLONE HERO" 3D Metallic Emblem
// ============================================================================
// Inspired by the official Clone Hero logo:
//   - Scaled 520x200 1080p emblem positioned above QUICKPLAY on the left
//   - Bilinear SDF contour upsampling from TrueType glyphs (~88px & ~96px tall)
//   - 8-layer 3D block extrusion in deep navy/electric cyan
//   - Crisp dark obsidian outer bevel stroke + top chrome specular lip
//   - Vertical icy-white to sky-blue horizon metallic reflection on letter faces
//   - Flanking 3-bar slanted speed wings beside "HERO"
static const int CH_LOGO_W = 520;
static const int CH_LOGO_H = 200;
static uint32_t* g_chLogoPixels = nullptr;
static uint8_t*  g_chLogoAlpha  = nullptr;

static float sampleGlyphBilinear(const GlyphHD& g, float gx, float gy) {
    if (!g.data || gx < -0.5f || gy < -0.5f || gx >= (float)g.w - 0.5f || gy >= (float)g.h - 0.5f) return 0.0f;
    float x = std::clamp(gx, 0.0f, (float)(g.w - 1));
    float y = std::clamp(gy, 0.0f, (float)(g.h - 1));
    int x0 = (int)std::floor(x);
    int y0 = (int)std::floor(y);
    int x1 = std::min(x0 + 1, (int)g.w - 1);
    int y1 = std::min(y0 + 1, (int)g.h - 1);
    float fx = x - (float)x0;
    float fy = y - (float)y0;
    float v00 = (float)g.data[y0 * g.w + x0] * (1.0f / 255.0f);
    float v10 = (float)g.data[y0 * g.w + x1] * (1.0f / 255.0f);
    float v01 = (float)g.data[y1 * g.w + x0] * (1.0f / 255.0f);
    float v11 = (float)g.data[y1 * g.w + x1] * (1.0f / 255.0f);
    float top = v00 + (v10 - v00) * fx;
    float bot = v01 + (v11 - v01) * fx;
    return top + (bot - top) * fy;
}

static void stampScaledItalicWordMask(float* mask, float* normYBuf, int bufW, int bufH,
                                      const char* word, int centerX, int topY, float scale, float italicShear, int letterSpacingPx) {
    int totalOrigW = 0;
    int len = (int)strlen(word);
    for (int i = 0; i < len; i++) {
        uint8_t c = (uint8_t)word[i];
        totalOrigW += (c < 128 && g_fontHD_Large[c].data) ? g_fontHD_Large[c].w : 20;
    }
    int scaledTotalW = (int)((float)totalOrigW * scale) + std::max(0, len - 1) * letterSpacingPx;
    int startX = centerX - scaledTotalW / 2;
    int scaledH = (int)(39.0f * scale);

    int curX = startX;
    for (int i = 0; i < len; i++) {
        uint8_t c = (uint8_t)word[i];
        if (c >= 128 || !g_fontHD_Large[c].data) continue;
        const GlyphHD& g = g_fontHD_Large[c];
        int gwScaled = (int)((float)g.w * scale);

        for (int dy = 0; dy < scaledH; dy++) {
            int py = topY + dy;
            if (py < 0 || py >= bufH) continue;
            float gy = ((float)dy + 0.5f) / scale - 0.5f;
            // Only active glyph rows (gy in 5..34 of 39) map to 0..1 vertical gradient
            float vNorm = std::clamp((gy - 5.0f) / 27.0f, 0.0f, 1.0f);
            float shearShift = ((float)(scaledH / 2 - dy)) * italicShear;

            for (int dx = -24; dx < gwScaled + 24; dx++) {
                int px = curX + dx;
                if (px < 0 || px >= bufW) continue;
                float gx = ((float)dx - shearShift + 0.5f) / scale - 0.5f;
                float rawA = sampleGlyphBilinear(g, gx, gy);
                if (rawA > 0.05f) {
                    // SDF contour sharpening for razor-crisp 1080p vector edges at 3.6x magnification
                    float sdf = std::clamp((rawA - 0.36f) / 0.22f, 0.0f, 1.0f);
                    sdf = sdf * sdf * (3.0f - 2.0f * sdf);
                    size_t idx = (size_t)py * bufW + px;
                    if (sdf > mask[idx]) {
                        mask[idx] = sdf;
                        normYBuf[idx] = vNorm;
                    }
                }
            }
        }
        curX += gwScaled + letterSpacingPx;
    }
}

static void stampWingBarMask(float* mask, float* normYBuf, int bufW, int bufH,
                             int x0, int x1, int y0, int barH, float italicShear) {
    for (int dy = 0; dy < barH; dy++) {
        int py = y0 + dy;
        if (py < 0 || py >= bufH) continue;
        float vNorm = (float)dy / (float)std::max(1, barH - 1);
        float shift = ((float)(barH / 2 - dy)) * italicShear;
        float leftEdge  = (float)x0 + shift;
        float rightEdge = (float)x1 + shift;
        int minX = std::max(0, (int)std::floor(leftEdge - 2.0f));
        int maxX = std::min(bufW - 1, (int)std::ceil(rightEdge + 2.0f));
        for (int px = minX; px <= maxX; px++) {
            float covL = std::clamp((float)px - leftEdge + 1.0f, 0.0f, 1.0f);
            float covR = std::clamp(rightEdge - (float)px + 1.0f, 0.0f, 1.0f);
            float cov = std::min(covL, covR);
            if (cov > 0.01f) {
                size_t idx = (size_t)py * bufW + px;
                if (cov > mask[idx]) {
                    mask[idx] = cov;
                    normYBuf[idx] = vNorm;
                }
            }
        }
    }
}

static void initOfficialCloneHeroLogo() {
    if (g_chLogoPixels) return;
    size_t count = (size_t)CH_LOGO_W * CH_LOGO_H;
    g_chLogoPixels = (uint32_t*)calloc(count, sizeof(uint32_t));
    g_chLogoAlpha  = (uint8_t*)calloc(count, sizeof(uint8_t));
    float* faceMask = (float*)calloc(count, sizeof(float));
    float* normYBuf = (float*)calloc(count, sizeof(float));
    if (!g_chLogoPixels || !g_chLogoAlpha || !faceMask || !normYBuf) {
        if (faceMask) free(faceMask);
        if (normYBuf) free(normYBuf);
        return;
    }

    const int cx = CH_LOGO_W / 2;
    // Stamp "CLONE" (top row, scaled 2.22x ~86px tall, bold forward slant)
    stampScaledItalicWordMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, "CLONE", cx + 4, 6, 2.22f, 0.22f, 3);
    // Stamp "HERO" (bottom row, heroic 2.38x ~93px tall, bold forward slant)
    stampScaledItalicWordMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, "HERO",  cx + 2, 86, 2.38f, 0.22f, 4);

    // Stamp Iconic Flanking Speed-Wing Bars on Left & Right of "HERO"
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 32,  118, 108, 9, 0.22f);
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 46,  115, 124, 8, 0.22f);
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 62,  112, 138, 7, 0.22f);

    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 404, 490, 108, 9, 0.22f);
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 407, 476, 124, 8, 0.22f);
    stampWingBarMask(faceMask, normYBuf, CH_LOGO_W, CH_LOGO_H, 410, 460, 138, 7, 0.22f);

    // Pass 1: Soft outer drop shadow + 8-layer 3D metallic block extrusion + dark bevel outline
    for (int y = 0; y < CH_LOGO_H; y++) {
        for (int x = 0; x < CH_LOGO_W; x++) {
            size_t idx = (size_t)y * CH_LOGO_W + x;
            float fCov = faceMask[idx];

            // Check 3px dark obsidian outer stroke around the front face
            float strokeMax = 0.0f;
            for (int sy = -3; sy <= 3; sy++) {
                int ny = y + sy;
                if (ny < 0 || ny >= CH_LOGO_H) continue;
                for (int sx = -3; sx <= 3; sx++) {
                    if (sx * sx + sy * sy > 11) continue;
                    int nx = x + sx;
                    if (nx < 0 || nx >= CH_LOGO_W) continue;
                    float m = faceMask[(size_t)ny * CH_LOGO_W + nx];
                    if (m > strokeMax) strokeMax = m;
                }
            }

            // Check 10-layer 3D extrusion along (-dx, -dy) -> projects down-right (+dx, +dy)
            int hitDepth = 0;
            for (int d = 1; d <= 10; d++) {
                int ex = x - d;
                int ey = y - d - (d / 2);
                if (ex >= 0 && ey >= 0 && faceMask[(size_t)ey * CH_LOGO_W + ex] > 0.35f) {
                    hitDepth = d;
                    break;
                }
            }

            // Check ambient drop shadow at (-12, -18)
            float dropShadow = 0.0f;
            if (x >= 12 && y >= 18) {
                dropShadow = faceMask[(size_t)(y - 18) * CH_LOGO_W + (x - 12)];
            }

            uint32_t outCol = C(0, 0, 0);
            int outAlpha = 0;

            if (dropShadow > 0.05f) {
                outCol = C(2, 6, 14);
                outAlpha = (int)(dropShadow * 155.0f);
            }

            if (hitDepth > 0) {
                int shadeT = ((10 - hitDepth) * 255) / 10;
                uint32_t extCol = lerpCol(C(10, 32, 64), C(38, 128, 198), shadeT);
                outCol = extCol;
                outAlpha = 250;
            }

            if (strokeMax > 0.15f) {
                uint32_t stkCol = C(8, 18, 36);
                int stkA = (int)(std::clamp(strokeMax * 1.3f, 0.0f, 1.0f) * 255.0f);
                outCol = (outAlpha > 0) ? lerpCol(outCol, stkCol, stkA) : stkCol;
                outAlpha = std::max(outAlpha, stkA);
            }

            if (fCov > 0.02f) {
                float vn = normYBuf[idx];
                uint32_t faceCol;
                // Authentic Clone Hero metallic chrome horizon gradient
                if (vn < 0.48f) {
                    int t = (int)((vn / 0.48f) * 255.0f);
                    faceCol = lerpCol(C(255, 255, 255), C(186, 230, 253), t);
                } else if (vn < 0.55f) {
                    int t = (int)(((vn - 0.48f) / 0.07f) * 255.0f);
                    faceCol = lerpCol(C(186, 230, 253), C(42, 158, 232), t);
                } else {
                    int t = (int)(((vn - 0.55f) / 0.45f) * 255.0f);
                    faceCol = lerpCol(C(56, 189, 248), C(238, 250, 255), t);
                }

                // Bright top-left inner bevel highlight
                bool isTopBevel = (y >= 2 && faceMask[(size_t)(y - 2) * CH_LOGO_W + x] < 0.35f) ||
                                  (x >= 2 && faceMask[(size_t)y * CH_LOGO_W + (x - 2)] < 0.35f);
                if (isTopBevel) {
                    faceCol = lerpCol(faceCol, C(255, 255, 255), 210);
                }

                int fAlpha = (int)(fCov * 255.0f);
                outCol = (outAlpha > 0) ? lerpCol(outCol, faceCol, fAlpha) : faceCol;
                outAlpha = std::max(outAlpha, fAlpha);
            }

            g_chLogoPixels[idx] = outCol;
            g_chLogoAlpha[idx]  = (uint8_t)std::clamp(outAlpha, 0, 255);
        }
    }

    free(faceMask);
    free(normYBuf);
}

static void drawOfficialCloneHeroLogo(uint32_t* fb, int centerX, int topY) {
    if (!g_chLogoPixels) initOfficialCloneHeroLogo();
    if (!g_chLogoPixels || !g_chLogoAlpha) return;

    int startX = centerX - CH_LOGO_W / 2;
    for (int dy = 0; dy < CH_LOGO_H; dy++) {
        int py = topY + dy;
        if ((unsigned)py >= (unsigned)H) continue;
        uint32_t* dstRow = fb + (size_t)py * W;
        const uint32_t* srcCol = g_chLogoPixels + (size_t)dy * CH_LOGO_W;
        const uint8_t*  srcAlp = g_chLogoAlpha  + (size_t)dy * CH_LOGO_W;

        for (int dx = 0; dx < CH_LOGO_W; dx++) {
            uint8_t a = srcAlp[dx];
            if (a == 0) continue;
            int px = startX + dx;
            if ((unsigned)px >= (unsigned)W) continue;
            dstRow[px] = (a >= 250) ? srcCol[dx] : lerpCol(dstRow[px], srcCol[dx], a);
        }
    }
}

static const int HIT_Y = 935, HORIZON_Y = 395, TOP_W = 330, BOT_W = 840;
static const int HUD_X = 1180, HUD_Y = 392, HUD_W = 308, HUD_H = 86;
static const int ODO_W = 282, ODO_H = 48, ODO_X = HUD_X + 18, ODO_Y = HUD_Y + HUD_H - 2;

// ============================================================================
// ============================================================================
// ALL-IN-ONE CUSTOM UI & STAGE COLOR THEME STUDIO (8 Slots + 2D HSV Spectrum)
// ============================================================================
// Slots:
//   0: Background Deep     (Top & deep background gradient)
//   1: Panel / Glass BG    (Card, modal, and HUD glass fill)
//   2: Primary Neon Trim   (Active borders, neon buttons, primary accents)
//   3: Secondary Trim      (Badges, timeline conduits, secondary highlights)
//   4: Primary Font        (Main headers, song titles, card titles)
//   5: Subtitle Font       (Secondary labels, specs, unselected text)
//   6: Highway Fret Tint   (Asphalt and 3D highway surface tint)
//   7: Note Glow / Stars   (Receptor glow, star power aura, combo rings)
static const int NUM_COLOR_SLOTS = 8;
static const char* g_themeSlotNames[NUM_COLOR_SLOTS] = {
    "Background Deep",
    "Panel / Glass BG",
    "Primary Neon Trim",
    "Secondary Trim",
    "Primary Font",
    "Subtitle Font",
    "Highway Fret Tint",
    "Note Glow / Stars"
};

static int g_activeColorSlot = 0;
static int g_themePresetIdx  = 0;
static const int NUM_THEME_PRESETS = 8;
static const char* g_themePresetNames[NUM_THEME_PRESETS] = {
    "Clone Hero Cyber Slate",
    "Guitar Hero III Inferno",
    "Rock Band Electric Neon",
    "YARG Cyber Violet",
    "Midnight Emerald & Mint",
    "Sunset Gold & Crimson",
    "Tokyo Cyberpunk 2077",
    "Arctic Frost & Deep Ice"
};

// Per-slot HSV values: Hue (0..359), Saturation (0..100), Value/Brightness (0..100)
static int g_themeSlotH[NUM_COLOR_SLOTS] = { 212, 216, 199, 45,  0, 214, 215, 199 };
static int g_themeSlotS[NUM_COLOR_SLOTS] = { 84,  88,  78,  92,  0,  18,  45,  85  };
static int g_themeSlotV[NUM_COLOR_SLOTS] = { 22,  11,  97,  96, 100, 80,  20,  98  };

static uint32_t g_themeBgPrimary     = 0xFF081C34u;
static uint32_t g_themeBgSecondary   = 0xFF030C18u;
static uint32_t g_themeTrimPrimary   = 0xFF38BDF8u;
static uint32_t g_themeTrimSecondary = 0xFFFACC15u;
static uint32_t g_themeFontPrimary   = 0xFFFFFFFFu;
static uint32_t g_themeFontSecondary = 0xFFCBD5E1u;
static uint32_t g_themeHighwayTint   = 0xFF1E293Bu;
static uint32_t g_themeReceptorGlow  = 0xFF38BDF8u;

static bool g_flubSoundEnabled   = true;
static int  g_songBrowserStyle   = 1; // 1 = Netflix/Stremio App-Tile Grid, 0 = Original Classic Wheel List
// Avec une guitare USB branchee, la liste (roue classique) est imposee : elle se parcourt au strum
static inline int effectiveSongBrowserStyle() { return g_ghConnected.load() ? 0 : g_songBrowserStyle; }

static uint32_t hsvToRgbCol(int hDeg, int sPct, int vPct) {
    float h = (float)(((hDeg % 360) + 360) % 360);
    float s = std::clamp((float)sPct / 100.0f, 0.0f, 1.0f);
    float v = std::clamp((float)vPct / 100.0f, 0.0f, 1.0f);
    float c = v * s;
    float x = c * (1.0f - (float)std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;
    if (h < 60.0f)       { r1 = c; g1 = x; b1 = 0; }
    else if (h < 120.0f) { r1 = x; g1 = c; b1 = 0; }
    else if (h < 180.0f) { r1 = 0; g1 = c; b1 = x; }
    else if (h < 240.0f) { r1 = 0; g1 = x; b1 = c; }
    else if (h < 300.0f) { r1 = x; g1 = 0; b1 = c; }
    else                 { r1 = c; g1 = 0; b1 = x; }
    return C((int)((r1 + m) * 255.0f), (int)((g1 + m) * 255.0f), (int)((b1 + m) * 255.0f));
}

static void recomputeThemeColorsFromHsv() {
    g_themeBgPrimary     = hsvToRgbCol(g_themeSlotH[0], g_themeSlotS[0], g_themeSlotV[0]);
    g_themeBgSecondary   = hsvToRgbCol(g_themeSlotH[1], g_themeSlotS[1], g_themeSlotV[1]);
    g_themeTrimPrimary   = hsvToRgbCol(g_themeSlotH[2], g_themeSlotS[2], g_themeSlotV[2]);
    g_themeTrimSecondary = hsvToRgbCol(g_themeSlotH[3], g_themeSlotS[3], g_themeSlotV[3]);
    g_themeFontPrimary   = hsvToRgbCol(g_themeSlotH[4], g_themeSlotS[4], g_themeSlotV[4]);
    g_themeFontSecondary = hsvToRgbCol(g_themeSlotH[5], g_themeSlotS[5], g_themeSlotV[5]);
    g_themeHighwayTint   = hsvToRgbCol(g_themeSlotH[6], g_themeSlotS[6], g_themeSlotV[6]);
    g_themeReceptorGlow  = hsvToRgbCol(g_themeSlotH[7], g_themeSlotS[7], g_themeSlotV[7]);
}

static void applyThemePreset(int presetIdx) {
    g_themePresetIdx = ((presetIdx % NUM_THEME_PRESETS) + NUM_THEME_PRESETS) % NUM_THEME_PRESETS;
    // Format: H[8], S[8], V[8]
    if (g_themePresetIdx == 0) { // Clone Hero Cyber Slate
        int h[8] = {212, 216, 199, 45,   0, 214, 215, 199};
        int s[8] = {84,  88,  78,  92,   0,  18,  45,  85};
        int v[8] = {22,  11,  97,  96, 100,  80,  20,  98};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 1) { // Guitar Hero III Inferno Fire
        int h[8] = {10,   6,  28,  46,   0,  25,  15,  38};
        int s[8] = {86,  92,  95,  96,   0,  20,  70,  96};
        int v[8] = {24,  11,  96,  98, 100,  82,  18, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 2) { // Rock Band Electric Neon
        int h[8] = {248, 255, 322, 190,   0, 270, 260, 318};
        int s[8] = {78,  86,  86,  92,   0,  16,  60,  92};
        int v[8] = {24,  12,  96,  96, 100,  80,  18, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 3) { // YARG Cyber Violet
        int h[8] = {276, 282, 292, 174,   0, 280, 280, 174};
        int s[8] = {80,  88,  82,  88,   0,  18,  55,  92};
        int v[8] = {23,  10,  96,  94, 100,  82,  18, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 4) { // Midnight Emerald & Mint
        int h[8] = {162, 168, 152,  44,   0, 160, 165, 152};
        int s[8] = {84,  90,  80,  92,   0,  18,  60,  90};
        int v[8] = {20,  10,  92,  96, 100,  82,  16, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 5) { // Sunset Gold & Crimson
        int h[8] = { 22,  12,  42, 348,   0,  30,  20,  45};
        int s[8] = { 88,  92,  94,  92,   0,  20,  65,  95};
        int v[8] = { 24,  12,  98,  96, 100,  82,  18, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 6) { // Tokyo Cyberpunk 2077
        int h[8] = {185, 230, 328, 185,   0, 195, 220, 330};
        int s[8] = { 92,  94,  95,  92,   0,  18,  65,  96};
        int v[8] = { 20,  10,  98,  98, 100,  84,  16, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    } else if (g_themePresetIdx == 7) { // Arctic Frost & Deep Ice
        int h[8] = {205, 215, 190, 175,   0, 205, 210, 188};
        int s[8] = { 76,  84,  70,  85,   0,  15,  50,  90};
        int v[8] = { 26,  12,  98,  96, 100,  86,  20, 100};
        for (int i = 0; i < 8; i++) { g_themeSlotH[i] = h[i]; g_themeSlotS[i] = s[i]; g_themeSlotV[i] = v[i]; }
    }
    recomputeThemeColorsFromHsv();
}

// Interactive 2D HSV Color Square (Saturation X vs Value/Brightness Y) + Rainbow Sliders Card
static void drawHsvColorSquareCard(uint32_t* fb, int cardX, int cardY, int cardW, int cardH) {
    borderRect(fb, cardX, cardY, cardW, cardH, 2, lerpCol(g_themeBgSecondary, C(10, 16, 28), 128), g_themeTrimPrimary);
    drawTextHDCentered(fb, cardX + cardW / 2, cardY + 8, "ALL-IN-ONE THEME & COLOR STUDIO", g_themeTrimPrimary, false, cardW - 24);

    // 8 Color Swatch Pills across top of card (2 rows of 4)
    const char* shortSlotLabels[NUM_COLOR_SLOTS] = {
        "BG DEEP", "GLASS", "TRIM 1", "TRIM 2",
        "FONT 1",  "FONT 2", "HIGHWAY", "GLOW"
    };
    uint32_t slotCols[NUM_COLOR_SLOTS] = {
        g_themeBgPrimary, g_themeBgSecondary, g_themeTrimPrimary, g_themeTrimSecondary,
        g_themeFontPrimary, g_themeFontSecondary, g_themeHighwayTint, g_themeReceptorGlow
    };

    int colW = (cardW - 32 - 18) / 4;
    for (int s = 0; s < NUM_COLOR_SLOTS; s++) {
        int r = s / 4;
        int c = s % 4;
        int sx = cardX + 16 + c * (colW + 6);
        int sy = cardY + 34 + r * 30;
        bool isAct = (s == g_activeColorSlot);
        borderRect(fb, sx, sy, colW, 25, isAct ? 3 : 1, slotCols[s], isAct ? C(255, 255, 255) : C(75, 85, 99));
        uint32_t txtC = (((slotCols[s] >> 16) & 0xFF) > 160 && ((slotCols[s] >> 8) & 0xFF) > 160) ? C(12, 16, 24) : C(255, 255, 255);
        drawTextCentered(fb, sx + colW / 2, sy + 5, 1, shortSlotLabels[s], txtC);
    }

    int curH = g_themeSlotH[g_activeColorSlot];
    int curS = g_themeSlotS[g_activeColorSlot];
    int curV = g_themeSlotV[g_activeColorSlot];

    // 2D Color Square (cardX + 16, cardY + 102, width 144, height 144)
    // Cached in static RAM so hsvToRgbCol only runs when curH changes (locked 60 FPS!)
    const int sqX = cardX + 16;
    const int sqY = cardY + 102;
    const int sqW = 144;
    const int sqH = 144;

    static uint32_t s_cachedHsvSquare[sqW * sqH];
    static int s_cachedHsvHue = -1;
    if (s_cachedHsvHue != curH) {
        s_cachedHsvHue = curH;
        for (int py = 0; py < sqH; py++) {
            int vVal = 100 - (py * 100) / (sqH - 1);
            uint32_t* sqRow = s_cachedHsvSquare + py * sqW;
            for (int px = 0; px < sqW; px++) {
                int sVal = (px * 100) / (sqW - 1);
                sqRow[px] = hsvToRgbCol(curH, sVal, vVal);
            }
        }
    }

    borderRect(fb, sqX - 2, sqY - 2, sqW + 4, sqH + 4, 2, C(6, 8, 14), C(148, 163, 184));
    for (int py = 0; py < sqH; py++) {
        int yPos = sqY + py;
        if ((unsigned)yPos >= (unsigned)H) continue;
        memcpy(fb + (size_t)yPos * W + sqX, s_cachedHsvSquare + py * sqW, sqW * sizeof(uint32_t));
    }

    // Crosshair reticle at active (curS, curV) inside 2D Color Square
    int retX = sqX + (curS * (sqW - 1)) / 100;
    int retY = sqY + ((100 - curV) * (sqH - 1)) / 100;
    fillEllipseAA(fb, (float)retX, (float)retY, 7.5f, 7.5f, C(0, 0, 0));
    fillEllipseAA(fb, (float)retX, (float)retY, 5.5f, 5.5f, C(255, 255, 255));
    fillEllipseAA(fb, (float)retX, (float)retY, 3.0f, 3.0f, slotCols[g_activeColorSlot]);

    // Rainbow Hue Slider & Precision Saturation/Brightness Sliders
    int barX = cardX + 178;
    int barW = cardW - 194;
    const char* barTitles[3] = { "HUE (COLOR)", "SATURATION", "BRIGHTNESS" };
    int barVals[3] = { curH, curS, curV };
    int barMax[3]  = { 359, 100, 100 };

    for (int b = 0; b < 3; b++) {
        int by = cardY + 100 + b * 50;
        char lbl[48];
        snprintf(lbl, sizeof(lbl), "%s: %d%s", barTitles[b], barVals[b], (b == 0) ? " deg" : "%");
        drawText(fb, barX, by, 1, lbl, C(226, 232, 240));

        int trackY = by + 18;
        borderRect(fb, barX - 2, trackY - 2, barW + 4, 16, 1, C(10, 14, 22), C(100, 116, 139));
        for (int dx = 0; dx < barW; dx++) {
            int pct = (dx * barMax[b]) / std::max(1, barW - 1);
            uint32_t c = (b == 0) ? hsvToRgbCol(pct, 95, 95)
                       : (b == 1) ? hsvToRgbCol(curH, pct, std::max(30, curV))
                                  : hsvToRgbCol(curH, curS, pct);
            vline(fb, barX + dx, trackY, trackY + 12, 1, c);
        }
        int thumbX = barX + (barVals[b] * (barW - 1)) / std::max(1, barMax[b]);
        borderRect(fb, thumbX - 4, trackY - 3, 8, 18, 2, slotCols[g_activeColorSlot], C(255, 255, 255));
    }

    // Active Slot Name & Concise Hex + HSV Readout at bottom of card (Zero truncation!)
    uint32_t actCol = slotCols[g_activeColorSlot];
    char hexBuf[96];
    snprintf(hexBuf, sizeof(hexBuf), "%s: #%02X%02X%02X (H:%d S:%d%% V:%d%%)",
             g_themeSlotNames[g_activeColorSlot],
             (actCol >> 16) & 0xFF, (actCol >> 8) & 0xFF, actCol & 0xFF,
             curH, curS, curV);
    drawTextHDCentered(fb, cardX + cardW / 2, cardY + cardH - 32, hexBuf, g_themeTrimSecondary, false, cardW - 20);
}

// ============================================================================
// REDESIGNED CLONE HERO SCORE, STAR POWER & COMBO ODOMETER BOX HUD
// ============================================================================
// Matches Clone Hero's signature right-side HUD:
//   - Brushed gunmetal score chassis with top song progress bar & bottom SP bar
//   - Overlapping 5-pointed Gold Star rating badge with smooth vertical fill
//   - Attached lower compartment with Multiplier (1x..8x), 10-note streak progress
//     arc/dots, Full Combo (FC) gold crown ring, and 4-cell digital combo odometer
static void drawCloneHeroScoreBoxHUD(uint32_t* fb, const Game& g, const Chart& chart, double now) {
    (void)chart;
    // High-framerate kinetic animation state for odometer roll, combo hit-pulse, and smooth rail gauges
    static int   s_lastCombo   = 0;
    static float s_comboPulse  = 0.0f;
    static float s_smoothCombo = 0.0f;
    static float s_smoothSp    = 0.0f;
    static float s_smoothRock  = 70.0f;

    if (g.combo != s_lastCombo) {
        if (g.combo > s_lastCombo) s_comboPulse = 1.0f;
        s_lastCombo = g.combo;
    }
    s_comboPulse *= 0.86f;
    if (s_comboPulse < 0.01f) s_comboPulse = 0.0f;

    if (g.combo == 0) {
        s_smoothCombo = 0.0f;
    } else {
        s_smoothCombo += ((float)g.combo - s_smoothCombo) * 0.38f;
        if (std::fabs((float)g.combo - s_smoothCombo) < 0.05f) s_smoothCombo = (float)g.combo;
    }
    s_smoothSp   += ((float)g.starPower - s_smoothSp) * 0.25f;
    s_smoothRock += ((float)g.rockMeter - s_smoothRock) * 0.18f;

    int baseMult = g.baseMultiplier();
    int mult = g.activeMultiplier();
    float beatPulse = 0.5f + 0.5f * fastSin((float)(now * 10.0));

    // Helper: compute exact left & right outer edge of the perspective highway at scanline Y
    auto getHighwayEdgesAtY = [&](int y, int& outLeftRailX, int& outRightRailX, int& outRailW) {
        double p = (double)(y - HORIZON_Y) / (double)(HIT_Y - HORIZON_Y);
        int curW = TOP_W + (int)((BOT_W - TOP_W) * p);
        int curX0 = (W - curW) / 2;
        outRailW = std::max(8, (int)(7 + 18 * p));
        outLeftRailX  = curX0 - outRailW;
        outRightRailX = curX0 + curW;
    };

    // =========================================================================
    // 1. LEFT HIGHWAY RAIL: ULTRA-MODERN 3D EMERALD PLASMA ROCK METER TUBE
    //    Runs along the lower-left highway rail (y = 592 .. 884) with diamond-cut
    //    titanium end-caps, 12 illuminated chambers, laser scale ticks & dual-core plasma!
    // =========================================================================
    const int railTopY = 592;
    const int railBotY = 884;
    const int railSpan = railBotY - railTopY;
    double rockNorm = std::clamp((double)s_smoothRock / 100.0, 0.0, 1.0);
    int rockFillTopY = railBotY - (int)(railSpan * rockNorm);

    uint32_t rockBaseCol = (s_smoothRock < 30.0f) ? C(239, 68, 68)
                         : (s_smoothRock < 55.0f) ? C(250, 204, 21)
                                                  : C(16, 185, 129);
    uint32_t rockBrightCol = (s_smoothRock < 30.0f) ? C(254, 202, 202)
                           : (s_smoothRock < 55.0f) ? C(254, 249, 195)
                                                    : C(167, 243, 208);
    uint32_t rockDeepCol = (s_smoothRock < 30.0f) ? C(88, 12, 16)
                         : (s_smoothRock < 55.0f) ? C(92, 58, 6)
                                                  : C(6, 48, 32);

    for (int y = railTopY - 9; y <= railBotY + 9; y++) {
        int lx = 0, rx = 0, rw = 12;
        getHighwayEdgesAtY(y, lx, rx, rw);
        int tubeW = std::max(20, rw + 14);
        int x0 = lx - 13;

        uint32_t* row = fb + (size_t)y * W;

        // Top & Bottom Diamond-Cut Titanium End-Cap Housings with Neon Collar Ring
        if (y < railTopY || y > railBotY) {
            bool isCapRim = (y == railTopY - 9 || y == railTopY - 1 || y == railBotY + 1 || y == railBotY + 9);
            bool isNeonCollar = (y == railTopY - 4 || y == railBotY + 4);
            float invCapW = 1.0f / (float)std::max(1, tubeW + 5);
            for (int dx = -3; dx < tubeW + 3; dx++) {
                int px = x0 + dx;
                if ((unsigned)px >= (unsigned)W) continue;
                float u = (float)(dx + 3) * invCapW;
                float cyl = 4.0f * u * (1.0f - u);
                uint32_t capCol = isNeonCollar
                    ? lerpCol(rockDeepCol, rockBrightCol, (int)(cyl * 255.0f))
                    : (isCapRim
                        ? lerpCol(C(30, 38, 52), C(248, 250, 255), (int)(cyl * 255.0f))
                        : lerpCol(C(14, 18, 28), C(182, 196, 218), (int)(cyl * cyl * 255.0f)));
                row[px] = capCol;
            }
            continue;
        }

        int relY = railBotY - y;
        bool isLit = (y >= rockFillTopY);
        int chamberMod = relY % 24;
        bool isChamberRing = (chamberMod == 0 || chamberMod == 1);
        bool isSubRib      = ((relY % 6) == 0);
        bool isZone30Clasp = std::abs(relY - (railSpan * 30) / 100) <= 2;
        bool isZone55Clasp = std::abs(relY - (railSpan * 55) / 100) <= 2;

        // Outer left laser-etched telemetry scale tick marks & metallic housing shadow
        if (x0 - 7 >= 0) {
            blendPx(fb, x0 - 1, y, C(4, 8, 16), 225);
            if (isChamberRing || isZone30Clasp || isZone55Clasp) {
                uint32_t tickCol = isZone30Clasp ? C(248, 113, 113)
                                 : isZone55Clasp ? C(250, 204, 21)
                                 : (isLit ? rockBrightCol : C(148, 163, 184));
                int tickLen = (isZone30Clasp || isZone55Clasp) ? 7 : 5;
                for (int tx = x0 - tickLen; tx < x0 - 1; tx++) {
                    if ((unsigned)tx < (unsigned)W) row[tx] = tickCol;
                }
            }
        }

        // Multi-pixel outer emerald bioluminescent aura when lit
        if (isLit) {
            blendPx(fb, x0 - 2, y, rockBaseCol, (int)(120.0f + 65.0f * beatPulse));
            blendPx(fb, x0 - 3, y, rockBaseCol, 65);
            blendPx(fb, x0 - 4, y, rockBaseCol, 28);
        }

        float plasmaWave = 0.5f + 0.5f * fastSin((float)y * 0.11f - (float)now * 18.0f);
        uint32_t corePulse = lerpCol(rockBaseCol, rockBrightCol, (int)(plasmaWave * 195.0f));
        float invTubeW = 1.0f / (float)std::max(1, tubeW - 1);

        for (int dx = 0; dx < tubeW; dx++) {
            int px = x0 + dx;
            if ((unsigned)px >= (unsigned)W) continue;
            float u = (float)dx * invTubeW;
            float cyl = 4.0f * u * (1.0f - u);

            // Outer 2px armored titanium-chrome bezel walls on left & right of tube
            if (dx == 0 || dx == tubeW - 1) {
                row[px] = C(14, 20, 32);
            } else if (dx == 1 || dx == tubeW - 2) {
                row[px] = isLit ? lerpCol(C(176, 192, 214), rockBrightCol, 145) : C(148, 163, 184);
            } else if (dx == 2 || dx == tubeW - 3) {
                row[px] = C(10, 14, 22);
            } else if (isZone30Clasp) {
                row[px] = lerpCol(C(120, 24, 28), C(254, 202, 202), (int)(cyl * 245.0f));
            } else if (isZone55Clasp) {
                row[px] = lerpCol(C(120, 82, 12), C(254, 240, 138), (int)(cyl * 245.0f));
            } else if (isChamberRing) {
                row[px] = lerpCol(C(12, 16, 24), C(148, 163, 184), (int)(cyl * 230.0f));
            } else if (isLit) {
                uint32_t c = lerpCol(rockDeepCol, corePulse, (int)(cyl * 255.0f));
                float centerDist = std::fabs(u - 0.50f);
                if (centerDist < 0.25f) {
                    float coreT = 1.0f - centerDist * 4.0f;
                    c = lerpCol(c, rockBrightCol, (int)(coreT * 230.0f));
                    if (centerDist < 0.11f) {
                        c = lerpCol(c, C(255, 255, 255), (int)((1.0f - centerDist * 9.09f) * 235.0f));
                    }
                }
                if (u >= 0.18f && u <= 0.34f) {
                    float specT = 1.0f - std::fabs(u - 0.26f) * 12.5f;
                    c = lerpCol(c, C(255, 255, 255), (int)(specT * 205.0f));
                }
                if (isSubRib) {
                    c = lerpCol(c, rockDeepCol, 48);
                }
                row[px] = c;
            } else {
                uint32_t darkTube = lerpCol(C(6, 10, 16), isSubRib ? C(16, 22, 32) : C(30, 42, 58), (int)(cyl * 225.0f));
                if (u >= 0.20f && u <= 0.32f) {
                    darkTube = lerpCol(darkTube, C(125, 145, 172), 110);
                }
                row[px] = lerpCol(row[px], darkTube, 240);
            }
        }
    }
    // Bright glowing 3D beacon meniscus lens at the top of the Left-Rail Rock Meter
    {
        int lx = 0, rx = 0, rw = 12;
        getHighwayEdgesAtY(rockFillTopY, lx, rx, rw);
        int tubeW = std::max(20, rw + 14);
        float tipCx = (float)(lx - 13) + tubeW * 0.5f;
        float tipCy = (float)rockFillTopY;
        fillEllipseAA(fb, tipCx, tipCy, 22.0f, 14.0f, rockBaseCol, 165);
        fillEllipseAA(fb, tipCx, tipCy, 13.0f, 8.0f, rockBrightCol, 245);
        fillEllipseAA(fb, tipCx, tipCy, 6.5f,  4.2f, C(255, 255, 255), 255);
    }

    // =========================================================================
    // 2. RIGHT HIGHWAY RAIL: ULTRA-MODERN 3D SAPPHIRE STAR POWER CAPACITOR TUBE
    //    Sculpted 6-bulb sapphire/cyan crystal tube with diamond-cut end-caps,
    //    golden 50% Overdrive clasp, electric plasma waves & outer aura!
    // =========================================================================
    double spPct = std::clamp((double)s_smoothSp / 100.0, 0.0, 1.0);
    if (g.spActive) spPct = std::clamp(g.starPower / 100.0, 0.0, 1.0);
    int spFillTopY = railBotY - (int)(railSpan * spPct);
    bool spReadyOrActive = (g.spActive || g.starPower >= 50.0);

    for (int y = railTopY - 9; y <= railBotY + 9; y++) {
        int lx = 0, rx = 0, rw = 12;
        getHighwayEdgesAtY(y, lx, rx, rw);
        int tubeW = std::max(20, rw + 14);
        int x0 = rx - 1;

        uint32_t* row = fb + (size_t)y * W;

        // Top & Bottom Diamond-Cut Titanium End-Cap Housings
        if (y < railTopY || y > railBotY) {
            bool isCapRim = (y == railTopY - 9 || y == railTopY - 1 || y == railBotY + 1 || y == railBotY + 9);
            bool isNeonCollar = (y == railTopY - 4 || y == railBotY + 4);
            float invCapW = 1.0f / (float)std::max(1, tubeW + 5);
            uint32_t rimTint = spReadyOrActive ? C(186, 238, 255) : C(238, 244, 252);
            for (int dx = -3; dx < tubeW + 3; dx++) {
                int px = x0 + dx;
                if ((unsigned)px >= (unsigned)W) continue;
                float u = (float)(dx + 3) * invCapW;
                float cyl = 4.0f * u * (1.0f - u);
                uint32_t capCol = isNeonCollar
                    ? lerpCol(C(6, 48, 92), C(125, 211, 252), (int)(cyl * 255.0f))
                    : (isCapRim
                        ? lerpCol(C(24, 34, 52), rimTint, (int)(cyl * 255.0f))
                        : lerpCol(C(14, 22, 36), C(172, 192, 218), (int)(cyl * cyl * 255.0f)));
                row[px] = capCol;
            }
            continue;
        }

        bool isLit = (y >= spFillTopY);
        int relY = railBotY - y;
        bool isHalfMarker = std::abs(relY - railSpan / 2) <= 2;
        int bulbMod = relY % 48;
        bool isBulbRing = (bulbMod < 3);
        bool isCoilLine = ((relY % 8) == 0);

        // Outer right graduated scale ticks & golden 50% threshold clasp
        if (x0 + tubeW + 7 < W) {
            if (isHalfMarker || isBulbRing) {
                uint32_t tickCol = isHalfMarker ? C(253, 224, 71)
                                 : (isLit ? C(125, 211, 252) : C(148, 163, 184));
                int tickLen = isHalfMarker ? 8 : 5;
                for (int tx = x0 + tubeW + 1; tx < x0 + tubeW + 1 + tickLen; tx++) {
                    if ((unsigned)tx < (unsigned)W) row[tx] = tickCol;
                }
            }
        }

        float energyWave = 0.5f + 0.5f * fastSin((float)y * 0.11f - (float)now * 26.0f);
        float bulbCurve  = fastSin(((float)bulbMod * 0.0208333f) * 3.14159265f);
        uint32_t midCyan = spReadyOrActive
            ? lerpCol(C(14, 165, 233), C(165, 243, 252), (int)(energyWave * 255.0f))
            : C(14, 165, 233);
        float invTubeW = 1.0f / (float)std::max(1, tubeW - 1);

        for (int dx = 0; dx < tubeW; dx++) {
            int px = x0 + dx;
            if ((unsigned)px >= (unsigned)W) continue;
            float u = (float)dx * invTubeW;
            float cyl = 4.0f * u * (1.0f - u);

            if (dx == 0 || dx == tubeW - 1) {
                row[px] = C(14, 22, 36);
            } else if (dx == 1 || dx == tubeW - 2) {
                row[px] = spReadyOrActive ? C(186, 230, 253) : C(148, 163, 184);
            } else if (dx == 2 || dx == tubeW - 3) {
                row[px] = C(8, 14, 24);
            } else if (isHalfMarker) {
                row[px] = lerpCol(C(146, 64, 14), C(254, 240, 138), (int)(cyl * 255.0f));
            } else if (isBulbRing) {
                row[px] = lerpCol(C(12, 20, 34), C(162, 182, 210), (int)(cyl * 240.0f));
            } else if (isLit) {
                uint32_t deepBlue = C(6, 42, 84);
                uint32_t c = lerpCol(deepBlue, midCyan, (int)(cyl * (0.75f + 0.25f * bulbCurve) * 255.0f));
                float centerDist = std::fabs(u - 0.50f);
                if (centerDist < 0.26f) {
                    float coreT = (1.0f - centerDist * 3.846f) * (0.65f + 0.35f * bulbCurve);
                    c = lerpCol(c, C(224, 248, 255), (int)(coreT * (spReadyOrActive ? 250.0f : 210.0f)));
                    if (centerDist < 0.11f) {
                        c = lerpCol(c, C(255, 255, 255), (int)((1.0f - centerDist * 9.09f) * 245.0f));
                    }
                }
                if (u >= 0.64f && u <= 0.78f) {
                    float specT = 1.0f - std::fabs(u - 0.71f) * 14.2857f;
                    c = lerpCol(c, C(255, 255, 255), (int)(specT * 205.0f));
                }
                if (isCoilLine) {
                    c = lerpCol(c, C(2, 64, 118), 45);
                }
                row[px] = c;
            } else {
                uint32_t darkChamber = lerpCol(C(5, 10, 20), isCoilLine ? C(14, 24, 42) : C(28, 48, 74), (int)(cyl * 225.0f));
                if (u >= 0.64f && u <= 0.76f) {
                    darkChamber = lerpCol(darkChamber, C(110, 140, 178), 110);
                }
                row[px] = lerpCol(row[px], darkChamber, 240);
            }
        }
        // Multi-pixel outer cyan plasma aura when Star Power is charged (>= 50%) or active
        if (isLit && spReadyOrActive) {
            blendPx(fb, x0 + tubeW + 1, y, C(56, 189, 248), (int)(160.0f + 75.0f * beatPulse));
            blendPx(fb, x0 + tubeW + 2, y, C(56, 189, 248), (int)(95.0f + 55.0f * beatPulse));
            blendPx(fb, x0 + tubeW + 3, y, C(14, 165, 233), 55);
        }
    }
    if (spPct > 0.02) {
        int lx = 0, rx = 0, rw = 12;
        getHighwayEdgesAtY(spFillTopY, lx, rx, rw);
        int tubeW = std::max(20, rw + 14);
        float tipCx = (float)(rx - 1) + tubeW * 0.5f;
        float tipCy = (float)spFillTopY;
        fillEllipseAA(fb, tipCx, tipCy, 22.0f, 13.5f, C(56, 189, 248), 185);
        fillEllipseAA(fb, tipCx, tipCy, 12.0f, 7.5f,  C(224, 248, 255), 250);
        fillEllipseAA(fb, tipCx, tipCy, 6.0f,  4.0f,  C(255, 255, 255), 255);
    }

    // =========================================================================
    // 3. RIGHT HIGHWAY RAIL: 10-PIP 3D JEWEL STREAK STRIP & MULTIPLIER ORB ("x4")
    //    Positioned with clean breathing room away from the right highway rail!
    // =========================================================================
    uint32_t multOrbCol = g.spActive ? C(56, 189, 248) :
                          (baseMult >= 4) ? C(168, 85, 247) :
                          (baseMult == 3) ? C(59, 130, 246) :
                          (baseMult == 2) ? C(234, 179, 8)  : C(148, 163, 184);
    uint32_t multGlowCol = g.spActive ? C(224, 248, 255) :
                           (baseMult >= 4) ? C(233, 213, 255) :
                           (baseMult == 3) ? C(191, 219, 254) :
                           (baseMult == 2) ? C(254, 240, 138) : C(241, 245, 249);

    // 10-Pip 3D Beveled Jewel Streak Strip climbing along the right highway rail (y = 468 .. 576)
    int streakPips = g.multiplierPips();
    for (int p = 0; p < 10; p++) {
        int pipTopY = 568 - p * 10;
        int pipBotY = pipTopY + 7;
        bool isLit = (p < streakPips);
        for (int py = pipTopY; py <= pipBotY; py++) {
            int lx = 0, rx = 0, rw = 10;
            getHighwayEdgesAtY(py, lx, rx, rw);
            int px0 = rx + rw + 6;
            int pw = 14;
            for (int dx = 0; dx < pw; dx++) {
                int px = px0 + dx;
                if ((unsigned)px >= (unsigned)W) continue;
                if (dx == 0 || dx == pw - 1 || py == pipTopY || py == pipBotY) {
                    fb[(size_t)py * W + px] = isLit ? C(245, 235, 255) : C(82, 98, 120);
                } else if (isLit) {
                    uint32_t pipBase = g.spActive ? C(14, 165, 233) : multOrbCol;
                    uint32_t pipHi   = g.spActive ? C(224, 248, 255) : multGlowCol;
                    fb[(size_t)py * W + px] = (py == pipTopY + 1 || dx == 2) ? pipHi : pipBase;
                } else {
                    fb[(size_t)py * W + px] = C(14, 20, 32);
                }
            }
        }
    }

    // Circular 3D Multiplier Orb positioned with generous clearance from the highway & streak pips
    int orbAnchorL = 0, orbAnchorR = 0, orbAnchorW = 12;
    getHighwayEdgesAtY(548, orbAnchorL, orbAnchorR, orbAnchorW);
    float orbCx = (float)(orbAnchorR + orbAnchorW + 76);
    float orbCy = 548.0f;
    float orbR  = 38.0f + s_comboPulse * 3.2f;

    // Sleek horizontal titanium mounting strut connecting streak ladder to Multiplier Orb
    hline(fb, orbAnchorR + orbAnchorW + 20, (int)(orbCx - orbR), (int)orbCy - 2, 4, C(24, 32, 48));
    hline(fb, orbAnchorR + orbAnchorW + 20, (int)(orbCx - orbR), (int)orbCy - 1, 2, multOrbCol);

    // Outer ambient glow + diamond-cut titanium ring + glossy obsidian sphere interior
    fillEllipseAA(fb, orbCx, orbCy, orbR + 11.0f, orbR + 11.0f, multOrbCol, (int)(105.0f + s_comboPulse * 95.0f));
    fillEllipseAA(fb, orbCx, orbCy + 3.0f, orbR + 3.5f, orbR + 3.5f, C(4, 6, 12), 235);
    fillEllipseAA(fb, orbCx, orbCy, orbR, orbR, C(242, 248, 255), 255);
    fillEllipseAA(fb, orbCx, orbCy, orbR - 2.4f, orbR - 2.4f, C(46, 56, 74), 255);
    fillEllipseAA(fb, orbCx, orbCy, orbR - 4.5f, orbR - 4.5f, multOrbCol, 255);
    fillEllipseAA(fb, orbCx, orbCy, orbR - 8.2f, orbR - 8.2f, C(6, 10, 22), 255);
    // Inner colored lower crescent reflection + top glass specular highlight
    fillEllipseAA(fb, orbCx, orbCy + 9.0f, orbR - 10.5f, (orbR - 10.5f) * 0.65f, multOrbCol, 175);
    fillEllipseAA(fb, orbCx - 7.5f, orbCy - 13.0f, 15.0f, 8.0f, C(255, 255, 255), 155);

    char multNumStr[8];
    snprintf(multNumStr, sizeof(multNumStr), "%d", mult);
    drawTextHD(fb, (int)orbCx - 22, (int)orbCy - 10, "x", multGlowCol, false);
    drawTextHD(fb, (int)orbCx - 3,  (int)orbCy - 19, multNumStr, C(0, 0, 0), true);
    drawTextHD(fb, (int)orbCx - 5,  (int)orbCy - 21, multNumStr, C(255, 255, 255), true);

    // =========================================================================
    // 4. BOTTOM-RIGHT GH5 / MACOS LIQUID GLASS SCORE CAPSULE, STAR & ODOMETER
    // =========================================================================
    const int sbX = 1396;
    const int sbY = 796;
    const int sbW = 324;
    const int sbH = 50;

    // 4A. Attached Lower 4-Cell Precision Rolling-Drum Odometer Box (x = 1468, y = 844, w = 192, h = 44)
    const int odoX = sbX + 72;
    const int odoY = sbY + sbH - 2;
    const int odoW = 192;
    const int odoH = 44;

    // Outer diamond-cut titanium & neon trim frame for lower odometer
    uint32_t odoAccent = g.spActive ? C(56, 189, 248) : C(245, 158, 11);
    drawLiquidGlassBox(fb, odoX - 4, odoY, odoW + 8, odoH + 4, 9, 2, C(6, 10, 18), C(182, 196, 218), 250);
    gradRectV(fb, odoX, odoY + 2, odoW, odoH - 2, C(8, 12, 20), C(24, 30, 42));
    hline(fb, odoX + 3, odoX + odoW - 3, odoY + odoH, 2, odoAccent);

    int clampedCombo = std::min(9999, g.combo);
    char comboDigits[8];
    snprintf(comboDigits, sizeof(comboDigits), "%4d", clampedCombo);
    float rollFrac = std::clamp((float)g.combo - s_smoothCombo, -1.0f, 1.0f);
    int cellW = odoW / 4;

    for (int d = 0; d < 4; d++) {
        int cx = odoX + d * cellW;
        // 3D Cylindrical vertical drum shading inside each digit tumbler wheel
        for (int py = 3; py < odoH - 3; py++) {
            float ny = (float)(py - 3) / (float)std::max(1, odoH - 7);
            float cyl = 4.0f * ny * (1.0f - ny);
            uint32_t drumCol = lerpCol(C(4, 6, 12), C(40, 48, 66), (int)(cyl * 255.0f));
            hline(fb, cx + 2, cx + cellW - 2, odoY + py, 1, drumCol);
        }
        // Top & bottom curved crystal reflection bands on each tumbler wheel
        hlineAlpha(fb, cx + 3, cx + cellW - 3, odoY + 6, 2, C(255, 255, 255), 52);
        hlineAlpha(fb, cx + 3, cx + cellW - 3, odoY + odoH - 6, 1, odoAccent, 68);
        if (d > 0) {
            vline(fb, cx, odoY + 2, odoY + odoH - 2, 2, C(4, 6, 10));
            vline(fb, cx + 1, odoY + 4, odoY + odoH - 4, 1, C(118, 134, 158));
        }
        char chDig = comboDigits[d];
        if (chDig != ' ') {
            bool rolling = (d == 3) || (d == 2 && (g.combo % 10 == 0) && g.combo > 0);
            int yRoll = rolling ? (int)(rollFrac * 8.0f) : 0;
            char digStr[2] = { chDig, '\0' };
            uint32_t amberCol = g.spActive
                ? C(165, 243, 252)
                : lerpCol(C(251, 191, 36), C(255, 251, 235), (int)(s_comboPulse * 215.0f));
            int dy = std::clamp(odoY + 9 + yRoll, odoY + 2, odoY + odoH - 26);
            drawTextHDCentered(fb, cx + cellW / 2 + 1, dy + 1, digStr, C(0, 0, 0), false);
            drawTextHDCentered(fb, cx + cellW / 2,     dy,     digStr, amberCol, false);
        } else {
            // Subtle dim '0' ghost wheel on leading unused digits for authentic mechanical odometer look
            drawTextHDCentered(fb, cx + cellW / 2, odoY + 9, "0", C(36, 44, 60), false);
        }
    }

    // 4B. Top Horizontal Brushed-Titanium & Liquid Glass Score Capsule ("79,434")
    uint32_t sbTrim = g.spActive ? C(56, 189, 248) : C(212, 222, 238);
    drawLiquidGlassBox(fb, sbX - 4, sbY - 4, sbW + 8, sbH + 8, 12, 2, C(12, 16, 26), sbTrim, 250);
    gradRectV(fb, sbX, sbY, sbW, sbH / 2, C(68, 78, 96), C(16, 20, 30));
    gradRectV(fb, sbX, sbY + sbH / 2, sbW, sbH - sbH / 2, C(8, 12, 20), C(38, 46, 62));
    hlineAlpha(fb, sbX + 6, sbX + sbW - 6, sbY + 2, 2, C(255, 255, 255), 180);
    hlineAlpha(fb, sbX + 6, sbX + sbW - 6, sbY + sbH - 2, 2, g.spActive ? C(56, 189, 248) : C(148, 163, 184), 175);

    char scoreStr[32];
    formatCommaScoreBuf(g.score, scoreStr, sizeof(scoreStr));
    drawTextHDRight(fb, sbX + sbW - 56, sbY + 8, scoreStr, C(0, 0, 0), true, sbW - 68);
    drawTextHDRight(fb, sbX + sbW - 58, sbY + 6, scoreStr, C(255, 255, 255), true, sbW - 68);

    // 4C. Overlapping 5-Pointed 3D 10-Facet Gold Star on the Right End of the Score Box
    double starProgress = 0.0;
    int curStars = g.getStarRating(&starProgress);
    int starCx = sbX + sbW - 6;
    int starCy = sbY + sbH / 2 + 2;
    fillEllipseAA(fb, (float)starCx, (float)starCy, 54.0f, 54.0f, g.spActive ? C(56, 189, 248) : C(250, 204, 21), 95);
    fillEllipseAA(fb, (float)starCx, (float)starCy, 39.0f, 39.0f, C(254, 240, 138), 115);
    drawGoldStarEmblem(fb, starCx, starCy, starProgress,
                       C(217, 119, 6), C(254, 240, 138), C(28, 22, 12));
    if (curStars > 0) {
        fillEllipseAA(fb, (float)starCx, (float)starCy, 16.5f, 16.5f, C(12, 16, 24), 235);
        fillEllipseAA(fb, (float)starCx, (float)starCy, 14.0f, 14.0f, C(28, 20, 8), 245);
        char starNumBuf[8];
        snprintf(starNumBuf, sizeof(starNumBuf), "%d", curStars);
        drawTextHDCentered(fb, starCx + 1, starCy - 13, starNumBuf, C(0, 0, 0), false);
        drawTextHDCentered(fb, starCx,     starCy - 14, starNumBuf, C(255, 255, 255), false);
    }
}

// High-Definition SDF-Sharpened Scaled Lyric Renderer with Built-In 360-Degree Dark Obsidian Outline
// (Completely eliminates any need for a lyrics backbar while keeping lyrics razor-sharp over any video!)
static int getScaledLyricWidthHD(const char* s, float scale) {
    if (!s) return 0;
    int totalW = 0;
    for (int i = 0; s[i]; i++) {
        uint8_t c = (uint8_t)s[i];
        int gw = (c < 128 && g_fontHD_Large[c].data) ? g_fontHD_Large[c].w : 18;
        totalW += (int)std::round((float)gw * scale);
    }
    return totalW;
}

static constexpr int LYRIC_STRIP_H = 114;
static uint32_t g_lyricStripPacked[W * LYRIC_STRIP_H]; // (alpha8 << 24) | (rgb24)
static std::string g_cachedLyricChartTitle;
static int g_cachedLyricActiveIdx = -999;
static int g_cachedLyricLitWords  = -999;
static int g_cachedLyricMinX = 0;
static int g_cachedLyricMaxX = W - 1;

static void drawScaledLyricWordToStrip(int x, int y, const char* s, uint32_t col, float scale, bool withFullOutline = false) {
    if (!s) return;
    int scaledH = (int)std::ceil(39.0f * scale);
    int curX = x;
    uint32_t topHiCol = lerpCol(col, C(255, 255, 255), 115);

    for (int i = 0; s[i]; i++) {
        uint8_t c = (uint8_t)s[i];
        if (c >= 128 || !g_fontHD_Large[c].data) {
            curX += (int)std::round(18.0f * scale);
            continue;
        }
        const GlyphHD& g = g_fontHD_Large[c];
        int gwScaled = (int)std::round((float)g.w * scale);
        for (int dy = -3; dy < scaledH + 3; dy++) {
            int py = y + dy;
            if ((unsigned)py >= (unsigned)LYRIC_STRIP_H) continue;
            float gy = ((float)dy + 0.5f) / scale - 0.5f;
            float vNorm = std::clamp((gy - 5.0f) / 26.0f, 0.0f, 1.0f);
            uint32_t faceGradCol = lerpCol(topHiCol, col, (int)(vNorm * 255.0f));
            uint32_t* row = g_lyricStripPacked + (size_t)py * W;

            for (int dx = -3; dx < gwScaled + 4; dx++) {
                int px = curX + dx;
                if ((unsigned)px >= (unsigned)W) continue;
                float gx = ((float)dx + 0.5f) / scale - 0.5f;
                float rawA = sampleGlyphBilinear(g, gx, gy);

                if (withFullOutline) {
                    float maxNeighbor = rawA;
                    if (rawA < 0.46f) {
                        float m1 = sampleGlyphBilinear(g, gx - 1.35f, gy);
                        float m2 = sampleGlyphBilinear(g, gx + 1.35f, gy);
                        float m3 = sampleGlyphBilinear(g, gx, gy - 1.35f);
                        float m4 = sampleGlyphBilinear(g, gx, gy + 1.35f);
                        float m5 = sampleGlyphBilinear(g, gx - 1.05f, gy - 1.05f);
                        float m6 = sampleGlyphBilinear(g, gx + 1.05f, gy + 1.05f);
                        maxNeighbor = std::max({rawA, m1, m2, m3, m4, m5, m6});
                    }
                    if (rawA >= 0.36f) {
                        float sdf = std::clamp((rawA - 0.34f) / 0.20f, 0.0f, 1.0f);
                        sdf = sdf * sdf * (3.0f - 2.0f * sdf);
                        uint32_t cOut = lerpCol(C(4, 6, 12), faceGradCol, (int)(sdf * 255.0f));
                        row[px] = 0xFF000000u | (cOut & 0x00FFFFFFu);
                    } else if (maxNeighbor > 0.14f) {
                        float outA = std::clamp((maxNeighbor - 0.14f) / 0.22f, 0.0f, 1.0f);
                        uint32_t alpha = (uint32_t)(outA * 250.0f);
                        uint32_t prevA = row[px] >> 24;
                        if (alpha >= prevA) {
                            row[px] = (alpha << 24) | (C(4, 6, 12) & 0x00FFFFFFu);
                        }
                    }
                } else if (rawA > 0.08f) {
                    float sdf = std::clamp((rawA - 0.34f) / 0.24f, 0.0f, 1.0f);
                    sdf = sdf * sdf * (3.0f - 2.0f * sdf);
                    uint32_t alpha = (uint32_t)(sdf * 215.0f);
                    if (alpha > (row[px] >> 24)) {
                        row[px] = (alpha << 24) | (col & 0x00FFFFFFu);
                    }
                }
            }
        }
        curX += gwScaled;
    }
}

static void drawGameplayLyrics(uint32_t* fb, const Chart& chart, double now) {
    if (chart.lyrics.empty()) return;

    // Apply +0.52s lead timing offset for line anticipatory appearance
    double lineAppearNow = now + 0.52;
    // Apply +0.02s lead timing offset for accurate word-by-word vocal synchronization
    double wordHighlightNow = now + 0.02;

    int activeIdx = -1;
    for (size_t i = 0; i < chart.lyrics.size(); i++) {
        const LyricLine& l = chart.lyrics[i];
        // Immediately advance to the next lyric line as soon as it is within 0.48s of starting,
        // so the previous line never blocks the upcoming line from appearing on screen!
        double nextLineLeadStart = (i + 1 < chart.lyrics.size()) ? (chart.lyrics[i + 1].time - 0.48) : 999999.0;
        double lineHoldEnd = std::min(l.endTime + 0.85, nextLineLeadStart);
        if (lineAppearNow >= l.time - 1.5 && lineAppearNow < lineHoldEnd) {
            activeIdx = (int)i;
            break;
        }
    }

    if (activeIdx < 0) return;

    const LyricLine& curLine = chart.lyrics[activeIdx];
    int litWords = 0;
    if (!curLine.words.empty()) {
        for (size_t wIdx = 0; wIdx < curLine.words.size(); wIdx++) {
            if (wordHighlightNow >= curLine.words[wIdx].time) litWords = (int)wIdx + 1;
        }
    } else {
        litWords = (wordHighlightNow >= curLine.time) ? 1 : 0;
    }

    // Rebuild the cached top lyric strip ONLY when activeIdx or litWords changes (~3 times/sec instead of 60 times/sec!)
    if (g_cachedLyricActiveIdx != activeIdx || g_cachedLyricLitWords != litWords || g_cachedLyricChartTitle != chart.title) {
        g_cachedLyricActiveIdx = activeIdx;
        g_cachedLyricLitWords  = litWords;
        g_cachedLyricChartTitle = chart.title;
        memset(g_lyricStripPacked, 0, sizeof(g_lyricStripPacked));

        float lyricScale = 1.34f; // ~52px crisp SDF-sharpened vector font across the entire top of the screen
        const int textY = 20;

        if (!curLine.words.empty()) {
            std::vector<std::string> formattedWords;
            formattedWords.reserve(curLine.words.size());
            int totalW = 0;

            for (size_t wIdx = 0; wIdx < curLine.words.size(); wIdx++) {
                std::string wText = curLine.words[wIdx].text;
                while (!wText.empty() && (wText.back() == '-' || wText.back() == '=' || wText.back() == '+')) {
                    wText.pop_back();
                }
                if (wIdx + 1 < curLine.words.size()) {
                    wText += " ";
                }
                formattedWords.push_back(wText);
                totalW += getScaledLyricWidthHD(wText.c_str(), lyricScale);
            }

            // Auto-fit extra-long lines across the full 1920px top width (24..1896) so words never clip
            if (totalW > W - 48) {
                lyricScale = std::max(0.88f, lyricScale * (float)(W - 48) / (float)totalW);
                totalW = 0;
                for (const auto& fw : formattedWords) {
                    totalW += getScaledLyricWidthHD(fw.c_str(), lyricScale);
                }
            }

            // Strictly centered horizontally across the entire 1920px top of the screen!
            int curX = std::max(24, (W - totalW) / 2);
            g_cachedLyricMinX = std::max(0, curX - 12);

            for (size_t wIdx = 0; wIdx < curLine.words.size(); wIdx++) {
                const std::string& dispText = formattedWords[wIdx];
                bool isPast = ((int)wIdx < litWords);
                uint32_t wCol = isPast ? C(253, 224, 71) : C(255, 255, 255);
                int wPxWidth = getScaledLyricWidthHD(dispText.c_str(), lyricScale);

                drawScaledLyricWordToStrip(curX + 3, textY + 4, dispText.c_str(), C(0, 0, 0), lyricScale, false);
                drawScaledLyricWordToStrip(curX,     textY,     dispText.c_str(), wCol, lyricScale, true);
                curX += wPxWidth;
                if (curX >= W - 24) break;
            }
            g_cachedLyricMaxX = std::min(W - 1, curX + 12);
        } else {
            uint32_t lineCol = (litWords > 0) ? C(253, 224, 71) : C(255, 255, 255);
            int lineW = getScaledLyricWidthHD(curLine.text.c_str(), lyricScale);
            if (lineW > W - 48) {
                lyricScale = std::max(0.88f, lyricScale * (float)(W - 48) / (float)lineW);
                lineW = getScaledLyricWidthHD(curLine.text.c_str(), lyricScale);
            }
            int startX = std::max(24, (W - lineW) / 2);
            g_cachedLyricMinX = std::max(0, startX - 12);
            g_cachedLyricMaxX = std::min(W - 1, startX + lineW + 12);
            drawScaledLyricWordToStrip(startX + 3, textY + 4, curLine.text.c_str(), C(0, 0, 0), lyricScale, false);
            drawScaledLyricWordToStrip(startX,     textY,     curLine.text.c_str(), lineCol, lyricScale, true);
        }
    }

    // Blit cached active lyric line in O(1) scanline pass (< 0.05ms per frame!)
    for (int py = 14; py < 84; py++) {
        uint32_t* dstRow = fb + (size_t)py * W;
        const uint32_t* srcRow = g_lyricStripPacked + (size_t)py * W;
        for (int px = g_cachedLyricMinX; px <= g_cachedLyricMaxX; px++) {
            uint32_t sp = srcRow[px];
            if (!sp) continue;
            uint32_t a = sp >> 24;
            if (a >= 252) dstRow[px] = 0xFF000000u | sp;
            else dstRow[px] = lerpCol(dstRow[px], 0xFF000000u | sp, (int)a);
        }
    }

    // Next line preview centered across the full top width with crisp dark outline + drop shadow (no backbar!)
    if (activeIdx + 1 < (int)chart.lyrics.size()) {
        const LyricLine& nextLine = chart.lyrics[activeIdx + 1];
        drawTextHDCentered(fb, W / 2 + 2, 76, nextLine.text.c_str(), C(4, 6, 12), false, 1840);
        drawTextHDCentered(fb, W / 2 - 2, 74, nextLine.text.c_str(), C(4, 6, 12), false, 1840);
        drawTextHDCentered(fb, W / 2,     74, nextLine.text.c_str(), C(212, 224, 240), false, 1840);
    }
}


static const int NUM_HIGHWAYS = 21;
struct HighwaySkinDef {
    const char* name;
    const char* fileMain;
    const char* fileAlt;
    const char* fileOrig;
};

static const HighwaySkinDef g_highwaySkins[NUM_HIGHWAYS] = {
    { "VelocityColor",     "VelocityColor.jpg",     "velocitycolor.jpg",     "VelocityColor_7d0fef2b.jpg" },
    { "mA.I.nia",          "mA.I.nia.jpg",          "mA.I.nia.png",          "mA.I.nia_77db3120.png" },
    { "Electric",          "Electric.jpg",          "electric.jpg",          "electric_b7cf0828.jpg" },
    { "Floral-2",          "Floral-2.jpg",          "floral-2.jpg",          "Floral-2_4306e828.jpg" },
    { "Floral-1",          "Floral-1.jpg",          "floral-1.jpg",          "Floral-1_62771e7f.jpg" },
    { "Transparent",       "Transparent.png",       "transparent.png",       "Transparent_f5997ba3.png" },
    { "Rainbow_Border",    "Rainbow_Border.jpg",    "Rainbow_Border.png",    "Rainbow_Border_ae17cfd5.png" },
    { "Pink_Border",       "Pink_Border.jpg",       "pink_border.jpg",       "Pink_Border_2de4a07a.jpg" },
    { "Cracked",           "Cracked.jpg",           "cracked.jpg",           "Cracked_0cdc06dc.jpg" },
    { "Velocity",          "Velocity.jpg",          "velocity.jpg",          "Velocity_e80521f2.jpg" },
    { "SmokeHero",         "SmokeHero.jpg",         "smokehero.jpg",         "smokehero_a3e0c47d.jpg" },
    { "PinkLaser",         "PinkLaser.jpg",         "pnklzr.jpg",            "pnklzr_125d0d2b.jpg" },
    { "Christmas06",       "Christmas06.jpg",       "christmas06.jpg",       "Christmas06_1ef548bb.jpg" },
    { "RoyalCarpet",       "RoyalCarpet.jpg",       "royalcarpet.jpg",       "RoyalCarpet_3d8a3075.jpg" },
    { "Overdose",          "Overdose.jpg",          "overdose.jpg",          "Overdose_4659dbc7.jpg" },
    { "Cosmic-3",          "Cosmic-3.jpg",          "cosmic-3.jpg",          "Cosmic-3_dcd4c585.jpg" },
    { "Cosmic-1",          "Cosmic-1.jpg",          "cosmic-1.jpg",          "Cosmic-1_2f1c635f.jpg" },
    { "Cosmic-2",          "Cosmic-2.jpg",          "cosmic-2.jpg",          "Cosmic-2_db57466a.jpg" },
    { "Metallic",          "Metallic.jpg",          "metallic.jpg",          "Metallic_02eeec5b.jpg" },
    { "FlowerPower",       "FlowerPower.jpg",       "flowerpower.jpg",       "FlowerPower_81645027.jpg" },
    { "FatTony-Fretboard", "FatTony.jpg",           "FatTony-Fretboard.jpg", "FatTony-Fretboard_6586f517.jpg" }
};

// ---- Pistes personnalisees : toute image .png / .jpg de /data/GH/highways/ (ou de la cle USB) qui
// ne porte pas le nom d'une piste integree s'ajoute apres les 21 pistes, sous le nom du fichier.
static std::vector<std::string> g_userHighwayFiles; // chemins complets
static std::vector<std::string> g_userHighwayNames; // noms affiches (fichier sans extension)

static void scanUserHighways() {
    g_userHighwayFiles.clear();
    g_userHighwayNames.clear();
    std::set<std::string> builtin;
    auto lower = [](std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; };
    for (const HighwaySkinDef& d : g_highwaySkins) {
        builtin.insert(lower(d.fileMain));
        builtin.insert(lower(d.fileAlt));
        builtin.insert(lower(d.fileOrig));
    }
    const char* dirs[] = { "/data/GH/highways/", "/mnt/usb0/GH/highways/" };
    for (const char* dir : dirs) {
        DIR* d = opendir(dir);
        if (!d) continue;
        std::vector<std::string> found;
        struct dirent* ent;
        while ((ent = readdir(d)) != nullptr) {
            std::string fn = ent->d_name;
            if (fn.empty() || fn[0] == '.') continue;
            std::string lf = lower(fn);
            size_t dot = lf.rfind('.');
            if (dot == std::string::npos) continue;
            std::string ext = lf.substr(dot);
            if (ext != ".png" && ext != ".jpg" && ext != ".jpeg") continue;
            if (builtin.count(lf)) continue;
            found.push_back(fn);
        }
        closedir(d);
        std::sort(found.begin(), found.end());
        for (const std::string& fn : found) {
            g_userHighwayFiles.push_back(std::string(dir) + fn);
            g_userHighwayNames.push_back(fn.substr(0, fn.rfind('.')));
        }
    }
}

static inline int numHighways() { return NUM_HIGHWAYS + (int)g_userHighwayFiles.size(); }
static inline const char* highwayName(int idx) {
    if (idx >= NUM_HIGHWAYS && idx < numHighways()) return g_userHighwayNames[idx - NUM_HIGHWAYS].c_str();
    return g_highwaySkins[((idx % NUM_HIGHWAYS) + NUM_HIGHWAYS) % NUM_HIGHWAYS].name;
}

static bool loadHighwayTextureFile(int skinIdx, unsigned char** outRgba, int* outW, int* outH) {
    *outRgba = nullptr; *outW = 0; *outH = 0;
    if (skinIdx >= NUM_HIGHWAYS && skinIdx < numHighways()) { // piste personnalisee
        int w = 0, h = 0, ch = 0;
        unsigned char* data = stbi_load(g_userHighwayFiles[skinIdx - NUM_HIGHWAYS].c_str(), &w, &h, &ch, 4);
        if (data && w > 0 && h > 0) { *outRgba = data; *outW = w; *outH = h; return true; }
        if (data) stbi_image_free(data);
        return false;
    }
    if (skinIdx < 0 || skinIdx >= NUM_HIGHWAYS || skinIdx == 5) return false; // 5 = Transparent

    const char* dirs[] = {
        "/app0/assets/highways/",
        "/data/GH/highways/",
        "/data/GH_highways/",
        "/mnt/usb0/GH/highways/",
        "/mnt/usb0/GH_highways/"
    };
    const HighwaySkinDef& def = g_highwaySkins[skinIdx];
    const char* names[3] = { def.fileMain, def.fileAlt, def.fileOrig };

    for (const char* d : dirs) {
        for (int n = 0; n < 3; n++) {
            std::string full = std::string(d) + names[n];
            int w = 0, h = 0, ch = 0;
            unsigned char* data = stbi_load(full.c_str(), &w, &h, &ch, 4);
            if (data && w > 0 && h > 0) {
                *outRgba = data; *outW = w; *outH = h;
                return true;
            }
            if (data) stbi_image_free(data);
        }
    }
    return false;
}

// High-Precision Procedural Shader for all 21 Custom Highways (also used for instant preview & fallback)
static uint32_t sampleProceduralHighwaySkin(int skinIdx, float u, float v) {
    skinIdx = ((skinIdx % NUM_HIGHWAYS) + NUM_HIGHWAYS) % NUM_HIGHWAYS;
    switch (skinIdx) {
        case 0: // VelocityColor: Dark geometric constellation mesh with colored fret nodes
        case 9: { // Velocity: Monochrome dark geometric wireframe constellation mesh
            uint32_t bg = C(14, 15, 18);
            float gx = u * 4.0f, gy = v * 7.0f;
            float fx = gx - (float)std::floor(gx), fy = gy - (float)std::floor(gy);
            float d1 = (float)std::fabs(fx - fy);
            float d2 = (float)std::fabs(fx + fy - 1.0f);
            float d3 = (fx < 1.0f - fx) ? fx : (1.0f - fx);
            float d4 = (fy < 1.0f - fy) ? fy : (1.0f - fy);
            float m12 = (d1 < d2) ? d1 : d2;
            float m34 = (d3 < d4) ? d3 : d4;
            float minLine = (m12 < m34) ? m12 : m34;
            if (minLine < 0.032f) {
                int alpha = (int)((1.0f - minLine / 0.032f) * 78.0f);
                bg = lerpCol(bg, C(110, 118, 130), alpha);
            }
            float vxDist = (float)std::sqrt((fx - 0.5f) * (fx - 0.5f) + (fy - 0.5f) * (fy - 0.5f));
            if (vxDist < 0.085f) {
                int cellId = ((int)std::floor(gx) * 7 + (int)std::floor(gy) * 13) % 5;
                uint32_t nodeCols[5] = { C(34, 197, 94), C(239, 68, 68), C(250, 204, 21), C(59, 130, 246), C(249, 115, 22) };
                uint32_t nCol = (skinIdx == 0) ? nodeCols[cellId] : C(185, 195, 210);
                int a = (int)((1.0f - vxDist / 0.085f) * 235.0f);
                bg = lerpCol(bg, nCol, a);
            }
            return bg;
        }
        case 1: { // mA.I.nia: Neon rainbow digital rain matrix droplets on black
            float cols = 16.0f, rows = 28.0f;
            float cx = u * cols, cy = v * rows;
            int colIdx = (int)std::floor(cx);
            float fx = (cx - (float)std::floor(cx)) - 0.5f;
            float phase = (float)std::fmod(cy + (colIdx * 3.7f), 2.0f);
            float fy = (phase - 0.8f);
            float dist = (float)std::sqrt(fx * fx * 3.2f + fy * fy * 1.4f);
            if (dist < 0.48f) {
                uint32_t rainCol;
                if (v < 0.30f) rainCol = lerpCol(C(14, 165, 233), C(52, 211, 153), (int)(v / 0.30f * 255.0f));
                else if (v < 0.60f) rainCol = lerpCol(C(52, 211, 153), C(250, 204, 21), (int)((v - 0.30f) / 0.30f * 255.0f));
                else rainCol = lerpCol(C(244, 63, 94), C(217, 70, 239), (int)((v - 0.60f) / 0.40f * 255.0f));
                int a = (int)((1.0f - dist / 0.48f) * 245.0f);
                return lerpCol(C(4, 6, 16), rainCol, a);
            }
            return C(4, 6, 16);
        }
        case 2: { // Electric: Glowing electric blue lightning bolt on midnight black
            float boltCenter = (v < 0.48f) ? (0.85f - v * 1.15f) : (0.15f + (1.0f - v) * 1.15f);
            float dist = (float)std::fabs(u - boltCenter);
            if (dist < 0.14f) {
                float glow = 1.0f - dist / 0.14f;
                uint32_t c = lerpCol(C(3, 12, 42), C(37, 99, 235), (int)(glow * 255.0f));
                if (dist < 0.025f) c = lerpCol(c, C(147, 197, 253), (int)((1.0f - dist / 0.025f) * 240.0f));
                return c;
            }
            return C(2, 4, 14);
        }
        case 3: // Floral-2: Dark vintage botanical floral vines II
        case 4: { // Floral-1: Rich crimson/amber botanical floral tapestry I
            float p1 = (float)(std::sin(u * 14.0f + std::cos(v * 18.0f) * 2.0f) * std::cos(v * 16.0f - u * 9.0f));
            uint32_t darkBg = (skinIdx == 3) ? C(18, 16, 22) : C(14, 12, 18);
            if (p1 > 0.35f) {
                float t = (p1 - 0.35f) / 0.65f;
                uint32_t petal = (skinIdx == 3)
                    ? lerpCol(C(110, 58, 78), C(215, 125, 110), (int)(t * 255.0f))
                    : lerpCol(C(145, 38, 65), C(235, 95, 82), (int)(t * 255.0f));
                return lerpCol(darkBg, petal, (int)(t * 210.0f));
            }
            return darkBg;
        }
        case 5: // Transparent
            return C(6, 10, 18);
        case 6: // Rainbow_Border: Pitch black highway deck (rainbow is on side borders)
            return C(4, 4, 6);
        case 7: // Pink_Border: Pitch black highway deck (hot pink is on side borders)
            return C(4, 4, 6);
        case 8: { // Cracked: Dark shattered obsidian with gold kintsugi cracks
            float crackPath = 0.5f + 0.18f * (float)std::sin(v * 11.0f) + 0.08f * (float)std::cos(v * 27.0f);
            float branch = 0.5f - (v - 0.35f) * 1.4f + 0.05f * (float)std::sin(u * 19.0f);
            float d = std::min((float)std::fabs(u - crackPath), (v > 0.25f && v < 0.55f) ? (float)std::fabs(u - branch) : 1.0f);
            if (d < 0.018f) return C(4, 4, 4);
            if (d < 0.032f) return C(145, 110, 32);
            return C(16, 16, 18);
        }
        case 10: { // SmokeHero: Deep electric-blue swirling smoke wisps on black
            float swirl = (float)(std::sin(u * 6.5f + v * 9.0f + std::sin(v * 5.0f) * 2.2f) *
                          std::cos(u * 4.5f - v * 7.5f));
            if (swirl > 0.0f) {
                int a = (int)(swirl * swirl * 210.0f);
                return lerpCol(C(2, 3, 10), C(24, 58, 225), a);
            }
            return C(2, 3, 10);
        }
        case 11: { // PinkLaser: Hot pink zigzag laser beams with magenta nebula smoke
            float nebRaw = (float)(std::sin(u * 7.0f + v * 8.0f) * std::cos(u * 5.0f - v * 6.0f));
            float neb = (nebRaw > 0.0f) ? nebRaw : 0.0f;
            uint32_t c = lerpCol(C(5, 2, 8), C(120, 18, 85), (int)(neb * 145.0f));
            float z1 = (float)std::fabs(u - (0.15f + 0.70f * (float)std::fabs(std::fmod(v * 3.5f, 2.0f) - 1.0f)));
            if (z1 < 0.022f) {
                c = lerpCol(c, C(255, 65, 195), (int)((1.0f - z1 / 0.022f) * 255.0f));
            }
            return c;
        }
        case 12: { // Christmas06: Deep crimson velvet with white snowflakes
            int shade = 42 + (int)(16.0f * (float)std::sin(u * 25.0f) * (float)std::cos(v * 35.0f));
            uint32_t c = C(shade, 4, 8);
            float sx = u * 5.0f - (float)std::floor(u * 5.0f) - 0.5f;
            float sy = v * 9.0f - (float)std::floor(v * 9.0f) - 0.5f;
            float r = (float)std::sqrt(sx * sx + sy * sy);
            float ang = (float)std::atan2(sy, sx);
            float spoke = (float)std::fabs(std::sin(ang * 3.0f));
            if (r < 0.22f && spoke > 0.82f) {
                c = lerpCol(c, C(215, 225, 235), 185);
            }
            return c;
        }
        case 13: { // RoyalCarpet: Deep maroon/burgundy crushed royal velvet texture
            float crush = (float)(std::sin(u * 38.0f + std::cos(v * 42.0f)) * std::cos(v * 48.0f - u * 29.0f));
            int r = 36 + (int)(crush * 22.0f);
            return C(std::clamp(r, 12, 68), 3, 6);
        }
        case 14: { // Overdose: Neon pink overlapping expressive pattern on pitch black
            float cx = u * 3.0f - (float)std::floor(u * 3.0f) - 0.5f;
            float cy = v * 5.0f - (float)std::floor(v * 5.0f) - 0.5f;
            float ring = (float)std::fabs(std::sqrt(cx * cx + cy * cy) - 0.34f);
            float eye = (float)std::fabs(std::sqrt((std::fabs(cx) - 0.12f) * (std::fabs(cx) - 0.12f) + (cy + 0.05f) * (cy + 0.05f)) - 0.07f);
            float d = (ring < eye) ? ring : eye;
            if (d < 0.038f) {
                return lerpCol(C(10, 4, 12), C(255, 85, 165), (int)((1.0f - d / 0.038f) * 245.0f));
            }
            return C(8, 3, 10);
        }
        case 15: // Cosmic-3: Deep space cyan/magenta/gold orbital arcs
        case 16: // Cosmic-1: Deep space gold/pink/teal orbital arcs
        case 17: { // Cosmic-2: Deep space turquoise/violet orbital arcs
            uint32_t bg = C(4, 6, 12);
            float arc1 = (float)std::fabs(std::sin(u * 5.5f + v * 7.2f) - 0.65f);
            float arc2 = (float)std::fabs(std::cos(u * 4.2f - v * 8.5f) - 0.72f);
            uint32_t c1 = (skinIdx == 15) ? C(56, 189, 248) : (skinIdx == 16) ? C(250, 204, 21) : C(45, 212, 191);
            uint32_t c2 = (skinIdx == 15) ? C(217, 70, 239) : (skinIdx == 16) ? C(244, 114, 182): C(168, 85, 247);
            if (arc1 < 0.045f) bg = lerpCol(bg, c1, (int)((1.0f - arc1 / 0.045f) * 225.0f));
            if (arc2 < 0.045f) bg = lerpCol(bg, c2, (int)((1.0f - arc2 / 0.045f) * 210.0f));
            return bg;
        }
        case 18: { // Metallic: Dark scratched gunmetal steel with copper lower corner
            int scratch = (int)(12.0f * (float)std::sin(u * 22.0f + v * 18.0f));
            uint32_t base = C(std::clamp(14 + scratch, 6, 36), std::clamp(18 + scratch, 8, 42), std::clamp(22 + scratch, 10, 48));
            if (u + v > 1.32f) {
                float cop = std::clamp((u + v - 1.32f) / 0.55f, 0.0f, 1.0f);
                base = lerpCol(base, C(135, 62, 28), (int)(cop * 190.0f));
            }
            return base;
        }
        case 19: { // FlowerPower: Deep purple velvet with embossed retro daisy flowers
            uint32_t bg = C(20, 6, 26);
            float fx = u * 2.2f - (float)std::floor(u * 2.2f) - 0.5f;
            float fy = v * 3.8f - (float)std::floor(v * 3.8f) - 0.5f;
            float r = (float)std::sqrt(fx * fx + fy * fy);
            float ang = (float)std::atan2(fy, fx);
            float petalR = 0.22f + 0.16f * (float)std::cos(ang * 10.0f);
            if (r < 0.10f) return C(68, 22, 78);
            if ((float)std::fabs(r - petalR) < 0.035f) return C(82, 28, 92);
            return bg;
        }
        case 20: // FatTony-Fretboard: Crimson stippled portrait contour on pitch black
        default: {
            float dx = (u - 0.5f) * 2.0f;
            float dy = (v - 0.48f) * 2.0f;
            float sil = (float)std::fabs(std::sqrt(dx * dx * 1.4f + dy * dy * 0.9f) - 0.62f);
            float lapel = (float)std::fabs(std::fabs(dx) - (0.18f + std::fabs(dy) * 0.25f));
            float d = (sil < lapel) ? sil : lapel;
            if (d < 0.045f) {
                return lerpCol(C(4, 2, 2), C(195, 18, 24), (int)((1.0f - d / 0.045f) * 235.0f));
            }
            return C(3, 2, 2);
        }
    }
}

static bool loadBackgroundToFb(uint32_t* fb, const std::string& path) {
    if (path.empty()) return false;
    if (path.size() >= 4 && path.substr(path.size() - 4) == ".raw") {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return false;
        size_t readBytes = fread(fb, 1, (size_t)W * H * 4, f);
        fclose(f);
        return (readBytes == (size_t)W * H * 4);
    }
    int imgW = 0, imgH = 0, imgCh = 0;
    unsigned char* data = stbi_load(path.c_str(), &imgW, &imgH, &imgCh, 4);
    if (!data || imgW <= 0 || imgH <= 0) return false;
    for (int y = 0; y < H; y++) {
        int srcY = (int)(((int64_t)y * imgH) / H);
        if (srcY >= imgH) srcY = imgH - 1;
        const uint8_t* srcRow = data + (size_t)srcY * imgW * 4;
        uint32_t* dstRow = fb + (size_t)y * W;
        for (int x = 0; x < W; x++) {
            int srcX = (int)(((int64_t)x * imgW) / W);
            if (srcX >= imgW) srcX = imgW - 1;
            const uint8_t* p = srcRow + srcX * 4;
            dstRow[x] = C(p[0], p[1], p[2]);
        }
    }
    stbi_image_free(data);
    return true;
}

static void buildStageCaches(const char* songBgPath = nullptr, int theme = 0) {
    theme = ((theme % numHighways()) + numHighways()) % numHighways();
    bool loadedCustomBg = false;
    std::vector<std::string> bgCandidates;
    if (songBgPath && strlen(songBgPath) > 0) bgCandidates.push_back(songBgPath);
    bgCandidates.push_back("/data/GH/background.png");
    bgCandidates.push_back("/data/GH/background.jpg");
    bgCandidates.push_back("/data/GH/background.jpeg");
    bgCandidates.push_back("/mnt/usb0/GH/background.png");
    bgCandidates.push_back("/mnt/usb0/GH/background.jpg");

    for (const auto& cand : bgCandidates) {
        if (loadBackgroundToFb(g_stageCacheFb[0], cand)) {
            loadedCustomBg = true;
            break;
        }
    }

    if (loadedCustomBg) {
        for (int y = 0; y < H; y++) {
            uint32_t* row = g_stageCacheFb[0] + (size_t)y * W;
            for (int x = 0; x < W; x++) {
                row[x] = lerpCol(row[x], g_themeBgSecondary, 95);
            }
        }
    } else {
        gradRectV(g_stageCacheFb[0], 0, 0, W, HORIZON_Y, g_themeBgPrimary, g_themeBgSecondary);
        gradRectV(g_stageCacheFb[0], 0, HORIZON_Y, W, H - HORIZON_Y, g_themeBgSecondary, C(2, 4, 10));
        hlineAlpha(g_stageCacheFb[0], 0, W, HORIZON_Y, 2, g_themeTrimPrimary, 85);
    }

    for (int variant = 1; variant < 3; variant++) {
        memcpy(g_stageCacheFb[variant], g_stageCacheFb[0], (size_t)W * H * 4);
    }

    // Attempt to load the active custom highway texture image file (if installed in /app0/assets/highways or /data/GH/highways)
    unsigned char* hwyTex = nullptr;
    int hwyW = 0, hwyH = 0;
    bool hasHwyTex = loadHighwayTextureFile(theme, &hwyTex, &hwyW, &hwyH);

    for (int variant = 0; variant < 3; variant++) {
        uint32_t* fb = g_stageCacheFb[variant];
        bool spActive = (variant == 1);
        bool overstrumFlash = (variant == 2);

        for (int y = HORIZON_Y; y < H; y++) {
            double p = (double)(y - HORIZON_Y) / (double)(HIT_Y - HORIZON_Y);
            double pClamped = std::clamp(p, 0.0, 1.35);
            float vTex = std::clamp((float)(y - HORIZON_Y) / (float)(H - 1 - HORIZON_Y), 0.0f, 1.0f);
            int curW = TOP_W + (int)((BOT_W - TOP_W) * p);
            int curX0 = (W - curW) / 2;
            int railW = std::max(10, (int)(9 + 22 * p));

            uint32_t railOuter, railBright, railMid, railInner, railGlow, railNeonCore;
            if (spActive) {
                railOuter    = C(8, 72, 108);
                railMid      = C(14, 165, 233);
                railBright   = C(224, 248, 255);
                railInner    = C(6, 95, 138);
                railGlow     = C(56, 189, 248);
                railNeonCore = C(186, 248, 255);
            } else if (theme == 6) { // Rainbow_Border: Full RGB spectrum along highway height!
                float hue = std::fmod(vTex * 6.0f, 6.0f);
                int hi = (int)std::floor(hue);
                float hf = hue - hi;
                int q = (int)((1.0f - hf) * 255.0f), t = (int)(hf * 255.0f);
                uint32_t rCol = (hi == 0) ? C(255, t, 0) : (hi == 1) ? C(q, 255, 0) :
                                (hi == 2) ? C(0, 255, t) : (hi == 3) ? C(0, q, 255) :
                                (hi == 4) ? C(t, 0, 255) : C(255, 0, q);
                railOuter    = lerpCol(C(10, 12, 18), rCol, 140);
                railMid      = rCol;
                railBright   = lerpCol(rCol, C(255, 255, 255), 165);
                railInner    = lerpCol(C(10, 12, 18), rCol, 195);
                railGlow     = rCol;
                railNeonCore = lerpCol(rCol, C(255, 255, 255), 185);
            } else if (theme == 7 || theme == 11 || theme == 14) { // Pink_Border / PinkLaser / Overdose
                railOuter    = C(88, 12, 62);
                railMid      = C(236, 35, 155);
                railBright   = C(255, 210, 242);
                railInner    = C(155, 18, 104);
                railGlow     = C(244, 63, 165);
                railNeonCore = C(255, 182, 232);
            } else if (theme == 2 || theme == 10) { // Electric / SmokeHero
                railOuter    = C(12, 32, 95);
                railMid      = C(37, 99, 235);
                railBright   = C(219, 234, 254);
                railInner    = C(29, 78, 216);
                railGlow     = C(59, 130, 246);
                railNeonCore = C(147, 197, 253);
            } else if (theme == 12 || theme == 13 || theme == 20) { // Christmas06 / RoyalCarpet / FatTony
                railOuter    = C(65, 14, 18);
                railMid      = C(155, 165, 180);
                railBright   = C(248, 250, 252);
                railInner    = C(95, 24, 30);
                railGlow     = C(239, 68, 68);
                railNeonCore = C(254, 202, 202);
            } else { // Modern Anodized Titanium Chrome + Theme Trim Light-Pipe
                railOuter    = C(18, 24, 36);
                railMid      = C(126, 138, 158);
                railBright   = C(242, 247, 255);
                railInner    = C(44, 54, 72);
                railGlow     = g_themeTrimPrimary;
                railNeonCore = lerpCol(g_themeTrimPrimary, C(255, 255, 255), 155);
            }

            // Sculpted 3D Multi-Channel Anodized Titanium & Neon Light-Pipe Side Rails with Fret Clasps
            bool isRailClasp = (((y - HORIZON_Y) % 64) < 5);
            uint32_t* row = fb + (size_t)y * W;

            // Soft outer neon atmospheric glow outside the physical highway rails
            int glowOutW = std::max(4, (int)(5 + 8 * pClamped));
            for (int gx = 1; gx <= glowOutW; gx++) {
                int ga = (int)(((glowOutW + 1 - gx) * (spActive ? 68 : 34) * pClamped) / std::max(1, glowOutW));
                int lxOut = curX0 - railW - gx;
                int rxOut = curX0 + curW + railW - 1 + gx;
                if ((unsigned)lxOut < (unsigned)W) row[lxOut] = lerpCol(row[lxOut], railGlow, ga);
                if ((unsigned)rxOut < (unsigned)W) row[rxOut] = lerpCol(row[rxOut], railGlow, ga);
            }

            for (int rx = 0; rx < railW; rx++) {
                float rf = (float)rx / (float)std::max(1, railW - 1); // 0 = outer edge, 1 = inner highway seam
                uint32_t cRail;
                if (rf < 0.14f) {
                    // Outer dark titanium armor chamfer
                    cRail = lerpCol(C(6, 8, 14), railOuter, (int)(rf / 0.14f * 255.0f));
                } else if (rf < 0.42f) {
                    // Primary convex brushed titanium cylinder crown
                    float arch = std::sin(((rf - 0.14f) / 0.28f) * 3.14159265f);
                    cRail = lerpCol(railMid, railBright, (int)(arch * 255.0f));
                    if (isRailClasp) cRail = lerpCol(cRail, C(255, 255, 255), 120);
                } else if (rf < 0.52f) {
                    // Precision dark machined channel groove
                    cRail = C(10, 14, 24);
                } else if (rf < 0.78f) {
                    // Embedded Neon Fiber-Optic Light-Pipe Strip along the highway rail!
                    float pipeArch = std::sin(((rf - 0.52f) / 0.26f) * 3.14159265f);
                    cRail = lerpCol(railGlow, railNeonCore, (int)(pipeArch * 255.0f));
                } else {
                    // Inner polished stainless lip locking the fretboard deck
                    cRail = lerpCol(railBright, railInner, (int)((rf - 0.78f) / 0.22f * 255.0f));
                }
                int lx = curX0 - railW + rx;
                int rrx = curX0 + curW + (railW - 1 - rx);
                if ((unsigned)lx < (unsigned)W) row[lx] = cRail;
                if ((unsigned)rrx < (unsigned)W) row[rrx] = cRail;
            }

            // Render Fretboard Deck (unless theme == 5 "Transparent", which keeps background/video visible!)
            float laneW = (float)curW / 5.0f;
            float invCurW = 1.0f / (float)std::max(1, curW);
            int horizonFade256 = (p < 0.10) ? (int)((p / 0.10) * 256.0) : 256;

            if (theme != 5) {
                int srcY = hasHwyTex ? std::clamp((int)(vTex * (hwyH - 1)), 0, hwyH - 1) : 0;
                const unsigned char* texRow = hasHwyTex ? (hwyTex + (size_t)srcY * hwyW * 4) : nullptr;

                for (int dx = 0; dx < curW; dx++) {
                    int px = curX0 + dx;
                    if ((unsigned)px >= (unsigned)W) continue;
                    float uTex = (float)dx * invCurW;

                    uint32_t c;
                    if (hasHwyTex) {
                        int srcX = std::clamp((int)(uTex * (hwyW - 1)), 0, hwyW - 1);
                        const unsigned char* tp = texRow + srcX * 4;
                        c = C(tp[0], tp[1], tp[2]);
                    } else {
                        c = sampleProceduralHighwaySkin(theme, uTex, vTex);
                    }

                    if (overstrumFlash) {
                        c = lerpCol(c, C(160, 24, 24), 95);
                    } else if (spActive) {
                        float centerGlow = 1.0f - std::fabs(uTex - 0.5f) * 1.6f;
                        int spWash = 54 + (int)(std::max(0.0f, centerGlow) * 52.0f);
                        c = lerpCol(c, C(14, 165, 233), spWash);
                        if (((y - HORIZON_Y) % 36) < 2) {
                            c = lerpCol(c, C(125, 211, 252), 75);
                        }
                    }

                    // Rich 18px inner neon rail light spill onto the outer edges of the fretboard deck
                    if (dx < 18) {
                        c = lerpCol(railGlow, c, (dx * 256) / 18);
                    } else if (curW - 1 - dx < 18) {
                        c = lerpCol(railGlow, c, ((curW - 1 - dx) * 256) / 18);
                    }

                    if (horizonFade256 < 256) {
                        c = lerpCol(C(6, 10, 18), c, horizonFade256);
                    }
                    row[px] = c;
                }
            }

            // Anti-Aliased 3D Lane Divider Grooves with Subtle Specular Ridge (4 dividers between the 5 lanes)
            for (int div = 1; div < 5; div++) {
                float fx = (float)curX0 + div * laneW;
                int ix = (int)fx;
                uint32_t divHi = spActive ? C(125, 211, 252) : C(148, 163, 184);
                blendPx(fb, ix - 1, y, C(4, 6, 12), (int)(115 * pClamped));
                blendPx(fb, ix,     y, divHi,       (int)((spActive ? 135 : 92) * pClamped));
                blendPx(fb, ix + 1, y, C(4, 6, 12), (int)(115 * pClamped));
            }

            // High-Resolution Sub-Pixel Anti-Aliased 3D Wound-Steel Guitar Strings
            float strHalfW = 0.90f + 1.45f * (float)pClamped;
            for (int l = 0; l < 5; l++) {
                float sxCenter = (float)curX0 + (l + 0.5f) * laneW;
                int sx0 = (int)std::floor(sxCenter - strHalfW - 2.0f);
                int sx1 = (int)std::ceil(sxCenter + strHalfW + 2.0f);
                for (int px = sx0; px <= sx1; px++) {
                    if ((unsigned)px >= (unsigned)W) continue;
                    float dist = (float)px - sxCenter;
                    float absD = std::fabs(dist);
                    if (absD <= strHalfW) {
                        float norm = dist / strHalfW;
                        float spec = std::max(0.0f, 1.0f - (norm + 0.2f) * (norm + 0.2f) * 1.35f);
                        uint32_t strBase = spActive ? C(56, 189, 248) : C(118, 130, 150);
                        uint32_t strCol  = lerpCol(strBase, C(248, 250, 255), (int)(spec * 255.0f));
                        float edgeAA = std::clamp((strHalfW - absD) * 1.85f, 0.0f, 1.0f);
                        blendPx(fb, px, y, strCol, (int)(edgeAA * 215.0f * (0.38f + 0.62f * pClamped)));
                    } else if (absD <= strHalfW + 1.8f) {
                        float sh = 1.0f - (absD - strHalfW) / 1.8f;
                        blendPx(fb, px, y, C(4, 6, 10), (int)(sh * 110.0f * pClamped));
                    }
                }
            }
        }

        // 3. Modern 3D Beveled Titanium & Neon Strikeline Nut Bar at HIT_Y
        int nutX0 = (W - BOT_W) / 2;
        gradRectV(fb, nutX0, HIT_Y - 8, BOT_W, 8, C(28, 36, 52), C(226, 232, 240));
        gradRectV(fb, nutX0, HIT_Y,     BOT_W, 8, C(226, 232, 240), C(18, 24, 36));
        hlineAlpha(fb, nutX0, nutX0 + BOT_W, HIT_Y - 1, 2, C(255, 255, 255), 185);
        hlineAlpha(fb, nutX0, nutX0 + BOT_W, HIT_Y - 9, 2, spActive ? C(56, 189, 248) : g_themeTrimPrimary, 140);
    }

    if (hwyTex) stbi_image_free(hwyTex);
}

// Live Highway Preview Renderer for Settings Screen (Cached in RAM for locked 60 FPS!)
static void drawHighwayPreviewCard(uint32_t* fb, int bx, int by, int bw, int bh, int skinIdx) {
    borderRect(fb, bx - 3, by - 3, bw + 6, bh + 6, 2, C(12, 20, 34), C(56, 189, 248));
    if (bw <= 0 || bh <= 0 || bw > 256 || bh > 280) return;

    static uint32_t s_cachedHwyPreview[256 * 280];
    static int s_cachedSkin = -1;
    static int s_cachedW = 0, s_cachedH = 0;

    if (s_cachedSkin != skinIdx || s_cachedW != bw || s_cachedH != bh) {
        s_cachedSkin = skinIdx;
        s_cachedW = bw;
        s_cachedH = bh;
        for (int dy = 0; dy < bh; dy++) {
            float v = (float)dy / (float)std::max(1, bh - 1);
            uint32_t* row = s_cachedHwyPreview + dy * bw;
            for (int dx = 0; dx < bw; dx++) {
                float u = (float)dx / (float)std::max(1, bw - 1);
                if (dx < 5 || dx >= bw - 5) {
                    if (skinIdx == 6) {
                        int q = (int)((1.0f - v) * 255.0f), t = (int)(v * 255.0f);
                        row[dx] = C(t, q, 220);
                    } else if (skinIdx == 7 || skinIdx == 11) {
                        row[dx] = C(244, 63, 165);
                    } else {
                        row[dx] = C(165, 178, 198);
                    }
                } else if (skinIdx == 5) {
                    bool chk = (((dx / 12) + (dy / 12)) & 1) != 0;
                    row[dx] = chk ? C(16, 28, 46) : C(10, 18, 32);
                } else {
                    row[dx] = sampleProceduralHighwaySkin(skinIdx, u, v);
                }
            }
            for (int s = 0; s < 5; s++) {
                int sx = (int)((s + 0.5f) * (bw / 5.0f));
                if (sx >= 5 && sx < bw - 5) row[sx] = lerpCol(row[sx], C(210, 220, 235), 110);
            }
        }
    }

    for (int dy = 0; dy < bh; dy++) {
        int py = by + dy;
        if ((unsigned)py >= (unsigned)H) continue;
        memcpy(fb + (size_t)py * W + bx, s_cachedHwyPreview + dy * bw, bw * sizeof(uint32_t));
    }
}

// ---------------------------------------------------------------- Authentic GH5 (gems_2c24bf1c.jpg & -QUwaFCzcCA) 3D Fret Receptor, Hit Flame & 3D Gem Renderers
static void drawCloneHeroReceptorProcedural(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t laneCol, uint32_t laneBright, bool isHeld, bool laneEnabled, bool isSustainedOrHit = false) {
    // 1. Pointed 3D Machined Metallic String-Entry Bracket at the Back of the Receptor Ring (matches gems_2c24bf1c.jpg)
    int brkTopY = std::max(0, (int)std::floor(cy - ry * 1.34f));
    int brkBotY = std::min(H - 1, (int)std::ceil(cy - ry * 0.66f));
    for (int py = brkTopY; py <= brkBotY; py++) {
        float t = (float)(py - brkTopY) / (float)std::max(1, brkBotY - brkTopY); // 0 at tip -> 1 at ring join
        float halfW = 3.8f + t * (rx * 0.38f);
        int xL = std::max(0, (int)std::floor(cx - halfW));
        int xR = std::min(W - 1, (int)std::ceil(cx + halfW));
        uint32_t* row = fb + (size_t)py * W;
        for (int px = xL; px <= xR; px++) {
            float dx = std::fabs((float)px - cx) / std::max(1.0f, halfW);
            uint32_t bCol;
            if (dx > 0.82f) {
                bCol = C(18, 22, 32);
            } else if (dx > 0.62f) {
                bCol = C(226, 234, 246); // Polished chrome bevel edge
            } else if (dx < 0.16f) {
                bCol = isHeld ? laneBright : C(148, 163, 184); // Center string channel
            } else {
                bCol = lerpCol(C(14, 18, 26), C(72, 84, 102), (int)((1.0f - dx) * 235.0f));
            }
            row[px] = bCol;
        }
    }

    // 2. High-Detail 3D Base Receptor Ring & Interior Bowl / Unpressed Machined Dome (matches gems_2c24bf1c.jpg)
    float maxRx = rx * 1.08f;
    float maxRy = ry * 1.15f;
    int x0 = std::max(0, (int)std::floor(cx - maxRx - 1.0f));
    int x1 = std::min(W - 1, (int)std::ceil(cx + maxRx + 1.0f));
    int y0 = std::max(0, (int)std::floor(cy - maxRy - 1.0f));
    int y1 = std::min(H - 1, (int)std::ceil(cy + maxRy + 3.0f));

    float invRx = 1.0f / std::max(1.0f, rx);
    float invRy = 1.0f / std::max(1.0f, ry);

    for (int py = y0; py <= y1; py++) {
        uint32_t* row = fb + (size_t)py * W;
        float ny = ((float)py + 0.5f - cy) * invRy;
        for (int px = x0; px <= x1; px++) {
            float nx = ((float)px + 0.5f - cx) * invRx;
            float r = (float)std::sqrt(nx * nx + ny * ny);
            if (r > 1.08f) continue;

            if (!laneEnabled) {
                if (r <= 1.0f) {
                    float aa = std::clamp((1.0f - r) * rx * 0.8f, 0.0f, 1.0f);
                    uint32_t c = (r > 0.72f) ? C(36, 40, 48) : C(16, 18, 24);
                    row[px] = lerpCol(row[px], c, (int)(aa * 255.0f));
                }
                continue;
            }

            float light = std::clamp((-nx * 0.38f - ny * 0.75f) + 0.36f, -0.85f, 1.0f);
            uint32_t outCol;
            int alpha = 255;

            if (r <= 0.54f) {
                float normCap = r / 0.54f;
                float domeZ = (float)std::sqrt(std::max(0.0f, 1.0f - normCap * normCap));
                if (isSustainedOrHit && !isHeld) {
                    // Active Glowing Plasma Bowl (like Yellow in gems_2c24bf1c.jpg)
                    float concentric = 0.5f + 0.5f * std::cos(normCap * 9.42477f);
                    uint32_t bowlCol = lerpCol(laneCol, laneBright, (int)(domeZ * 250.0f));
                    outCol = lerpCol(bowlCol, C(255, 255, 255), (int)((domeZ * domeZ * 0.78f + concentric * 0.22f) * 230.0f));
                } else {
                    // Unpressed Dark Convex Obsidian/Titanium Dome Cap with Neon Accent Ring & Specular Lobe
                    float ang = std::atan2(ny, nx);
                    float radialFlutes = 0.5f + 0.5f * std::cos(ang * 12.0f);
                    uint32_t darkCap = lerpCol(C(6, 9, 16), C(68, 82, 104), (int)(domeZ * 245.0f));
                    darkCap = lerpCol(darkCap, laneCol, (int)((1.0f - domeZ) * 65.0f));
                    darkCap = lerpCol(darkCap, C(110, 126, 148), (int)(radialFlutes * normCap * 54.0f));
                    float topSpec = std::max(0.0f, 1.0f - ((nx + 0.16f) * (nx + 0.16f) + (ny + 0.26f) * (ny + 0.26f)) * 3.8f);
                    float horizSheen = std::max(0.0f, 1.0f - std::fabs(ny + 0.06f) / 0.16f) * (1.0f - normCap * 0.42f);
                    outCol = lerpCol(darkCap, C(245, 248, 255), (int)(std::max(topSpec * 225.0f, horizSheen * 180.0f)));
                    if (normCap > 0.78f) {
                        float ledRing = (normCap - 0.78f) / 0.22f;
                        outCol = lerpCol(outCol, laneBright, (int)(ledRing * 155.0f));
                    }
                }
            } else if (r <= 0.58f) {
                // Crisp machined metallic chamfer rim around the inner dome
                outCol = isHeld ? laneBright : lerpCol(C(165, 180, 202), laneBright, 85);
            } else if (r <= 0.63f) {
                // Deep dark mechanical recess moat separating inner dome from white collar ring
                outCol = isSustainedOrHit ? lerpCol(C(18, 22, 30), laneCol, 165) : C(6, 8, 14);
            } else if (r <= 0.76f) {
                // Gleaming 3D Convex Bright White / Silver Inner Collar Ring (Green, Blue, Orange in gems_2c24bf1c.jpg)
                float wPos = (r - 0.63f) / 0.13f;
                float wArch = (float)std::sin(wPos * 3.14159265f);
                uint32_t ringBase = (isSustainedOrHit || isHeld)
                    ? lerpCol(C(215, 228, 245), laneBright, 135)
                    : C(204, 216, 234);
                outCol = lerpCol(ringBase, C(255, 255, 255), (int)(wArch * 252.0f));
                if (wPos < 0.15f || wPos > 0.85f) {
                    outCol = lerpCol(outCol, C(71, 85, 105), 110);
                }
            } else if (r <= 0.79f) {
                // Precision dark separation groove between white ring and colored outer bezel
                outCol = C(10, 14, 22);
            } else if (r <= 0.98f) {
                // Vivid Fret-Colored 3D Anodized Metallic Outer Bezel Ring (Green, Red, Yellow, Blue, Orange)
                float cPos = (r - 0.79f) / 0.19f;
                float cArch = (float)std::sin(cPos * 3.14159265f);
                uint32_t deepCol = lerpCol(C(8, 10, 16), laneCol, 155);
                outCol = lerpCol(deepCol, (isHeld || isSustainedOrHit) ? laneBright : laneCol, (int)((0.35f + 0.65f * cArch) * 255.0f));
                // Dual flank specular highlights + front crescent reflection
                float flankSpec = std::exp(-((std::fabs(nx) - 0.55f) * (std::fabs(nx) - 0.55f)) * 8.5f);
                outCol = lerpCol(outCol, laneBright, (int)(cArch * ( std::max(0.0f, light) * 0.62f + flankSpec * 0.45f ) * 215.0f));
                if (ny > 0.18f) {
                    outCol = lerpCol(outCol, C(255, 255, 255), (int)((ny - 0.18f) * cArch * 195.0f));
                }
            } else if (r <= 1.02f) {
                // Outer titanium chrome lip with anti-aliased edge
                outCol = lerpCol(C(30, 38, 52), laneBright, isHeld ? 160 : 55);
                float aa = std::clamp((1.02f - r) / 0.04f, 0.0f, 1.0f);
                alpha = (int)(aa * 255.0f);
            } else {
                float sh = std::clamp((1.08f - r) / 0.06f, 0.0f, 1.0f);
                outCol = isHeld ? laneCol : C(4, 6, 10);
                alpha = (int)(sh * (isHeld ? 135.0f : 185.0f));
            }

            if (alpha >= 254) row[px] = outCol;
            else if (alpha > 0) row[px] = lerpCol(row[px], outCol, alpha);
        }
    }

    // 3. PRESSED / HELD STATE: High-Detail 3D Popped-Up Turret Plunger (Matches pressed Red receptor in gems_2c24bf1c.jpg!)
    if (laneEnabled && isHeld) {
        float popLift = ry * 0.76f;       // Tall, unmistakable 3D pop-up lift
        float baseCy  = cy + ry * 0.06f;  // Turret base center inside receptor socket
        float topCy   = cy - popLift;     // Turret upper crown center
        float baseRx  = rx * 0.86f;
        float baseRy  = ry * 0.78f;
        float topRx   = rx * 0.54f;
        float topRy   = ry * 0.46f;

        // 3A. Dark ambient-occlusion socket moat inside the base receptor ring around the rising turret
        fillEllipseAA(fb, cx, baseCy + 2.0f, baseRx * 1.04f, baseRy * 1.02f, C(4, 6, 10), 210);

        int py0 = std::max(0, (int)std::floor(topCy - topRy - 14.0f));
        int py1 = std::min(H - 1, (int)std::ceil(baseCy + baseRy + 3.0f));
        int px0 = std::max(0, (int)std::floor(cx - baseRx - 2.0f));
        int px1 = std::min(W - 1, (int)std::ceil(cx + baseRx + 2.0f));

        uint32_t deepLaneCol   = lerpCol(C(10, 12, 18), laneCol, 120);
        uint32_t midLaneCol    = laneCol;
        uint32_t brightLaneCol = lerpCol(laneBright, C(255, 255, 255), 95);

        // 3B. Render 3D Popped-Up Turret Frustum with True Elliptical Perspective Bands & Machined Fluting
        for (int py = py0; py <= py1; py++) {
            uint32_t* row = fb + (size_t)py * W;
            for (int px = px0; px <= px1; px++) {
                float dx = (float)px + 0.5f - cx;
                if (std::fabs(dx) > baseRx) continue;

                float approxNx = std::clamp(dx / (baseRx * 0.74f), -1.0f, 1.0f);
                float frontArch = (float)std::sqrt(std::max(0.0f, 1.0f - approxNx * approxNx));

                float yBotCurve = baseCy + baseRy * (float)std::sqrt(std::max(0.0f, 1.0f - (dx / baseRx) * (dx / baseRx)));
                float clampedTopDx = std::clamp(dx / topRx, -1.0f, 1.0f);
                float yTopBack  = topCy - topRy * 0.72f * (float)std::sqrt(std::max(0.0f, 1.0f - clampedTopDx * clampedTopDx));

                if ((float)py > yBotCurve || (float)py < yTopBack) continue;

                float yTopFront = topCy + topRy * 0.85f * frontArch;
                float hFrac = (yBotCurve - (float)py) / std::max(1.0f, yBotCurve - yTopFront);

                float taperT = (hFrac <= 0.44f)
                    ? (hFrac * 0.18f)
                    : (0.079f + (std::clamp(hFrac, 0.44f, 1.15f) - 0.44f) * 1.30f);
                taperT = std::clamp(taperT, 0.0f, 1.0f);
                float curHalfW = baseRx + (topRx - baseRx) * taperT;
                float absDx = std::fabs(dx);
                if (absDx > curHalfW) continue;

                float nx = dx / std::max(1.0f, curHalfW);
                float cylZ = (float)std::sqrt(std::max(0.0f, 1.0f - nx * nx));
                float edgeAA = std::clamp((curHalfW - absDx) * 1.25f, 0.0f, 1.0f);

                float lobeL = std::exp(-((nx + 0.42f) * (nx + 0.42f)) * 12.5f);
                float lobeR = std::exp(-((nx - 0.44f) * (nx - 0.44f)) * 14.0f);
                float specLobe = std::max(lobeL, lobeR * 0.88f);
                float centerDark = std::exp(-(nx * nx) * 15.0f);
                float machRib = 0.5f + 0.5f * std::cos(nx * 22.0f);

                uint32_t surfCol;
                if (hFrac < 0.05f) {
                    surfCol = lerpCol(C(10, 12, 18), laneBright, (int)(cylZ * 140.0f));
                } else if (hFrac < 0.21f) {
                    float bandPos = (hFrac - 0.05f) / 0.16f;
                    float vArch = std::sin(bandPos * 3.14159265f);
                    surfCol = lerpCol(deepLaneCol, midLaneCol, (int)(cylZ * 255.0f));
                    surfCol = lerpCol(surfCol, brightLaneCol, (int)(specLobe * vArch * 225.0f));
                    surfCol = lerpCol(surfCol, C(14, 16, 22), (int)(centerDark * 95.0f));
                } else if (hFrac < 0.25f) {
                    surfCol = lerpCol(C(8, 10, 16), C(48, 56, 70), (int)(cylZ * 180.0f));
                } else if (hFrac <= 0.47f) {
                    float wBandPos = (hFrac - 0.25f) / 0.22f;
                    float wVertArch = std::sin(wBandPos * 3.14159265f);
                    uint32_t wEdge = C(148, 162, 182);
                    uint32_t wCore = C(242, 247, 255);
                    surfCol = lerpCol(wEdge, wCore, (int)(cylZ * 255.0f));
                    surfCol = lerpCol(surfCol, C(200, 212, 228), (int)((1.0f - machRib) * 42.0f));
                    surfCol = lerpCol(surfCol, C(255, 255, 255), (int)((specLobe * 0.7f + wVertArch * 0.3f) * 235.0f));
                } else if (hFrac < 0.51f) {
                    surfCol = lerpCol(C(8, 10, 16), deepLaneCol, (int)(cylZ * 175.0f));
                } else {
                    float conePos = std::clamp((hFrac - 0.51f) / 0.49f, 0.0f, 1.0f);
                    surfCol = lerpCol(deepLaneCol, midLaneCol, (int)((0.28f + 0.72f * cylZ) * 255.0f));
                    surfCol = lerpCol(surfCol, C(12, 14, 22), (int)(centerDark * 135.0f));
                    surfCol = lerpCol(surfCol, laneBright, (int)(specLobe * 245.0f));
                    surfCol = lerpCol(surfCol, C(255, 255, 255), (int)(specLobe * specLobe * 175.0f));
                    surfCol = lerpCol(surfCol, laneBright, (int)(machRib * cylZ * 28.0f));
                    if (conePos < 0.14f) {
                        float lipT = (1.0f - conePos / 0.14f) * cylZ;
                        surfCol = lerpCol(surfCol, C(255, 255, 255), (int)(lipT * 145.0f));
                    }
                    if (absDx > curHalfW - 2.2f) {
                        surfCol = lerpCol(surfCol, C(8, 10, 16), 175);
                    }
                }

                int alpha = (int)(edgeAA * 255.0f);
                row[px] = (alpha >= 252) ? surfCol : lerpCol(row[px], surfCol, alpha);
            }
        }

        // 3C. Sculpted Black Anodized Upper Collar Ring & Metallic Inner Bevel on Top of the Colored Cone
        fillEllipseAA(fb, cx, topCy,        topRx * 0.84f, topRy * 0.80f, C(6, 8, 14), 255);
        fillEllipseAA(fb, cx, topCy - 0.8f, topRx * 0.76f, topRy * 0.72f, C(52, 60, 74), 255);
        fillEllipseAA(fb, cx, topCy - 1.2f, topRx * 0.68f, topRy * 0.64f, C(10, 12, 18), 255);

        // 3D. Raised 3D White Cylindrical Plunger Button Cap on the Very Top (matches Red in gems_2c24bf1c.jpg)
        float capRx    = topRx * 0.58f;
        float capRy    = topRy * 0.52f;
        float capBaseY = topCy - 1.8f;
        float capTopY  = topCy - ry * 0.30f;

        int cPy0 = std::max(0, (int)std::floor(capTopY));
        int cPy1 = std::min(H - 1, (int)std::ceil(capBaseY + capRy + 1.0f));
        int cPx0 = std::max(0, (int)std::floor(cx - capRx - 2.0f));
        int cPx1 = std::min(W - 1, (int)std::ceil(cx + capRx + 2.0f));
        for (int py = cPy0; py <= cPy1; py++) {
            uint32_t* row = fb + (size_t)py * W;
            for (int px = cPx0; px <= cPx1; px++) {
                float dx = ((float)px + 0.5f - cx) / std::max(1.0f, capRx);
                float absDx = std::fabs(dx);
                if (absDx > 1.04f) continue;
                float cylArch = (float)std::sqrt(std::max(0.0f, 1.0f - std::min(1.0f, dx * dx)));
                float lowBound = capBaseY + capRy * cylArch;
                if ((float)py <= lowBound && (float)py >= capTopY) {
                    if (absDx > 0.94f || (float)py > lowBound - 1.4f) {
                        row[px] = C(24, 30, 42);
                    } else {
                        float spec = std::exp(-((dx + 0.28f) * (dx + 0.28f)) * 6.0f);
                        uint32_t wWall = lerpCol(C(162, 174, 192), C(242, 247, 255), (int)(cylArch * 255.0f));
                        row[px] = lerpCol(wWall, C(255, 255, 255), (int)(spec * 210.0f));
                    }
                }
            }
        }
        fillEllipseAA(fb, cx, capTopY,        capRx,         capRy,         C(148, 163, 184), 255);
        fillEllipseAA(fb, cx, capTopY - 0.5f, capRx * 0.92f, capRy * 0.90f, C(255, 255, 255), 255);
        fillEllipseAA(fb, cx, capTopY - 0.8f, capRx * 0.68f, capRy * 0.64f, C(226, 234, 246), 255);
        fillEllipseAA(fb, cx - capRx * 0.16f, capTopY - 1.4f, capRx * 0.44f, capRy * 0.36f, C(255, 255, 255), 255);
    }
}

// Pre-Baked Premultiplied 3D Fret Receptor Sprite Cache (5 Lanes x 4 States, 192x112 each)
// Captures 100% of the procedural 3D detail once on first use and blits in <0.04ms per frame!
static constexpr int RECEPTOR_SPR_W = 192;
static constexpr int RECEPTOR_SPR_H = 112;
static constexpr int RECEPTOR_ANCHOR_X = 96;
static constexpr int RECEPTOR_ANCHOR_Y = 60;
static uint32_t g_receptorSpriteCache[5][4][RECEPTOR_SPR_W * RECEPTOR_SPR_H];
static bool     g_receptorSpriteBaked[5][4] = {};

static int getLaneIndexFromColor(uint32_t c) {
    int r = (int)((c >> 16) & 0xFF);
    int g = (int)((c >> 8) & 0xFF);
    int b = (int)(c & 0xFF);
    if (g > 170 && r < 100 && b < 150) return 0; // Green
    if (r > 200 && g < 95)             return 1; // Red
    if (r > 210 && g > 170)            return 2; // Yellow
    if (b > 200 && r < 100)            return 3; // Blue
    if (r > 200 && g >= 95 && g <= 170) return 4; // Orange
    return -1;
}

static void drawCloneHeroReceptor(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t laneCol, uint32_t laneBright, bool isHeld, bool laneEnabled, bool isSustainedOrHit = false) {
    int laneIdx = getLaneIndexFromColor(laneCol);
    if (laneIdx >= 0 && std::fabs(rx - 78.12f) < 4.0f) {
        int stateIdx = !laneEnabled ? 3 : (isHeld ? 1 : (isSustainedOrHit ? 2 : 0));
        if (!g_receptorSpriteBaked[laneIdx][stateIdx]) {
            // Dual-background (black & white) exact premultiplied alpha capture using g_lyricStripPacked row stride W
            for (int sy = 0; sy < RECEPTOR_SPR_H; sy++) {
                uint32_t* row = g_lyricStripPacked + (size_t)sy * W;
                for (int sx = 0; sx < RECEPTOR_SPR_W; sx++) {
                    row[sx]       = C(0, 0, 0);
                    row[256 + sx] = C(255, 255, 255);
                }
            }
            drawCloneHeroReceptorProcedural(g_lyricStripPacked, (float)RECEPTOR_ANCHOR_X, (float)RECEPTOR_ANCHOR_Y,
                                            rx, ry, laneCol, laneBright, isHeld, laneEnabled, isSustainedOrHit);
            drawCloneHeroReceptorProcedural(g_lyricStripPacked, (float)(256 + RECEPTOR_ANCHOR_X), (float)RECEPTOR_ANCHOR_Y,
                                            rx, ry, laneCol, laneBright, isHeld, laneEnabled, isSustainedOrHit);

            uint32_t* dstSpr = g_receptorSpriteCache[laneIdx][stateIdx];
            for (int sy = 0; sy < RECEPTOR_SPR_H; sy++) {
                const uint32_t* row = g_lyricStripPacked + (size_t)sy * W;
                for (int sx = 0; sx < RECEPTOR_SPR_W; sx++) {
                    uint32_t pB = row[sx];
                    uint32_t pW = row[256 + sx];
                    int invA = ((int)((pW >> 16) & 0xFF) - (int)((pB >> 16) & 0xFF) +
                                (int)((pW >> 8)  & 0xFF) - (int)((pB >> 8)  & 0xFF) +
                                (int)(pW & 0xFF)         - (int)(pB & 0xFF)) / 3;
                    invA = std::clamp(invA, 0, 255);
                    dstSpr[sy * RECEPTOR_SPR_W + sx] = ((uint32_t)invA << 24) | (pB & 0x00FFFFFFu);
                }
            }
            g_receptorSpriteBaked[laneIdx][stateIdx] = true;
            g_cachedLyricActiveIdx = -999; // Force lyric strip cache refresh
        }

        const uint32_t* spr = g_receptorSpriteCache[laneIdx][stateIdx];
        int dstX0 = (int)std::round(cx) - RECEPTOR_ANCHOR_X;
        int dstY0 = (int)std::round(cy) - RECEPTOR_ANCHOR_Y;
        int sx0 = std::max(0, -dstX0);
        int sx1 = std::min(RECEPTOR_SPR_W, W - dstX0);
        if (sx0 >= sx1) return;

        for (int sy = 0; sy < RECEPTOR_SPR_H; sy++) {
            int py = dstY0 + sy;
            if ((unsigned)py >= (unsigned)H) continue;
            uint32_t* dstRow = fb + (size_t)py * W;
            const uint32_t* srcRow = spr + (size_t)sy * RECEPTOR_SPR_W;
            for (int sx = sx0; sx < sx1; sx++) {
                uint32_t sp = srcRow[sx];
                uint32_t invA = sp >> 24;
                if (invA == 255) continue;
                int px = dstX0 + sx;
                if (invA == 0) {
                    dstRow[px] = 0xFF000000u | sp;
                } else {
                    uint32_t d = dstRow[px];
                    uint32_t rb = (((d & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu;
                    uint32_t g  = (((d & 0x0000FF00u) * invA) >> 8) & 0x0000FF00u;
                    dstRow[px] = (0xFF000000u | sp) + (rb | g);
                }
            }
        }
        return;
    }

    drawCloneHeroReceptorProcedural(fb, cx, cy, rx, ry, laneCol, laneBright, isHeld, laneEnabled, isSustainedOrHit);
}

// Crisp 3D 10-Facet Anti-Aliased 5-Pointed Star Renderer using Pre-Baked 128x128 LUTs (Zero Per-Pixel Trig/Raycast!)
static void drawSmallStarAA(uint32_t* fb, float cx, float cy, float outerR, uint32_t fillCol, uint32_t brightCol, bool isEarned = true) {
    if (outerR <= 1.2f) return;
    if (!g_starLutsInitialized) initStarLookups();

    uint32_t specWhite = lerpCol(brightCol, C(255, 255, 255), 215);
    uint32_t deepFacet = lerpCol(C(24, 16, 6), fillCol, 135);
    uint32_t shadePal[32];
    for (int s = 0; s < 32; s++) {
        int shadeVal = s * 8 + 4;
        if (!isEarned) {
            shadePal[s] = (shadeVal >= 210) ? C(82, 104, 138) : C(14, 20, 34);
        } else if (shadeVal >= 248) {
            shadePal[s] = specWhite;
        } else if (shadeVal >= 200) {
            shadePal[s] = lerpCol(brightCol, specWhite, ((shadeVal - 200) * 255) / 55);
        } else if (shadeVal >= 130) {
            shadePal[s] = lerpCol(fillCol, brightCol, ((shadeVal - 130) * 255) / 70);
        } else {
            shadePal[s] = lerpCol(deepFacet, fillCol, (shadeVal * 255) / 130);
        }
    }
    uint32_t rimEdgeCol = isEarned ? lerpCol(brightCol, C(255, 255, 255), 165) : C(72, 92, 124);
    uint32_t darkOutlineCol = isEarned ? C(8, 10, 16) : C(10, 14, 24);

    // g_goldStarLut has reference outerR = 55.0f centered at (64, 64) with codes:
    //   0 = outside, 1 = outer glow aura, 2 = dark obsidian contour, 3 = 3D beveled rim, 4/5 = 10-facet star body
    float scaleToLut = 55.0f / outerR;
    int stepFixed = (int)(scaleToLut * 65536.0f);
    int rInt = (int)std::ceil(outerR * 1.22f);
    int icx = (int)std::round(cx);
    int icy = (int)std::round(cy);

    int x0 = std::max(0, icx - rInt);
    int x1 = std::min(W - 1, icx + rInt);
    int y0 = std::max(0, icy - rInt);
    int y1 = std::min(H - 1, icy + rInt);

    int uStartFixed = (64 << 16) + (x0 - icx) * stepFixed;

    for (int py = y0; py <= y1; py++) {
        int lutY = (64 + (((py - icy) * stepFixed) >> 16));
        if ((unsigned)lutY >= 128u) continue;
        const uint8_t* covRow = g_goldStarLut[lutY];
        const uint8_t* shRow  = g_goldStarShadeLut[lutY];
        uint32_t* dstRow = fb + (size_t)py * W;

        int uFixed = uStartFixed;
        for (int px = x0; px <= x1; px++, uFixed += stepFixed) {
            int lutX = uFixed >> 16;
            if ((unsigned)lutX >= 128u) continue;
            uint8_t code = covRow[lutX];
            if (!code) continue;

            if (code >= 4) {
                dstRow[px] = shadePal[shRow[lutX] >> 3];
            } else if (code == 3) {
                dstRow[px] = rimEdgeCol;
            } else if (code == 2) {
                dstRow[px] = lerpCol(dstRow[px], darkOutlineCol, 185);
            } else if (code == 1 && isEarned) {
                dstRow[px] = lerpCol(dstRow[px], brightCol, 65);
            }
        }
    }
}

// Electric Cyan Star Sparks & Upward Lightning Arc at the Receptor Base (Matches Yellow & Red in gems_2c24bf1c.jpg)
static void drawSustainActiveFlare(uint32_t* fb, float cx, float cy, double now, bool spActive, uint32_t laneCol, uint32_t laneBright, float whammyAmt = 0.0f) {
    float pulse = 0.90f + 0.10f * fastSin((float)(now * 48.0)) + whammyAmt * 0.18f;
    uint32_t glowCol  = spActive ? C(56, 189, 248) : laneBright;
    uint32_t outerCol = spActive ? C(2, 132, 199)  : laneCol;

    // 1. Glowing Contact Bowl Plasma right inside the receptor
    fillEllipseAA(fb, cx, cy - 2.0f, 38.0f * pulse, 15.0f * pulse, outerCol, 155);
    fillEllipseAA(fb, cx, cy - 4.0f, 25.0f * pulse, 10.5f * pulse, glowCol,  225);
    fillEllipseAA(fb, cx, cy - 5.0f, 14.0f * pulse, 6.0f * pulse,  C(255, 255, 255), 255);

    // 2. Electric Cyan-White Upward Lightning Arc along the Guitar String (matches Red & Yellow in gems_2c24bf1c.jpg)
    int arcH = 74;
    for (int dy = 0; dy < arcH; dy++) {
        int py = (int)cy - 6 - dy;
        if ((unsigned)py >= (unsigned)H) continue;
        float frac = (float)dy * (1.0f / 74.0f);
        float wave = fastSin((float)now * 62.0f - frac * 11.0f) * (3.5f * (1.0f - frac * 0.5f));
        float ax = cx + wave;
        float halfW = (1.0f - frac * 0.75f) * 4.2f;
        int xL = std::max(0, (int)std::floor(ax - halfW));
        int xR = std::min(W - 1, (int)std::ceil(ax + halfW));
        uint32_t* row = fb + (size_t)py * W;
        float invHalfW = 1.0f / std::max(0.5f, halfW);
        for (int px = xL; px <= xR; px++) {
            float d = std::fabs((float)px - ax) * invHalfW;
            uint32_t c = (d < 0.42f) ? C(255, 255, 255) : C(56, 189, 248);
            int a = (int)((1.0f - d) * (1.0f - frac * 0.65f) * 235.0f);
            row[px] = lerpCol(row[px], c, a);
        }
    }

    // 3. Crisp 5-Pointed Electric Cyan Star Sparks around the Receptor Rim (matches the blue star sparks in gems_2c24bf1c.jpg)
    float t = (float)now * 16.0f;
    for (int s = 0; s < 3; s++) {
        float phase = (float)std::fmod(now * (3.2 + s * 0.55) + s * 0.33, 1.0);
        float side = (s == 0) ? -1.0f : (s == 1) ? 0.15f : 0.85f;
        float sx = cx + side * (22.0f + phase * 18.0f) + fastSin(t + s * 2.1f) * 3.0f;
        float sy = cy - 12.0f - phase * 22.0f;
        float starR = (1.0f - phase * 0.45f) * 9.5f;
        drawSmallStarAA(fb, sx, sy, starR, C(224, 242, 254), C(14, 165, 233));
    }
}

// GH5 (-QUwaFCzcCA) Hit Flame: Slightly larger height & width, lasts slightly longer (0.38s), shoots upward and disappears!
static void drawReceptorHitFlame(uint32_t* fb, float cx, float cy, double ageSec, bool spActive,
                                 uint32_t laneCol = C(245, 158, 11), uint32_t laneBright = C(254, 240, 138),
                                 double now = 0.0, int laneIdx = 0) {
    const double maxDur = 0.38;
    if (ageSec < 0.0 || ageSec > maxDur) return;
    float progress = (float)(ageSec / maxDur); // 0.0 -> 1.0
    float life = 1.0f - progress;

    // Continuous turbulence phase so rapid note streams never look static
    float contT = (float)((now > 0.0 ? now : ageSec) * 40.0 + laneIdx * 2.37);

    // Enlarged flame plume height (~198px peak) + smooth upward-shooting liftoff trajectory!
    float shootLift = progress * progress * 82.0f;
    float plumeSpan = (198.0f * (0.45f + 0.55f * fastSin(progress * 2.25f))) * (0.68f + 0.32f * life);

    // 1. Initial Hit Flash & Electric Cyan Star Sparks right inside the receptor (first 0.16s)
    if (ageSec < 0.16) {
        float flashLife = 1.0f - (float)(ageSec / 0.16);
        fillEllipseAA(fb, cx, cy - 2.0f, 52.0f * flashLife + 14.0f, 21.0f * flashLife + 7.0f,
                      spActive ? C(56, 189, 248) : laneBright, (int)(flashLife * 225.0f));
        fillEllipseAA(fb, cx, cy - 4.0f, 32.0f * flashLife + 9.0f,  13.0f * flashLife + 4.5f,
                      C(255, 255, 255), (int)(flashLife * 255.0f));
        drawSmallStarAA(fb, cx - 28.0f * (1.1f - flashLife * 0.3f), cy - 14.0f - (1.0f - flashLife) * 16.0f,
                        9.5f * flashLife + 2.0f, C(224, 242, 254), C(14, 165, 233));
        drawSmallStarAA(fb, cx + 26.0f * (1.1f - flashLife * 0.3f), cy - 16.0f - (1.0f - flashLife) * 18.0f,
                        8.5f * flashLife + 2.0f, C(224, 242, 254), C(14, 165, 233));
    }

    // Bottom of the flame detaches from the receptor and shoots upward as it dissipates
    int yBottom = (int)(cy + 3.0f - shootLift);
    int yTop = std::max(0, (int)(yBottom - plumeSpan));
    if (yBottom <= yTop) return;

    uint32_t coreCol  = C(255, 255, 255);
    uint32_t innerCol = spActive ? C(186, 230, 253) : C(254, 240, 138);
    uint32_t midCol   = spActive ? C(56, 189, 248)  : lerpCol(C(250, 204, 21), laneBright, 115);
    uint32_t edgeCol  = spActive ? C(2, 132, 199)   : lerpCol(C(234, 88, 12), laneCol, 125);

    float invPlumeSpan = 1.0f / std::max(1.0f, plumeSpan);

    // 2. Upward-Shooting 3-Tongue Flame Plume (Wider & Taller)
    for (int y = yBottom; y >= yTop; y--) {
        if ((unsigned)y >= (unsigned)H) continue;
        float frac = (float)(yBottom - y) * invPlumeSpan; // 0 at rising base -> 1 at tip
        if (frac < 0.0f || frac > 1.0f) continue;

        float bottomPinch = (progress > 0.28f && frac < 0.24f)
            ? std::clamp(frac * 4.16667f + (1.0f - progress), 0.18f, 1.0f)
            : 1.0f;

        float scroll1 = frac * 10.5f - contT * 1.55f;
        float scroll2 = frac * 16.0f - contT * 2.20f;

        float tongueCx[3] = {
            cx - (12.0f + 16.0f * frac) + fastSin(scroll1 + 0.8f) * (12.0f * frac),
            cx + fastCos(scroll2) * (9.5f * frac),
            cx + (12.0f + 16.0f * frac) + fastCos(scroll1 + 2.1f) * (12.0f * frac)
        };
        float mainTaper = (1.0f - frac * 0.82f) * life * bottomPinch;
        float sideLife  = std::max(0.0f, 1.0f - frac * 1.12f) * life * bottomPinch;
        float tongueW[3] = {
            27.0f * sideLife,
            43.0f * mainTaper,
            27.0f * sideLife
        };

        int minPx = std::max(0, (int)(cx - 88.0f));
        int maxPx = std::min(W - 1, (int)(cx + 88.0f));
        uint32_t* row = fb + (size_t)y * W;

        for (int tIdx = 0; tIdx < 3; tIdx++) {
            float tw = tongueW[tIdx];
            if (tw <= 1.0f) continue;
            float tcx = tongueCx[tIdx];
            int sL = std::max(minPx, (int)(tcx - tw));
            int sR = std::min(maxPx, (int)(tcx + tw));
            float invTw = 1.0f / tw;

            for (int px = sL; px <= sR; px++) {
                float dx = std::fabs((float)px - tcx) * invTw;
                if (dx >= 1.0f) continue;
                float heat = (1.0f - dx * dx) * (1.0f - frac * 0.58f);
                uint32_t c;
                int alpha;
                if (heat > 0.64f) {
                    c = coreCol;
                    alpha = (int)(life * 255.0f);
                } else if (heat > 0.42f) {
                    c = innerCol;
                    alpha = (int)(life * 245.0f);
                } else if (heat > 0.20f) {
                    c = midCol;
                    alpha = (int)(heat * 3.2f * life * 235.0f);
                } else {
                    c = edgeCol;
                    alpha = (int)((1.0f - dx) * life * 195.0f);
                }
                alpha = std::clamp(alpha, 0, 255);
                row[px] = (alpha >= 250) ? c : lerpCol(row[px], c, alpha);
            }
        }
    }

    // 3. 12 Upward-Shooting Embers that Rise with the Burst and Vanish
    for (int s = 0; s < 12; s++) {
        float spkFrac = std::clamp(progress * (1.04f + (s % 4) * 0.16f), 0.0f, 1.0f);
        float spreadDir = ((s & 1) ? 1.0f : -1.0f) * (6.0f + (s % 5) * 4.8f);
        float sx = cx + spreadDir * spkFrac + fastSin(contT * 0.6f + s * 1.4f) * 6.0f * spkFrac;
        float sy = cy - shootLift - spkFrac * (plumeSpan + 34.0f);
        float sRad = (1.0f - spkFrac) * 3.8f * life + 0.8f;
        int sAlpha = (int)((1.0f - spkFrac) * life * 245.0f);
        if (sAlpha > 8) {
            uint32_t spkCol = (s % 3 == 0) ? C(255, 255, 255) : (spActive ? C(125, 211, 252) : C(253, 224, 71));
            fillEllipseAA(fb, sx, sy, sRad, sRad, spkCol, sAlpha);
        }
    }
}

// Authentic GH5 (-QUwaFCzcCA) 3D Note Gem Procedural Generator:
static void drawCloneHeroGemProcedural(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t laneCol, bool isHopo, bool isStarPower, bool isMissed) {
    uint32_t bodyCol = isMissed ? C(68, 72, 82) : laneCol;
    uint32_t brightBody = lerpCol(bodyCol, C(255, 255, 255), 165);
    uint32_t darkBody   = lerpCol(C(6, 8, 14), bodyCol, 95);

    // 1. Subtle Fretboard Floor Underglow & HOPO / Star Power Corona (Matches GH5 -QUwaFCzcCA)
    if (!isMissed) {
        if (isStarPower) {
            fillEllipseAA(fb, cx, cy + ry * 0.10f, rx * 1.38f, ry * 1.32f, C(14, 165, 233), 85);
            drawStarPowerWingsAA(fb, cx, cy + ry * 0.04f, rx * 1.12f, ry * 1.12f, bodyCol, C(165, 243, 252));
        } else if (isHopo) {
            fillEllipseAA(fb, cx, cy - ry * 0.08f, rx * 1.24f, ry * 1.22f, C(255, 255, 255), 95);
            fillEllipseAA(fb, cx, cy,             rx * 1.14f, ry * 1.12f, brightBody, 115);
        }
    }

    float maxRx = rx * 1.10f;
    float maxRy = ry * 1.22f;
    int x0 = std::max(0, (int)std::floor(cx - maxRx - 1.0f));
    int x1 = std::min(W - 1, (int)std::ceil(cx + maxRx + 1.0f));
    int y0 = std::max(0, (int)std::floor(cy - maxRy - 1.0f));
    int y1 = std::min(H - 1, (int)std::ceil(cy + maxRy + 3.0f));

    float invRx = 1.0f / std::max(1.0f, rx);
    float invRy = 1.0f / std::max(1.0f, ry);

    for (int py = y0; py <= y1; py++) {
        uint32_t* row = fb + (size_t)py * W;
        float ny = ((float)py + 0.5f - cy) * invRy;

        float capNy  = (ny + 0.24f) / 0.58f;
        float domeNy = (ny + 0.10f) / 0.86f;
        float baseNy = (ny - 0.14f) / 0.92f;

        for (int px = x0; px <= x1; px++) {
            float nx = ((float)px + 0.5f - cx) * invRx;
            float capR  = (float)std::sqrt((nx * 1.05f) * (nx * 1.05f) + capNy * capNy);
            float domeR = (float)std::sqrt(nx * nx + domeNy * domeNy);
            float baseR = (float)std::sqrt(nx * nx + baseNy * baseNy);

            if (domeR > 1.0f && baseR > 1.06f) continue;

            uint32_t outCol;
            int alpha = 255;

            float capInner = isHopo ? 0.64f : 0.50f;
            float blackCollarOuter = isHopo ? 0.74f : 0.62f;

            if (capR <= capInner) {
                float normCap = capR / capInner;
                float z = (float)std::sqrt(std::max(0.0f, 1.0f - normCap * normCap));
                if (isMissed) {
                    outCol = lerpCol(C(95, 100, 112), C(160, 168, 180), (int)(z * 255.0f));
                } else if (isStarPower) {
                    uint32_t spCrown = lerpCol(C(186, 248, 255), C(255, 255, 255), (int)(std::clamp(z * 1.25f, 0.0f, 1.0f) * 255.0f));
                    outCol = spCrown;
                } else if (isHopo) {
                    outCol = lerpCol(C(240, 250, 255), C(255, 255, 255), (int)(std::clamp(z * 1.3f, 0.0f, 1.0f) * 255.0f));
                } else {
                    uint32_t topWhite = lerpCol(C(220, 228, 242), C(255, 255, 255), (int)(z * 255.0f));
                    if (normCap > 0.80f) {
                        topWhite = lerpCol(topWhite, brightBody, (int)((normCap - 0.80f) / 0.20f * 135.0f));
                    }
                    outCol = topWhite;
                }
            } else if (capR <= blackCollarOuter && domeR <= 0.90f) {
                if (isHopo && !isMissed) {
                    float glowT = 1.0f - (capR - capInner) / (blackCollarOuter - capInner);
                    outCol = lerpCol(C(20, 28, 42), isStarPower ? C(125, 211, 252) : C(255, 255, 255), (int)(glowT * 220.0f));
                } else {
                    outCol = C(8, 10, 16);
                }
            } else if (domeR <= 0.92f) {
                float absX = std::fabs(nx);
                float flankLobe = std::sin(std::clamp((absX - 0.08f) / 0.72f, 0.0f, 1.0f) * 3.14159265f);
                float centerDarkBand = std::max(0.0f, 1.0f - absX / 0.16f);

                outCol = lerpCol(darkBody, bodyCol, (int)((0.38f + 0.62f * flankLobe) * 255.0f));
                if (!isMissed) {
                    outCol = lerpCol(outCol, brightBody, (int)(flankLobe * flankLobe * 225.0f));
                    float specCrescent = std::max(0.0f, 1.0f - std::fabs(domeR - 0.76f) / 0.12f) * flankLobe;
                    outCol = lerpCol(outCol, C(255, 255, 255), (int)(specCrescent * 145.0f));
                    if (isHopo || isStarPower) {
                        float upperGlow = std::clamp((-domeNy + 0.48f) * 0.90f, 0.0f, 1.0f);
                        outCol = lerpCol(outCol, C(255, 255, 255), (int)(upperGlow * 175.0f));
                    }
                }
                if (centerDarkBand > 0.0f && ny > -0.15f) {
                    outCol = lerpCol(outCol, C(10, 12, 20), (int)(centerDarkBand * 155.0f));
                }
                if (domeR > 0.85f) {
                    float seamT = (domeR - 0.85f) / 0.07f;
                    outCol = lerpCol(outCol, C(12, 16, 24), (int)(seamT * 215.0f));
                }
            } else if (baseR <= 1.03f) {
                float baseShade = std::clamp(0.82f - std::fabs(nx) * 0.22f, 0.0f, 1.0f);
                outCol = isMissed
                    ? C(95, 100, 110)
                    : lerpCol(isStarPower ? C(125, 211, 252) : C(196, 208, 226), C(255, 255, 255), (int)(baseShade * 255.0f));
                if (baseR > 0.95f) {
                    float aa = std::clamp((1.03f - baseR) / 0.08f, 0.0f, 1.0f);
                    alpha = (int)(aa * 255.0f);
                }
            } else {
                float sh = std::clamp((1.06f - baseR) / 0.03f, 0.0f, 1.0f);
                outCol = C(4, 6, 12);
                alpha = (int)(sh * 165.0f);
            }

            if (alpha >= 254) row[px] = outCol;
            else if (alpha > 0) row[px] = lerpCol(row[px], outCol, alpha);
        }
    }
}

// Pre-Baked Premultiplied 3D Note Gem Sprite Cache (7 Palettes x 2 HOPO x 2 StarPower = 28 Sprites, 128x88 each)
// Eliminates all per-pixel sqrt/sin calls across 35+ highway notes for locked 60fps gameplay!
static constexpr int GEM_SPR_W = 128;
static constexpr int GEM_SPR_H = 88;
static constexpr int GEM_ANCHOR_X = 64;
static constexpr int GEM_ANCHOR_Y = 44;
static constexpr float GEM_REF_RX = 40.0f;
static constexpr float GEM_REF_RY = 20.6f;
static uint32_t g_gemSpriteCache[7][2][2][GEM_SPR_W * GEM_SPR_H];
static bool     g_gemSpriteBaked[7][2][2] = {};

static int getGemPaletteIndex(uint32_t laneCol, bool isMissed) {
    if (isMissed) return 6;
    int l = getLaneIndexFromColor(laneCol);
    if (l >= 0) return l;
    return 5; // Star Power Cyan
}

static void drawCloneHeroGem(uint32_t* fb, float cx, float cy, float rx, float ry, uint32_t laneCol, bool isHopo, bool isStarPower, bool isMissed) {
    int palIdx  = getGemPaletteIndex(laneCol, isMissed);
    int hopoIdx = isHopo ? 1 : 0;
    int spIdx   = (isStarPower && !isMissed) ? 1 : 0;

    if (!g_gemSpriteBaked[palIdx][hopoIdx][spIdx]) {
        for (int sy = 0; sy < GEM_SPR_H; sy++) {
            uint32_t* row = g_lyricStripPacked + (size_t)sy * W;
            for (int sx = 0; sx < GEM_SPR_W; sx++) {
                row[sx]       = C(0, 0, 0);
                row[256 + sx] = C(255, 255, 255);
            }
        }
        drawCloneHeroGemProcedural(g_lyricStripPacked, (float)GEM_ANCHOR_X, (float)GEM_ANCHOR_Y,
                                   GEM_REF_RX, GEM_REF_RY, laneCol, isHopo, isStarPower, isMissed);
        drawCloneHeroGemProcedural(g_lyricStripPacked, (float)(256 + GEM_ANCHOR_X), (float)GEM_ANCHOR_Y,
                                   GEM_REF_RX, GEM_REF_RY, laneCol, isHopo, isStarPower, isMissed);

        uint32_t* dstSpr = g_gemSpriteCache[palIdx][hopoIdx][spIdx];
        for (int sy = 0; sy < GEM_SPR_H; sy++) {
            const uint32_t* row = g_lyricStripPacked + (size_t)sy * W;
            for (int sx = 0; sx < GEM_SPR_W; sx++) {
                uint32_t pB = row[sx];
                uint32_t pW = row[256 + sx];
                int invA = ((int)((pW >> 16) & 0xFF) - (int)((pB >> 16) & 0xFF) +
                            (int)((pW >> 8)  & 0xFF) - (int)((pB >> 8)  & 0xFF) +
                            (int)(pW & 0xFF)         - (int)(pB & 0xFF)) / 3;
                invA = std::clamp(invA, 0, 255);
                dstSpr[sy * GEM_SPR_W + sx] = ((uint32_t)invA << 24) | (pB & 0x00FFFFFFu);
            }
        }
        g_gemSpriteBaked[palIdx][hopoIdx][spIdx] = true;
        g_cachedLyricActiveIdx = -999;
    }

    const uint32_t* spr = g_gemSpriteCache[palIdx][hopoIdx][spIdx];
    float scaleX = std::max(0.15f, rx / GEM_REF_RX);
    float scaleY = std::max(0.15f, ry / GEM_REF_RY);
    int stepU = (int)((GEM_REF_RX / std::max(2.0f, rx)) * 65536.0f);
    int stepV = (int)((GEM_REF_RY / std::max(2.0f, ry)) * 65536.0f);

    float halfSpanX = (GEM_ANCHOR_X - 1.0f) * scaleX;
    float halfSpanY = (GEM_ANCHOR_Y - 1.0f) * scaleY;
    int x0 = std::max(0, (int)std::floor(cx - halfSpanX));
    int x1 = std::min(W - 1, (int)std::ceil(cx + halfSpanX));
    int y0 = std::max(0, (int)std::floor(cy - halfSpanY));
    int y1 = std::min(H - 1, (int)std::ceil(cy + halfSpanY));

    int uStartFixed = (GEM_ANCHOR_X << 16) + (int)(((float)x0 + 0.5f - cx) * (float)stepU);
    int vFixed      = (GEM_ANCHOR_Y << 16) + (int)(((float)y0 + 0.5f - cy) * (float)stepV);

    for (int py = y0; py <= y1; py++, vFixed += stepV) {
        int sy = vFixed >> 16;
        if ((unsigned)sy >= (unsigned)GEM_SPR_H) continue;
        const uint32_t* srcRow = spr + (size_t)sy * GEM_SPR_W;
        uint32_t* dstRow = fb + (size_t)py * W;

        int uFixed = uStartFixed;
        for (int px = x0; px <= x1; px++, uFixed += stepU) {
            int sx = uFixed >> 16;
            if ((unsigned)sx >= (unsigned)GEM_SPR_W) continue;
            uint32_t sp = srcRow[sx];
            uint32_t invA = sp >> 24;
            if (invA == 255) continue;
            if (invA == 0) {
                dstRow[px] = 0xFF000000u | sp;
            } else {
                uint32_t d = dstRow[px];
                uint32_t rb = (((d & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu;
                uint32_t g  = (((d & 0x0000FF00u) * invA) >> 8) & 0x0000FF00u;
                dstRow[px] = (0xFF000000u | sp) + (rb | g);
            }
        }
    }
}

// High-Resolution 3D Cylindrical Neon Open Note Bar Renderer (Spans all 5 lanes with Chrome End-Caps & Plasma Core)
static void drawOpenNoteBar3D(uint32_t* fb, int curX0, int curW, int curY, double np, bool isStarPower, bool isMissed) {
    int bh = std::max(10, (int)(22.0 * np));
    int halfH = bh / 2;
    int x0 = std::max(0, curX0 + 4);
    int x1 = std::min(W - 1, curX0 + curW - 4);
    int capW = std::max(8, (int)(18.0 * np));

    uint32_t baseCol   = isMissed ? C(68, 72, 82) : (isStarPower ? C(14, 165, 233) : C(168, 85, 247));
    uint32_t brightCol = isMissed ? C(110, 116, 128) : (isStarPower ? C(125, 211, 252) : C(233, 213, 255));

    // Fretboard floor glow under the open bar
    if (!isMissed) {
        for (int gy = std::max(0, curY - halfH - 6); gy <= std::min(H - 1, curY + halfH + 8); gy++) {
            int distY = std::abs(gy - curY);
            if (distY > halfH) {
                int a = ((halfH + 8 - distY) * 85) / 8;
                hlineAlpha(fb, x0, x1, gy, 1, baseCol, std::clamp(a, 0, 255));
            }
        }
    }

    for (int py = std::max(0, curY - halfH); py <= std::min(H - 1, curY + halfH); py++) {
        float ny = (float)(py - curY) / (float)std::max(1, halfH); // -1..+1
        float cyl = (float)std::sqrt(std::max(0.0f, 1.0f - ny * ny));
        uint32_t tubeCol = lerpCol(C(18, 12, 34), baseCol, (int)(cyl * 255.0f));
        if (!isMissed) {
            tubeCol = lerpCol(tubeCol, brightCol, (int)(cyl * cyl * 215.0f));
            if (std::fabs(ny + 0.18f) < 0.28f) {
                float coreT = 1.0f - (float)std::fabs(ny + 0.18f) / 0.28f;
                tubeCol = lerpCol(tubeCol, C(255, 255, 255), (int)(coreT * 245.0f));
            }
        }
        uint32_t chromeCol = lerpCol(C(32, 38, 52), C(240, 246, 255), (int)(cyl * 255.0f));
        uint32_t* row = fb + (size_t)py * W;
        for (int px = x0; px <= x1; px++) {
            bool isEndCap = (px - x0 < capW) || (x1 - px < capW);
            row[px] = isEndCap ? chromeCol : tubeCol;
        }
    }
}

// ---------------------------------------------------------------- Song Catalog, .OPUS/.OGG/.WAV Audio & Album Art Loader
struct SongEntry {
    std::string dir;
    std::string prefix;
    std::string title;
    std::string artist;
    std::string album;
    std::string genre;
    std::string year;
    std::string charter;
    std::string lengthStr;
    std::string albumArtPath;
    std::string audioFormatLabel = "OGG";
    std::vector<std::string> audioStemPaths;
    int diffNoteCounts[4] = {0, 0, 0, 0};
    bool hasOwnVideo = false;
    double delaySec = 0.0;
    double startOffsetSec = 0.0;
    bool isChapterEntry = false;
    std::vector<Section> chapters;
    int playCount = 0;
    int64_t lastPlayedSeq = 0;
    int64_t downloadedAt = 0;
    int bestScore = 0;
    int bestStars = 0;     // Starts at 0 until the player finishes the song!
    int bestStreak = 0;    // Highest note streak earned on this song
    int bestAccuracy = 0;  // Best note accuracy percentage (0..100)
    bool isFullCombo = false;

    std::string statKey() const { return dir + prefix + title; }
    std::string iniPath() const { return dir + prefix + "song.ini"; }
    std::string midPath() const { return dir + prefix + "notes.mid"; }
    std::string chartPath() const { return dir + prefix + "notes.chart"; }
    std::string oggPath() const {
        if (!audioStemPaths.empty()) return audioStemPaths[0];
        return dir + prefix + "song.ogg";
    }
    std::string folder() const { return dir; }
};

enum SongSortMode {
    SORT_AZ                  = 0,
    SORT_RECENTLY_DOWNLOADED = 1,
    SORT_LAST_PLAYED         = 2,
    SORT_MOST_PLAYED         = 3
};

static int g_songSortMode = SORT_AZ;
static const char* g_songSortNames[4] = {
    "A-Z ALPHABETICAL",
    "RECENTLY DOWNLOADED",
    "LAST PLAYED",
    "MOST PLAYED"
};

struct SongPlayStat {
    int playCount = 0;
    int64_t lastPlayedSeq = 0;
    int64_t downloadedAt = 0;
    int bestScore = 0;
    int bestStars = 0;
    int bestStreak = 0;
    int bestAccuracy = 0;
    bool isFullCombo = false;
};
static std::map<std::string, SongPlayStat> g_songStatsMap;
static int64_t g_playSeqCounter = 1;

static void loadSongPlayStats() {
    g_songStatsMap.clear();
    FILE* f = fopen("/data/GH/song_stats.ini", "rb");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        std::vector<std::string> parts;
        char* cur = line;
        while (cur) {
            char* bar = strchr(cur, '|');
            if (bar) {
                *bar = '\0';
                parts.push_back(trimStr(cur));
                cur = bar + 1;
            } else {
                parts.push_back(trimStr(cur));
                break;
            }
        }
        if (parts.size() >= 3 && !parts[0].empty()) {
            SongPlayStat st;
            st.playCount     = std::max(0, atoi(parts[1].c_str()));
            st.lastPlayedSeq = std::max<int64_t>(0, atoll(parts[2].c_str()));
            if (parts.size() >= 4) st.bestScore    = std::max(0, atoi(parts[3].c_str()));
            if (parts.size() >= 5) st.bestStars    = std::clamp(atoi(parts[4].c_str()), 0, 5);
            if (parts.size() >= 6) st.bestStreak   = std::max(0, atoi(parts[5].c_str()));
            if (parts.size() >= 7) st.bestAccuracy = std::clamp(atoi(parts[6].c_str()), 0, 100);
            if (parts.size() >= 8) st.isFullCombo  = (atoi(parts[7].c_str()) != 0);
            g_songStatsMap[parts[0]] = st;
            if (st.lastPlayedSeq >= g_playSeqCounter) g_playSeqCounter = st.lastPlayedSeq + 1;
        }
    }
    fclose(f);
}

static void saveSongPlayStats() {
    mkdir("/data/GH", 0777);
    FILE* f = fopen("/data/GH/song_stats.ini", "wb");
    if (!f) return;
    for (const auto& kv : g_songStatsMap) {
        if (kv.second.playCount > 0 || kv.second.lastPlayedSeq > 0 || kv.second.bestScore > 0) {
            fprintf(f, "%s|%d|%lld|%d|%d|%d|%d|%d\n",
                    kv.first.c_str(),
                    kv.second.playCount,
                    (long long)kv.second.lastPlayedSeq,
                    kv.second.bestScore,
                    kv.second.bestStars,
                    kv.second.bestStreak,
                    kv.second.bestAccuracy,
                    kv.second.isFullCombo ? 1 : 0);
        }
    }
    fclose(f);
}

// ============================================================================
// 28-BUCKET ALPHABETICAL INDEXING ('#' NUMBERS AT TOP, THEN A..Z, THEN '?' UNKNOWN AT BOTTOM)
// ============================================================================
static const int NUM_ALPHA_BUCKETS = 28;
static const char* g_alphaBucketShortLabels[NUM_ALPHA_BUCKETS] = {
    "#",
    "A","B","C","D","E","F","G","H","I","J","K","L","M",
    "N","O","P","Q","R","S","T","U","V","W","X","Y","Z",
    "?"
};
static const char* g_alphaBucketFullNames[NUM_ALPHA_BUCKETS] = {
    "0-9 (NUMERICAL)",
    "LETTER A","LETTER B","LETTER C","LETTER D","LETTER E","LETTER F","LETTER G",
    "LETTER H","LETTER I","LETTER J","LETTER K","LETTER L","LETTER M","LETTER N",
    "LETTER O","LETTER P","LETTER Q","LETTER R","LETTER S","LETTER T","LETTER U",
    "LETTER V","LETTER W","LETTER X","LETTER Y","LETTER Z",
    "SPECIAL CHARACTERS / OTHER"
};

static int getStringAlphaBucket(const std::string& str) {
    for (size_t i = 0; i < str.size(); i++) {
        unsigned char uc = (unsigned char)str[i];
        if (uc <= ' ') continue;
        if (uc >= '0' && uc <= '9') {
            return 0; // '#' Numbers (0-9) at top!
        }
        if ((uc >= 'A' && uc <= 'Z') || (uc >= 'a' && uc <= 'z')) {
            return 1 + (std::toupper(uc) - 'A'); // 1..26 (A..Z)
        }
        return 27; // '?' Special / Unknown at bottom
    }
    return 27; // '?' Unknown / Empty
}

static int getSongAlphaBucket(const SongEntry& se) {
    if (!se.artist.empty() && se.artist != "Custom Artist" && se.artist != "Unknown Artist") {
        return getStringAlphaBucket(se.artist);
    }
    if (!se.artist.empty()) {
        return getStringAlphaBucket(se.artist);
    }
    return getStringAlphaBucket(se.title);
}

static void sortSongCatalog(std::vector<SongEntry>& catalog, int sortMode) {
    for (auto& se : catalog) {
        auto it = g_songStatsMap.find(se.statKey());
        if (it != g_songStatsMap.end()) {
            se.playCount     = it->second.playCount;
            se.lastPlayedSeq = it->second.lastPlayedSeq;
            se.bestScore     = it->second.bestScore;
            se.bestStars     = it->second.bestStars;
            se.bestStreak    = it->second.bestStreak;
            se.bestAccuracy  = it->second.bestAccuracy;
            se.isFullCombo   = it->second.isFullCombo;
        } else {
            se.bestScore    = 0;
            se.bestStars    = 0;
            se.bestStreak   = 0;
            se.bestAccuracy = 0;
            se.isFullCombo  = false;
        }
    }
    auto toLowerKey = [](const std::string& s) {
        std::string out = s;
        for (char& c : out) c = (char)std::tolower((unsigned char)c);
        return out;
    };
    std::stable_sort(catalog.begin(), catalog.end(), [&](const SongEntry& a, const SongEntry& b) {
        if (sortMode == SORT_RECENTLY_DOWNLOADED) {
            if (a.downloadedAt != b.downloadedAt) return a.downloadedAt > b.downloadedAt;
        } else if (sortMode == SORT_LAST_PLAYED) {
            if (a.lastPlayedSeq != b.lastPlayedSeq) return a.lastPlayedSeq > b.lastPlayedSeq;
            if (a.playCount != b.playCount) return a.playCount > b.playCount;
        } else if (sortMode == SORT_MOST_PLAYED) {
            if (a.playCount != b.playCount) return a.playCount > b.playCount;
            if (a.lastPlayedSeq != b.lastPlayedSeq) return a.lastPlayedSeq > b.lastPlayedSeq;
        }
        // Sort A..Z first (buckets 0..25), then Numbers (26), Special Chars (27), Unknowns (28) at the bottom!
        int bucketA = getSongAlphaBucket(a);
        int bucketB = getSongAlphaBucket(b);
        if (bucketA != bucketB) return bucketA < bucketB;

        std::string aa = toLowerKey(a.artist);
        std::string ba = toLowerKey(b.artist);
        if (aa != ba) return aa < ba;
        return toLowerKey(a.title) < toLowerKey(b.title);
    });
}

static void recordSongPlayed(SongEntry& se) {
    SongPlayStat& st = g_songStatsMap[se.statKey()];
    st.playCount++;
    st.lastPlayedSeq = ++g_playSeqCounter;
    se.playCount = st.playCount;
    se.lastPlayedSeq = st.lastPlayedSeq;
    saveSongPlayStats();
}

static void recordSongCompletionStats(SongEntry& se, int score, int stars, int maxStreak, int accuracyPct, bool fullCombo) {
    SongPlayStat& st = g_songStatsMap[se.statKey()];
    if (score > st.bestScore) st.bestScore = score;
    if (stars > st.bestStars) st.bestStars = std::clamp(stars, 0, 5);
    if (maxStreak > st.bestStreak) st.bestStreak = maxStreak;
    if (accuracyPct > st.bestAccuracy) st.bestAccuracy = std::clamp(accuracyPct, 0, 100);
    if (fullCombo) st.isFullCombo = true;

    se.bestScore    = st.bestScore;
    se.bestStars    = st.bestStars;
    se.bestStreak   = st.bestStreak;
    se.bestAccuracy = st.bestAccuracy;
    se.isFullCombo  = st.isFullCombo;
    saveSongPlayStats();
}

#ifndef FILE_EXISTS_DEFINED
#define FILE_EXISTS_DEFINED
static inline bool fileExists(const std::string& p) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}
#endif

// Discover all playable audio files (.opus, .ogg, .mp3, .flac, .wav) inside a song directory
static bool collectSongAudioStems(const std::string& songDir, const std::string& prefix, std::vector<std::string>& outStems, std::string& outFormatLabel) {
    outStems.clear();
    outFormatLabel = "OGG";
    std::string base = songDir;
    if (!base.empty() && base.back() != '/') base += "/";

    const char* stemNames[] = {
        "song", "guitar", "rhythm", "bass", "vocals", "keys",
        "drums", "drums_1", "drums_2", "drums_3", "drums_4", "crowd", "audio"
    };
    struct ExtInfo { const char* ext; const char* singleLabel; const char* multiLabel; };
    const ExtInfo exts[] = {
        { ".opus", "OPUS", "MULTI-OPUS" },
        { ".ogg",  "OGG",  "MULTI-OGG"  },
        { ".mp3",  "MP3",  "MULTI-MP3"  },
        { ".flac", "FLAC", "MULTI-FLAC" },
        { ".wav",  "WAV",  "MULTI-WAV"  }
    };

    // 1. Check standard Clone Hero single or multi-stem names for each format
    for (const auto& fmt : exts) {
        for (const char* s : stemNames) {
            std::string p = base + prefix + s + fmt.ext;
            if (fileExists(p)) {
                outStems.push_back(p);
                if (outStems.size() >= 8) break;
            }
        }
        if (!outStems.empty()) {
            outFormatLabel = (outStems.size() > 1) ? fmt.multiLabel : fmt.singleLabel;
            return true;
        }
    }

    // 2. Scan directory for any *.opus, *.ogg, *.mp3, *.flac, or *.wav file with custom naming
    if (prefix.empty()) {
        DIR* d = opendir(base.c_str());
        if (d) {
            std::string primaryExt;
            struct dirent* ent;
            while ((ent = readdir(d)) != nullptr) {
                if (ent->d_name[0] == '.') continue;
                std::string fn = ent->d_name;
                std::string ext = Ps4AudioStream::getLowerExt(fn);
                if (ext == ".opus" || ext == ".ogg" || ext == ".mp3" || ext == ".flac" || ext == ".wav") {
                    outStems.push_back(base + fn);
                    if (primaryExt.empty()) primaryExt = ext;
                    if (outStems.size() >= 8) break;
                }
            }
            closedir(d);
            if (!outStems.empty()) {
                bool isMulti = (outStems.size() > 1);
                if (primaryExt == ".opus") outFormatLabel = isMulti ? "MULTI-OPUS" : "OPUS";
                else if (primaryExt == ".ogg") outFormatLabel = isMulti ? "MULTI-OGG" : "OGG";
                else if (primaryExt == ".mp3") outFormatLabel = isMulti ? "MULTI-MP3" : "MP3";
                else if (primaryExt == ".flac") outFormatLabel = isMulti ? "MULTI-FLAC" : "FLAC";
                else if (primaryExt == ".wav") outFormatLabel = isMulti ? "MULTI-WAV" : "WAV";
            }
        }
    }
    return !outStems.empty();
}

// Recursively delete all files and subdirectories inside a song directory on PS4 storage (/data/GH/...)
static int removeDirectoryRecursive(const std::string& dirPath) {
    if (dirPath.empty() || dirPath == "/" || dirPath == "/data" || dirPath == "/data/GH" ||
        dirPath == "/data/songs" || dirPath == "/mnt" || dirPath == "/mnt/usb0" ||
        dirPath == "/mnt/usb0/GH" || dirPath.rfind("/app0", 0) == 0) {
        return 0;
    }
    DIR* d = opendir(dirPath.c_str());
    if (!d) return 0;
    int removedFiles = 0;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        std::string full = dirPath + "/" + ent->d_name;
        struct stat st;
        if (stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            removedFiles += removeDirectoryRecursive(full);
            rmdir(full.c_str());
        } else {
            if (unlink(full.c_str()) == 0) removedFiles++;
        }
    }
    closedir(d);
    rmdir(dirPath.c_str());
    return removedFiles;
}

static bool deleteSongFolderFromDisk(const SongEntry& se, std::string& outStatusMsg) {
    std::string cleanDir = se.dir;
    while (!cleanDir.empty() && cleanDir.back() == '/') cleanDir.pop_back();

    if (cleanDir.rfind("/app0", 0) == 0) {
        outStatusMsg = "CANNOT DELETE BUILT-IN /app0 PACKAGE TRACK!";
        return false;
    }

    // If song uses a shared directory with a prefix, delete all files matching that prefix
    if (!se.prefix.empty()) {
        DIR* d = opendir(cleanDir.c_str());
        if (!d) {
            outStatusMsg = "ERR: Could not access " + cleanDir;
            return false;
        }
        int delCount = 0;
        struct dirent* ent;
        while ((ent = readdir(d)) != nullptr) {
            std::string fn = ent->d_name;
            if (fn.rfind(se.prefix, 0) == 0) {
                std::string full = cleanDir + "/" + fn;
                if (unlink(full.c_str()) == 0) delCount++;
            }
        }
        closedir(d);
        g_songStatsMap.erase(se.statKey());
        saveSongPlayStats();
        outStatusMsg = "DELETED " + std::to_string(delCount) + " FILES FOR: " + se.title;
        return (delCount > 0);
    }

    // Standard dedicated song folder inside /data/GH/<folder> or /mnt/usb0/GH/<folder>
    int removedCount = removeDirectoryRecursive(cleanDir);
    if (removedCount > 0) {
        g_songStatsMap.erase(se.statKey());
        saveSongPlayStats();
        outStatusMsg = "DELETED FROM DISK: " + se.artist + " - " + se.title;
        return true;
    }
    outStatusMsg = "ERR: Could not delete folder " + cleanDir;
    return false;
}

static inline bool deleteSongFolderFromDisk(const SongEntry& se) {
    std::string dummy;
    return deleteSongFolderFromDisk(se, dummy);
}

// Find any photo/image file packaged with the song folder (album.png/jpg, cover.png/jpg, or any *.png/*.jpg/*.jpeg/*.bmp)
static std::string findSongPhotoFile(const std::string& songDir) {
    const char* preferred[] = {
        "album.png", "album.jpg", "album.jpeg",
        "cover.png", "cover.jpg", "cover.jpeg",
        "jacket.png", "jacket.jpg",
        "background.png", "background.jpg", "background.jpeg",
        "bg.png", "bg.jpg"
    };
    for (const char* name : preferred) {
        std::string cand = songDir + name;
        if (fileExists(cand)) return cand;
    }
    DIR* d = opendir(songDir.c_str());
    if (!d) return "";
    std::string fallbackImg;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        std::string fn = ent->d_name;
        std::string lower = fn;
        for (char& c : lower) c = (char)tolower((unsigned char)c);
        if ((lower.size() >= 4 && (lower.substr(lower.size() - 4) == ".png" ||
                                   lower.substr(lower.size() - 4) == ".jpg" ||
                                   lower.substr(lower.size() - 4) == ".bmp")) ||
            (lower.size() >= 5 && lower.substr(lower.size() - 5) == ".jpeg")) {
            fallbackImg = songDir + fn;
            break;
        }
    }
    closedir(d);
    return fallbackImg;
}

static bool songFolderHasOwnMp4(const std::string& songDir) {
    std::vector<std::string> mp4s;
    collectMp4FilesInDir(songDir, mp4s);
    return !mp4s.empty();
}

// Bilinear-filtered Album Art Cache matching exact 360x360 showcase box resolution
static const int ALBUM_BOX_W = 360;
static const int ALBUM_BOX_H = 360;
static std::string g_cachedAlbumArtPath = "__none__";
static bool g_cachedAlbumArtValid = false;
static uint32_t g_cachedAlbumArtPixels[ALBUM_BOX_W * ALBUM_BOX_H];

static bool getCachedAlbumArt(const std::string& path) {
    if (path == g_cachedAlbumArtPath) return g_cachedAlbumArtValid;
    g_cachedAlbumArtPath = path;
    g_cachedAlbumArtValid = false;
    if (path.empty()) return false;

    int imgW = 0, imgH = 0, imgCh = 0;
    unsigned char* data = stbi_load(path.c_str(), &imgW, &imgH, &imgCh, 4);
    if (!data || imgW <= 0 || imgH <= 0) {
        if (data) stbi_image_free(data);
        return false;
    }

    int cropSize = std::min(imgW, imgH);
    int cropX0 = (imgW - cropSize) / 2;
    int cropY0 = (imgH - cropSize) / 2;

    for (int y = 0; y < ALBUM_BOX_H; y++) {
        float fy = cropY0 + ((y + 0.5f) * (float)cropSize) / (float)ALBUM_BOX_H - 0.5f;
        int y0 = std::clamp((int)std::floor(fy), 0, imgH - 1);
        int y1 = std::clamp(y0 + 1, 0, imgH - 1);
        int wy = (int)((fy - (float)std::floor(fy)) * 256.0f);

        for (int x = 0; x < ALBUM_BOX_W; x++) {
            float fx = cropX0 + ((x + 0.5f) * (float)cropSize) / (float)ALBUM_BOX_W - 0.5f;
            int x0 = std::clamp((int)std::floor(fx), 0, imgW - 1);
            int x1 = std::clamp(x0 + 1, 0, imgW - 1);
            int wx = (int)((fx - (float)std::floor(fx)) * 256.0f);

            const uint8_t* p00 = data + ((size_t)y0 * imgW + x0) * 4;
            const uint8_t* p10 = data + ((size_t)y0 * imgW + x1) * 4;
            const uint8_t* p01 = data + ((size_t)y1 * imgW + x0) * 4;
            const uint8_t* p11 = data + ((size_t)y1 * imgW + x1) * 4;

            uint32_t topCol = lerpCol(C(p00[0], p00[1], p00[2]), C(p10[0], p10[1], p10[2]), wx);
            uint32_t botCol = lerpCol(C(p01[0], p01[1], p01[2]), C(p11[0], p11[1], p11[2]), wx);
            g_cachedAlbumArtPixels[y * ALBUM_BOX_W + x] = lerpCol(topCol, botCol, wy);
        }
    }

    stbi_image_free(data);
    g_cachedAlbumArtValid = true;
    return true;
}

// ============================================================================
// MULTI-SLOT 136x136 ALBUM COVER THUMBNAIL LRU CACHE FOR NETFLIX/STREMIO TILES
// Caches up to 24 decoded album covers in RAM for instant 60fps 4x3 tile grid
// scrolling, plus a vibrant color-keyed procedural cover fallback!
// ============================================================================
static const int TILE_ART_SZ = 136;
static const int TILE_CACHE_SLOTS = 36;

struct TileArtCacheSlot {
    std::string path;
    bool valid = false;
    uint64_t lastUsedTick = 0;
    uint32_t pixels[TILE_ART_SZ * TILE_ART_SZ];
};

static TileArtCacheSlot g_tileArtCache[TILE_CACHE_SLOTS];
static uint64_t g_tileArtUseCounter = 1;
static uint64_t g_lastTileArtDecodeFrame = UINT64_MAX;

static const TileArtCacheSlot* getOrLoadTileAlbumArt(const std::string& path) {
    if (path.empty()) return nullptr;
    g_tileArtUseCounter++;

    // 1. Check existing cache slots
    for (int i = 0; i < TILE_CACHE_SLOTS; i++) {
        if (g_tileArtCache[i].path == path) {
            g_tileArtCache[i].lastUsedTick = g_tileArtUseCounter;
            return g_tileArtCache[i].valid ? &g_tileArtCache[i] : nullptr;
        }
    }

    // Throttle synchronous disk image decoding to at most 1 cover per frame so menu scrolling stays locked at 60fps!
    if (g_lastTileArtDecodeFrame == g_frameId) {
        return nullptr;
    }
    g_lastTileArtDecodeFrame = g_frameId;

    // 2. Pick empty or LRU slot
    int victim = 0;
    uint64_t oldest = UINT64_MAX;
    for (int i = 0; i < TILE_CACHE_SLOTS; i++) {
        if (g_tileArtCache[i].path.empty()) {
            victim = i;
            break;
        }
        if (g_tileArtCache[i].lastUsedTick < oldest) {
            oldest = g_tileArtCache[i].lastUsedTick;
            victim = i;
        }
    }

    TileArtCacheSlot& slot = g_tileArtCache[victim];
    slot.path = path;
    slot.valid = false;
    slot.lastUsedTick = g_tileArtUseCounter;

    int imgW = 0, imgH = 0, imgCh = 0;
    unsigned char* data = stbi_load(path.c_str(), &imgW, &imgH, &imgCh, 4);
    if (!data || imgW <= 0 || imgH <= 0) {
        if (data) stbi_image_free(data);
        return nullptr;
    }

    int cropSize = std::min(imgW, imgH);
    int cropX0 = (imgW - cropSize) / 2;
    int cropY0 = (imgH - cropSize) / 2;

    for (int y = 0; y < TILE_ART_SZ; y++) {
        float fy = cropY0 + ((y + 0.5f) * (float)cropSize) / (float)TILE_ART_SZ - 0.5f;
        int y0 = std::clamp((int)std::floor(fy), 0, imgH - 1);
        int y1 = std::clamp(y0 + 1, 0, imgH - 1);
        int wy = (int)((fy - (float)std::floor(fy)) * 256.0f);

        for (int x = 0; x < TILE_ART_SZ; x++) {
            float fx = cropX0 + ((x + 0.5f) * (float)cropSize) / (float)TILE_ART_SZ - 0.5f;
            int x0 = std::clamp((int)std::floor(fx), 0, imgW - 1);
            int x1 = std::clamp(x0 + 1, 0, imgW - 1);
            int wx = (int)((fx - (float)std::floor(fx)) * 256.0f);

            const uint8_t* p00 = data + ((size_t)y0 * imgW + x0) * 4;
            const uint8_t* p10 = data + ((size_t)y0 * imgW + x1) * 4;
            const uint8_t* p01 = data + ((size_t)y1 * imgW + x0) * 4;
            const uint8_t* p11 = data + ((size_t)y1 * imgW + x1) * 4;

            uint32_t topCol = lerpCol(C(p00[0], p00[1], p00[2]), C(p10[0], p10[1], p10[2]), wx);
            uint32_t botCol = lerpCol(C(p01[0], p01[1], p01[2]), C(p11[0], p11[1], p11[2]), wx);
            slot.pixels[y * TILE_ART_SZ + x] = lerpCol(topCol, botCol, wy);
        }
    }

    stbi_image_free(data);
    slot.valid = true;
    return &slot;
}

static void drawSongTileAlbumCover(uint32_t* fb, int dstX, int dstY, const SongEntry& se, bool isFocused) {
    const TileArtCacheSlot* art = getOrLoadTileAlbumArt(se.albumArtPath);
    if (art && art->valid) {
        for (int row = 0; row < TILE_ART_SZ; row++) {
            int py = dstY + row;
            if ((unsigned)py >= (unsigned)H) continue;
            memcpy(fb + (size_t)py * W + dstX,
                   art->pixels + (size_t)row * TILE_ART_SZ,
                   (size_t)TILE_ART_SZ * 4);
        }
    } else {
        // Vibrant deterministic procedural album cover art when song has no album.jpg/png
        uint32_t hash = 2166136261u;
        for (char c : se.artist) hash = (hash ^ (uint8_t)c) * 16777619u;
        for (char c : se.title)  hash = (hash ^ (uint8_t)c) * 16777619u;
        int hue1 = (int)(hash % 360u);
        int hue2 = (hue1 + 48) % 360;
        uint32_t topC = hsvToRgbCol(hue1, 78, 44);
        uint32_t botC = hsvToRgbCol(hue2, 88, 18);
        uint32_t accC = hsvToRgbCol((hue1 + 25) % 360, 92, 96);

        gradRectV(fb, dstX, dstY, TILE_ART_SZ, TILE_ART_SZ, topC, botC);

        float vcx = (float)(dstX + TILE_ART_SZ / 2);
        float vcy = (float)(dstY + TILE_ART_SZ / 2);
        fillEllipseAA(fb, vcx, vcy, 50.0f, 50.0f, C(10, 14, 22));
        fillEllipseAA(fb, vcx, vcy, 46.0f, 46.0f, C(26, 34, 50));
        fillEllipseAA(fb, vcx, vcy, 34.0f, 34.0f, C(14, 20, 32));
        fillEllipseAA(fb, vcx, vcy, 17.5f, 17.5f, accC);
        fillEllipseAA(fb, vcx, vcy, 14.0f, 14.0f, C(15, 23, 42));
        fillEllipseAA(fb, vcx, vcy, 4.5f, 4.5f, C(241, 245, 249));

        // Initials or micro-header on procedural cover
        char initBuf[4] = { 'G', 'H', '\0', '\0' };
        if (!se.artist.empty()) initBuf[0] = (char)std::toupper((unsigned char)se.artist[0]);
        if (!se.title.empty())  initBuf[1] = (char)std::toupper((unsigned char)se.title[0]);
        drawTextCentered(fb, dstX + TILE_ART_SZ / 2, dstY + 8, 1, initBuf, C(255, 255, 255));
    }

    // Crisp 3D inner gloss rim around the 136x136 album art square
    uint32_t rimCol = isFocused ? C(255, 255, 255) : g_themeTrimPrimary;
    hline(fb, dstX, dstX + TILE_ART_SZ - 1, dstY, 1, rimCol);
    hline(fb, dstX, dstX + TILE_ART_SZ - 1, dstY + TILE_ART_SZ - 1, 1, C(8, 12, 22));
    vline(fb, dstX, dstY, dstY + TILE_ART_SZ - 1, 1, rimCol);
    vline(fb, dstX + TILE_ART_SZ - 1, dstY, dstY + TILE_ART_SZ - 1, 1, C(8, 12, 22));
}

static bool loadAnySongChartInDir(const SongEntry& se, int diffIdx, Chart& out, std::string* usedTrack = nullptr) {
    bool ok = false;
    if (loadChart(se.chartPath(), diffIdx, out) && !out.notes.empty()) ok = true;
    else if (loadMidi(se.midPath(), diffIdx, out, usedTrack) && !out.notes.empty()) ok = true;
    else {
        std::string base = se.dir;
        if (!base.empty() && base.back() != '/') base += "/";
        DIR* d = opendir(base.c_str());
        if (d) {
            struct dirent* ent;
            while ((ent = readdir(d)) != nullptr) {
                if (ent->d_name[0] == '.') continue;
                std::string fn = ent->d_name;
                std::string low = fn;
                for (char& c : low) c = (char)std::tolower((unsigned char)c);
                if (low.size() >= 6 && low.substr(low.size() - 6) == ".chart") {
                    if (loadChart(base + fn, diffIdx, out) && !out.notes.empty()) {
                        ok = true;
                        break;
                    }
                } else if (low.size() >= 4 && low.substr(low.size() - 4) == ".mid") {
                    if (loadMidi(base + fn, diffIdx, out, usedTrack) && !out.notes.empty()) {
                        ok = true;
                        break;
                    }
                }
            }
            closedir(d);
        }
    }
    if (ok && out.lyrics.empty()) {
        loadSongLyricsFile(se.dir, out.lyrics);
    }
    return ok;
}

static void populateSongChapters(SongEntry& se, const std::map<std::string, std::string>& ini) {
    se.album   = ini.count("album")   ? ini.at("album")   : "Single / Custom Track";
    se.genre   = ini.count("genre")   ? ini.at("genre")   : "Rock";
    se.year    = ini.count("year")    ? ini.at("year")    : "2024";
    se.charter = ini.count("charter") ? ini.at("charter") : (ini.count("frets") ? ini.at("frets") : "Community");
    if (se.charter.empty()) se.charter = "Community";
    if (ini.count("downloaded_at")) {
        se.downloadedAt = atoll(ini.at("downloaded_at").c_str());
    }

    se.albumArtPath = findSongPhotoFile(se.dir);
    se.hasOwnVideo  = songFolderHasOwnMp4(se.dir);

    Chart tmp;
    bool loadedOk = loadAnySongChartInDir(se, 3, tmp, nullptr);
    double iniDurSec = (ini.count("song_length") && atof(ini.at("song_length").c_str()) > 1000.0)
        ? (atof(ini.at("song_length").c_str()) / 1000.0)
        : 210.0;
    if (!loadedOk || tmp.notes.empty()) {
        generateProceduralFallbackChart(iniDurSec, 3, se.title + se.artist, tmp);
    }

    if (se.delaySec != 0.0) {
        for (auto& n : tmp.notes) n.time += se.delaySec;
        for (auto& s : tmp.sections) s.time += se.delaySec;
    }

    int expertCount = std::max(1, (int)tmp.notes.size());
    se.diffNoteCounts[3] = expertCount;
    se.diffNoteCounts[2] = std::max(1, (expertCount * 78) / 100);
    se.diffNoteCounts[1] = std::max(1, (expertCount * 56) / 100);
    se.diffNoteCounts[0] = std::max(1, (expertCount * 38) / 100);

    double lastNoteTime = tmp.notes.empty() ? 0.0 : (tmp.notes.back().time + tmp.notes.back().sustain);
    if (ini.count("song_length") && atof(ini.at("song_length").c_str()) > 1000.0) {
        se.lengthStr = formatTimeMMSS(atof(ini.at("song_length").c_str()) / 1000.0);
    } else if (lastNoteTime > 1.0) {
        se.lengthStr = formatTimeMMSS(lastNoteTime);
    } else {
        se.lengthStr = "03:30";
    }

    bool isEndless = (se.title.find("Endless") != std::string::npos ||
                      se.title.find("ENDLESS") != std::string::npos ||
                      se.title.find("Setlist") != std::string::npos ||
                      lastNoteTime > 480.0);

    if (isEndless && tmp.notes.size() > 50) {
        int songNum = 1;
        double firstTime = std::max(0.0, tmp.notes.front().time - 2.0);
        std::string firstLabel = "SONG 1";
        for (auto& s : tmp.sections) {
            if (std::fabs(s.time - tmp.notes.front().time) < 8.0) { firstLabel = s.name; break; }
        }
        se.chapters.push_back({firstTime, firstLabel});

        for (size_t i = 1; i < tmp.notes.size(); i++) {
            double gap = tmp.notes[i].time - (tmp.notes[i - 1].time + tmp.notes[i - 1].sustain);
            if (gap >= 4.2 && (tmp.notes[i].time - se.chapters.back().time) >= 45.0) {
                songNum++;
                double startT = std::max(0.0, tmp.notes[i].time - 2.0);
                char fallback[64];
                snprintf(fallback, sizeof(fallback), "SETLIST TRACK %d", songNum);
                std::string label = fallback;
                for (auto& s : tmp.sections) {
                    if (s.time >= tmp.notes[i - 1].time && s.time <= tmp.notes[i].time + 5.0) {
                        label = s.name;
                        break;
                    }
                }
                se.chapters.push_back({startT, label});
            }
        }
    }

    if (se.chapters.size() <= 1 && !tmp.sections.empty()) {
        se.chapters = tmp.sections;
    }
}

static void scanFolderForSongs(const std::string& baseDir, std::vector<SongEntry>& list) {
    DIR* dir = opendir(baseDir.c_str());
    if (!dir) return;

    struct dirent* ent;
    while ((ent = readdir(dir)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        std::string sub = baseDir;
        if (sub.back() != '/') sub += "/";
        sub += ent->d_name;

        std::vector<std::string> stems;
        std::string fmtLabel;
        bool hasMetaOrChart = fileExists(sub + "/notes.mid") || fileExists(sub + "/notes.chart") ||
                              fileExists(sub + "/Notes.mid") || fileExists(sub + "/Notes.chart") ||
                              fileExists(sub + "/song.ini");

        if (hasMetaOrChart && collectSongAudioStems(sub, "", stems, fmtLabel)) {
            SongEntry se;
            se.dir = sub + "/";
            se.prefix = "";
            se.audioStemPaths = stems;
            se.audioFormatLabel = fmtLabel;
            auto ini = loadSongIni(sub + "/song.ini");
            se.title = ini.count("name") ? ini["name"] : ent->d_name;
            se.artist = ini.count("artist") ? ini["artist"] : "Custom Artist";
            if (ini.count("delay")) se.delaySec = atof(ini["delay"].c_str()) / 1000.0;
            else if (ini.count("offset")) se.delaySec = atof(ini["offset"].c_str()) / 1000.0;
            populateSongChapters(se, ini);
            list.push_back(se);
        } else {
            DIR* subDir = opendir(sub.c_str());
            if (subDir) {
                struct dirent* subEnt;
                while ((subEnt = readdir(subDir)) != nullptr) {
                    if (subEnt->d_name[0] == '.') continue;
                    std::string nested = sub + "/" + subEnt->d_name;
                    std::vector<std::string> nStems;
                    std::string nFmt;
                    bool nHasMeta = fileExists(nested + "/notes.mid") || fileExists(nested + "/notes.chart") ||
                                    fileExists(nested + "/Notes.mid") || fileExists(nested + "/Notes.chart") ||
                                    fileExists(nested + "/song.ini");
                    if (nHasMeta && collectSongAudioStems(nested, "", nStems, nFmt)) {
                        SongEntry se;
                        se.dir = nested + "/";
                        se.prefix = "";
                        se.audioStemPaths = nStems;
                        se.audioFormatLabel = nFmt;
                        auto ini = loadSongIni(nested + "/song.ini");
                        se.title = ini.count("name") ? ini["name"] : subEnt->d_name;
                        se.artist = ini.count("artist") ? ini["artist"] : "Custom Artist";
                        if (ini.count("delay")) se.delaySec = atof(ini["delay"].c_str()) / 1000.0;
                        else if (ini.count("offset")) se.delaySec = atof(ini["offset"].c_str()) / 1000.0;
                        populateSongChapters(se, ini);
                        list.push_back(se);
                    }
                }
                closedir(subDir);
            }
        }
    }
    closedir(dir);
}

static std::vector<SongEntry> discoverSongs() {
    std::vector<SongEntry> list;

    // Automatically unpack any Chorus Encore / Geomitron Bridge .sng packages placed in /data/GH or USB
    scanAndUnpackStandaloneSngFiles("/data/GH");
    scanAndUnpackStandaloneSngFiles("/mnt/usb0/GH");

    scanFolderForSongs("/data/GH", list);
    scanFolderForSongs("/data/songs", list);
    scanFolderForSongs("/data/hero/song", list);

    scanFolderForSongs("/mnt/usb0/GH", list);
    scanFolderForSongs("/mnt/usb0/songs", list);
    scanFolderForSongs("/mnt/usb0/hero/song", list);
    scanFolderForSongs("/mnt/usb1/GH", list);
    scanFolderForSongs("/mnt/usb1/songs", list);

    const char* baseDirs[] = {"/mnt/usb0/hero/song/", "/data/hero/song/", "/app0/assets/song/", "/app0/songs/"};
    for (const char* bd : baseDirs) {
        std::string dir(bd);
        std::string manifestPath = dir + "manifest.txt";
        FILE* mf = fopen(manifestPath.c_str(), "rb");
        if (mf) {
            char line[256];
            while (fgets(line, sizeof(line), mf)) {
                std::string pfx = trimStr(line);
                if (pfx.empty() || pfx[0] == '#') continue;
                if (pfx.back() != '_') pfx += "_";
                SongEntry se;
                se.dir = dir;
                se.prefix = pfx;
                if (!collectSongAudioStems(dir, pfx, se.audioStemPaths, se.audioFormatLabel)) continue;
                auto ini = loadSongIni(se.iniPath());
                se.title = ini.count("name") ? ini["name"] : pfx;
                se.artist = ini.count("artist") ? ini["artist"] : "Unknown Artist";
                if (ini.count("delay")) se.delaySec = atof(ini["delay"].c_str()) / 1000.0;
                else if (ini.count("offset")) se.delaySec = atof(ini["offset"].c_str()) / 1000.0;
                populateSongChapters(se, ini);
                list.push_back(se);
            }
            fclose(mf);
        }

        std::vector<std::string> rootStems;
        std::string rootFmt;
        if (collectSongAudioStems(dir, "", rootStems, rootFmt) &&
            (fileExists(dir + "notes.chart") || fileExists(dir + "notes.mid"))) {
            SongEntry se;
            se.dir = dir;
            se.prefix = "";
            se.audioStemPaths = rootStems;
            se.audioFormatLabel = rootFmt;
            auto ini = loadSongIni(se.iniPath());
            se.title = ini.count("name") ? ini["name"] : "Queens of the Stone Age - Mexicola";
            se.artist = ini.count("artist") ? ini["artist"] : "Queens of the Stone Age";
            if (ini.count("delay")) se.delaySec = atof(ini["delay"].c_str()) / 1000.0;
            else if (ini.count("offset")) se.delaySec = atof(ini["offset"].c_str()) / 1000.0;
            populateSongChapters(se, ini);
            list.push_back(se);
        }
    }

    int64_t scanIdx = 0;
    for (auto& se : list) {
        scanIdx++;
        if (se.downloadedAt > 0) continue; // Already populated from song.ini downloaded_at

        // Probe regular files inside the song folder (avoiding trailing '/' on directories in Orbis OS stat())
        std::string cleanDir = se.folder();
        while (cleanDir.size() > 1 && cleanDir.back() == '/') cleanDir.pop_back();
        const std::string candidates[5] = {
            se.iniPath(),
            se.chartPath(),
            se.midPath(),
            se.oggPath(),
            cleanDir
        };
        int64_t bestMtime = 0;
        for (const auto& p : candidates) {
            if (p.empty()) continue;
            struct stat st;
            if (stat(p.c_str(), &st) == 0 && (int64_t)st.st_mtime > bestMtime) {
                bestMtime = (int64_t)st.st_mtime;
            }
        }
        bool isUserStorage = (se.dir.rfind("/data/", 0) == 0 || se.dir.rfind("/mnt/", 0) == 0);
        if (bestMtime > 0) {
            se.downloadedAt = bestMtime * 1000LL + (isUserStorage ? 500LL : 0LL) + (scanIdx % 500LL);
        } else {
            // Fallback when filesystem doesn't report st_mtime: user-downloaded songs in /data/GH sort newest-first above built-in /app0 songs
            se.downloadedAt = (isUserStorage ? 1000000LL : 1000LL) + scanIdx;
        }
    }

    std::vector<SongEntry> expanded;
    for (const auto& se : list) {
        expanded.push_back(se);
        bool isEndless = (se.title.find("Endless") != std::string::npos ||
                          se.title.find("ENDLESS") != std::string::npos ||
                          se.title.find("Setlist") != std::string::npos);
        if (isEndless && se.chapters.size() > 1) {
            for (size_t c = 0; c < se.chapters.size(); c++) {
                SongEntry chEntry = se;
                chEntry.isChapterEntry = true;
                chEntry.startOffsetSec = se.chapters[c].time;
                chEntry.title = "  [" + formatTimeMMSS(se.chapters[c].time) + "] " + se.chapters[c].name;
                expanded.push_back(chEntry);
            }
        }
    }
    sortSongCatalog(expanded, g_songSortMode);
    return expanded;
}

// ---------------------------------------------------------------- Custom Button Remapper, Presets & Audio/Input Thread
enum AppState {
    STATE_MAIN_MENU              = 0,
    STATE_TRACKLIST              = 1,
    STATE_PLAYING                = 2,
    STATE_PAUSED                 = 3,
    STATE_RESULTS                = 4,
    STATE_SETTINGS               = 5,
    STATE_BRIDGE_STORE           = 6,
    STATE_RHYTHMVERSE_STORE      = 7,
    STATE_MYLIVEWALLPAPERS_STORE = 8,
    STATE_PEXELS_STORE           = 8
};

static int settingsCursor = 0;
static int fretboardTheme = 0; // Index 0..20 into g_highwaySkins[21]
static bool g_randomHighwayEachSong = false;
static int g_remapListeningLane = -1; // -1 = not listening, 0..4 = Green..Orange fret capture

static int pickRandomHighwayIndex(int currentIdx) {
    static bool seeded = false;
    if (!seeded) {
        srand((unsigned int)(time(nullptr) ^ clock() ^ 0xA5A5u));
        seeded = true;
    }
    if (numHighways() <= 1) return 0;
    int next = rand() % numHighways();
    if (next == currentIdx) next = (next + 1 + (rand() % (numHighways() - 1))) % numHighways();
    return next;
}

// 0: Standard DS4, 1: Bumpers + Triggers, 2: Alt Classic, 3: USB Guitar, 4: Custom Remap
static int controllerPreset = 0;
static const int NUM_CTRL_PRESETS = 5;
static const char* controllerPresetNames[5] = {
    "Standard DualShock (Cross/Circle/Tri/Sq/R1)",
    "Bumpers + Triggers (L2/L1/R1/R2/Cross)",
    "Alt Classic (Cross/Circle/Tri/Sq/L1)",
    "USB Guitar (GH / Rock Band PS3/PS4)",
    "Custom User Mapping"
};

#ifndef ORBIS_PAD_BUTTON_TOUCH_PAD
#define ORBIS_PAD_BUTTON_TOUCH_PAD 0x00100000
#endif

// Atomic per-lane button masks (0=Green, 1=Red, 2=Yellow, 3=Blue, 4=Orange, 5=StarPower)
static std::atomic<int> g_laneMasks[6] = {
    {ORBIS_PAD_BUTTON_CROSS},
    {ORBIS_PAD_BUTTON_CIRCLE},
    {ORBIS_PAD_BUTTON_TRIANGLE},
    {ORBIS_PAD_BUTTON_SQUARE},
    {ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L1},
    {ORBIS_PAD_BUTTON_R2}
};

static void applyControllerPreset(int preset) {
    controllerPreset = ((preset % NUM_CTRL_PRESETS) + NUM_CTRL_PRESETS) % NUM_CTRL_PRESETS;
    if (controllerPreset == 0) {
        g_laneMasks[0].store(ORBIS_PAD_BUTTON_CROSS);
        g_laneMasks[1].store(ORBIS_PAD_BUTTON_CIRCLE);
        g_laneMasks[2].store(ORBIS_PAD_BUTTON_TRIANGLE);
        g_laneMasks[3].store(ORBIS_PAD_BUTTON_SQUARE);
        g_laneMasks[4].store(ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L1);
        g_laneMasks[5].store(ORBIS_PAD_BUTTON_R2);
    } else if (controllerPreset == 1) {
        g_laneMasks[0].store(ORBIS_PAD_BUTTON_L2);
        g_laneMasks[1].store(ORBIS_PAD_BUTTON_L1);
        g_laneMasks[2].store(ORBIS_PAD_BUTTON_R1);
        g_laneMasks[3].store(ORBIS_PAD_BUTTON_R2);
        g_laneMasks[4].store(ORBIS_PAD_BUTTON_CROSS);
        g_laneMasks[5].store(ORBIS_PAD_BUTTON_SQUARE);
    } else if (controllerPreset == 2) {
        g_laneMasks[0].store(ORBIS_PAD_BUTTON_CROSS);
        g_laneMasks[1].store(ORBIS_PAD_BUTTON_CIRCLE);
        g_laneMasks[2].store(ORBIS_PAD_BUTTON_TRIANGLE);
        g_laneMasks[3].store(ORBIS_PAD_BUTTON_SQUARE);
        g_laneMasks[4].store(ORBIS_PAD_BUTTON_L1);
        g_laneMasks[5].store(ORBIS_PAD_BUTTON_R2);
    } else if (controllerPreset == 3) {
        // Authentic PS3/PS4 Guitar Hero & Rock Band USB Guitar layout:
        // - Green Fret: R2 trigger (or L2 on RB4 Stratocasters)
        // - Red Fret: Circle
        // - Yellow Fret: Triangle
        // - Blue Fret: Cross
        // - Orange Fret: Square / R1
        // - Star Power: Touchpad / Select / Back / Tilt
        g_laneMasks[0].store(ORBIS_PAD_BUTTON_R2 | ORBIS_PAD_BUTTON_L2);
        g_laneMasks[1].store(ORBIS_PAD_BUTTON_CIRCLE);
        g_laneMasks[2].store(ORBIS_PAD_BUTTON_TRIANGLE);
        g_laneMasks[3].store(ORBIS_PAD_BUTTON_CROSS);
        g_laneMasks[4].store(ORBIS_PAD_BUTTON_SQUARE | ORBIS_PAD_BUTTON_R1);
        g_laneMasks[5].store(ORBIS_PAD_BUTTON_TOUCH_PAD | ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_OPTIONS);
    }
}

static const char* getButtonMaskName(int mask) {
    if (mask == (ORBIS_PAD_BUTTON_R2 | ORBIS_PAD_BUTTON_L2)) return "GUITAR GREEN (R2/L2)";
    if (mask == (ORBIS_PAD_BUTTON_SQUARE | ORBIS_PAD_BUTTON_R1)) return "GUITAR ORANGE (SQ/R1)";
    if (mask == (ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L1)) return "R1 / L1 BUMPERS";
    if (mask & ORBIS_PAD_BUTTON_CROSS)    return "CROSS (X) / BLUE";
    if (mask & ORBIS_PAD_BUTTON_CIRCLE)   return "CIRCLE (O) / RED";
    if (mask & ORBIS_PAD_BUTTON_TRIANGLE) return "TRIANGLE / YELLOW";
    if (mask & ORBIS_PAD_BUTTON_SQUARE)   return "SQUARE / ORANGE";
    if (mask & ORBIS_PAD_BUTTON_L1)       return "L1 BUMPER";
    if (mask & ORBIS_PAD_BUTTON_R1)       return "R1 BUMPER";
    if (mask & ORBIS_PAD_BUTTON_L2)       return "L2 TRIGGER";
    if (mask & ORBIS_PAD_BUTTON_R2)       return "R2 TRIGGER";
    if (mask & ORBIS_PAD_BUTTON_TOUCH_PAD)return "TOUCHPAD / TILT";
    if (mask & ORBIS_PAD_BUTTON_LEFT)     return "D-PAD LEFT";
    if (mask & ORBIS_PAD_BUTTON_RIGHT)    return "D-PAD RIGHT";
    if (mask & ORBIS_PAD_BUTTON_UP)       return "STRUM UP / D-PAD UP";
    if (mask & ORBIS_PAD_BUTTON_DOWN)     return "STRUM DOWN / D-PAD DOWN";
    if (mask & ORBIS_PAD_BUTTON_L3)       return "L3 STICK";
    if (mask & ORBIS_PAD_BUTTON_R3)       return "R3 STICK";
    return "CUSTOM BTN";
}

static const char* getShortButtonMaskName(int mask) {
    if (mask == (ORBIS_PAD_BUTTON_R2 | ORBIS_PAD_BUTTON_L2)) return "R2/L2";
    if (mask == (ORBIS_PAD_BUTTON_SQUARE | ORBIS_PAD_BUTTON_R1)) return "SQ/R1";
    if (mask == (ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L1)) return "R1/L1";
    if (mask & ORBIS_PAD_BUTTON_CROSS)    return "X";
    if (mask & ORBIS_PAD_BUTTON_CIRCLE)   return "O";
    if (mask & ORBIS_PAD_BUTTON_TRIANGLE) return "TRI";
    if (mask & ORBIS_PAD_BUTTON_SQUARE)   return "SQ";
    if (mask & ORBIS_PAD_BUTTON_L1)       return "L1";
    if (mask & ORBIS_PAD_BUTTON_R1)       return "R1";
    if (mask & ORBIS_PAD_BUTTON_L2)       return "L2";
    if (mask & ORBIS_PAD_BUTTON_R2)       return "R2";
    if (mask & ORBIS_PAD_BUTTON_TOUCH_PAD)return "TOUCH";
    if (mask & ORBIS_PAD_BUTTON_LEFT)     return "LEFT";
    if (mask & ORBIS_PAD_BUTTON_RIGHT)    return "RIGHT";
    if (mask & ORBIS_PAD_BUTTON_UP)       return "UP";
    if (mask & ORBIS_PAD_BUTTON_DOWN)     return "DOWN";
    return "?";
}

static int extractSingleRemapButton(int pressedMask) {
    const int candidates[] = {
        ORBIS_PAD_BUTTON_CROSS,
        ORBIS_PAD_BUTTON_CIRCLE,
        ORBIS_PAD_BUTTON_TRIANGLE,
        ORBIS_PAD_BUTTON_SQUARE,
        ORBIS_PAD_BUTTON_L1,
        ORBIS_PAD_BUTTON_R1,
        ORBIS_PAD_BUTTON_L2,
        ORBIS_PAD_BUTTON_R2,
        ORBIS_PAD_BUTTON_TOUCH_PAD,
        ORBIS_PAD_BUTTON_LEFT,
        ORBIS_PAD_BUTTON_RIGHT,
        ORBIS_PAD_BUTTON_L3,
        ORBIS_PAD_BUTTON_R3
    };
    for (int c : candidates) {
        if (pressedMask & c) return c;
    }
    return 0;
}

static Mp4VideoPlayer g_mp4Player;

// Graphical PlayStation Button Icon Renderer (Cross, Circle, Triangle, Square)
static void drawPSButtonIcon(uint32_t* fb, float cx, float cy, float r, char type) {
    // Guitare USB branchee : pastille de frette a la place du symbole PlayStation
    // (X = vert, O = rouge, triangle = jaune, carre = Select / Star Power en argent)
    if (g_hdGuitarHints) {
        uint32_t gemCol = type == 'X' ? g_hdGemCols[0]
                        : type == 'O' ? g_hdGemCols[1]
                        : type == 'T' ? g_hdGemCols[2]
                                      : C(203, 213, 225);
        fillEllipseAA(fb, cx, cy + 1.5f, r + 1.5f, r + 1.5f, C(8, 12, 20), 200);
        fillEllipseAA(fb, cx, cy, r, r, C(16, 20, 24));
        fillEllipseAA(fb, cx, cy, r * 0.82f, r * 0.82f, gemCol);
        fillEllipseAA(fb, cx - r * 0.30f, cy - r * 0.30f, r * 0.26f, r * 0.26f, C(255, 255, 255), 150);
        return;
    }
    fillEllipseAA(fb, cx, cy + 1.5f, r + 1.5f, r + 1.5f, C(8, 12, 20), 200);
    fillEllipseAA(fb, cx, cy, r, r, C(24, 32, 48));
    if (type == 'X') {
        fillEllipseAA(fb, cx, cy, r * 0.86f, r * 0.86f, C(37, 99, 235));
        fillEllipseAA(fb, cx, cy, r * 0.70f, r * 0.70f, C(15, 23, 42));
        int ir = (int)(r * 0.42f);
        for (int d = -ir; d <= ir; d++) {
            rect(fb, (int)cx + d - 1, (int)cy + d - 1, 3, 3, C(147, 197, 253));
            rect(fb, (int)cx + d - 1, (int)cy - d - 1, 3, 3, C(147, 197, 253));
        }
    } else if (type == 'O') {
        fillEllipseAA(fb, cx, cy, r * 0.86f, r * 0.86f, C(220, 38, 38));
        fillEllipseAA(fb, cx, cy, r * 0.70f, r * 0.70f, C(15, 23, 42));
        fillEllipseAA(fb, cx, cy, r * 0.48f, r * 0.48f, C(252, 165, 165));
        fillEllipseAA(fb, cx, cy, r * 0.28f, r * 0.28f, C(15, 23, 42));
    } else if (type == 'T') {
        fillEllipseAA(fb, cx, cy, r * 0.86f, r * 0.86f, C(22, 163, 74));
        fillEllipseAA(fb, cx, cy, r * 0.70f, r * 0.70f, C(15, 23, 42));
        int h = (int)(r * 0.45f);
        for (int dy = -h; dy <= h; dy++) {
            int span = ((dy + h) * h) / std::max(1, 2 * h);
            int y = (int)cy + dy;
            if (dy == h || dy == h - 1) {
                rect(fb, (int)cx - span, y, 2 * span + 1, 2, C(134, 239, 172));
            } else {
                rect(fb, (int)cx - span, y, 2, 2, C(134, 239, 172));
                rect(fb, (int)cx + span - 1, y, 2, 2, C(134, 239, 172));
            }
        }
    } else if (type == 'S') {
        fillEllipseAA(fb, cx, cy, r * 0.86f, r * 0.86f, C(219, 39, 119));
        fillEllipseAA(fb, cx, cy, r * 0.70f, r * 0.70f, C(15, 23, 42));
        int sq = (int)(r * 0.42f);
        borderRect(fb, (int)cx - sq, (int)cy - sq, sq * 2, sq * 2, 2, C(15, 23, 42), C(249, 168, 212));
    }
}

struct Ev { double t; int held; int justPressed; bool isTap; int src; int dir; }; // src : 1 guitare, 2 manette, 3 tap ; dir : 1 haut, 2 bas

// ---- Journal des entrees : /data/GH/input_log.txt, reecrit a chaque morceau ----
static FILE* g_inputLog = nullptr;
static const char* inputLogMask(int m, char* buf) {
    const char* L = "GRYBO";
    for (int i = 0; i < 5; i++) buf[i] = (m & (1 << i)) ? L[i] : '.';
    buf[5] = (m & 32) ? 'o' : 0; buf[6] = 0; // o = note ouverte
    return buf;
}
static void inputLogf(const char* fmt, ...) {
    if (!g_inputLog) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_inputLog, fmt, ap); va_end(ap);
    fputc('\n', g_inputLog);
    fflush(g_inputLog);
}

static const int MAX_AUDIO_STEMS = 8;
static pthread_mutex_t g_vorbisMutex = PTHREAD_MUTEX_INITIALIZER;
static Ps4AudioStream g_audioStems[MAX_AUDIO_STEMS];
static bool g_isGuitarStem[MAX_AUDIO_STEMS] = {false};
static int g_numAudioStems = 0;
static int64_t g_totalFrames = 0;
static bool g_silentClockFallback = false;

// ============================================================================
// GUITAR HERO / CLONE HERO MISS & OVERSTRUM FRETBOARD FLUB AUDIO SYNTHESIZER
// ============================================================================
// 6 distinct physical-modeling damped low guitar string thud + metallic fret
// buzz + pick scrape transients (~145ms at 48kHz). Triggered on note miss or
// overstrum when g_flubSoundEnabled is active.
static const int NUM_FLUB_VARIANTS = 6;
static const int FLUB_FRAMES = 6960; // 145ms @ 48000 Hz
static short g_flubBank[NUM_FLUB_VARIANTS][FLUB_FRAMES];
static std::atomic<int>  g_flubTriggerSeq{0};
static std::atomic<bool> g_guitarStemMuted{false};

static void initGuitarFlubSounds() {
    // 6 authentic low string fundamentals (Drop D, Low E, F, G, A, D)
    const float baseFreqs[NUM_FLUB_VARIANTS] = { 73.4f, 82.4f, 87.3f, 98.0f, 110.0f, 146.8f };
    uint32_t rng = 0x9E3779B9u;
    auto nextNoise = [&]() -> float {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return ((float)(rng & 0xFFFFu) / 32768.0f) - 1.0f;
    };

    for (int v = 0; v < NUM_FLUB_VARIANTS; v++) {
        float f0 = baseFreqs[v];
        float phase1 = 0.0f, phase2 = 0.0f, phase3 = 0.0f, phase4 = 0.0f;
        float bpf1 = 0.0f, bpf2 = 0.0f;
        for (int i = 0; i < FLUB_FRAMES; i++) {
            float t = (float)i / (float)RATE;

            // 1. Sharp Pick Attack / Plectrum Snap (first 10-12ms):
            // Bandpass-filtered high frequency click simulating plastic pick snapping wound string
            float clickEnv = std::exp(-t * 260.0f);
            float n = nextNoise();
            bpf1 += (n - bpf1) * 0.42f;
            bpf2 += (bpf1 - bpf2) * 0.42f;
            float pickClick = (bpf1 - bpf2) * 1.6f * clickEnv;

            // 2. Heavy Palm-Muted String Body:
            // Fast downward pitch detuning as palm mutes string against bridge
            float pitchDrop = 1.0f - 0.28f * (1.0f - std::exp(-t * 45.0f));
            float freq1 = f0 * pitchDrop;
            // Dissonant minor second beat frequency (audible sour clash)
            float freq2 = f0 * 1.05946f * pitchDrop;
            // Tritone disharmonic string buzz
            float freq3 = f0 * 1.4142f * pitchDrop;
            // High metallic fret wire scrape
            float freq4 = f0 * 2.82f;

            phase1 += (2.0f * 3.14159265f * freq1) / (float)RATE;
            phase2 += (2.0f * 3.14159265f * freq2) / (float)RATE;
            phase3 += (2.0f * 3.14159265f * freq3) / (float)RATE;
            phase4 += (2.0f * 3.14159265f * freq4) / (float)RATE;

            float envBody   = std::exp(-t * 18.0f);
            float envRattle = std::exp(-t * 36.0f);

            // Raw physical synthesis
            float raw = std::sin(phase1) * 0.55f * envBody
                      + std::sin(phase2) * 0.35f * envBody
                      + std::sin(phase3) * 0.25f * envRattle
                      + std::sin(phase4) * 0.18f * envRattle
                      + pickClick * 0.75f;

            // 3. Authentic High-Gain Tube Overdrive Saturation (Marshall JCM amp clipping)
            float driven = raw * 2.1f;
            float saturated = std::clamp(driven - 0.16f * (driven * driven * driven), -1.0f, 1.0f);

            // 4. Loud, punchy amplitude (±28,500 for unmistakable prominence in the mix!)
            int pcm = (int)(saturated * 28500.0f);
            g_flubBank[v][i] = (short)std::clamp(pcm, -32000, 32000);
        }
    }
}

// ============================================================================
// STADIUM CROWD CHEERING & APPLAUSE SYNTHESIZER (POST-SONG FINALE)
// ============================================================================
// 4.44-second authentic stereo stadium roar, rhythmic clapping, and cheers!
static const int CHEER_FRAMES = 213120; // 4.44 seconds @ 48000 Hz
static short g_crowdCheerBank[CHEER_FRAMES * 2]; // Interleaved Stereo (L, R)
static std::atomic<int> g_cheerTriggerSeq{0};

static void initCrowdCheerSound() {
    // 1. First priority: load authentic MP3-converted PCM crowd audio from package or disk
    const char* pcmPaths[] = {
        "/app0/assets/audio/cheer.pcm",
        "/app0/cheer.pcm",
        "/data/GH/cheer.pcm",
        "/mnt/usb0/GH/cheer.pcm",
        "cheer.pcm"
    };
    for (const char* path : pcmPaths) {
        FILE* fp = fopen(path, "rb");
        if (fp) {
            size_t bytesRead = fread(g_crowdCheerBank, 1, sizeof(g_crowdCheerBank), fp);
            fclose(fp);
            if (bytesRead >= 20000) {
                return; // Custom crowd cheering loaded successfully!
            }
        }
    }

    // 2. Fallback procedural synthesis if custom PCM not present on filesystem
    uint32_t rngL = 0x13579BDFu;
    uint32_t rngR = 0x2468ACE0u;
    auto nextNoise = [](uint32_t& st) -> float {
        st ^= st << 13;
        st ^= st >> 17;
        st ^= st << 5;
        return ((float)(st & 0xFFFFu) / 32768.0f) - 1.0f;
    };

    float lpL1 = 0.0f, lpL2 = 0.0f, bpL = 0.0f;
    float lpR1 = 0.0f, lpR2 = 0.0f, bpR = 0.0f;
    float wPhase1 = 0.0f, wPhase2 = 0.0f, wPhase3 = 0.0f;

    for (int i = 0; i < CHEER_FRAMES; i++) {
        float t = (float)i / (float)RATE;

        // Swelling stadium envelope: fast 0.25s swell, sustained roar, smooth fade out
        float swell = std::clamp(t / 0.25f, 0.0f, 1.0f);
        float decay = (t > 2.0f) ? std::exp(-(t - 2.0f) * 1.65f) : 1.0f;
        float waveMod = 0.88f + 0.12f * std::sin(t * 7.5f) * std::cos(t * 4.3f);
        float masterEnv = swell * decay * waveMod;

        float nL = nextNoise(rngL);
        float nR = nextNoise(rngR);

        // Multi-band crowd roar (warm low-mid stadium hall resonance + vocal formant band)
        lpL1 += (nL - lpL1) * 0.045f;
        lpL2 += (nL - lpL2) * 0.18f;
        bpL  += ((lpL2 - lpL1) - bpL) * 0.12f;

        lpR1 += (nR - lpR1) * 0.045f;
        lpR2 += (nR - lpR2) * 0.18f;
        bpR  += ((lpR2 - lpR1) - bpR) * 0.12f;

        // Dense individual hand-clap impulses scattered across the stereo field
        float clapEnvL = 0.0f, clapEnvR = 0.0f;
        int clapTickL = (i + 137) % 680;
        int clapTickR = (i + 419) % 730;
        if (clapTickL < 95) clapEnvL = std::exp(-(float)clapTickL * 0.045f) * 0.55f;
        if (clapTickR < 95) clapEnvR = std::exp(-(float)clapTickR * 0.045f) * 0.55f;
        float clapL = (nL - lpL2) * clapEnvL;
        float clapR = (nR - lpR2) * clapEnvR;

        // Stadium crowd whistles (3 distinct celebratory pitch arcs)
        float whistleL = 0.0f, whistleR = 0.0f;
        if (t > 0.18f && t < 1.15f) {
            float wt = t - 0.18f;
            float wf = 2150.0f + 380.0f * std::sin(wt * 4.2f);
            wPhase1 += (2.0f * 3.14159265f * wf) / (float)RATE;
            float wEnv = std::sin(std::clamp(wt / 0.97f, 0.0f, 1.0f) * 3.14159265f) * 0.16f;
            whistleL += std::sin(wPhase1) * wEnv;
            whistleR += std::sin(wPhase1) * wEnv * 0.65f;
        }
        if (t > 0.55f && t < 1.75f) {
            float wt = t - 0.55f;
            float wf = 2480.0f + 290.0f * std::sin(wt * 3.6f);
            wPhase2 += (2.0f * 3.14159265f * wf) / (float)RATE;
            float wEnv = std::sin(std::clamp(wt / 1.20f, 0.0f, 1.0f) * 3.14159265f) * 0.14f;
            whistleL += std::sin(wPhase2) * wEnv * 0.60f;
            whistleR += std::sin(wPhase2) * wEnv;
        }
        if (t > 1.25f && t < 2.45f) {
            float wt = t - 1.25f;
            float wf = 1980.0f + 420.0f * std::sin(wt * 3.1f);
            wPhase3 += (2.0f * 3.14159265f * wf) / (float)RATE;
            float wEnv = std::sin(std::clamp(wt / 1.20f, 0.0f, 1.0f) * 3.14159265f) * 0.13f;
            whistleL += std::sin(wPhase3) * wEnv * 0.85f;
            whistleR += std::sin(wPhase3) * wEnv * 0.85f;
        }

        float mixL = (lpL1 * 0.70f + bpL * 1.45f + clapL + whistleL) * masterEnv;
        float mixR = (lpR1 * 0.70f + bpR * 1.45f + clapR + whistleR) * masterEnv;

        g_crowdCheerBank[i * 2]     = (short)std::clamp((int)(mixL * 23000.0f), -32000, 32000);
        g_crowdCheerBank[i * 2 + 1] = (short)std::clamp((int)(mixR * 23000.0f), -32000, 32000);
    }
}

static std::atomic<float> g_whammyAmount{0.0f}; // 0.0f .. 1.0f live whammy bar / stick deflection

// Safely extract analog stick / whammy bar deflection (0.0f .. 1.0f) from OrbisPadData
static float extractWhammyFromPad(const OrbisPadData& pd, int buttons) {
    float maxDeflect = 0.0f;
    // In Sony ScePadData / OpenOrbis OrbisPadData, the 4 analog stick axes (lx, ly, rx, ry)
    // immediately follow uint32_t buttons at byte offsets 4..7 (centered at 128).
    // Use Right Stick (offsets 6..7) and Left Stick X (offset 4) with a clean deadzone so fret buttons never false-trigger whammy!
    if (sizeof(OrbisPadData) >= 8) {
        const uint8_t* raw = reinterpret_cast<const uint8_t*>(&pd);
        for (int a = 4; a < 8; a++) {
            float d = std::fabs((float)raw[a] - 128.0f) / 127.0f;
            if (d > 0.28f && d <= 1.0f) {
                float norm = (d - 0.28f) / 0.72f;
                if (norm > maxDeflect) maxDeflect = norm;
            }
        }
    }
    // Allow L3 (0x0002) or R3 (0x0004) click to trigger whammy modulation (NEVER Square/R1/Cross which are Blue/Orange fret buttons!)
    int activeFretMasks = 0;
    for (int l = 0; l < 6; l++) activeFretMasks |= g_laneMasks[l].load();
    int whammyClickMask = (0x00000002 | 0x00000004) & ~activeFretMasks;
    if (buttons & whammyClickMask) {
        maxDeflect = 1.0f;
    }
    return std::clamp(maxDeflect, 0.0f, 1.0f);
}

static std::atomic<int> g_appState{STATE_MAIN_MENU};
static std::atomic<int64_t> g_submitted{0};
static std::atomic<uint64_t> g_audioTicks{0};
static std::atomic<int64_t> g_seekRequestFrame{-999999999LL};
static std::atomic<int> g_held{0}, g_calibMs{0};
static std::atomic<bool> g_ghStarPowerRequest{false}; // Star Power demande par la guitare USB (Select / tilt)

// ---- Assistant de calibrage de latence : metronome genere par le thread audio + strums horodates ----
// Les strums sont horodates exactement comme en jeu (songTime() sans calib_ms) : l'ecart moyen
// avec les clics donne directement la valeur de calib_ms a appliquer.
static const int     CALIB_BPM = 100, CALIB_COUNTIN = 4, CALIB_MEASURED = 16;
static const int     CALIB_TOTAL = CALIB_COUNTIN + CALIB_MEASURED;
static const int64_t CALIB_FIRST_FRAME = 48000;               // premier clic 1 s apres le lancement
static const int64_t CALIB_PERIOD = 48000LL * 60 / CALIB_BPM;  // 28800 trames entre deux clics
static std::atomic<bool>    g_calibAudioActive{false};
static std::atomic<bool>    g_calibClicksAudible{true}; // false = assistant video (flashs silencieux)
static std::atomic<int>     g_videoMs{0};               // avance d'affichage des notes (retard de l'ecran)
// Tolerance de timing : 0 Normal (Clone Hero, ±70-85 ms), 1 Large (+25 ms, ~Guitar Hero), 2 Tres large (+50 ms)
static std::atomic<int>     g_timingTolerance{0};
static inline double timingToleranceSec() { int t = g_timingTolerance.load(); return t == 1 ? 0.025 : t == 2 ? 0.050 : 0.0; }
static inline const char* timingToleranceName() {
    int t = g_timingTolerance.load();
    return t == 1 ? "LARGE (GUITAR HERO FEEL)" : t == 2 ? "EXTRA LARGE" : "NORMAL (CLONE HERO)";
}
static std::atomic<int64_t> g_calibFrame{0};
static std::atomic<int>     g_calibHitCount{0};
static double               g_calibHits[64];
static std::atomic<int> g_uiPressed{0};
static std::atomic<int> g_stickYDelta{0};
static std::atomic<int> g_stickXDelta{0};
static std::atomic<bool> g_tapMode{true};
static std::atomic<bool> g_botAutoplay{false};
static std::atomic<bool> g_appQuitRequested{false};

static Ev g_ring[256];
static std::atomic<uint32_t> g_head{0}, g_tail{0};
static int g_audio = -1, g_pad = -1;

static void saveUserSettings() {
    mkdir("/data/GH", 0777);
    FILE* f = fopen("/data/GH/settings.ini", "wb");
    if (!f) return;
    fprintf(f, "highway_theme=%d\n", fretboardTheme);
    fprintf(f, "random_highway=%d\n", g_randomHighwayEachSong ? 1 : 0);
    fprintf(f, "tap_mode=%d\n", g_tapMode.load() ? 1 : 0);
    fprintf(f, "calib_ms=%d\n", g_calibMs.load());
    fprintf(f, "video_ms=%d\n", g_videoMs.load());
    fprintf(f, "timing_tolerance=%d\n", g_timingTolerance.load());
    fprintf(f, "language=%d\n", g_language);
    fprintf(f, "ctrl_preset=%d\n", controllerPreset);
    fprintf(f, "song_sort_mode=%d\n", g_songSortMode);
    fprintf(f, "theme_preset=%d\n", g_themePresetIdx);
    fprintf(f, "menu_bg_video=%d\n", g_menuBgVideoEnabled ? 1 : 0);
    fprintf(f, "bg_pool_mode=%d\n", g_bgPoolMode);
    fprintf(f, "song_mp4_priority=%d\n", g_songSpecificMp4Priority ? 1 : 0);
    fprintf(f, "selected_bg_idx=%d\n", g_selectedBgDropdownIdx);
    fprintf(f, "selected_bg_path=%s\n", g_selectedBgUserPath.c_str());
    fprintf(f, "flub_sound=%d\n", g_flubSoundEnabled ? 1 : 0);
    fprintf(f, "bot_autoplay=%d\n", g_botAutoplay.load() ? 1 : 0);
    fprintf(f, "song_browser_style=%d\n", g_songBrowserStyle);
    for (int s = 0; s < NUM_COLOR_SLOTS; s++) {
        fprintf(f, "slot_h_%d=%d\n", s, g_themeSlotH[s]);
        fprintf(f, "slot_s_%d=%d\n", s, g_themeSlotS[s]);
        fprintf(f, "slot_v_%d=%d\n", s, g_themeSlotV[s]);
    }
    for (int i = 0; i < 6; i++) {
        fprintf(f, "lane_mask_%d=%d\n", i, g_laneMasks[i].load());
    }
    // Calibrage du tilt de la guitare USB (-1 = repos appris a la connexion)
    fprintf(f, "gh_tilt_rest=%d\n", g_ghCfg.tiltRest);
    fprintf(f, "gh_tilt_dir=%d\n", g_ghCfg.tiltDirection);
    fprintf(f, "gh_tilt_thr=%d\n", g_ghCfg.tiltThreshold);
    fclose(f);
}

static void loadUserSettings() {
    FILE* f = fopen("/data/GH/settings.ini", "rb");
    if (!f) {
        recomputeThemeColorsFromHsv();
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        std::string k = trimStr(line);
        std::string vStr = trimStr(eq + 1);
        int val = atoi(vStr.c_str());
        if (k == "highway_theme") fretboardTheme = std::clamp(val, 0, numHighways() - 1);
        else if (k == "random_highway") g_randomHighwayEachSong = (val != 0);
        else if (k == "tap_mode") g_tapMode.store(val != 0);
        else if (k == "calib_ms") g_calibMs.store(std::clamp(val, -250, 250));
        else if (k == "video_ms") g_videoMs.store(std::clamp(val, -250, 250));
        else if (k == "timing_tolerance") g_timingTolerance.store(std::clamp(val, 0, 2));
        else if (k == "language") g_language = std::clamp(val, 0, LANG_COUNT - 1);
        else if (k == "gh_tilt_rest") g_ghCfg.tiltRest = std::clamp(val, -1, 1023);
        else if (k == "gh_tilt_dir") g_ghCfg.tiltDirection = std::clamp(val, -1, 1);
        else if (k == "gh_tilt_thr") g_ghCfg.tiltThreshold = std::clamp(val, 5, 500);
        else if (k == "ctrl_preset") controllerPreset = std::clamp(val, 0, NUM_CTRL_PRESETS - 1);
        else if (k == "song_sort_mode") g_songSortMode = std::clamp(val, 0, 3);
        else if (k == "theme_preset") g_themePresetIdx = std::clamp(val, 0, NUM_THEME_PRESETS - 1);
        else if (k == "menu_bg_video") g_menuBgVideoEnabled = (val != 0);
        else if (k == "bg_pool_mode") g_bgPoolMode = std::clamp(val, 0, 2);
        else if (k == "song_mp4_priority") g_songSpecificMp4Priority = (val != 0);
        else if (k == "selected_bg_idx") g_selectedBgDropdownIdx = std::max(0, val);
        else if (k == "selected_bg_path") g_selectedBgUserPath = vStr;
        else if (k == "flub_sound") g_flubSoundEnabled = (val != 0);
        else if (k == "bot_autoplay") g_botAutoplay.store(val != 0);
        else if (k == "song_browser_style") g_songBrowserStyle = std::clamp(val, 0, 1);
        else if (k.rfind("slot_h_", 0) == 0) {
            int idx = atoi(k.c_str() + 7);
            if (idx >= 0 && idx < NUM_COLOR_SLOTS) g_themeSlotH[idx] = std::clamp(val, 0, 359);
        } else if (k.rfind("slot_s_", 0) == 0) {
            int idx = atoi(k.c_str() + 7);
            if (idx >= 0 && idx < NUM_COLOR_SLOTS) g_themeSlotS[idx] = std::clamp(val, 0, 100);
        } else if (k.rfind("slot_v_", 0) == 0) {
            int idx = atoi(k.c_str() + 7);
            if (idx >= 0 && idx < NUM_COLOR_SLOTS) g_themeSlotV[idx] = std::clamp(val, 0, 100);
        } else if (k.rfind("lane_mask_", 0) == 0) {
            int idx = atoi(k.c_str() + 10);
            if (idx >= 0 && idx < 6 && val > 0) g_laneMasks[idx].store(val);
        }
    }
    fclose(f);
    recomputeThemeColorsFromHsv();
}

static std::atomic<bool> g_catalogDirty{false};

// 55ms baseline HDMI & AudioOut DMA hardware latency compensation for TV display sync
static const double HW_AUDIO_LATENCY_SEC = 0.055;

static double songTime() {
    return (double)(g_submitted.load() - 2 * GRAIN) / RATE - HW_AUDIO_LATENCY_SEC - (double)g_calibMs.load() / 1000.0;
}

static void requestSeekSec(double targetSec) {
    int64_t frame = (int64_t)(targetSec * RATE);
    g_seekRequestFrame.store(frame);
}

static void* audioThread(void*) {
    // Elevate audio output thread priority to avoid any thread starvation/jitter
    struct sched_param param;
    param.sched_priority = 90;
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);

    static short silence[GRAIN * 2];
    static short pcmBuf[GRAIN * 2];
    static short stemBuf[GRAIN * 2];
    int prev = 0;
    int prevHeld = 0;
    int lastHandledFlubSeq = 0;
    int activeFlubVariant = 0;
    int activeFlubPos = FLUB_FRAMES;
    int lastHandledCheerSeq = 0;
    int activeCheerPos = CHEER_FRAMES;
    int singleTrackLowL = 0, singleTrackLowR = 0;
    int singleTrackHighLpL = 0, singleTrackHighLpR = 0;
    int singleTrackDuckEnv = 0; // 0 = 100% normal volume, 256 = full guitar-band ducking

    while (!g_appQuitRequested.load()) {
        int state = g_appState.load();
        int64_t seekTarget = g_seekRequestFrame.exchange(-999999999LL);

        if (seekTarget != -999999999LL) {
            pthread_mutex_lock(&g_vorbisMutex);
            uint64_t sampleTarget = (seekTarget > 0) ? (uint64_t)seekTarget : 0ULL;
            for (int s = 0; s < g_numAudioStems; s++) {
                if (sampleTarget == 0ULL) {
                    g_audioStems[s].seekStart();
                } else {
                    g_audioStems[s].seekSample48k(sampleTarget);
                }
            }
            g_submitted.store(seekTarget);
            pthread_mutex_unlock(&g_vorbisMutex);
        }

        // Check if gameplay or settings preview triggered a new Guitar Hero miss flub sound
        int curFlubSeq = g_flubTriggerSeq.load();
        if (curFlubSeq != lastHandledFlubSeq) {
            lastHandledFlubSeq = curFlubSeq;
            if (g_flubSoundEnabled) {
                activeFlubVariant = (curFlubSeq & 0x7FFFFFFF) % NUM_FLUB_VARIANTS;
                activeFlubPos = 0;
            }
        }

        // Check if song completion triggered the stadium crowd cheer & applause
        int curCheerSeq = g_cheerTriggerSeq.load();
        if (curCheerSeq != lastHandledCheerSeq) {
            lastHandledCheerSeq = curCheerSeq;
            activeCheerPos = 0;
        }

        short* outPtr = silence;
        if (state == STATE_PLAYING) {
            int64_t pos = g_submitted.load();
            bool muteGuitar = g_guitarStemMuted.load();
            if (pos >= 0 && pos < g_totalFrames) {
                pthread_mutex_lock(&g_vorbisMutex);
                if (g_numAudioStems == 1) {
                    int got = g_audioStems[0].read48kStereoFrames(pcmBuf, GRAIN);
                    if (got < GRAIN) {
                        memset(pcmBuf + got * 2, 0, (size_t)(GRAIN - got) * 2 * sizeof(short));
                    }
                    // 3-Band Frequency-Selective Guitar Ducking + Smooth Auto-Bounce Envelope for Single-Track (.opus / .ogg):
                    // Keeps Bass/Kick (< 280 Hz) at ~85% and High Hat/Air (> 3.5 kHz) at ~60% so the backing band never
                    // dies, while carving out the Guitar Mid-Band (280 Hz - 3.5 kHz) down to 12% during the 0.55s miss
                    // window and smoothly gliding back to 100% volume when muteGuitar clears or a note is hit!
                    for (int f = 0; f < GRAIN; f++) {
                        if (muteGuitar) {
                            if (singleTrackDuckEnv < 256) singleTrackDuckEnv = std::min(256, singleTrackDuckEnv + 4);
                        } else {
                            if (singleTrackDuckEnv > 0) singleTrackDuckEnv = std::max(0, singleTrackDuckEnv - 1);
                        }

                        int inL = (int)pcmBuf[f * 2];
                        int inR = (int)pcmBuf[f * 2 + 1];

                        // Low-pass @ ~280 Hz (extracts bass guitar & kick drum)
                        singleTrackLowL += ((inL - singleTrackLowL) * 9) >> 8;
                        singleTrackLowR += ((inR - singleTrackLowR) * 9) >> 8;

                        // Low-pass @ ~3.5 kHz (separates mid-range electric guitar body from high cymbals)
                        singleTrackHighLpL += ((inL - singleTrackHighLpL) * 96) >> 8;
                        singleTrackHighLpR += ((inR - singleTrackHighLpR) * 96) >> 8;

                        if (singleTrackDuckEnv > 0) {
                            int lowL = singleTrackLowL;
                            int lowR = singleTrackLowR;
                            int midL = singleTrackHighLpL - lowL;
                            int midR = singleTrackHighLpR - lowR;
                            int hiL  = inL - singleTrackHighLpL;
                            int hiR  = inR - singleTrackHighLpR;

                            // When ducked (env=256): Bass=85% (218/256), Guitar Mids=12% (30/256), Highs=58% (148/256)
                            int duckedL = ((lowL * 218) + (midL * 30) + (hiL * 148)) >> 8;
                            int duckedR = ((lowR * 218) + (midR * 30) + (hiR * 148)) >> 8;

                            int outL = ((inL * (256 - singleTrackDuckEnv)) + (duckedL * singleTrackDuckEnv)) >> 8;
                            int outR = ((inR * (256 - singleTrackDuckEnv)) + (duckedR * singleTrackDuckEnv)) >> 8;
                            pcmBuf[f * 2]     = (short)std::clamp(outL, -32768, 32767);
                            pcmBuf[f * 2 + 1] = (short)std::clamp(outR, -32768, 32767);
                        }
                    }
                    outPtr = pcmBuf;
                } else if (g_numAudioStems > 1) {
                    memset(pcmBuf, 0, sizeof(pcmBuf));
                    bool anyDedicatedGuitarStem = false;
                    for (int s = 0; s < g_numAudioStems; s++) {
                        if (g_isGuitarStem[s]) { anyDedicatedGuitarStem = true; break; }
                    }
                    for (int s = 0; s < g_numAudioStems; s++) {
                        int got = g_audioStems[s].read48kStereoFrames(stemBuf, GRAIN);
                        int count = got * 2;
                        // Authentic Guitar Hero 3 / Clone Hero guitar stem muting: 0 gain on guitar stem while muted!
                        int gainNum = 3;
                        if (muteGuitar) {
                            if (g_isGuitarStem[s]) gainNum = 0;
                            else if (!anyDedicatedGuitarStem) gainNum = 1;
                        }
                        for (int i = 0; i < count; i++) {
                            int sum = (int)pcmBuf[i] + ((int)stemBuf[i] * gainNum) / 4;
                            if (sum > 32767) sum = 32767;
                            else if (sum < -32768) sum = -32768;
                            pcmBuf[i] = (short)sum;
                        }
                    }
                    outPtr = pcmBuf;
                }
                pthread_mutex_unlock(&g_vorbisMutex);
            }
            g_submitted.store(pos + GRAIN);
        }

        // Assistant de calibrage : clics de metronome places a l'echantillon pres
        if (g_calibAudioActive.load()) {
            if (outPtr == silence) {
                memset(pcmBuf, 0, sizeof(pcmBuf));
                outPtr = pcmBuf;
            }
            const int64_t base = g_calibFrame.load();
            const int clickLen = RATE * 35 / 1000;
            const bool audible = g_calibClicksAudible.load();
            for (int f = 0; audible && f < GRAIN; f++) {
                int64_t rel = base + f - CALIB_FIRST_FRAME;
                if (rel < 0) continue;
                int64_t k = rel / CALIB_PERIOD;
                if (k >= CALIB_TOTAL) break;
                int ph = (int)(rel % CALIB_PERIOD);
                if (ph >= clickLen) continue;
                float ts = (float)ph / (float)RATE;
                float freq = (k % 4 == 0) ? 1760.0f : 1320.0f; // temps fort plus aigu
                int s = (int)(sinf(6.2831853f * freq * ts) * expf(-ts * 90.0f) * 15000.0f);
                outPtr[f * 2]     = (short)std::clamp((int)outPtr[f * 2] + s, -32768, 32767);
                outPtr[f * 2 + 1] = (short)std::clamp((int)outPtr[f * 2 + 1] + s, -32768, 32767);
            }
            g_calibFrame.store(base + GRAIN);
        }

        // Mix active Guitar Hero Fretboard Flub Sound into 48kHz output buffer
        if (activeFlubPos < FLUB_FRAMES) {
            if (outPtr == silence) {
                memset(pcmBuf, 0, sizeof(pcmBuf));
                outPtr = pcmBuf;
            }
            for (int f = 0; f < GRAIN && activeFlubPos < FLUB_FRAMES; f++, activeFlubPos++) {
                int flubSample = (int)g_flubBank[activeFlubVariant][activeFlubPos];
                int L = (int)outPtr[f * 2]     + flubSample;
                int R = (int)outPtr[f * 2 + 1] + flubSample;
                outPtr[f * 2]     = (short)std::clamp(L, -32768, 32767);
                outPtr[f * 2 + 1] = (short)std::clamp(R, -32768, 32767);
            }
        }

        // Mix active Stadium Crowd Cheering & Applause (plays during song finish & into Results screen)
        if (activeCheerPos < CHEER_FRAMES) {
            if (outPtr == silence) {
                memset(pcmBuf, 0, sizeof(pcmBuf));
                outPtr = pcmBuf;
            }
            // Smooth natural volume mixing: comfortable ~26% max volume (sitting warmly behind song finish),
            // with 1.2s cosine swell-in and 2.2s smooth quadratic fade-out tail
            const float maxCheerVol = 0.26f;
            const int fadeInFrames = 48000 * 120 / 100; // ~1.20s smooth swell
            const int fadeOutFrames = 48000 * 22 / 10;  // ~2.20s natural fade tail
            const int fadeOutStart = CHEER_FRAMES - fadeOutFrames;

            for (int f = 0; f < GRAIN && activeCheerPos < CHEER_FRAMES; f++, activeCheerPos++) {
                float env = 1.0f;
                if (activeCheerPos < fadeInFrames) {
                    float s = (float)activeCheerPos / (float)fadeInFrames;
                    env = 0.5f * (1.0f - cosf(s * 3.14159265f)); // Smooth cosine swell
                } else if (activeCheerPos > fadeOutStart) {
                    float tail = (float)(CHEER_FRAMES - activeCheerPos) / (float)fadeOutFrames;
                    env = tail * tail; // Quadratic fade-out
                }
                float gain = maxCheerVol * env;

                int cL = (int)((float)g_crowdCheerBank[activeCheerPos * 2] * gain);
                int cR = (int)((float)g_crowdCheerBank[activeCheerPos * 2 + 1] * gain);
                int L = (int)outPtr[f * 2]     + cL;
                int R = (int)outPtr[f * 2 + 1] + cR;
                outPtr[f * 2]     = (short)std::clamp(L, -32768, 32767);
                outPtr[f * 2 + 1] = (short)std::clamp(R, -32768, 32767);
            }
        }

        sceAudioOutOutput(g_audio, outPtr);
        g_audioTicks.fetch_add(GRAIN);

        OrbisPadData pd;
        if (scePadReadState(g_pad, &pd) != 0) {
            // Manette absente ou eteinte : on continue quand meme pour la guitare USB
            memset(&pd, 0, sizeof(pd));
            if (sizeof(OrbisPadData) >= 8) {
                uint8_t* rawp = reinterpret_cast<uint8_t*>(&pd);
                rawp[4] = rawp[5] = rawp[6] = rawp[7] = 0x80; // sticks au centre
            }
        }
        int b = pd.buttons;
        const int padOnlyButtons = b; // boutons de la manette seule (avant ajout de la guitare)

        // Guitare Guitar Hero PS3 (dongle USB) : strum = croix haut/bas, Start = pause partout ;
        // dans les menus : vert = X (valider), rouge = O (retour), jaune = triangle,
        // bleu = L1 / orange = R1 (section precedente / suivante), Select = carre.
        // En jeu, les frettes vont directement aux colonnes (plus bas), sans passer par les
        // profils manette, pour ne pas entrer en conflit avec un remappage.
        GhGuitarState gh = ghGuitarRead();
        if (gh.connected) {
            if (gh.hat == GH_HAT_UP)   b |= ORBIS_PAD_BUTTON_UP;
            if (gh.hat == GH_HAT_DOWN) b |= ORBIS_PAD_BUTTON_DOWN;
            if (gh.buttons & GH_BTN_START) b |= ORBIS_PAD_BUTTON_OPTIONS;
            if (state != STATE_PLAYING) {
                if (gh.hat == GH_HAT_LEFT)  b |= ORBIS_PAD_BUTTON_LEFT;
                if (gh.hat == GH_HAT_RIGHT) b |= ORBIS_PAD_BUTTON_RIGHT;
                if (gh.frets & 0x01) b |= ORBIS_PAD_BUTTON_CROSS;
                if (gh.frets & 0x02) b |= ORBIS_PAD_BUTTON_CIRCLE;
                if (gh.frets & 0x04) b |= ORBIS_PAD_BUTTON_TRIANGLE;
                if (gh.frets & 0x08) b |= ORBIS_PAD_BUTTON_L1;
                if (gh.frets & 0x10) b |= ORBIS_PAD_BUTTON_R1;
                if (gh.buttons & GH_BTN_SELECT) b |= ORBIS_PAD_BUTTON_SQUARE;
                if (gh.buttons & GH_BTN_PS)     b |= ORBIS_PAD_BUTTON_R2; // tri des morceaux, recherche
            }
            // Star Power : bouton Select ou guitare levee (front montant uniquement)
            static bool s_ghPrevSp = false;
            bool spNow = (gh.buttons & GH_BTN_SELECT) || gh.tilted;
            if (spNow && !s_ghPrevSp && state == STATE_PLAYING) g_ghStarPowerRequest.store(true);
            s_ghPrevSp = spNow;
        }

        // Track live Whammy bar / Analog Stick deflection (smoothed envelope)
        float rawWhammy = (state == STATE_PLAYING) ? extractWhammyFromPad(pd, b) : 0.0f;
        if (gh.connected && state == STATE_PLAYING) rawWhammy = std::max(rawWhammy, gh.whammy);
        float curWhammy = g_whammyAmount.load();
        float nextWhammy = (rawWhammy > curWhammy)
            ? std::min(1.0f, curWhammy + 0.08f)
            : std::max(0.0f, curWhammy - 0.035f);
        g_whammyAmount.store(nextWhammy);

        // Real-time 5-lane fret evaluation from customizable g_laneMasks[0..4]
        int held = 0;
        for (int l = 0; l < 5; l++) {
            if (b & g_laneMasks[l].load()) {
                held |= (1 << l);
            }
        }
        if (gh.connected) held |= gh.frets; // frettes guitare -> colonnes 1..5
        g_held.store(held);

        int pressed = b & ~prev;
        int justPressedFrets = held & ~prevHeld;
        prev = b;
        prevHeld = held;

        if (pressed != 0) {
            g_uiPressed.fetch_or(pressed);
        }

        // Repetition automatique haut / bas dans les menus (strum ou croix maintenus) :
        // 1re repetition apres ~375 ms, puis toutes les ~75 ms, et ~32 ms apres 2,3 s de maintien.
        // (une boucle = GRAIN echantillons = ~10,7 ms)
        {
            static int s_navHoldTicks = 0, s_navHoldBits = 0;
            int dirBits = (state != STATE_PLAYING) ? (b & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN)) : 0;
            if (dirBits != 0 && dirBits == s_navHoldBits) {
                int t = ++s_navHoldTicks;
                int period = (t > 250) ? 3 : 7;
                if (t >= 35 && ((t - 35) % period) == 0) g_uiPressed.fetch_or(dirBits);
            } else {
                s_navHoldBits = dirBits;
                s_navHoldTicks = 0;
            }
        }

        // Assistant de calibrage : horodatage des strums (meme formule que songTime(), sans calib_ms)
        if (g_calibAudioActive.load() &&
            (pressed & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_CROSS))) {
            int n = g_calibHitCount.load();
            if (n < 64) {
                g_calibHits[n] = (double)(g_calibFrame.load() - 2 * GRAIN) / RATE - HW_AUDIO_LATENCY_SEC;
                g_calibHitCount.store(n + 1);
            }
        }

        static int s_stickDebounceY = 0;
        static int s_stickDebounceX = 0;
        if (s_stickDebounceY > 0) s_stickDebounceY--;
        if (s_stickDebounceX > 0) s_stickDebounceX--;
        if (sizeof(OrbisPadData) >= 8) {
            const uint8_t* raw = reinterpret_cast<const uint8_t*>(&pd);
            int lx = (int)raw[4]; // left stick X: 0=left, 255=right
            int ly = (int)raw[5]; // left stick Y: 0=up, 255=down
            int rx = (int)raw[6]; // right stick X
            int ry = (int)raw[7]; // right stick Y

            if (ly >= 85 && ly <= 170 && ry >= 85 && ry <= 170) {
                s_stickDebounceY = 0;
            } else if (s_stickDebounceY == 0) {
                if (ry < 50 || ly < 50) {
                    g_stickYDelta.store(-1);
                    s_stickDebounceY = 38;
                } else if (ry > 205 || ly > 205) {
                    g_stickYDelta.store(1);
                    s_stickDebounceY = 38;
                }
            }

            if (lx >= 85 && lx <= 170 && rx >= 85 && rx <= 170) {
                s_stickDebounceX = 0;
            } else if (s_stickDebounceX == 0) {
                if (rx < 50 || lx < 50) {
                    g_stickXDelta.store(-1);
                    s_stickDebounceX = 48;
                } else if (rx > 205 || lx > 205) {
                    g_stickXDelta.store(1);
                    s_stickDebounceX = 48;
                }
            }
        }

        // Coups de mediator comptes par le dongle depuis la derniere boucle (aucun n'est perdu,
        // meme s'il dure moins que l'intervalle de lecture). Consomme a chaque boucle pour ne
        // jamais rejouer des coups anciens en entrant dans un morceau.
        static uint32_t s_ghLastStrum = 0;
        uint32_t ghStrumNow = g_ghStrumCount.load();
        int ghNewStrums = (int)(ghStrumNow - s_ghLastStrum);
        s_ghLastStrum = ghStrumNow;

        // Deux sources independantes, jamais additionnees pour un meme coup :
        //  - la croix de la MANETTE seule (front montant sur ses propres boutons) ;
        //  - les coups de la GUITARE, comptes par le dongle (la croix injectee par la guitare
        //    n'est plus utilisee pour le strum : c'etait la cause des doubles coups).
        static int s_prevPadOnly = 0;
        bool padStrum = ((padOnlyButtons & ~s_prevPadOnly) & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN)) != 0;
        s_prevPadOnly = padOnlyButtons;

        if (state == STATE_PLAYING) {
            int guitarStrums = std::min(std::max(ghNewStrums, 0), 3);
            bool tapTriggered = g_tapMode.load() && (justPressedFrets != 0);
            if (padStrum || guitarStrums > 0 || tapTriggered) {
                double t = songTime();
                const int ghDir = (int)g_ghStrumLastDir.load();
                auto push = [&](int jp, bool isTap, int src) {
                    uint32_t h = g_head.load();
                    int dir = src == 1 ? ghDir : src == 2 ? ((padOnlyButtons & ORBIS_PAD_BUTTON_UP) ? 1 : 2) : 0;
                    g_ring[h % 256] = {t, held, jp, isTap, src, dir};
                    g_head.store(h + 1);
                };
                int first = 1;
                for (int e = 0; e < guitarStrums; e++) { push(first ? justPressedFrets : 0, false, 1); first = 0; }
                if (padStrum) { push(first ? justPressedFrets : 0, false, 2); first = 0; }
                if (first && tapTriggered) push(justPressedFrets, true, 3);
            }
        }
    }
    return nullptr;
}

static bool g_menuVideoModeActive = false;

static void ensureMenuBackdropVideoOpen(bool forceNextRandom = false) {
    if (!g_menuBgVideoEnabled) {
        if (g_menuVideoModeActive) {
            g_mp4Player.close();
            g_menuVideoModeActive = false;
        }
        return;
    }
    if (forceNextRandom || !g_menuVideoModeActive || !g_mp4Player.isDecodable) {
        g_mp4Player.close();
        openSongOrDefaultVideo(g_mp4Player, "");
        g_menuVideoModeActive = g_mp4Player.isDecodable;
    }
}

static void renderMenuBackdrop(uint32_t* fb, int darkenAlpha = 22) {
    double menuTimeSec = (double)g_audioTicks.load() / (double)RATE;
    if (g_menuBgVideoEnabled && g_menuVideoModeActive && g_mp4Player.isDecodable) {
        if (g_mp4Player.updateAndBlitMenuBackdrop(menuTimeSec, fb, g_themeBgPrimary, g_themeBgSecondary, darkenAlpha)) {
            return;
        }
    }
    gradRectV(fb, 0, 0, W, H, g_themeBgPrimary, g_themeBgSecondary);
}

// ---------------------------------------------------------------- Load Song & Difficulty
static bool startSongSession(const SongEntry& se, int diffIdx, double customStartSec, Chart& chart, Game& game) {
    g_appState.store(STATE_TRACKLIST);

    game.toleranceExtra = timingToleranceSec(); // fenetres de jugement + tolerance choisie
    // Nouveau journal des entrees pour ce morceau (/data/GH/input_log.txt)
    if (g_inputLog) fclose(g_inputLog);
    g_inputLog = fopen("/data/GH/input_log.txt", "w");
    inputLogf("# %s - %s | difficulte %d | audio %+d ms | video %+d ms | guitare USB %s | tap %s | depart %.1f s",
              se.artist.c_str(), se.title.c_str(), diffIdx, g_calibMs.load(), g_videoMs.load(),
              g_ghConnected.load() ? "oui" : "non", g_tapMode.load() ? "oui" : "non", customStartSec);
    inputLogf("# temps (s) | evenement | frettes : G R Y B O (point = relachee)");

    pthread_mutex_lock(&g_vorbisMutex);
    for (int s = 0; s < MAX_AUDIO_STEMS; s++) {
        g_audioStems[s].close();
        g_isGuitarStem[s] = false;
    }
    g_numAudioStems = 0;
    g_silentClockFallback = false;
    g_guitarStemMuted.store(false);

    uint64_t maxSamples = 0;
    std::vector<std::string> stems = se.audioStemPaths;
    std::string dummyFmt;
    if (stems.empty()) {
        collectSongAudioStems(se.dir, se.prefix, stems, dummyFmt);
    }

    // Open all discovered stems natively (.opus, .ogg, .mp3, .flac, .wav)
    for (size_t i = 0; i < stems.size() && g_numAudioStems < MAX_AUDIO_STEMS; i++) {
        if (g_audioStems[g_numAudioStems].open(stems[i])) {
            uint64_t len = g_audioStems[g_numAudioStems].totalSamples48k;
            if (len > maxSamples) maxSamples = len;
            std::string lowerPath = stems[i];
            for (char& c : lowerPath) c = (char)std::tolower((unsigned char)c);
            g_isGuitarStem[g_numAudioStems] = (lowerPath.find("guitar") != std::string::npos ||
                                               lowerPath.find("rhythm") != std::string::npos);
            g_numAudioStems++;
        }
    }

    // Fallback check for sibling song.opus / song.ogg / song.mp3 / song.flac / song.wav
    if (g_numAudioStems == 0) {
        const char* fallbacks[] = {"song.opus", "song.ogg", "song.mp3", "song.flac", "song.wav", "guitar.opus", "guitar.ogg", "audio.opus", "audio.ogg"};
        for (const char* fbName : fallbacks) {
            std::string cand = se.dir + se.prefix + fbName;
            if (fileExists(cand) && g_audioStems[0].open(cand)) {
                maxSamples = g_audioStems[0].totalSamples48k;
                g_isGuitarStem[0] = false;
                g_numAudioStems = 1;
                break;
            }
        }
    }

    Chart loaded;
    std::string used;
    if (!loadAnySongChartInDir(se, diffIdx, loaded, &used) || loaded.notes.empty()) {
        double audioDurSec = (maxSamples > 0) ? ((double)maxSamples / (double)RATE) : 210.0;
        generateProceduralFallbackChart(audioDurSec, diffIdx, se.title + se.artist, loaded);
    }

    loaded.title = se.title;
    loaded.artist = se.artist;
    loaded.charter = se.charter;

    if (se.delaySec != 0.0) {
        for (auto& n : loaded.notes) n.time += se.delaySec;
        for (auto& s : loaded.sections) s.time += se.delaySec;
        for (auto& l : loaded.lyrics) {
            l.time += se.delaySec;
            l.endTime += se.delaySec;
            for (auto& w : l.words) w.time += se.delaySec;
        }
    }
    if (loaded.lyrics.empty()) {
        loadSongLyricsFile(se.dir, loaded.lyrics);
    }
    if (!se.chapters.empty() && loaded.sections.size() < se.chapters.size()) {
        loaded.sections = se.chapters;
    }

    double chartDur = loaded.notes.empty() ? 210.0 : (loaded.notes.back().time + loaded.notes.back().sustain + 6.0);
    uint64_t chartSamples = (uint64_t)(chartDur * RATE);
    if (g_numAudioStems == 0) {
        g_silentClockFallback = true;
        maxSamples = chartSamples;
    } else if (maxSamples < chartSamples) {
        // Ensure audio playback window never cuts off before the last note ends
        maxSamples = chartSamples;
    }

    if (maxSamples == 0) maxSamples = (uint64_t)(RATE * 600);
    g_totalFrames = (int64_t)maxSamples;
    pthread_mutex_unlock(&g_vorbisMutex);

    chart = loaded;
    game.reset(&chart, diffIdx);

    // Stage background image fallback: ONLY use dedicated widescreen stage backgrounds,
    // NEVER stretch square album.png/album.jpg/cover.png/cover.jpg as the stage background!
    std::string songBg;
    const char* extList[] = {
        "background.png", "background.jpg", "background.jpeg",
        "bg.png", "bg.jpg", "bg.jpeg",
        "video.png", "video.jpg"
    };
    for (const char* ext : extList) {
        std::string cand = se.dir + ext;
        if (FILE* f = fopen(cand.c_str(), "rb")) {
            fclose(f);
            songBg = cand;
            break;
        }
    }

    // Open song's own .mp4 if present & prioritized; otherwise open selected/random background MP4!
    g_menuVideoModeActive = false;
    g_mp4Player.close();
    openSongOrDefaultVideo(g_mp4Player, se.dir);

    if (g_randomHighwayEachSong) {
        fretboardTheme = pickRandomHighwayIndex(fretboardTheme);
    }

    buildStageCaches(songBg.empty() ? nullptr : songBg.c_str(), fretboardTheme);

    double startSec = (customStartSec > 0.0) ? customStartSec : se.startOffsetSec;
    int64_t initialFrame = (startSec > 0.0) ? (int64_t)(startSec * RATE) : -(int64_t)(LEAD * RATE);
    g_submitted.store(initialFrame);
    if (startSec > 0.0) {
        game.seekTo(startSec);
        requestSeekSec(startSec);
    } else {
        requestSeekSec(-LEAD);
    }

    g_tail.store(g_head.load());
    g_appState.store(STATE_PLAYING);
    return true;
}

// ============================================================================
// MYLIVEWALLPAPERS REAL WALLPAPER FRAME PREVIEW & THUMBNAIL RENDERERS (v1.56)
// Displays the actual decoded H.264 IDR keyframe / thumbnail fetched directly
// from https://mylivewallpapers.com/wp-content/uploads/... (zero fake art!)
// ============================================================================
static void drawWallpaperPhotoThumbnail(uint32_t* fb, int tx, int ty, int tw, int th, const MlwWallpaperItem& item) {
    if (tw <= 0 || th <= 0) return;
    ensureMlwPreviewWorkerRunning();

    if (!blitMlwRealPreviewRect(fb, W, H, tx, ty, tw, th, item.id)) {
        rect(fb, tx, ty, tw, th, C(10, 16, 30));
        drawTextCentered(fb, tx + tw / 2, ty + th / 2 - 6, 1, "LOAD", C(148, 163, 184));
    }
    // Crisp 1px outline without darkening the decoded video frame!
    hline(fb, tx, tx + tw, ty, 1, C(56, 189, 248));
    hline(fb, tx, tx + tw, ty + th - 1, 1, C(56, 189, 248));
    vline(fb, tx, ty, ty + th, 1, C(56, 189, 248));
    vline(fb, tx + tw - 1, ty, ty + th, 1, C(56, 189, 248));
}

static void drawWallpaperPhotoPreview(uint32_t* fb, int px, int py, int pw, int ph, const MlwWallpaperItem& item, double animTime) {
    (void)animTime;
    if (pw <= 0 || ph <= 0) return;
    ensureMlwPreviewWorkerRunning();

    bool hasRealPreview = blitMlwRealPreviewRect(fb, W, H, px, py, pw, ph, item.id);
    if (!hasRealPreview) {
        rect(fb, px, py, pw, ph, C(8, 14, 26));
        drawTextHDCentered(fb, px + pw / 2, py + ph / 2 - 12,
                           "FETCHING PREVIEW...", C(250, 204, 21), false, pw - 16);
        drawTextHDCentered(fb, px + pw / 2, py + ph / 2 + 12,
                           item.resolution.c_str(), C(148, 163, 184), false, pw - 16);
    }

    // Viewfinder Corner Brackets strictly inside bounds
    const int bLen = 14, bThick = 2;
    uint32_t hudCol = C(56, 189, 248);
    rect(fb, px + 4, py + 4, bLen, bThick, hudCol);
    rect(fb, px + 4, py + 4, bThick, bLen, hudCol);
    rect(fb, px + pw - 4 - bLen, py + 4, bLen, bThick, hudCol);
    rect(fb, px + pw - 4 - bThick, py + 4, bThick, bLen, hudCol);
    rect(fb, px + 4, py + ph - 4 - bThick, bLen, bThick, hudCol);
    rect(fb, px + 4, py + ph - 4 - bLen, bThick, bLen, hudCol);
    rect(fb, px + pw - 4 - bLen, py + ph - 4 - bThick, bLen, bThick, hudCol);
    rect(fb, px + pw - 4 - bThick, py + ph - 4 - bLen, bThick, bLen, hudCol);

    // Bounded bottom status pill inside the frame
    rectAlpha(fb, px + 8, py + ph - 26, pw - 16, 20, C(4, 8, 18), 195);
    drawTextHDCentered(fb, px + pw / 2, py + ph - 24,
                       hasRealPreview ? "LIVE VIDEO PREVIEW" : "CONNECTING...",
                       hasRealPreview ? C(52, 211, 153) : C(250, 204, 21), false, pw - 20);

    // Crisp 2px neon outline without darkening the decoded video preview!
    hline(fb, px, px + pw, py, 2, C(168, 85, 247));
    hline(fb, px, px + pw, py + ph - 2, 2, C(168, 85, 247));
    vline(fb, px, py, py + ph, 2, C(168, 85, 247));
    vline(fb, px + pw - 2, py, py + ph, 2, C(168, 85, 247));
}


// ---------------------------------------------------------------- Main Application Loop
// ---------------------------------------------------------------- Assistants de calibrage (Settings > Audio & Calibration)
enum {
    CALIB_NONE = 0,
    CALIB_AUDIO_RUN, CALIB_AUDIO_RESULT,
    CALIB_TILT_REST, CALIB_TILT_UP, CALIB_TILT_RESULT
};
static int   g_calibWizard = CALIB_NONE;
static int   g_calibResultMs = 0, g_calibSpreadMs = 0, g_calibValid = 0;
static float g_tiltSmooth = -1.0f;
static int   g_tiltCapturedRest = 0;
static const char* g_calibMsg = "";
static bool  g_calibVideo = false; // false = etape audio (clics), true = etape video (notes qui descendent)
static int   g_pendingAudioMs = 0;  // resultat de l'etape audio, applique seulement a la fin de l'etape video

// Calibrage audio : on gratte sur des clics -> calib_ms (jugement des notes).
// Calibrage video : on gratte sur des flashs silencieux -> video_ms (avance d'affichage).
// Les deux mesurent avec la meme horloge (trames audio generees), voir songTime().
static void calibAudioStart(bool video = false) {
    g_calibAudioActive.store(false);
    g_calibVideo = video;
    g_calibClicksAudible.store(!video);
    g_calibHitCount.store(0);
    g_calibFrame.store(0);
    g_calibAudioActive.store(true);
    g_calibWizard = CALIB_AUDIO_RUN;
}

static void calibAudioFinish() {
    g_calibAudioActive.store(false);
    const double period = (double)CALIB_PERIOD / RATE;
    const double t0 = (double)CALIB_FIRST_FRAME / RATE;
    bool used[CALIB_TOTAL] = {false};
    std::vector<double> offs;
    int n = std::min(g_calibHitCount.load(), 64);
    for (int i = 0; i < n; i++) {
        // Video : les flashs sont dessines selon l'horloge brute (sans la latence materielle audio)
        double raw = g_calibHits[i] + (g_calibVideo ? HW_AUDIO_LATENCY_SEC : 0.0);
        int k = (int)std::floor((raw - t0) / period + 0.5);
        if (k < CALIB_COUNTIN || k >= CALIB_TOTAL || used[k]) continue; // decompte ignore, 1 strum par clic
        double off = raw - (t0 + k * period);
        if (std::fabs(off) > 0.25) continue;
        used[k] = true;
        offs.push_back(off);
    }
    g_calibValid = (int)offs.size();
    if (g_calibValid >= 8) {
        std::sort(offs.begin(), offs.end());
        double med = offs[offs.size() / 2];
        std::vector<double> dev;
        for (double o : offs) dev.push_back(std::fabs(o - med));
        std::sort(dev.begin(), dev.end());
        g_calibResultMs = (int)std::lround(med * 1000.0);
        g_calibSpreadMs = (int)std::lround(dev[dev.size() / 2] * 1000.0);
    }
    g_calibWizard = CALIB_AUDIO_RESULT;
}

static void calibWizardInput(int pressed) {
    switch (g_calibWizard) {
    case CALIB_AUDIO_RUN:
        if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
            g_calibAudioActive.store(false);
            g_calibWizard = CALIB_NONE;
        } else if (g_calibFrame.load() > CALIB_FIRST_FRAME + CALIB_TOTAL * CALIB_PERIOD + RATE / 2) {
            calibAudioFinish();
        }
        break;
    case CALIB_AUDIO_RESULT:
        // Parcours guide en 2 etapes : audio (clics) puis video (notes qui descendent).
        // Rien n'est applique avant la fin de l'etape video.
        if ((pressed & ORBIS_PAD_BUTTON_CROSS) && g_calibValid >= 8) {
            if (!g_calibVideo) {
                g_pendingAudioMs = std::clamp(g_calibResultMs, -250, 250);
                calibAudioStart(true);
            } else {
                g_calibMs.store(g_pendingAudioMs);
                g_videoMs.store(std::clamp(g_calibResultMs, -250, 250));
                saveUserSettings();
                g_calibWizard = CALIB_NONE;
            }
        } else if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
            calibAudioStart(g_calibVideo);
        } else if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
            g_calibWizard = CALIB_NONE;
        }
        break;
    case CALIB_TILT_REST:
        if (pressed & ORBIS_PAD_BUTTON_CIRCLE) g_calibWizard = CALIB_NONE;
        else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && g_ghConnected.load() && g_tiltSmooth >= 0.0f) {
            g_tiltCapturedRest = (int)std::lround(g_tiltSmooth);
            g_calibMsg = "";
            g_calibWizard = CALIB_TILT_UP;
        }
        break;
    case CALIB_TILT_UP:
        if (pressed & ORBIS_PAD_BUTTON_CIRCLE) g_calibWizard = CALIB_NONE;
        else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && g_ghConnected.load()) {
            int up = (int)std::lround(g_tiltSmooth);
            int d = up - g_tiltCapturedRest;
            if (std::abs(d) < 20) {
                g_calibMsg = "MOVEMENT TOO SMALL - RAISE THE NECK HIGHER AND PRESS GREEN AGAIN";
            } else {
                g_ghCfg.tiltRest = g_tiltCapturedRest;
                g_ghCfg.tiltDirection = (d > 0) ? 1 : -1;
                g_ghCfg.tiltThreshold = std::max(15, std::abs(d) / 2);
                g_ghTiltRest.store(g_tiltCapturedRest);
                saveUserSettings();
                g_calibMsg = "";
                g_calibWizard = CALIB_TILT_RESULT;
            }
        }
        break;
    case CALIB_TILT_RESULT:
        if (pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_CIRCLE)) g_calibWizard = CALIB_NONE;
        break;
    default:
        break;
    }
}

static void drawCalibWizard(uint32_t* fb) {
    if (g_calibWizard == CALIB_NONE) return;
    if (g_ghConnected.load()) {
        float raw = (float)g_ghTiltRaw.load();
        g_tiltSmooth = (g_tiltSmooth < 0.0f) ? raw : g_tiltSmooth * 0.85f + raw * 0.15f;
    }

    rectAlpha(fb, 0, 0, W, H, C(3, 8, 18), 210);
    const int mw = 1180, mh = 600, mx = (W - mw) / 2, my = (H - mh) / 2;
    borderRect(fb, mx, my, mw, mh, 3, C(10, 20, 36), C(253, 224, 71));
    const uint32_t white = C(255, 255, 255), soft = C(186, 200, 218), green = C(52, 211, 153),
                   yellow = C(253, 224, 71), red = C(248, 113, 113);
    char buf[200];

    if (g_calibWizard == CALIB_AUDIO_RUN || g_calibWizard == CALIB_AUDIO_RESULT) {
        drawTextHDCentered(fb, W / 2, my + 30,
                           g_calibVideo ? "CALIBRATION - STEP 2 OF 2: VIDEO" : "CALIBRATION - STEP 1 OF 2: AUDIO",
                           yellow, true, mw - 60);
    } else {
        drawTextHDCentered(fb, W / 2, my + 30, "USB GUITAR TILT CALIBRATION", yellow, true, mw - 60);
    }

    if (g_calibWizard == CALIB_AUDIO_RUN && g_calibVideo) {
        // Etape video : des notes descendent une piste, SANS SON, et on gratte quand elles touchent
        // la ligne. Elles sont placees avec la meme horloge que l'horodatage des strums
        // (trames generees - 2 grains, sans latence audio) : l'ecart mesure = retard de l'ecran.
        const double rawNow = (double)(g_calibFrame.load() - 2 * GRAIN) / RATE;
        const double t0 = (double)CALIB_FIRST_FRAME / RATE, period = (double)CALIB_PERIOD / RATE;
        int k = (int)std::floor((rawNow - t0) / period + 0.5);
        if (rawNow < t0 - period / 2) snprintf(buf, sizeof buf, "GET READY - WATCH THE NOTES");
        else if (k < CALIB_COUNTIN) snprintf(buf, sizeof buf, "COUNT-IN  %d / %d  -  JUST WATCH", std::max(1, k + 1), CALIB_COUNTIN);
        else if (k < CALIB_TOTAL) snprintf(buf, sizeof buf, "STRUM WHEN THE NOTE TOUCHES THE LINE  %d / %d",
                                           k - CALIB_COUNTIN + 1, CALIB_MEASURED);
        else snprintf(buf, sizeof buf, "ANALYSING...");
        drawTextHDCentered(fb, W / 2, my + 90, buf, white, false, mw - 60);

        const int laneW = 220, laneX = W / 2 - laneW / 2, laneTop = my + 135, lineY = my + 420;
        const double pxPerSec = 330.0;
        rect(fb, laneX, laneTop, laneW, lineY - laneTop + 40, C(18, 28, 46));
        rect(fb, laneX - 3, laneTop, 3, lineY - laneTop + 40, C(70, 90, 120));
        rect(fb, laneX + laneW, laneTop, 3, lineY - laneTop + 40, C(70, 90, 120));
        // Ligne de frappe + cible
        rect(fb, laneX - 40, lineY - 3, laneW + 80, 6, white);
        fillEllipseAA(fb, (float)(W / 2), (float)lineY, 44.0f, 22.0f, C(60, 72, 92));
        fillEllipseAA(fb, (float)(W / 2), (float)lineY, 36.0f, 16.0f, C(18, 28, 46));
        for (int i = 0; i < CALIB_TOTAL; i++) {
            double nt = t0 + i * period;
            double y = lineY - (nt - rawNow) * pxPerSec;
            if (y < laneTop - 20 || y > lineY + 30) continue;
            uint32_t c = (i < CALIB_COUNTIN) ? C(120, 130, 150) : g_hdGemCols[0];
            fillEllipseAA(fb, (float)(W / 2), (float)y, 40.0f, 18.0f, C(10, 12, 16));
            fillEllipseAA(fb, (float)(W / 2), (float)y, 34.0f, 14.0f, c);
            fillEllipseAA(fb, (float)(W / 2 - 10), (float)y - 5.0f, 9.0f, 4.0f, C(255, 255, 255), 150);
        }
        snprintf(buf, sizeof buf, "STRUMS DETECTED: %d", g_calibHitCount.load());
        drawTextHDCentered(fb, W / 2, my + 480, buf, soft, false, mw - 60);
        drawTextHDCentered(fb, W / 2, my + 515, "NO SOUND IN THIS STEP - TRUST YOUR EYES", soft, false, mw - 60);
        drawTextHDCentered(fb, W / 2, my + mh - 50, "[O] CANCEL", yellow, false, mw - 60);
    } else if (g_calibWizard == CALIB_AUDIO_RUN) {
        int64_t fr = g_calibFrame.load();
        int64_t rel = fr - CALIB_FIRST_FRAME;
        int k = rel < 0 ? -1 : (int)(rel / CALIB_PERIOD);
        bool flash = rel >= 0 && (rel % CALIB_PERIOD) < RATE / 8 && k < CALIB_TOTAL;
        if (k < 0) snprintf(buf, sizeof buf, "GET READY...");
        else if (k < CALIB_COUNTIN) snprintf(buf, sizeof buf, "COUNT-IN  %d / %d  -  JUST LISTEN", k + 1, CALIB_COUNTIN);
        else if (k < CALIB_TOTAL) snprintf(buf, sizeof buf, "STRUM ON EVERY CLICK  %d / %d", k - CALIB_COUNTIN + 1, CALIB_MEASURED);
        else snprintf(buf, sizeof buf, "ANALYSING...");
        drawTextHDCentered(fb, W / 2, my + 130, buf, white, true, mw - 60);

        for (int i = 0; i < 4; i++) {
            bool on = (k >= 0 && k < CALIB_TOTAL && (k % 4) == i);
            uint32_t c = on ? (flash ? yellow : C(120, 110, 40)) : C(40, 56, 80);
            int size = (i == 0) ? 90 : 70;
            rect(fb, W / 2 - 230 + i * 130 + (90 - size) / 2, my + 240 + (90 - size) / 2, size, size, c);
        }
        snprintf(buf, sizeof buf, "STRUMS DETECTED: %d", g_calibHitCount.load());
        drawTextHDCentered(fb, W / 2, my + 380, buf, soft, false, mw - 60);
        drawTextHDCentered(fb, W / 2, my + 440,
                           "STRUM (OR PRESS X) EXACTLY ON EACH CLICK - FOLLOW YOUR EARS, NOT THE SQUARES",
                           soft, false, mw - 60);
        drawTextHDCentered(fb, W / 2, my + mh - 56, "[O] CANCEL", yellow, false, mw - 60);
    } else if (g_calibWizard == CALIB_AUDIO_RESULT) {
        if (g_calibValid >= 8) {
            if (!g_calibVideo) {
                drawTextHDCentered(fb, W / 2, my + 110, "AUDIO OFFSET MEASURED", soft, false, mw - 60);
                snprintf(buf, sizeof buf, "%+d ms", std::clamp(g_calibResultMs, -250, 250));
                drawTextHDCentered(fb, W / 2, my + 150, buf, white, true, mw - 60);
                snprintf(buf, sizeof buf, "(CURRENTLY %+d ms - NOTHING IS APPLIED BEFORE THE VIDEO STEP)", g_calibMs.load());
            } else {
                // Recapitulatif des deux etapes : c'est ce qui sera applique
                snprintf(buf, sizeof buf, "AUDIO  %+d ms        VIDEO  %+d ms", g_pendingAudioMs,
                         std::clamp(g_calibResultMs, -250, 250));
                drawTextHDCentered(fb, W / 2, my + 140, buf, white, true, mw - 60);
                snprintf(buf, sizeof buf, "(CURRENTLY AUDIO %+d ms, VIDEO %+d ms)", g_calibMs.load(), g_videoMs.load());
            }
            drawTextHDCentered(fb, W / 2, my + 210, buf, soft, false, mw - 60);
            const char* q = g_calibSpreadMs <= 15 ? "YOUR TIMING: EXCELLENT, VERY STEADY"
                          : g_calibSpreadMs <= 30 ? "YOUR TIMING: GOOD"
                                                  : "YOUR TIMING: UNSTEADY - CONSIDER RETRYING";
            drawTextHDCentered(fb, W / 2, my + 280, q, g_calibSpreadMs <= 30 ? green : red, false, mw - 60);
            snprintf(buf, sizeof buf, "%d OF %d BEATS USED", g_calibValid, CALIB_MEASURED);
            drawTextHDCentered(fb, W / 2, my + 320, buf, soft, false, mw - 60);
            if (std::abs(g_calibResultMs) > 250)
                drawTextHDCentered(fb, W / 2, my + 380, "MEASURED BEYOND THE 250 ms LIMIT - CHECK YOUR TV GAME MODE.",
                                   red, false, mw - 60);
            drawTextHDCentered(fb, W / 2, my + mh - 56,
                               g_calibVideo ? "[X] APPLY BOTH     [TRIANGLE] RETRY VIDEO     [O] CANCEL"
                                            : "[X] NEXT: VIDEO STEP     [TRIANGLE] RETRY AUDIO     [O] CANCEL",
                               yellow, false, mw - 60);
        } else {
            snprintf(buf, sizeof buf, "NOT ENOUGH STRUMS ON THE BEAT (%d / %d)", g_calibValid, CALIB_MEASURED);
            drawTextHDCentered(fb, W / 2, my + 160, buf, red, true, mw - 60);
            drawTextHDCentered(fb, W / 2, my + 260,
                               g_calibVideo ? "STRUM ONCE EACH TIME A GREEN NOTE TOUCHES THE LINE."
                                            : "STRUM ONCE ON EVERY CLICK AFTER THE 4-CLICK COUNT-IN.",
                               soft, false, mw - 60);
            drawTextHDCentered(fb, W / 2, my + mh - 56, "[TRIANGLE] RETRY     [O] CANCEL", yellow, false, mw - 60);
        }
    } else {
        // --- Tilt ---
        if (!g_ghConnected.load()) {
            drawTextHDCentered(fb, W / 2, my + 180, "USB GUITAR NOT DETECTED", red, true, mw - 60);
            drawTextHDCentered(fb, W / 2, my + 270, "PLUG IN THE GUITAR HERO DONGLE AND TURN THE GUITAR ON.", soft, false, mw - 60);
            drawTextHDCentered(fb, W / 2, my + mh - 56, "[O] CLOSE", yellow, false, mw - 60);
            return;
        }
        if (g_calibWizard == CALIB_TILT_REST) {
            drawTextHDCentered(fb, W / 2, my + 120, "STEP 1 / 2: HOLD THE GUITAR IN YOUR NORMAL PLAYING POSITION", white, false, mw - 60);
            drawTextHDCentered(fb, W / 2, my + 170, "THEN PRESS GREEN (OR X)", soft, false, mw - 60);
        } else if (g_calibWizard == CALIB_TILT_UP) {
            drawTextHDCentered(fb, W / 2, my + 120, "STEP 2 / 2: RAISE THE NECK AS YOU WOULD FOR STAR POWER", white, false, mw - 60);
            drawTextHDCentered(fb, W / 2, my + 170, "KEEP IT UP AND PRESS GREEN (OR X)", soft, false, mw - 60);
        } else {
            snprintf(buf, sizeof buf, "TILT CALIBRATED  (REST %d, TRIGGER AT %s%d)", g_ghCfg.tiltRest,
                     g_ghCfg.tiltDirection > 0 ? "+" : "-", g_ghCfg.tiltThreshold);
            drawTextHDCentered(fb, W / 2, my + 120, buf, green, false, mw - 60);
            drawTextHDCentered(fb, W / 2, my + 170, "TRY IT: RAISE THE NECK AND WATCH THE INDICATOR BELOW", soft, false, mw - 60);
        }

        // Jauge du capteur (plage typique 300..700)
        const int gx = mx + 120, gy = my + 260, gw = mw - 240, gh = 40;
        borderRect(fb, gx, gy, gw, gh, 2, C(16, 28, 48), C(60, 80, 110));
        auto toX = [&](float v) { return gx + (int)std::clamp((v - 300.0f) / 400.0f * gw, 0.0f, (float)gw); };
        if (g_calibWizard != CALIB_TILT_REST)
            rect(fb, toX((float)(g_calibWizard == CALIB_TILT_UP ? g_tiltCapturedRest : g_ghCfg.tiltRest)) - 2, gy - 10, 4, gh + 20, soft);
        rect(fb, toX(g_tiltSmooth) - 6, gy + 4, 12, gh - 8, yellow);
        snprintf(buf, sizeof buf, "SENSOR: %d", (int)std::lround(g_tiltSmooth));
        drawTextHDCentered(fb, W / 2, gy + 60, buf, soft, false, mw - 60);

        if (g_calibWizard == CALIB_TILT_RESULT) {
            bool tilted = ghGuitarRead().tilted;
            drawTextHDCentered(fb, W / 2, my + 400, tilted ? "STAR POWER TILT: ON" : "STAR POWER TILT: OFF",
                               tilted ? green : soft, true, mw - 60);
            drawTextHDCentered(fb, W / 2, my + mh - 56, "[X] / [O] DONE", yellow, false, mw - 60);
        } else {
            if (g_calibMsg[0]) drawTextHDCentered(fb, W / 2, my + 400, g_calibMsg, red, false, mw - 60);
            drawTextHDCentered(fb, W / 2, my + mh - 56, "[GREEN / X] CONFIRM     [O] CANCEL", yellow, false, mw - 60);
        }
    }
}

int main() {
    OrbisUserServiceInitializeParams up; up.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&up);
    OrbisUserServiceUserId uid = 0; sceUserServiceGetInitialUser(&uid);

    if (!videoInit()) { for (;;) sceKernelUsleep(1000000); }
    sceSystemServiceHideSplashScreen();

    initGuitarFlubSounds();
    initCrowdCheerSound();
    g_hdTranslate = trDraw; // interface traduite selon le reglage de langue (lang.h)
    scanUserHighways(); // pistes personnalisees de /data/GH/highways (avant le chargement des reglages)
    loadUserSettings();
    loadSongPlayStats();
    initStarLookups();
    initOfficialCloneHeroLogo();
    initBridgeDefaultCatalog();
    buildStageCaches(nullptr, fretboardTheme);
    ensureMenuBackdropVideoOpen(true);

    std::vector<SongEntry> catalog = discoverSongs();

    scePadInit();
    g_pad = scePadOpen(uid, 0, 0, NULL);
    ghGuitarStart(); // Guitares Guitar Hero PS3 (dongle USB), lues hors scePad
    sceAudioOutInit();
    g_audio = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, GRAIN, RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    g_submitted.store(-(int64_t)(LEAD * RATE));
    pthread_t th; pthread_create(&th, NULL, audioThread, NULL);

    Chart chart;
    Game g;
    int prevGameFlubEvents = 0;

    int selectedSong = 0;
    int selectedDiff = 2; // Default to HARD (0=EASY, 1=MEDIUM, 2=HARD, 3=EXPERT)
    bool showDiffModal = false;
    int selectedChapterIdx = 0;
    int pauseCursor = 0;
    int pauseSectionCursor = 0;
    size_t cachedSectionIdx = 0;
    int resultsCursor = 0;
    int songOutroFrames = 0;

    const char* diffNames[4] = {"EASY", "MEDIUM", "HARD", "EXPERT"};
    const char* diffDescs[4] = {
        "3 FRETS (GREEN / RED / YELLOW)  •  RELAXED SPEED",
        "4 FRETS (GREEN .. BLUE)  •  BALANCED SPEED",
        "5 FRETS (ALL 5 LANES)  •  FAST HIGHWAY",
        "5 FRETS (FULL CHART & CHORDS)  •  PRO CLONE HERO SPEED"
    };
    const double diffHighwayDur[4] = {1.50, 1.32, 1.16, 1.04};
    const uint32_t diffCols[4] = {C(34, 197, 94), C(250, 204, 21), C(249, 115, 22), C(239, 68, 68)};

    const uint32_t col[6]    = {C(22, 196, 46), C(228, 30, 42), C(245, 208, 12), C(30, 118, 242), C(238, 116, 14), C(179, 0, 255)};
    const uint32_t bright[6] = {C(74, 245, 96), C(255, 82, 92), C(255, 242, 75), C(96, 175, 255), C(255, 168, 56), C(216, 115, 255)};

    int mainMenuCursor = 0;
    const char* mainMenuLabels[6] = {
        "QUICKPLAY", "ENCHOR.US SONG STORE", "RHYTHMVERSE SONG STORE", "MYLIVEWALLPAPERS BG STORE", "SETTINGS & CALIBRATION", "QUIT"
    };
    char scanBannerText[128] = "";
    int scanBannerTimer = 0;
    char calibToastText[96] = "";
    int calibToastTimer = 0;

    for (;;) {
        // All rendering targets CPU-cached g_workFb for zero uncached video-memory reads!
        uint32_t* fb = g_workFb;
        int pressed = g_uiPressed.exchange(0);
        g_hdGuitarHints = g_ghConnected.load(); // aides d'ecran en pastilles de frettes si guitare USB
        int state = g_appState.load();
        if (state != STATE_PLAYING && (g_bridgeNeedsCatalogRefresh.exchange(false) || g_rvNeedsCatalogRefresh.exchange(false))) {
            refreshBridgeInstalledFlags();
            refreshRhythmverseInstalledFlags();
            catalog = discoverSongs();
        }
        if (state != STATE_PLAYING && g_mlwNeedsBgRefresh.exchange(false)) {
            ensureMenuBackdropVideoOpen(true);
        }

        // ====================================================================
        // SCREEN 0: CLONE HERO MAIN MENU TITLE SCREEN (WITH 1080P60 VIDEO BACKDROP)
        // ====================================================================
        if (state == STATE_MAIN_MENU) {
            ensureMenuBackdropVideoOpen(false);

            int stickY = g_stickYDelta.exchange(0);
            if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                mainMenuCursor = (mainMenuCursor - 1 + 6) % 6;
            }
            if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                mainMenuCursor = (mainMenuCursor + 1) % 6;
            }
            if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                g_selectedBgDropdownIdx = 0; // Switch to next random video
                ensureMenuBackdropVideoOpen(true);
            }
            if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                if (mainMenuCursor == 0) {
                    if (catalog.empty() || g_catalogDirty.exchange(false)) catalog = discoverSongs();
                    showDiffModal = false;
                    g_appState.store(STATE_TRACKLIST);
                    flip();
                    continue;
                } else if (mainMenuCursor == 1) {
                    initBridgeDefaultCatalog();
                    refreshBridgeInstalledFlags();
                    g_appState.store(STATE_BRIDGE_STORE);
                    flip();
                    continue;
                } else if (mainMenuCursor == 2) {
                    initRhythmverseDefaultCatalog();
                    refreshRhythmverseInstalledFlags();
                    g_appState.store(STATE_RHYTHMVERSE_STORE);
                    flip();
                    continue;
                } else if (mainMenuCursor == 3) {
                    initMlwCuratedCatalog();
                    refreshMlwInstalledFlags();
                    ensureMlwPreviewWorkerRunning();
                    startMlwLiveCatalogFetch();
                    g_appState.store(STATE_MYLIVEWALLPAPERS_STORE);
                    flip();
                    continue;
                } else if (mainMenuCursor == 4) {
                    g_remapListeningLane = -1;
                    g_appState.store(STATE_SETTINGS);
                    settingsCursor = 0;
                    flip();
                    continue;
                } else if (mainMenuCursor == 5) {
                    // Clean Orbis OS shutdown: stop audio & decode threads, close handles, and return to PS4 dashboard without crashing
                    saveUserSettings();
                    saveSongPlayStats();
                    g_appQuitRequested.store(true);
                    pthread_join(th, nullptr);
                    g_mp4Player.close();
                    if (g_audio >= 0) {
                        sceAudioOutClose(g_audio);
                        g_audio = -1;
                    }
                    if (g_pad >= 0) {
                        scePadClose(g_pad);
                        g_pad = -1;
                    }
                    sceSystemServiceLoadExec("exit", nullptr);
                    return 0;
                }
            }

            // Live 1080p60 MP4 Background Video (20 Real NASA/ESA Space & Galaxies or User MP4s)
            renderMenuBackdrop(fb);

            // Scaled Official-Style 3D Metallic "CLONE HERO" Logo above the QUICKPLAY button on the left
            drawOfficialCloneHeroLogo(fb, 336, 36);

            // Left Menu Stack (6 Items below the Clone Hero Logo)
            for (int i = 0; i < 6; i++) {
                int by = 248 + i * 72;
                bool isSel = (i == mainMenuCursor);
                if (isSel) {
                    drawSlantedButton(fb, 96, by, 480, 58, 0.16f, C(250, 250, 252), g_themeTrimPrimary, 3);
                    drawTextHD(fb, 142, by + 15, mainMenuLabels[i], C(14, 18, 28), false, 410);
                } else {
                    bool isStore = (i == 1 || i == 2 || i == 3);
                    uint32_t storeCol = (i == 3) ? C(168, 85, 247) : C(52, 211, 153);
                    uint32_t storeTxt = (i == 3) ? C(233, 213, 255) : C(167, 243, 208);
                    drawSlantedButton(fb, 96, by, 480, 58, 0.16f,
                                      lerpCol(g_themeBgSecondary, C(12, 24, 42), 130),
                                      isStore ? storeCol : g_themeTrimSecondary, 2);
                    drawTextHD(fb, 142, by + 15, mainMenuLabels[i],
                               isStore ? storeTxt : C(226, 232, 240), false, 410);
                }
            }

            // Top Right Version + Creator Tag ("by rieuxmin") & Compact Now Playing Card
            char buildCreatorBuf[96];
            snprintf(buildCreatorBuf, sizeof(buildCreatorBuf), "%s  •  by rieuxmin", BUILD_FULL_STR);
            drawTextHDRight(fb, W - 48, 34, buildCreatorBuf, g_themeTrimPrimary, false);
            drawTextHDRight(fb, W - 48, 176,
                            g_ghConnected.load() ? "USB GUITAR: CONNECTED" : "USB GUITAR: NOT DETECTED",
                            g_ghConnected.load() ? C(52, 211, 153) : C(148, 163, 184), false);
            borderRect(fb, W - 472, 68, 424, 96, 2,
                       lerpCol(g_themeBgSecondary, C(12, 20, 34), 125), g_themeTrimPrimary);
            if (!catalog.empty()) {
                const SongEntry& previewSong = catalog[selectedSong];
                drawTextHD(fb, W - 452, 78, previewSong.title.c_str(), C(255, 255, 255), false, 388);
                drawTextHD(fb, W - 452, 108, previewSong.artist.c_str(), C(186, 200, 218), false, 388);
            }
            rect(fb, W - 452, 146, 388, 4, C(28, 42, 64));
            rect(fb, W - 452, 146, 180, 4, g_themeTrimSecondary);

            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 5: REORGANIZED SUB-MENU SETTINGS & BACKGROUND MP4 DROPDOWN
        // ====================================================================
        if (state == STATE_SETTINGS) {
            static int  g_settingsSubMenu  = 0; // 0=Theme & Videos, 1=Audio & Calib, 2=Gameplay, 3=Controller, 4=User Guide
            static bool g_bgDropdownOpen   = false;
            static int  g_bgDropdownCursor = 0;
            static bool g_videoViewerOpen  = false;
            static int  g_videoViewerIdx   = 0;
            static bool g_videoViewerConfirmDelete = false;

            int stickY = g_stickYDelta.exchange(0);
            int stickX = g_stickXDelta.exchange(0);

            if (!g_videoViewerOpen) {
                ensureMenuBackdropVideoOpen(false);
            }

            const int subMenuCounts[6] = { 7, 6, 4, 9, 11, 0 };
            int curSubMenuRows = subMenuCounts[g_settingsSubMenu];
            int totalBgDropdownItems = getBackgroundDropdownCount();

            // Collect all available MP4 videos for Viewer
            std::vector<std::string> allAvailableVideos;
            if (g_videoViewerOpen) {
                collectBuiltInSpaceMp4Files(allAvailableVideos);
                collectUserInstalledMp4Files(allAvailableVideos);
                if (allAvailableVideos.empty()) {
                    g_videoViewerOpen = false;
                } else {
                    g_videoViewerIdx = std::clamp(g_videoViewerIdx, 0, (int)allAvailableVideos.size() - 1);
                }
            }

            // Modal C: assistants de calibrage (latence audio/video, tilt guitare USB)
            if (g_calibWizard != CALIB_NONE) {
                calibWizardInput(pressed);
            }
            // Modal 0: Interactive Background MP4 Fullscreen Viewer & Deletion Studio
            else if (g_videoViewerOpen && !allAvailableVideos.empty()) {
                const std::string& curVidPath = allAvailableVideos[g_videoViewerIdx];
                if (g_videoViewerConfirmDelete) {
                    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                        g_videoViewerConfirmDelete = false;
                    } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        std::string delPath = curVidPath;
                        size_t slashPos = delPath.find_last_of("/\\");
                        std::string baseFn = (slashPos != std::string::npos) ? delPath.substr(slashPos + 1) : delPath;
                        bool deleted = (unlink(delPath.c_str()) == 0);
                        if (!baseFn.empty()) {
                            std::string alt1 = "/data/GH_backgrounds/" + baseFn;
                            std::string alt2 = "/data/GH/backgrounds/" + baseFn;
                            if (unlink(alt1.c_str()) == 0) deleted = true;
                            if (unlink(alt2.c_str()) == 0) deleted = true;
                        }
                        if (deleted && g_selectedBgUserPath == delPath) {
                            g_selectedBgUserPath.clear();
                            g_selectedBgDropdownIdx = 0;
                        }
                        g_videoViewerConfirmDelete = false;
                        allAvailableVideos.clear();
                        collectBuiltInSpaceMp4Files(allAvailableVideos);
                        collectUserInstalledMp4Files(allAvailableVideos);
                        scanBannerTimer = 180;
                        if (deleted) {
                            snprintf(scanBannerText, sizeof(scanBannerText), "DELETED VIDEO FILE FROM DISK: %s", delPath.c_str());
                        } else {
                            snprintf(scanBannerText, sizeof(scanBannerText), "CANNOT DELETE READ-ONLY BUILT-IN VIDEO");
                        }
                        if (!allAvailableVideos.empty()) {
                            g_videoViewerIdx = std::clamp(g_videoViewerIdx, 0, (int)allAvailableVideos.size() - 1);
                            g_mp4Player.open(allAvailableVideos[g_videoViewerIdx]);
                            g_menuVideoModeActive = g_mp4Player.isDecodable;
                        } else {
                            g_videoViewerOpen = false;
                        }
                    }
                } else {
                    if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_L1)) || stickX < 0) {
                        g_videoViewerIdx = (g_videoViewerIdx - 1 + (int)allAvailableVideos.size()) % (int)allAvailableVideos.size();
                        g_menuBgVideoEnabled = true;
                        g_mp4Player.open(allAvailableVideos[g_videoViewerIdx]);
                        g_menuVideoModeActive = g_mp4Player.isDecodable;
                    }
                    if ((pressed & (ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_R1)) || stickX > 0) {
                        g_videoViewerIdx = (g_videoViewerIdx + 1) % (int)allAvailableVideos.size();
                        g_menuBgVideoEnabled = true;
                        g_mp4Player.open(allAvailableVideos[g_videoViewerIdx]);
                        g_menuVideoModeActive = g_mp4Player.isDecodable;
                    }
                    if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                        g_videoViewerConfirmDelete = true;
                    }
                    if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        g_selectedBgUserPath = curVidPath;
                        g_selectedBgDropdownIdx = g_videoViewerIdx + 1; // 1-indexed (0=auto)
                        g_menuBgVideoEnabled = true;
                        ensureMenuBackdropVideoOpen(true);
                        saveUserSettings();
                        g_videoViewerOpen = false;
                        snprintf(scanBannerText, sizeof(scanBannerText), "ACTIVE BACKGROUND SET: %s", curVidPath.c_str());
                        scanBannerTimer = 150;
                    }
                    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                        g_videoViewerOpen = false;
                        ensureMenuBackdropVideoOpen(true);
                    }
                }
            }
            // Modal 1: Interactive Background MP4 Dropdown Selector Open
            else if (g_bgDropdownOpen) {
                if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                    g_bgDropdownCursor = (g_bgDropdownCursor - 1 + totalBgDropdownItems) % totalBgDropdownItems;
                }
                if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                    g_bgDropdownCursor = (g_bgDropdownCursor + 1) % totalBgDropdownItems;
                }
                if (pressed & ORBIS_PAD_BUTTON_L1) {
                    g_bgDropdownCursor = (g_bgDropdownCursor - 6 + totalBgDropdownItems) % totalBgDropdownItems;
                }
                if (pressed & ORBIS_PAD_BUTTON_R1) {
                    g_bgDropdownCursor = (g_bgDropdownCursor + 6) % totalBgDropdownItems;
                }
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    // Instant random pick inside dropdown
                    g_selectedBgDropdownIdx = 0;
                    g_selectedBgUserPath.clear();
                    g_menuBgVideoEnabled = true;
                    ensureMenuBackdropVideoOpen(true);
                    saveUserSettings();
                }
                if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    g_selectedBgDropdownIdx = g_bgDropdownCursor;
                    std::vector<BgDropdownItem> ddItems;
                    buildBgDropdownList(ddItems);
                    if (g_selectedBgDropdownIdx > 0 && g_selectedBgDropdownIdx < (int)ddItems.size()) {
                        g_selectedBgUserPath = ddItems[g_selectedBgDropdownIdx].userFilePath;
                    } else {
                        g_selectedBgUserPath.clear();
                    }
                    g_menuBgVideoEnabled = true;
                    ensureMenuBackdropVideoOpen(true);
                    saveUserSettings();
                    g_bgDropdownOpen = false;
                    snprintf(scanBannerText, sizeof(scanBannerText), "ACTIVE BACKGROUND: %s",
                             getBackgroundDropdownLabel(g_selectedBgDropdownIdx).c_str());
                    scanBannerTimer = 150;
                } else if (pressed & (ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_OPTIONS)) {
                    g_bgDropdownOpen = false;
                }
            }
            // Modal 2: Waiting for user to press a controller button for lane g_remapListeningLane
            else if (g_remapListeningLane >= 0 && g_remapListeningLane < 5) {
                if (pressed & ORBIS_PAD_BUTTON_OPTIONS) {
                    g_remapListeningLane = -1;
                } else {
                    int candidateMask = extractSingleRemapButton(pressed);
                    if (candidateMask != 0) {
                        int oldMask = g_laneMasks[g_remapListeningLane].load();
                        for (int other = 0; other < 5; other++) {
                            if (other != g_remapListeningLane && g_laneMasks[other].load() == candidateMask) {
                                g_laneMasks[other].store(oldMask);
                            }
                        }
                        g_laneMasks[g_remapListeningLane].store(candidateMask);
                        controllerPreset = 3;
                        saveUserSettings();
                        snprintf(scanBannerText, sizeof(scanBannerText), "MAPPED FRET %d TO [%s]!",
                                 g_remapListeningLane + 1, getButtonMaskName(candidateMask));
                        scanBannerTimer = 150;
                        g_remapListeningLane = -1;
                    }
                }
            } else {
                // L1 / R1 Sub-Menu Tab Switching (6 tabs: 0..5)
                if (pressed & ORBIS_PAD_BUTTON_L1) {
                    g_settingsSubMenu = (g_settingsSubMenu - 1 + 6) % 6;
                    curSubMenuRows = subMenuCounts[g_settingsSubMenu];
                    settingsCursor = 0;
                }
                if (pressed & ORBIS_PAD_BUTTON_R1) {
                    g_settingsSubMenu = (g_settingsSubMenu + 1) % 6;
                    curSubMenuRows = subMenuCounts[g_settingsSubMenu];
                    settingsCursor = 0;
                }

                if (curSubMenuRows > 0) {
                    settingsCursor = std::clamp(settingsCursor, 0, curSubMenuRows - 1);
                    if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                        settingsCursor = (settingsCursor - 1 + curSubMenuRows) % curSubMenuRows;
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                        settingsCursor = (settingsCursor + 1) % curSubMenuRows;
                    }
                } else {
                    settingsCursor = 0;
                }

                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    fretboardTheme = pickRandomHighwayIndex(fretboardTheme);
                    buildStageCaches(nullptr, fretboardTheme);
                    saveUserSettings();
                    scanBannerTimer = 150;
                    snprintf(scanBannerText, sizeof(scanBannerText), "RANDOM HIGHWAY: [%d/%d] %s",
                             fretboardTheme + 1, numHighways(), highwayName(fretboardTheme));
                }
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    if (g_settingsSubMenu == 1) {
                        allAvailableVideos.clear();
                        collectBuiltInSpaceMp4Files(allAvailableVideos);
                        collectUserInstalledMp4Files(allAvailableVideos);
                        if (!allAvailableVideos.empty()) {
                            g_videoViewerOpen = true;
                            int startIdx = std::clamp(g_selectedBgDropdownIdx > 0 ? (g_selectedBgDropdownIdx - 1) : 0,
                                                      0, (int)allAvailableVideos.size() - 1);
                            if (!g_selectedBgUserPath.empty()) {
                                for (size_t vi = 0; vi < allAvailableVideos.size(); vi++) {
                                    if (allAvailableVideos[vi] == g_selectedBgUserPath) {
                                        startIdx = (int)vi;
                                        break;
                                    }
                                }
                            }
                            g_videoViewerIdx = startIdx;
                            g_videoViewerConfirmDelete = false;
                            g_menuBgVideoEnabled = true;
                            g_mp4Player.open(allAvailableVideos[g_videoViewerIdx]);
                            g_menuVideoModeActive = g_mp4Player.isDecodable;
                        } else {
                            scanBannerTimer = 120;
                            snprintf(scanBannerText, sizeof(scanBannerText), "NO MP4 VIDEOS FOUND IN STORAGE");
                        }
                    } else {
                        g_selectedBgDropdownIdx = 0;
                        g_selectedBgUserPath.clear();
                        g_menuBgVideoEnabled = true;
                        ensureMenuBackdropVideoOpen(true);
                        saveUserSettings();
                        scanBannerTimer = 140;
                        snprintf(scanBannerText, sizeof(scanBannerText), "RANDOMIZED SPACE / STAGE VIDEO!");
                    }
                }

                // ------------------------------------------------------------
                // SUB-MENU 0: ALL-IN-ONE THEMES & COLOR STUDIO
                // ------------------------------------------------------------
                if (g_settingsSubMenu == 0) {
                    if (settingsCursor == 0) { // 1. Theme Preset
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? (NUM_THEME_PRESETS - 1) : 1;
                            applyThemePreset((g_themePresetIdx + delta) % NUM_THEME_PRESETS);
                            buildStageCaches(nullptr, fretboardTheme);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 1) { // 2. App Target Color Slot
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? (NUM_COLOR_SLOTS - 1) : 1;
                            g_activeColorSlot = (g_activeColorSlot + delta) % NUM_COLOR_SLOTS;
                        }
                    } else if (settingsCursor == 2) { // 3. Hue Spectrum (0..359)
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) ? 6 : -6;
                            g_themeSlotH[g_activeColorSlot] = (g_themeSlotH[g_activeColorSlot] + step + 360) % 360;
                            recomputeThemeColorsFromHsv();
                            buildStageCaches(nullptr, fretboardTheme);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 3) { // 4. Saturation (0..100)
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) ? 5 : -5;
                            g_themeSlotS[g_activeColorSlot] = std::clamp(g_themeSlotS[g_activeColorSlot] + step, 0, 100);
                            recomputeThemeColorsFromHsv();
                            buildStageCaches(nullptr, fretboardTheme);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 4) { // 5. Brightness (4..100)
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) ? 5 : -5;
                            g_themeSlotV[g_activeColorSlot] = std::clamp(g_themeSlotV[g_activeColorSlot] + step, 4, 100);
                            recomputeThemeColorsFromHsv();
                            buildStageCaches(nullptr, fretboardTheme);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 5) { // 6. Reset Slot to Preset Default
                        if (pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) {
                            applyThemePreset(g_themePresetIdx);
                            buildStageCaches(nullptr, fretboardTheme);
                            saveUserSettings();
                            scanBannerTimer = 140;
                            snprintf(scanBannerText, sizeof(scanBannerText), "RESTORED DEFAULT PALETTE FOR: %s", g_themePresetNames[g_themePresetIdx]);
                        }
                    } else if (settingsCursor == 6) { // 7. Langue de l'interface
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? LANG_COUNT - 1 : 1;
                            g_language = (g_language + delta) % LANG_COUNT;
                            saveUserSettings();
                            scanBannerTimer = 120;
                            snprintf(scanBannerText, sizeof(scanBannerText), "LANGUAGE: %s", g_languageNames[g_language]);
                        }
                    }
                }
                // ------------------------------------------------------------
                // SUB-MENU 1: 1080P BACKGROUND VIDEOS
                // ------------------------------------------------------------
                else if (g_settingsSubMenu == 1) {
                    if (settingsCursor == 0) { // 1. Video Source Pool
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? 2 : 1;
                            g_bgPoolMode = (g_bgPoolMode + delta) % 3;
                            g_selectedBgDropdownIdx = 0;
                            g_selectedBgUserPath.clear();
                            ensureMenuBackdropVideoOpen(true);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 1) { // 2. Background MP4 Selector
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            g_bgDropdownCursor = std::clamp(g_selectedBgDropdownIdx, 0, std::max(0, totalBgDropdownItems - 1));
                            g_bgDropdownOpen = true;
                        } else if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? (totalBgDropdownItems - 1) : 1;
                            g_selectedBgDropdownIdx = (g_selectedBgDropdownIdx + delta) % totalBgDropdownItems;
                            std::vector<BgDropdownItem> ddItems;
                            buildBgDropdownList(ddItems);
                            if (g_selectedBgDropdownIdx > 0 && g_selectedBgDropdownIdx < (int)ddItems.size()) {
                                g_selectedBgUserPath = ddItems[g_selectedBgDropdownIdx].userFilePath;
                            } else {
                                g_selectedBgUserPath.clear();
                            }
                            g_menuBgVideoEnabled = true;
                            ensureMenuBackdropVideoOpen(true);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 2) { // 3. Song-Specific MP4 Top Priority
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            g_songSpecificMp4Priority = !g_songSpecificMp4Priority;
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 3) { // 4. Menu Background Video Playback
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            g_menuBgVideoEnabled = !g_menuBgVideoEnabled;
                            ensureMenuBackdropVideoOpen(true);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 4) { // 5. Fullscreen Video Viewer & File Deletion Tool
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            allAvailableVideos.clear();
                            collectBuiltInSpaceMp4Files(allAvailableVideos);
                            collectUserInstalledMp4Files(allAvailableVideos);
                            if (!allAvailableVideos.empty()) {
                                g_videoViewerOpen = true;
                                g_videoViewerIdx = 0;
                                g_videoViewerConfirmDelete = false;
                                g_mp4Player.open(allAvailableVideos[0]);
                                g_menuVideoModeActive = g_mp4Player.isDecodable;
                            }
                        }
                    } else if (settingsCursor == 5) { // 6. Rescan Background MP4s
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            discoverUserBgMp4s();
                            ensureMenuBackdropVideoOpen(true);
                            scanBannerTimer = 160;
                            snprintf(scanBannerText, sizeof(scanBannerText), "RESCANNED BACKGROUND VIDEOS: %d USER MP4S FOUND!", (int)g_userBgMp4Paths.size());
                        }
                    }
                }
                // ------------------------------------------------------------
                // SUB-MENU 2: HIGHWAYS & SKINS
                // ------------------------------------------------------------
                else if (g_settingsSubMenu == 2) {
                    if (settingsCursor == 0) { // 1. Highway Skin
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? (numHighways() - 1) : 1;
                            fretboardTheme = (fretboardTheme + delta) % numHighways();
                            buildStageCaches(nullptr, fretboardTheme);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 1) { // 2. Auto-Randomize Highway
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            g_randomHighwayEachSong = !g_randomHighwayEachSong;
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 2) { // 3. Highway Surface Transparency
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            // Toggle between Solid and Translucent
                            fretboardTheme = (fretboardTheme == 5) ? 0 : 5;
                            buildStageCaches(nullptr, fretboardTheme);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 3) { // 4. Note Speed / Hyperspeed
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            scanBannerTimer = 120;
                            snprintf(scanBannerText, sizeof(scanBannerText), "NOTE SPEED CALIBRATED: STANDARD (1.0X)");
                        }
                    }
                }
                // ------------------------------------------------------------
                // SUB-MENU 3: AUDIO & CALIBRATION
                // ------------------------------------------------------------
                else if (g_settingsSubMenu == 3) {
                    if (settingsCursor == 0) { // 1. Audio Latency Calibration Offset
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) ? 5 : -5;
                            int cur = std::clamp(g_calibMs.load() + delta, -250, 250);
                            g_calibMs.store(cur);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 1) { // 2. Stadium Crowd Cheer Audio
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            g_cheerTriggerSeq.fetch_add(1);
                            scanBannerTimer = 150;
                            snprintf(scanBannerText, sizeof(scanBannerText), "STADIUM OVATION CHEER: ACTIVE (DRAGON-STUDIO)");
                        }
                    } else if (settingsCursor == 2) { // 3. Guitar Miss & Overstrum Flub Sound
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            g_flubSoundEnabled = !g_flubSoundEnabled;
                            saveUserSettings();
                        } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            g_flubSoundEnabled = true;
                            g_flubTriggerSeq.fetch_add(1);
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 3) { // 4. Flub Audio Audition & Test
                        if ((pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            g_flubSoundEnabled = true;
                            g_flubTriggerSeq.fetch_add(1);
                        }
                    } else if (settingsCursor == 4) { // 5. Rescan Songs & Audio Stems
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            catalog = discoverSongs();
                            ensureMenuBackdropVideoOpen(true);
                            scanBannerTimer = 180;
                            snprintf(scanBannerText, sizeof(scanBannerText), "RESCANNED /DATA/GH: %d SONGS & %d USER MP4S!",
                                     (int)catalog.size(), (int)g_userBgMp4Paths.size());
                        }
                    } else if (settingsCursor == 5) { // 6. Assistant de latence (metronome)
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) calibAudioStart();
                    } else if (settingsCursor == 6) { // 7. Calibrage du tilt guitare USB
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            g_tiltSmooth = -1.0f;
                            g_calibMsg = "";
                            g_calibWizard = CALIB_TILT_REST;
                        }
                    } else if (settingsCursor == 7) { // 8. Decalage video : X = assistant, gauche/droite = +/- 5 ms
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            calibAudioStart(false); // X : calibrage guide complet (audio puis video)
                        } else if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) ? 5 : -5;
                            g_videoMs.store(std::clamp(g_videoMs.load() + delta, -250, 250));
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 8) { // 9. Tolerance de timing
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? 2 : 1;
                            g_timingTolerance.store((g_timingTolerance.load() + delta) % 3);
                            g.toleranceExtra = timingToleranceSec();
                            saveUserSettings();
                        }
                    }
                }
                // ------------------------------------------------------------
                // SUB-MENU 4: GAMEPLAY & CONTROLS
                // ------------------------------------------------------------
                else if (g_settingsSubMenu == 4) {
                    if (settingsCursor == 0) { // 1. Tap Mode
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            g_tapMode.store(!g_tapMode.load());
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 1) { // 2. Bot Autoplay
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            g_botAutoplay.store(!g_botAutoplay.load());
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 2) { // 3. Default Difficulty
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? 3 : 1;
                            selectedDiff = (selectedDiff + delta) % 4;
                        }
                    } else if (settingsCursor == 3) { // 4. Song Browser Layout Style (D-Pad, Stick & Cross all toggle & update text immediately!)
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            g_songBrowserStyle = (g_songBrowserStyle == 0) ? 1 : 0;
                            saveUserSettings();
                            scanBannerTimer = 150;
                            snprintf(scanBannerText, sizeof(scanBannerText),
                                     "SONG BROWSER VIEW: %s",
                                     (g_songBrowserStyle == 1) ? "APP-TILE GRID (NETFLIX / STREMIO)" : "CLASSIC WHEEL LIST");
                        }
                    } else if (settingsCursor == 4) { // 5. Controller Preset
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0) {
                            int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? 3 : 1;
                            controllerPreset = (controllerPreset + delta) % 4;
                            if (controllerPreset < 4) {
                                applyControllerPreset(controllerPreset);
                            }
                            saveUserSettings();
                        }
                    } else if (settingsCursor >= 5 && settingsCursor <= 9) { // 6..10. Frets 1..5
                        int laneIdx = settingsCursor - 5;
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            g_remapListeningLane = laneIdx;
                        } else if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            const int cycleMasks[10] = {
                                ORBIS_PAD_BUTTON_CROSS, ORBIS_PAD_BUTTON_CIRCLE,
                                ORBIS_PAD_BUTTON_TRIANGLE, ORBIS_PAD_BUTTON_SQUARE,
                                ORBIS_PAD_BUTTON_L1, ORBIS_PAD_BUTTON_R1,
                                ORBIS_PAD_BUTTON_L2, ORBIS_PAD_BUTTON_R2,
                                ORBIS_PAD_BUTTON_LEFT, ORBIS_PAD_BUTTON_RIGHT
                            };
                            int curM = g_laneMasks[laneIdx].load();
                            int curPos = 0;
                            for (int c = 0; c < 10; c++) {
                                if (cycleMasks[c] == curM) { curPos = c; break; }
                            }
                            int nextPos = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? ((curPos + 9) % 10) : ((curPos + 1) % 10);
                            g_laneMasks[laneIdx].store(cycleMasks[nextPos]);
                            controllerPreset = 4;
                            saveUserSettings();
                        }
                    } else if (settingsCursor == 10) { // 11. Star Power Button
                        if ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0) {
                            int curM = g_laneMasks[5].load();
                            g_laneMasks[5].store((curM == ORBIS_PAD_BUTTON_R2) ? ORBIS_PAD_BUTTON_L2 : ORBIS_PAD_BUTTON_R2);
                            saveUserSettings();
                        }
                    }
                }

                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    saveUserSettings();
                    g_appState.store(STATE_MAIN_MENU);
                    flip();
                    continue;
                }
            }

            // Interactive Fullscreen MP4 Video Viewer Mode (when g_videoViewerOpen is true)
            // Hides all Settings rows, tabs, and side cards so ONLY the full-brightness video and viewer controls are shown!
            if (g_videoViewerOpen && !allAvailableVideos.empty()) {
                double menuTimeSec = (double)g_audioTicks.load() / (double)RATE;
                if (!g_mp4Player.isDecodable ||
                    !g_mp4Player.updateAndBlitMenuBackdrop(menuTimeSec, fb, g_themeBgPrimary, g_themeBgSecondary, 0)) {
                    gradRectV(fb, 0, 0, W, H, g_themeBgPrimary, g_themeBgSecondary);
                }

                const std::string& curVidPath = allAvailableVideos[g_videoViewerIdx];
                size_t slash = curVidPath.find_last_of("/\\");
                std::string fname = (slash != std::string::npos) ? curVidPath.substr(slash + 1) : curVidPath;

                // Minimal Top Floating Glass Pill (Video Name & Index)
                rectAlpha(fb, 360, 24, 1200, 74, C(6, 12, 24), 195);
                borderRect(fb, 360, 24, 1200, 74, 2, C(10, 18, 36), g_themeTrimPrimary);
                char topVBuf[200];
                snprintf(topVBuf, sizeof(topVBuf), "BACKGROUND VIDEO [%d / %d]:  %s",
                         g_videoViewerIdx + 1, (int)allAvailableVideos.size(), fname.c_str());
                drawTextHDCentered(fb, W / 2, 46, topVBuf, C(255, 255, 255), false, 1150);

                if (g_videoViewerConfirmDelete) {
                    rectAlpha(fb, 400, 360, 1120, 260, C(36, 10, 18), 235);
                    borderRect(fb, 400, 360, 1120, 260, 3, C(248, 113, 113), C(255, 255, 255));
                    drawTextHDCentered(fb, W / 2, 388, "PERMANENTLY DELETE THIS VIDEO FILE FROM PS4 STORAGE?", C(248, 113, 113), true, 1080);
                    drawTextHDCentered(fb, W / 2, 436, fname.c_str(), C(253, 224, 71), false, 1080);
                    drawTextHDCentered(fb, W / 2, 474, "This will delete the file from /data/ or USB storage.", C(226, 232, 240), false, 1080);

                    drawSlantedButton(fb, 490, 530, 420, 54, 0.14f, C(220, 38, 38), C(255, 255, 255), 3);
                    drawTextHDCentered(fb, 700, 544, "[X] CONFIRM DELETE MP4", C(255, 255, 255), false, 390);

                    drawSlantedButton(fb, 1010, 530, 420, 54, 0.14f, C(15, 25, 44), g_themeTrimPrimary, 2);
                    drawTextHDCentered(fb, 1220, 544, "[O] KEEP VIDEO FILE", C(226, 232, 240), false, 390);
                } else {
                    // Minimal Bottom Floating Control Bar
                    rectAlpha(fb, 240, H - 86, 1440, 60, C(6, 12, 24), 195);
                    borderRect(fb, 240, H - 86, 1440, 60, 2, C(10, 18, 36), g_themeTrimSecondary);
                    drawTextHDCentered(fb, W / 2, H - 69,
                                       "[LEFT / RIGHT / L1 / R1] CHANGE VIDEO   •   [X] SET ACTIVE   •   [SQUARE] DELETE MP4   •   [O] EXIT",
                                       C(255, 255, 255), false, 1400);
                }

                if (scanBannerTimer > 0) {
                    scanBannerTimer--;
                    borderRect(fb, 460, H - 154, 1000, 52, 2, C(6, 42, 28), C(52, 211, 153));
                    drawTextHDCentered(fb, 960, H - 142, scanBannerText, C(167, 243, 208), false, 960);
                }

                flip();
                continue;
            }

            renderMenuBackdrop(fb);

            // Top Header Bar
            rect(fb, 0, 0, W, 68, lerpCol(g_themeBgSecondary, C(9, 14, 26), 110));
            hline(fb, 0, W, 68, 2, g_themeTrimPrimary);
            drawTextHD(fb, 80, 16, "SETTINGS & STUDIO DASHBOARD", C(255, 255, 255), true);
            drawTextHDRight(fb, W - 70, 20, BUILD_FULL_STR, g_themeTrimPrimary, false);

            // 6 Sub-Menu Navigation Tabs across x = 80..1840 (width 282px each, NO truncations!)
            const char* const subMenuTitles[6] = {
                "[L1] THEMES",
                "VIDEOS",
                "HIGHWAYS",
                "AUDIO",
                "CONTROLS",
                "GUIDE [R1]"
            };
            for (int m = 0; m < 6; m++) {
                int tabX = 80 + m * 294;
                int tabY = 78;
                int tabW = 282;
                int tabH = 40;
                bool isTabActive = (m == g_settingsSubMenu);
                borderRect(fb, tabX, tabY, tabW, tabH, isTabActive ? 2 : 1,
                           isTabActive ? lerpCol(g_themeBgPrimary, C(24, 46, 82), 160) : lerpCol(g_themeBgSecondary, C(10, 16, 28), 120),
                           isTabActive ? g_themeTrimPrimary : C(40, 56, 78));
                if (isTabActive) {
                    hline(fb, tabX + 4, tabX + tabW - 4, tabY + tabH - 3, 3, g_themeTrimSecondary);
                }
                drawTextHDCentered(fb, tabX + tabW / 2, tabY + 9, subMenuTitles[m],
                                   isTabActive ? C(255, 255, 255) : C(148, 163, 184), false, tabW - 16);
            }

            const uint32_t laneAccentCols[5] = {
                C(74, 245, 96), C(255, 82, 92), C(255, 242, 75), C(96, 175, 255), C(255, 168, 56)
            };

            // ----------------------------------------------------------------
            // SUB-MENU 5: DETAILED USER GUIDE & STUDIO HANDBOOK (x = 80..1840)
            // Aligned with active theme (g_themeBgPrimary, g_themeBgSecondary, g_themeTrimPrimary, g_themeTrimSecondary)
            // ----------------------------------------------------------------
            if (g_settingsSubMenu == 5) {
                uint32_t guideGlassBase = lerpCol(g_themeBgSecondary, C(10, 18, 34), 115);
                uint32_t guideCardFill  = lerpCol(g_themeBgPrimary, C(14, 24, 46), 130);

                // Card 1: Song Library, Online Stores & Folder Structure (y = 128..372)
                drawLiquidGlassModal(fb, 80, 128, 1760, 244, g_themeTrimPrimary, g_themeTrimSecondary, guideGlassBase);
                drawLiquidGlassBox(fb, 102, 144, 10, 34, 5, g_themeTrimPrimary, C(255, 255, 255), 245, 1);
                drawTextHD(fb, 124, 145, "1. SONG LIBRARY, ONLINE STORES & PS4 STORAGE PATHS", g_themeTrimPrimary, true, 1680);
                drawTextHD(fb, 112, 184, "• Online Stores: Download charts directly in-app via Enchor.us & Rhythmverse Stores (saved to /data/GH/).", g_themeFontPrimary, false, 1700);
                drawTextHD(fb, 112, 215, "• Manual USB / FTP Paths: /data/GH/<Artist - Song>/  or  /mnt/usb0/GH/<Artist - Song>/ (FAT32 / exFAT).", g_themeFontSecondary, false, 1700);
                drawTextHD(fb, 112, 246, "• Supported Files: notes.chart / notes.mid, song.ini, and .opus / .ogg / .mp3 / .flac / .wav audio stems.", g_themeFontSecondary, false, 1700);
                drawTextHD(fb, 112, 277, "• .SNG Packages: Place .sng files into /data/GH/ — they unpack automatically on launch or when pressing [TRIANGLE].", C(52, 211, 153), false, 1700);
                drawTextHD(fb, 112, 308, "• Setlist Sorting: Press [R2] in Song Browser to cycle A-Z, Recently Downloaded, Last Played, and Most Played.", C(253, 224, 71), false, 1700);

                // Card 2: 1080p60 Background Video Wallpapers & Custom Song Videos (y = 384..648)
                drawLiquidGlassModal(fb, 80, 384, 1760, 262, g_themeTrimSecondary, g_themeTrimPrimary, guideGlassBase);
                drawLiquidGlassBox(fb, 102, 400, 10, 34, 5, g_themeTrimSecondary, C(255, 255, 255), 245, 1);
                drawTextHD(fb, 124, 401, "2. 1080P60 LIVE WALLPAPER STORE & CUSTOM SONG VIDEOS", g_themeTrimSecondary, true, 1680);
                drawTextHD(fb, 112, 440, "• MyLiveWallpapers Store: Browse categories with Left Stick/D-Pad, press [X] to download 1080p60 MP4s.", g_themeFontPrimary, false, 1700);
                drawTextHD(fb, 112, 471, "• Custom Song Videos: Drop any 1080p H.264 .mp4 inside a song's folder to play automatically during that song.", g_themeFontSecondary, false, 1700);
                drawTextHD(fb, 112, 502, "• PC FFmpeg Command for Custom 1080p60 PS4 Hardware-Ready MP4s:", C(253, 224, 71), false, 1700);
                drawLiquidGlassBox(fb, 112, 534, 1696, 46, 12, guideCardFill, g_themeTrimSecondary, 225, 1);
                drawTextHD(fb, 130, 545, "ffmpeg -i input.mp4 -c:v libx264 -profile:v main -level 4.1 -pix_fmt yuv420p -movflags +faststart -an bg.mp4", C(167, 243, 208), false, 1660);
                drawTextHD(fb, 112, 592, "• Video Viewer & Cleanup: In Tab 2 (Videos), press [SQUARE] to preview all MP4s fullscreen or delete files.", C(52, 211, 153), false, 1700);

                // Card 3: Controls, Gameplay Mechanics & Theme Customization (y = 660..904)
                drawLiquidGlassModal(fb, 80, 660, 1760, 242, g_themeTrimPrimary, g_themeTrimSecondary, guideGlassBase);
                drawLiquidGlassBox(fb, 102, 676, 10, 34, 5, g_themeTrimPrimary, C(255, 255, 255), 245, 1);
                drawTextHD(fb, 124, 677, "3. GAMEPLAY CONTROLS, WHAMMY, STAR POWER & VIEW MODES", g_themeTrimPrimary, true, 1680);
                drawTextHD(fb, 112, 716, "• Song Browser: [X] Play   [OPTIONS] Song Menu / Switch Grid vs Wheel   [SQUARE] Multi-Select   [R2] Sort Mode", g_themeFontPrimary, false, 1700);
                drawTextHD(fb, 112, 747, "• In-Game Controls: [R2 / Touchpad] Activate Star Power (50%+)   [Analog Stick] Whammy Bar on Held Sustains", g_themeFontSecondary, false, 1700);
                drawTextHD(fb, 112, 778, "• Browser Layout Toggle: Switch between App-Tile Grid and Classic Wheel in Tab 5 (Controls) or via [OPTIONS].", g_themeFontSecondary, false, 1700);
                drawTextHD(fb, 112, 809, "• Custom Remapping: In Tab 5 (Controls), select any Fret Lane and press [X] or [LEFT/RIGHT] to bind buttons.", C(253, 224, 71), false, 1700);
                drawTextHD(fb, 112, 840, "• Theme Studio: In Tab 1 (Themes), customize all 8 UI color slots or choose from 12 macOS Liquid Glass presets!", C(52, 211, 153), false, 1700);
            } else {
                curSubMenuRows = subMenuCounts[g_settingsSubMenu];
                if (curSubMenuRows > 0) {
                    settingsCursor = std::clamp(settingsCursor, 0, curSubMenuRows - 1);
                } else {
                    settingsCursor = 0;
                }
                int rowPitch = (curSubMenuRows > 8) ? 68 : 74;
                int rowH     = (curSubMenuRows > 8) ? 58 : 64;

                // Render Rows for Active Sub-Menu (strictly non-overlapping label/value columns!)
                for (int r = 0; r < curSubMenuRows; r++) {
                    int by = 128 + r * rowPitch;
                    bool isSel = (r == settingsCursor);
                    bool isListeningRow = (g_settingsSubMenu == 4 && r >= 5 && r <= 9 && g_remapListeningLane == (r - 5));

                    uint32_t fillCol = isListeningRow
                        ? C(58, 24, 48)
                        : (isSel ? lerpCol(g_themeBgPrimary, C(18, 34, 62), 120)
                                 : lerpCol(g_themeBgSecondary, C(12, 20, 36), 140));
                    uint32_t brdCol = isListeningRow
                        ? C(244, 114, 182)
                        : (isSel ? g_themeTrimPrimary : C(34, 50, 74));
                    borderRect(fb, 80, by, 1280, rowH, isSel ? 3 : 1, fillCol, brdCol);

                    int labelX = 106;
                    int textY  = by + (rowH - 28) / 2;
                    if (g_settingsSubMenu == 4 && r >= 5 && r <= 9) {
                        int ln = r - 5;
                        fillEllipseAA(fb, 116.0f, (float)(by + rowH / 2), 10.0f, 10.0f, laneAccentCols[ln]);
                        labelX = 138;
                    }

                    // TAB 0: THEMES & COLOR STUDIO
                    if (g_settingsSubMenu == 0 && r < 7) {
                        const char* themeLabels[7] = {
                            "1. All-In-One UI Theme Preset",
                            "2. Target App Color Slot (8 UI Slots)",
                            "3. 2D Spectrum - Hue (0 to 359 deg)",
                            "4. 2D Spectrum - Saturation (0% to 100%)",
                            "5. 2D Spectrum - Brightness (4% to 100%)",
                            "6. Reset Active Slot to Palette Default",
                            "7. Language / Langue"
                        };
                        drawTextHD(fb, labelX, textY, themeLabels[r], isSel ? C(255, 255, 255) : C(195, 208, 226), false, 640);

                        if (r == 0) {
                            char pBuf[96];
                            snprintf(pBuf, sizeof(pBuf), "< %s >", g_themePresetNames[g_themePresetIdx]);
                            drawTextHDRight(fb, 1334, textY, pBuf, g_themeTrimPrimary, false, 560);
                        } else if (r == 1) {
                            char sBuf[96];
                            snprintf(sBuf, sizeof(sBuf), "< [%d/8] %s >", g_activeColorSlot + 1, g_themeSlotNames[g_activeColorSlot]);
                            drawTextHDRight(fb, 1334, textY, sBuf, g_themeTrimSecondary, false, 560);
                        } else if (r == 2) {
                            char hBuf[96];
                            snprintf(hBuf, sizeof(hBuf), "< HUE: %d deg >  [LEFT/RIGHT / STICK]", g_themeSlotH[g_activeColorSlot]);
                            drawTextHDRight(fb, 1334, textY, hBuf, hsvToRgbCol(g_themeSlotH[g_activeColorSlot], 90, 95), false, 560);
                        } else if (r == 3) {
                            char sBuf[96];
                            snprintf(sBuf, sizeof(sBuf), "< SATURATION: %d%% >  [LEFT/RIGHT / STICK]", g_themeSlotS[g_activeColorSlot]);
                            drawTextHDRight(fb, 1334, textY, sBuf, C(224, 242, 254), false, 560);
                        } else if (r == 4) {
                            char vBuf[96];
                            snprintf(vBuf, sizeof(vBuf), "< BRIGHTNESS: %d%% >  [LEFT/RIGHT / STICK]", g_themeSlotV[g_activeColorSlot]);
                            drawTextHDRight(fb, 1334, textY, vBuf, C(253, 224, 71), false, 560);
                        } else if (r == 5) {
                            drawTextHDRight(fb, 1334, textY, "[PRESS X TO RESTORE DEFAULT]", C(52, 211, 153), false, 560);
                        } else if (r == 6) {
                            char langBuf[64];
                            snprintf(langBuf, sizeof(langBuf), "< %s >", g_languageNames[g_language]);
                            drawTextHDRight(fb, 1334, textY, langBuf, C(250, 204, 21), false, 560);
                        }
                    }
                    // TAB 1: BACKGROUND VIDEOS
                    else if (g_settingsSubMenu == 1 && r < 6) {
                        const char* vidLabels[6] = {
                            "1. Background Video Source Pool",
                            "2. Background MP4 Selector & Viewer",
                            "3. Song-Specific MP4 Top Priority",
                            "4. Menu Background Video Playback",
                            "5. Launch Fullscreen MP4 Video Viewer & Deleter",
                            "6. Rescan Background MP4s from Storage"
                        };
                        drawTextHD(fb, labelX, textY, vidLabels[r], isSel ? C(255, 255, 255) : C(195, 208, 226), false, 640);

                        if (r == 0) {
                            char poolBuf[96];
                            snprintf(poolBuf, sizeof(poolBuf), "< %s >", g_bgPoolModeNames[g_bgPoolMode]);
                            drawTextHDRight(fb, 1334, textY, poolBuf, C(56, 189, 248), false, 560);
                        } else if (r == 1) {
                            std::string rawLbl = getBackgroundDropdownLabel(g_selectedBgDropdownIdx);
                            size_t slashPos = rawLbl.find_last_of("/\\");
                            std::string cleanLbl = (slashPos != std::string::npos) ? rawLbl.substr(slashPos + 1) : rawLbl;
                            char ddBuf[128];
                            snprintf(ddBuf, sizeof(ddBuf), "< %s >  [X / SQ]", cleanLbl.c_str());
                            drawTextHDRight(fb, 1334, textY, ddBuf, C(253, 224, 71), false, 540);
                        } else if (r == 2) {
                            drawTextHDRight(fb, 1334, textY,
                                            g_songSpecificMp4Priority ? "< ON (SONG MP4 OVERRIDES DEFAULT) >" : "< OFF (ALWAYS USE SELECTED BG) >",
                                            g_songSpecificMp4Priority ? C(52, 211, 153) : C(250, 204, 21), false, 560);
                        } else if (r == 3) {
                            drawTextHDRight(fb, 1334, textY, g_menuBgVideoEnabled ? "< ON (1080P LIVE VIDEO) >" : "< OFF (STATIC GRADIENT) >",
                                            g_menuBgVideoEnabled ? C(52, 211, 153) : C(148, 163, 184), false, 560);
                        } else if (r == 4) {
                            drawTextHDRight(fb, 1334, textY, "[PRESS X TO OPEN VIEWER]", g_themeTrimPrimary, false, 560);
                        } else if (r == 5) {
                            drawTextHDRight(fb, 1334, textY, "[PRESS X TO RESCAN MP4S]", C(52, 211, 153), false, 560);
                        }
                    }
                    // TAB 2: HIGHWAYS & SKINS
                    else if (g_settingsSubMenu == 2 && r < 4) {
                        const char* hwyLabels[4] = {
                            "1. Fretboard Highway Skin (21 Custom Skins)",
                            "2. Auto-Randomize Highway Every Song",
                            "3. Highway Surface Transparency",
                            "4. Highway Note Speed / Hyperspeed"
                        };
                        drawTextHD(fb, labelX, textY, hwyLabels[r], isSel ? C(255, 255, 255) : C(195, 208, 226), false, 640);

                        if (r == 0) {
                            char themeVal[96];
                            snprintf(themeVal, sizeof(themeVal), "< [%d/%d] %s >", fretboardTheme + 1, numHighways(), highwayName(fretboardTheme));
                            drawTextHDRight(fb, 1334, textY, themeVal, g_themeTrimSecondary, false, 560);
                        } else if (r == 1) {
                            drawTextHDRight(fb, 1334, textY, g_randomHighwayEachSong ? "< ON (RANDOM PER SONG) >" : "< OFF (KEEP SELECTED) >",
                                            g_randomHighwayEachSong ? C(52, 211, 153) : C(148, 163, 184), false, 560);
                        } else if (r == 2) {
                            drawTextHDRight(fb, 1334, textY, (fretboardTheme == 5) ? "< TRANSLUCENT GLASS (80%) >" : "< SOLID ASPHALT (100%) >",
                                            g_themeTrimPrimary, false, 560);
                        } else if (r == 3) {
                            drawTextHDRight(fb, 1334, textY, "< STANDARD 1.0X >", C(224, 242, 254), false, 560);
                        }
                    }
                    // TAB 3: AUDIO & CALIBRATION
                    else if (g_settingsSubMenu == 3 && r < 9) {
                        const char* audioLabels[9] = {
                            "1. Audio Latency Calibration Offset",
                            "2. Stadium Crowd Cheering Audio (Finale)",
                            "3. Guitar Miss & Overstrum Flub Sound",
                            "4. Flub Audio Audition & Test",
                            "5. Rescan Songs & User Videos in /data/GH",
                            "6. Calibrate Audio + Video (Guided, 2 Steps)",
                            "7. USB Guitar Tilt Calibration",
                            "8. Video Offset (Left / Right to Adjust)",
                            "9. Timing Tolerance (Hit Window)"
                        };
                        drawTextHD(fb, labelX, textY, audioLabels[r], isSel ? C(255, 255, 255) : C(195, 208, 226), false, 640);

                        if (r == 0) {
                            char calBuf[96];
                            snprintf(calBuf, sizeof(calBuf), "< %+d ms >", g_calibMs.load());
                            drawTextHDRight(fb, 1334, textY, calBuf, g_themeTrimSecondary, false, 560);
                        } else if (r == 1) {
                            drawTextHDRight(fb, 1334, textY, "< ON (HIGH FIDELITY APPLAUSE) >", C(52, 211, 153), false, 560);
                        } else if (r == 2) {
                            drawTextHDRight(fb, 1334, textY, g_flubSoundEnabled ? "< ON (GUITAR HERO FLUBS) >" : "< OFF (SILENT MISS) >",
                                            g_flubSoundEnabled ? C(52, 211, 153) : C(148, 163, 184), false, 560);
                        } else if (r == 3) {
                            drawTextHDRight(fb, 1334, textY, "[PRESS X TO AUDITION FLUB SFX]", C(250, 204, 21), false, 560);
                        } else if (r == 4) {
                            drawTextHDRight(fb, 1334, textY, "[PRESS X TO RESCAN STORAGE]", g_themeTrimPrimary, false, 560);
                        } else if (r == 5) {
                            drawTextHDRight(fb, 1334, textY, "[PRESS X TO START]", C(250, 204, 21), false, 560);
                        } else if (r == 6) {
                            char tiltBuf[96];
                            if (!g_ghConnected.load())
                                snprintf(tiltBuf, sizeof(tiltBuf), "[NO USB GUITAR]");
                            else if (g_ghCfg.tiltRest < 0)
                                snprintf(tiltBuf, sizeof(tiltBuf), "[AUTO - PRESS X TO CALIBRATE]");
                            else
                                snprintf(tiltBuf, sizeof(tiltBuf), "[CALIBRATED - PRESS X TO REDO]");
                            drawTextHDRight(fb, 1334, textY, tiltBuf,
                                            g_ghConnected.load() ? C(250, 204, 21) : C(148, 163, 184), false, 560);
                        } else if (r == 7) {
                            char vidBuf[96];
                            snprintf(vidBuf, sizeof(vidBuf), "< %+d ms >", g_videoMs.load());
                            drawTextHDRight(fb, 1334, textY, vidBuf, g_themeTrimSecondary, false, 560);
                        } else if (r == 8) {
                            char tolBuf[96];
                            snprintf(tolBuf, sizeof(tolBuf), "< %s >", timingToleranceName());
                            drawTextHDRight(fb, 1334, textY, tolBuf, g_themeTrimSecondary, false, 560);
                        }
                    }
                    // TAB 4: GAMEPLAY & CONTROLS
                    else if (g_settingsSubMenu == 4 && r < 11) {
                        const char* ctrlLabels[11] = {
                            "1. Tap / All-Taps Mode (No Strum Needed)",
                            "2. Bot Autoplay Performance",
                            "3. Default Difficulty Selection",
                            "4. Song Browser Layout Style (Toggle)",
                            "5. Controller Preset Layout",
                            "6. Green Fret (1st Lane) Button",
                            "7. Red Fret (2nd Lane) Button",
                            "8. Yellow Fret (3rd Lane) Button",
                            "9. Blue Fret (4th Lane) Button",
                            "10. Orange Fret (5th Lane) Button",
                            "11. Star Power Activation Button"
                        };
                        drawTextHD(fb, labelX, textY, ctrlLabels[r], isSel ? C(255, 255, 255) : C(195, 208, 226), false, 640);

                        if (r == 0) {
                            drawTextHDRight(fb, 1334, textY, g_tapMode.load() ? "< ALL-TAPS ON >" : "< STANDARD STRUM & HOPO >",
                                            g_tapMode.load() ? C(52, 211, 153) : C(148, 163, 184), false, 560);
                        } else if (r == 1) {
                            drawTextHDRight(fb, 1334, textY, g_botAutoplay.load() ? "< BOT AUTOPLAY ON >" : "< OFF (MANUAL PLAY) >",
                                            g_botAutoplay.load() ? C(250, 204, 21) : C(148, 163, 184), false, 560);
                        } else if (r == 2) {
                            char dfBuf[64];
                            snprintf(dfBuf, sizeof(dfBuf), "< %s >", diffNames[selectedDiff]);
                            drawTextHDRight(fb, 1334, textY, dfBuf, diffCols[selectedDiff], false, 560);
                        } else if (r == 3) {
                            if (g_ghConnected.load()) {
                                drawTextHDRight(fb, 1334, textY, "CLASSIC WHEEL LIST (AUTO: USB GUITAR)",
                                                C(52, 211, 153), false, 560);
                            } else {
                                drawTextHDRight(fb, 1334, textY,
                                                (g_songBrowserStyle == 1) ? "< APP-TILE GRID (NETFLIX / STREMIO) >"
                                                                          : "< CLASSIC WHEEL LIST >",
                                                (g_songBrowserStyle == 1) ? C(56, 189, 248) : C(253, 224, 71), false, 560);
                            }
                        } else if (r == 4) {
                            char mapVal[96];
                            snprintf(mapVal, sizeof(mapVal), "< %s >", controllerPresetNames[controllerPreset]);
                            drawTextHDRight(fb, 1334, textY, mapVal, g_themeTrimPrimary, false, 560);
                        } else if (r >= 5 && r <= 9) {
                            int ln = r - 5;
                            if (isListeningRow) {
                                drawTextHDRight(fb, 1334, textY, ">>> PRESS BUTTON (OPTIONS=CANCEL) <<<", g_themeTrimSecondary, false, 560);
                            } else {
                                char btnBuf[96];
                                snprintf(btnBuf, sizeof(btnBuf), "< %s >   [X: REMAP]", getButtonMaskName(g_laneMasks[ln].load()));
                                drawTextHDRight(fb, 1334, textY, btnBuf, laneAccentCols[ln], false, 560);
                            }
                        } else if (r == 10) {
                            drawTextHDRight(fb, 1334, textY, "< R2 TRIGGER / TOUCHPAD >", g_themeTrimSecondary, false, 560);
                        }
                    }
                }

                // ------------------------------------------------------------
                // RIGHT SIDEBAR: THEME STUDIO VS HIGHWAY TESTER (y = 128..898, Zero Overlap with Top Tabs!)
                // ------------------------------------------------------------
                if (g_settingsSubMenu == 0) {
                    // Right Card 1: Interactive 2D HSV Color Square & Sliders Studio (y = 128..444)
                    drawHsvColorSquareCard(fb, 1400, 128, 440, 316);

                    // Right Card 2: Live UI Element Theme Preview Bento Box (y = 456..898)
                    borderRect(fb, 1400, 456, 440, 442, 2, lerpCol(g_themeBgSecondary, C(12, 20, 36), 140), g_themeTrimPrimary);
                    drawTextHDCentered(fb, 1620, 468, "LIVE THEME PREVIEW", g_themeTrimPrimary, false, 400);

                    // Sample Action Button 1 (Selected state)
                    drawSlantedButton(fb, 1424, 502, 392, 46, 0.14f, C(250, 250, 252), g_themeTrimPrimary, 3);
                    drawTextHDCentered(fb, 1620, 513, "ACTIVE SELECTION BUTTON", C(12, 18, 30), false, 368);

                    // Sample Action Button 2 (Secondary state)
                    drawSlantedButton(fb, 1424, 558, 392, 46, 0.14f, g_themeBgSecondary, C(64, 92, 138), 2);
                    drawTextHDCentered(fb, 1620, 569, "SECONDARY GLASS CAPSULE", g_themeFontSecondary, false, 368);

                    // Sample Badge Pills (Strictly bounded inside 188px width)
                    drawLiquidGlassBox(fb, 1424, 616, 188, 36, 8, g_themeBgPrimary, g_themeTrimPrimary, 210, 1);
                    drawTextHDCentered(fb, 1518, 622, "TRIM 1 (PRIMARY)", g_themeTrimPrimary, false, 174);
                    drawLiquidGlassBox(fb, 1628, 616, 188, 36, 8, g_themeBgSecondary, g_themeTrimSecondary, 210, 1);
                    drawTextHDCentered(fb, 1722, 622, "TRIM 2 (ACCENT)", g_themeTrimSecondary, false, 174);

                    // Sample Typography (Using regular HD font so neither line truncates!)
                    drawTextHD(fb, 1424, 666, "Song Title (Primary Font)", g_themeFontPrimary, false, 392);
                    drawTextHD(fb, 1424, 698, "Artist & Details (Subtitle Font)", g_themeFontSecondary, false, 392);

                    // Highway & Receptor Color Bar
                    drawLiquidGlassBox(fb, 1424, 738, 392, 42, 10, g_themeHighwayTint, g_themeTrimPrimary, 220, 1);
                    drawTextHDCentered(fb, 1620, 747, "HIGHWAY & RECEPTOR GLOW", g_themeReceptorGlow, false, 372);

                    char prLabel[96];
                    snprintf(prLabel, sizeof(prLabel), "Preset: %s", g_themePresetNames[g_themePresetIdx]);
                    drawTextHDCentered(fb, 1620, 846, prLabel, g_themeTrimSecondary, false, 408);
                } else {
                    // Right Card 1: Interactive 2D HSV Color Square (y = 128..444)
                    drawHsvColorSquareCard(fb, 1400, 128, 440, 316);

                    // Right Card 2: Live Highway & 5-Fret Raised-Gem Receptor Tester Card (y = 456..898)
                    borderRect(fb, 1400, 456, 440, 442, 2, lerpCol(g_themeBgSecondary, C(12, 20, 34), 120), g_themeTrimPrimary);
                    drawTextHDCentered(fb, 1620, 468, "HIGHWAY & FRET TESTER", g_themeTrimPrimary, false, 400);
                    drawHighwayPreviewCard(fb, 1515, 500, 210, 224, fretboardTheme);
                    drawTextHDCentered(fb, 1620, 734, highwayName(fretboardTheme), g_themeTrimSecondary, false, 400);

                    int liveHeld = g_held.load();
                    for (int l = 0; l < 5; l++) {
                        float rcx = 1464.0f + l * 78.0f;
                        float rcy = 796.0f;
                        bool isFretHeld = ((liveHeld >> l) & 1) != 0;
                        drawCloneHeroReceptor(fb, rcx, rcy, 32.0f, 14.5f, col[l], bright[l], isFretHeld, true);
                        drawTextHDCentered(fb, (int)rcx, 822, getShortButtonMaskName(g_laneMasks[l].load()),
                                           isFretHeld ? C(255, 255, 255) : C(148, 163, 184), false, 74);
                    }
                    drawTextHDCentered(fb, 1620, 858, "Song MP4 Priority: Active", C(52, 211, 153), false, 400);
                }
            }

            // Interactive Background MP4 Dropdown Modal Overlay (when g_bgDropdownOpen is true)
            if (g_bgDropdownOpen) {
                rectAlpha(fb, 0, 0, W, H, C(3, 8, 18), 205);
                const int ddw = 1040, ddh = 760;
                const int ddx = (W - ddw) / 2, ddy = (H - ddh) / 2;
                borderRect(fb, ddx, ddy, ddw, ddh, 3, lerpCol(g_themeBgSecondary, C(10, 18, 32), 110), g_themeTrimPrimary);
                hline(fb, ddx + 6, ddx + ddw - 6, ddy + 6, 2, g_themeTrimSecondary);

                drawTextHDCentered(fb, W / 2, ddy + 20, "SELECT 1080P BACKGROUND VIDEO", C(255, 255, 255), true);
                char subHdr[160];
                snprintf(subHdr, sizeof(subHdr), "POOL: %s   •   20 BUILT-IN SPACE MP4S (45-60S) + %d USER MP4S",
                         g_bgPoolModeNames[g_bgPoolMode], (int)g_userBgMp4Paths.size());
                drawTextHDCentered(fb, W / 2, ddy + 72, subHdr, g_themeTrimPrimary, false, ddw - 60);

                const int visRows = 10;
                int startIdx = g_bgDropdownCursor - 4;
                if (startIdx + visRows > totalBgDropdownItems) startIdx = totalBgDropdownItems - visRows;
                if (startIdx < 0) startIdx = 0;

                for (int vis = 0; vis < visRows && (startIdx + vis) < totalBgDropdownItems; vis++) {
                    int idx = startIdx + vis;
                    int ry = ddy + 116 + vis * 56;
                    bool isCur = (idx == g_bgDropdownCursor);
                    bool isAct = (idx == g_selectedBgDropdownIdx);

                    uint32_t rFill = isCur ? lerpCol(g_themeBgPrimary, C(20, 48, 92), 135) : C(13, 22, 38);
                    uint32_t rBrd  = isCur ? C(253, 224, 71) : (isAct ? C(52, 211, 153) : C(32, 50, 76));
                    borderRect(fb, ddx + 36, ry, ddw - 72, 48, isCur ? 2 : 1, rFill, rBrd);

                    std::string itemLabel = getBackgroundDropdownLabel(idx);
                    drawTextHD(fb, ddx + 58, ry + 10, itemLabel.c_str(),
                               isCur ? C(255, 255, 255) : (idx == 0 ? C(253, 224, 71) : C(210, 224, 242)), false, ddw - 260);

                    const char* rightTag = isAct ? "ACTIVE" : (idx == 0 ? "AUTO" : (idx <= NUM_SPACE_BACKGROUNDS ? "SPACE 1080P" : "USER MP4"));
                    uint32_t tagCol = isAct ? C(52, 211, 153) : (idx <= NUM_SPACE_BACKGROUNDS ? g_themeTrimPrimary : g_themeTrimSecondary);
                    drawTextHDRight(fb, ddx + ddw - 56, ry + 10, rightTag, tagCol, false);
                }

                drawTextHDCentered(fb, W / 2, ddy + ddh - 48,
                                   "[UP/DOWN] SCROLL   [X] SELECT & PREVIEW   [SQUARE] RANDOMIZE   [O] CLOSE DROPDOWN",
                                   g_themeTrimSecondary, false, ddw - 60);
            }

            // Bottom Floating Translucent Liquid Glass Footer Dock
            drawLiquidGlassBox(fb, 24, H - 62, W - 48, 52, 16,
                               lerpCol(g_themeBgSecondary, C(8, 16, 28), 110), g_themeTrimPrimary, 155, 2);
            drawTextHDCentered(fb, W / 2, H - 46,
                               "[L1/R1] TAB   [UP/DOWN] ROW   [LEFT/RIGHT] ADJUST   [X] OPEN DROPDOWN / SELECT   [SQUARE] VIDEO VIEWER & DELETE   [O] BACK",
                               g_themeTrimSecondary, false, 1840);

            drawCalibWizard(fb);

            if (scanBannerTimer > 0) {
                scanBannerTimer--;
                borderRect(fb, 460, 946, 1000, 52, 2, C(6, 42, 28), C(52, 211, 153));
                drawTextHDCentered(fb, 960, 958, scanBannerText, C(167, 243, 208), false, 960);
            }

            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 6: ENCHOR.US / BRIDGE SONG STORE (v1.38 SIMPLIFIED 3-TAB WEBSTORE)
        // ====================================================================
        if (state == STATE_BRIDGE_STORE) {
            ensureMenuBackdropVideoOpen(false);
            initBridgeDefaultCatalog();

            // Refresh song catalog automatically if a background download finished
            if (g_bridgeNeedsCatalogRefresh.exchange(false)) {
                refreshBridgeInstalledFlags();
                catalog = discoverSongs();
            }

            // Take a thread-safe snapshot of g_bridgeSongs and g_bridgeStatusBanner
            std::vector<BridgeSongItem> storeSongsSnap;
            char statusBannerSnap[256];
            pthread_mutex_lock(&g_bridgeMutex);
            storeSongsSnap = g_bridgeSongs;
            snprintf(statusBannerSnap, sizeof(statusBannerSnap), "%s", g_bridgeStatusBanner);
            pthread_mutex_unlock(&g_bridgeMutex);

            int numStoreSongs = (int)storeSongsSnap.size();
            if (g_bridgeCursor >= numStoreSongs) g_bridgeCursor = std::max(0, numStoreSongs - 1);

            int stickY = g_stickYDelta.exchange(0);
            int stickX = g_stickXDelta.exchange(0);

            // --------------------------------------------------------
            // INPUT HANDLING: ON-SCREEN SEARCH KEYBOARD VS STORE BROWSING
            // --------------------------------------------------------
            if (g_bridgeKeyboardOpen) {
                // Navigate 4x10 Key Grid (Rows 0..3: 10 keys, Row 4: 4 action buttons)
                if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                    int prevRow = g_vkRow;
                    g_vkRow = (g_vkRow - 1 + 5) % 5;
                    if (prevRow == 4 && g_vkRow < 4) {
                        g_vkCol = std::clamp(g_vkCol * 3 + 1, 0, 9);
                    } else if (prevRow < 4 && g_vkRow == 4) {
                        g_vkCol = std::clamp(g_vkCol / 3, 0, 3);
                    }
                }
                if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                    int prevRow = g_vkRow;
                    g_vkRow = (g_vkRow + 1) % 5;
                    if (prevRow < 4 && g_vkRow == 4) {
                        g_vkCol = std::clamp(g_vkCol / 3, 0, 3);
                    } else if (prevRow == 4 && g_vkRow < 4) {
                        g_vkCol = std::clamp(g_vkCol * 3 + 1, 0, 9);
                    }
                }
                if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) {
                    if (g_vkRow < 4) {
                        g_vkCol = (g_vkCol - 1 + 10) % 10;
                    } else {
                        g_vkCol = (g_vkCol - 1 + 4) % 4;
                    }
                }
                if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) {
                    if (g_vkRow < 4) {
                        g_vkCol = (g_vkCol + 1) % 10;
                    } else {
                        g_vkCol = (g_vkCol + 1) % 4;
                    }
                }

                // CROSS (X) = ENTER: Type highlighted key or activate bottom action button
                if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (g_vkRow < 4) {
                        if (g_bridgeSearchInput.size() < 42) {
                            g_bridgeSearchInput += g_vkKeyGrid[g_vkRow][g_vkCol];
                        }
                    } else {
                        // Row 4: [0]=SPACE, [1]=BACKSPACE, [2]=CLEAR & HOME, [3]=SEARCH ENCHOR.US
                        if (g_vkCol == 0) {
                            if (g_bridgeSearchInput.size() < 42) {
                                g_bridgeSearchInput += ' ';
                            }
                        } else if (g_vkCol == 1) {
                            if (!g_bridgeSearchInput.empty()) {
                                g_bridgeSearchInput.pop_back();
                            }
                        } else if (g_vkCol == 2) {
                            // Clear search and return immediately to Featured Store Home!
                            g_bridgeKeyboardOpen = false;
                            resetBridgeStoreToFeaturedHome();
                        } else if (g_vkCol == 3) {
                            g_bridgeKeyboardOpen = false;
                            startBridgeAsyncSearch(g_bridgeSearchInput, 1);
                        }
                    }
                }

                // SQUARE = BACKSPACE shortcut
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    if (!g_bridgeSearchInput.empty()) {
                        g_bridgeSearchInput.pop_back();
                    }
                }

                // TRIANGLE = SPACE shortcut
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    if (g_bridgeSearchInput.size() < 42) {
                        g_bridgeSearchInput += ' ';
                    }
                }

                // CIRCLE = CLEAR search text; if already empty, close keyboard & return to Featured Store Home
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (!g_bridgeSearchInput.empty()) {
                        g_bridgeSearchInput.clear();
                    } else {
                        g_bridgeKeyboardOpen = false;
                        resetBridgeStoreToFeaturedHome();
                    }
                }

                // OPTIONS / R2 = Submit Live Enchor.us Search & Close Keyboard
                if ((pressed & ORBIS_PAD_BUTTON_OPTIONS) || (pressed & ORBIS_PAD_BUTTON_R2)) {
                    g_bridgeKeyboardOpen = false;
                    startBridgeAsyncSearch(g_bridgeSearchInput, 1);
                }
            } else {
                // Normal Song Store Browsing Controls
                // CIRCLE: If in Search Results or Installed tab, return to Store Home & auto-clear search!
                // If already on Featured Store Home, exit to Main Menu.
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (g_bridgeActiveTab != BRIDGE_CAT_FEATURED || !g_bridgeSearchInput.empty() || !g_bridgeLiveSearchResults.empty()) {
                        resetBridgeStoreToFeaturedHome();
                    } else {
                        if (g_catalogDirty.exchange(false)) catalog = discoverSongs();
                        g_appState.store(STATE_MAIN_MENU);
                        flip();
                        continue;
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_TOUCH_PAD) {
                    if (catalog.empty() || g_catalogDirty.exchange(false)) catalog = discoverSongs();
                    g_appState.store(STATE_TRACKLIST);
                    flip();
                    continue;
                }

                // Up / Down (D-Pad or Thumbstick Y): Single-page continuous scroll down to end of results
                if (((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) && numStoreSongs > 0) {
                    g_bridgeCursor = std::max(0, g_bridgeCursor - 1);
                }
                if (((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) && numStoreSongs > 0) {
                    g_bridgeCursor = std::min(numStoreSongs - 1, g_bridgeCursor + 1);
                }
                if (((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) && numStoreSongs > 0) {
                    g_bridgeCursor = std::max(0, g_bridgeCursor - 8);
                }
                if (((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) && numStoreSongs > 0) {
                    g_bridgeCursor = std::min(numStoreSongs - 1, g_bridgeCursor + 8);
                }

                // Switch between the 3 Store Tabs using L1 / R1 or Thumbstick Left / Right
                auto switchToStoreTab = [&](int newTab) {
                    g_bridgeActiveTab = ((newTab % NUM_BRIDGE_CATEGORIES) + NUM_BRIDGE_CATEGORIES) % NUM_BRIDGE_CATEGORIES;
                    if (g_bridgeActiveTab == BRIDGE_CAT_FEATURED) {
                        // Returning to Featured Home auto-clears previous search/results!
                        resetBridgeStoreToFeaturedHome();
                    } else if (g_bridgeActiveTab == BRIDGE_CAT_LIVE) {
                        if (g_bridgeLiveSearchResults.empty()) {
                            startBridgeAsyncSearch(g_bridgeSearchInput, 1);
                        } else {
                            filterBridgeLocalCatalog(g_bridgeSearchInput);
                        }
                    } else if (g_bridgeActiveTab == BRIDGE_CAT_INSTALLED) {
                        filterBridgeLocalCatalog("");
                    }
                };

                if ((pressed & ORBIS_PAD_BUTTON_L1) || stickX < 0) {
                    switchToStoreTab(g_bridgeActiveTab - 1);
                }
                if ((pressed & ORBIS_PAD_BUTTON_R1) || stickX > 0) {
                    switchToStoreTab(g_bridgeActiveTab + 1);
                }

                // L2 / R2: Fast Page-Up / Page-Down Scroll (14 rows) along the single continuous results page
                if ((pressed & ORBIS_PAD_BUTTON_L2) && numStoreSongs > 0) {
                    g_bridgeCursor = std::max(0, g_bridgeCursor - 14);
                }
                if ((pressed & ORBIS_PAD_BUTTON_R2) && numStoreSongs > 0) {
                    g_bridgeCursor = std::min(numStoreSongs - 1, g_bridgeCursor + 14);
                }

                // SQUARE: Open Search Keyboard
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    g_vkRow = 1;
                    g_vkCol = 0;
                    g_bridgeKeyboardOpen = true;
                }

                // TRIANGLE: Clear Search & Return to Store Home (if searching), or open Search Keyboard
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    if (g_bridgeActiveTab != BRIDGE_CAT_FEATURED || !g_bridgeSearchInput.empty() || !g_bridgeLiveSearchResults.empty()) {
                        resetBridgeStoreToFeaturedHome();
                    } else {
                        g_vkRow = 1;
                        g_vkCol = 0;
                        g_bridgeKeyboardOpen = true;
                    }
                }

                // OPTIONS: Unpack any standalone .sng files in /data/GH or /mnt/usb0/GH
                if (pressed & ORBIS_PAD_BUTTON_OPTIONS) {
                    int unpacked = scanAndUnpackStandaloneSngFiles("/data/GH") +
                                   scanAndUnpackStandaloneSngFiles("/mnt/usb0/GH");
                    refreshBridgeInstalledFlags();
                    catalog = discoverSongs();
                    pthread_mutex_lock(&g_bridgeMutex);
                    snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                             "UNPACKED %d .SNG ARCHIVES -> /DATA/GH (%d TOTAL SONGS IN LIBRARY)!",
                             unpacked, (int)catalog.size());
                    pthread_mutex_unlock(&g_bridgeMutex);
                }

                // CROSS (X): Download & Unpack selected song (blocks duplicate download if already installed!)
                if ((pressed & ORBIS_PAD_BUTTON_CROSS) && numStoreSongs > 0 && !g_bridgeIsDownloading.load()) {
                    refreshBridgeInstalledFlags();
                    BridgeSongItem chosen = storeSongsSnap[g_bridgeCursor];
                    if (isBridgeSongInstalledOnDisk(chosen.artist, chosen.name)) {
                        pthread_mutex_lock(&g_bridgeMutex);
                        snprintf(g_bridgeStatusBanner, sizeof(g_bridgeStatusBanner),
                                 "ALREADY INSTALLED! Delete in Tracklist [OPTIONS] first if you want to reinstall.");
                        pthread_mutex_unlock(&g_bridgeMutex);
                    } else {
                        startBridgeAsyncDownload(chosen);
                    }
                }
            }

            // Re-snapshot after input handling so UI reflects immediate changes
            pthread_mutex_lock(&g_bridgeMutex);
            storeSongsSnap = g_bridgeSongs;
            snprintf(statusBannerSnap, sizeof(statusBannerSnap), "%s", g_bridgeStatusBanner);
            pthread_mutex_unlock(&g_bridgeMutex);
            numStoreSongs = (int)storeSongsSnap.size();
            if (g_bridgeCursor >= numStoreSongs) g_bridgeCursor = std::max(0, numStoreSongs - 1);

            // Live 1080p MP4 Background Video or Custom Theme Gradient Backdrop
            renderMenuBackdrop(fb);

            // ================================================================
            // LEFT COLUMN: CLEAN HEADERLESS SONG LIST (x = 45..1195, y = 26..906)
            // ================================================================
            const int wheelX = 45;
            const int wheelW = 1150;

            if (numStoreSongs <= 0) {
                drawLiquidGlassModal(fb, wheelX + 20, 360, wheelW - 40, 190, g_themeTrimPrimary, g_themeTrimSecondary);
                drawTextHDCentered(fb, wheelX + wheelW / 2, 405,
                                   g_bridgeIsSearching.load() ? "SEARCHING ENCHOR.US DATABASE..." : "NO CHARTS IN THIS VIEW",
                                   g_bridgeIsSearching.load() ? C(253, 224, 71) : C(248, 113, 113), true, wheelW - 100);
                drawTextHDCentered(fb, wheelX + wheelW / 2, 472,
                                   "Press [SQUARE] to search Enchor.us or [O] to return to Featured Home",
                                   C(226, 232, 240), false, wheelW - 100);
            } else {
                const int visibleRows = 16;
                int startIdx = g_bridgeCursor - 7;
                if (startIdx + visibleRows > numStoreSongs) startIdx = numStoreSongs - visibleRows;
                if (startIdx < 0) startIdx = 0;

                int wheelY = 26;

                for (int r = 0; r < visibleRows && (startIdx + r) < numStoreSongs; r++) {
                    int idx = startIdx + r;
                    const BridgeSongItem& item = storeSongsSnap[idx];
                    bool isSel = (idx == g_bridgeCursor);
                    int rowH = 51;
                    bool isInstalled = item.installed;

                    const char* statusTag = isInstalled ? "INSTALLED" : "[X] GET";
                    std::string lenStr = formatBridgeLengthMMSS(item.songLengthMs);

                    if (isSel) {
                        drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.12f,
                                          C(250, 250, 252), g_themeTrimPrimary, 3);
                        drawLiquidGlassBox(fb, wheelX + 8, wheelY + 8, 10, rowH - 16, 5,
                                           isInstalled ? C(16, 185, 129) : g_themeTrimPrimary,
                                           C(255, 255, 255), 235, 1);
                        vlineAlpha(fb, wheelX + 390, wheelY + 10, wheelY + rowH - 10, 2, C(148, 163, 184), 160);
                        vlineAlpha(fb, wheelX + wheelW - 225, wheelY + 10, wheelY + rowH - 10, 1, C(148, 163, 184), 160);

                        drawTextHD(fb, wheelX + 28, wheelY + 12, item.artist.c_str(), C(12, 18, 28), false, 350);
                        drawTextHD(fb, wheelX + 404, wheelY + 12, item.name.c_str(), C(12, 18, 28), false, 505);

                        drawTextHDRight(fb, wheelX + wheelW - 100, wheelY + 12, statusTag,
                                        isInstalled ? C(5, 150, 105) : C(180, 83, 9), false, 118);
                        drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 12, lenStr.c_str(), C(30, 41, 59), false, 74);
                    } else {
                        drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.12f,
                                          lerpCol(g_themeBgSecondary, C(12, 24, 42), 130),
                                          isInstalled ? C(52, 211, 153) : g_themeTrimSecondary, 2);
                        vlineAlpha(fb, wheelX + 390, wheelY + 12, wheelY + rowH - 12, 1, C(148, 163, 184), 70);
                        vlineAlpha(fb, wheelX + wheelW - 225, wheelY + 12, wheelY + rowH - 12, 1, C(148, 163, 184), 70);

                        drawTextHD(fb, wheelX + 26, wheelY + 12, item.artist.c_str(),
                                   isInstalled ? C(167, 243, 208) : C(241, 245, 249), false, 350);
                        drawTextHD(fb, wheelX + 404, wheelY + 12, item.name.c_str(),
                                   C(203, 213, 225), false, 505);

                        drawTextHDRight(fb, wheelX + wheelW - 100, wheelY + 12, statusTag,
                                        isInstalled ? C(52, 211, 153) : g_themeTrimPrimary, false, 118);
                        drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 12, lenStr.c_str(), C(186, 200, 218), false, 74);
                    }
                    wheelY += rowH + 4;
                }
            }

            // ================================================================
            // RIGHT COLUMN: SELECTED SONG SHOWCASE & DOWNLOAD STATUS (x = 1225..1875, y = 26..906)
            // (No blank/placeholder album art in store — album art is viewed in Song Browser after download!)
            // ================================================================
            if (numStoreSongs > 0) {
                const BridgeSongItem& sel = storeSongsSnap[g_bridgeCursor];
                std::string safeFolder = sanitizeBridgeFolderName(sel.artist + " - " + sel.name);
                std::string targetFolder = "/data/GH/" + safeFolder;
                bool isInstalled = sel.installed;

                // 1. Expanded Liquid Glass Song Title & Artist Hero Card (x = 1225..1875, y = 26..176)
                drawLiquidGlassBox(fb, 1225, 26, 650, 150, 18,
                                   lerpCol(g_themeBgSecondary, C(12, 20, 36), 130), g_themeTrimPrimary, 170, 2);
                drawTextHDCentered(fb, 1550, 44, "SELECTED TRACK DETAILS", C(148, 163, 184), false, 610);
                drawTextHDCentered(fb, 1550, 82, sel.name.c_str(), C(255, 255, 255), true, 610);
                drawTextHDCentered(fb, 1550, 130, sel.artist.c_str(), g_themeTrimPrimary, false, 610);

                // 2. Expanded Two-Column Liquid Glass Metadata Bento Card (x = 1225..1875, y = 192..472)
                drawLiquidGlassBox(fb, 1225, 192, 650, 280, 18,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary, 160, 2);
                vlineAlpha(fb, 1550, 214, 450, 1, C(148, 163, 184), 95);

                drawTextHD(fb, 1246, 222, "Album:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 222, sel.album.c_str(), C(255, 255, 255), false, 196);

                drawTextHD(fb, 1246, 298, "Genre:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 298, sel.genre.c_str(), C(226, 232, 240), false, 196);

                drawTextHD(fb, 1246, 374, "Year:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 374, sel.year.c_str(), C(226, 232, 240), false, 196);

                drawTextHD(fb, 1568, 222, "Charter:", C(148, 163, 184), false);
                drawTextHD(fb, 1682, 222, sel.charter.c_str(), C(255, 255, 255), false, 178);

                drawTextHD(fb, 1568, 298, "Length:", C(148, 163, 184), false);
                std::string selLenStr = formatBridgeLengthMMSS(sel.songLengthMs);
                drawTextHD(fb, 1682, 298, selLenStr.c_str(), C(226, 232, 240), false, 178);

                drawTextHD(fb, 1568, 374, "Guitar:", C(148, 163, 184), false);
                char tierStr[48];
                snprintf(tierStr, sizeof(tierStr), "Tier %d / 6", std::clamp(sel.diffGuitar, 1, 6));
                drawTextHD(fb, 1682, 374, tierStr, g_themeTrimSecondary, false, 178);

                // 3. Expanded Full-Width Liquid Glass Download Progress & Status Card (x = 1225..1875, y = 488..792)
                drawLiquidGlassBox(fb, 1225, 488, 650, 304, 18,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130),
                                   isInstalled ? C(52, 211, 153) : g_themeTrimPrimary, 165, 2);

                if (g_bridgeIsDownloading.load()) {
                    int pct = g_bridgeDownloadProgress.load();
                    char dlHead[128];
                    snprintf(dlHead, sizeof(dlHead), "DOWNLOADING & UNPACKING SNG: %d%%", pct);
                    drawTextHD(fb, 1248, 520, dlHead, C(253, 224, 71), false, 604);

                    drawLiquidGlassBox(fb, 1248, 578, 604, 34, 14, C(6, 12, 22), g_themeTrimPrimary, 200, 1);
                    int fillW = (pct * 596) / 100;
                    if (fillW > 0) {
                        drawLiquidGlassBox(fb, 1252, 582, std::max(12, fillW), 26, 10, C(16, 185, 129), C(167, 243, 208), 240, 1);
                    }

                    drawTextHD(fb, 1248, 642, statusBannerSnap, C(226, 232, 240), false, 604);
                    drawTextHD(fb, 1248, 704, "Album artwork & chart assets unpack to Song Browser.", C(148, 163, 184), false, 604);
                } else {
                    const char* topStateTxt = isInstalled
                        ? "STATUS: INSTALLED IN /DATA/GH (READY TO PLAY)"
                        : "STATUS: READY TO DOWNLOAD ([X] INSTALL TO /DATA/GH)";
                    drawTextHD(fb, 1248, 520, topStateTxt,
                               isInstalled ? C(52, 211, 153) : C(253, 224, 71), false, 604);
                    drawTextHD(fb, 1248, 584, targetFolder.c_str(), C(186, 200, 218), false, 604);
                    drawTextHD(fb, 1248, 648, statusBannerSnap, C(226, 232, 240), false, 604);
                    drawTextHD(fb, 1248, 712,
                               isInstalled
                                   ? "View full album artwork in the Song Browser."
                                   : "Download song to view album artwork in Song Browser.",
                               C(148, 163, 184), false, 604);
                }

                // 5. 4 Liquid Glass Store Action Capsules (x = 1225..1875, y = 808..906)
                drawLiquidGlassBox(fb, 1225, 808, 650, 98, 16,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary, 155, 2);
                const char* actTitles[4] = {
                    isInstalled ? "INSTALLED" : "[X] DOWNLOAD",
                    "[SQUARE]",
                    "[L2 / R2]",
                    "[O] / [TRI]"
                };
                const char* actSubs[4] = {
                    isInstalled ? "IN LIBRARY" : "GET CHART",
                    "SEARCH BAR",
                    "FAST SCROLL",
                    "HOME / CLEAR"
                };
                const uint32_t actCols[4] = {
                    isInstalled ? C(52, 211, 153) : C(253, 224, 71),
                    g_themeTrimPrimary,
                    C(52, 211, 153),
                    C(248, 113, 113)
                };
                for (int c = 0; c < 4; c++) {
                    int cellX = 1239 + c * 156;
                    bool isPrimary = (c == 0 && !isInstalled);
                    drawSlantedButton(fb, cellX, 821, 144, 72, 0.12f,
                                      isPrimary ? C(250, 250, 252) : lerpCol(g_themeBgSecondary, C(12, 24, 42), 135),
                                      actCols[c], isPrimary ? 3 : 2);
                    drawTextHDCentered(fb, cellX + 72, 828, actTitles[c],
                                       isPrimary ? C(14, 18, 28) : actCols[c], false, 130);
                    drawTextHDCentered(fb, cellX + 72, 858, actSubs[c],
                                       isPrimary ? C(30, 41, 59) : C(226, 232, 240), false, 130);
                }
            }

            // Bottom Floating Translucent Liquid Glass Navigation Dock
            drawLiquidGlassBox(fb, 24, H - 62, W - 48, 52, 16,
                               lerpCol(g_themeBgSecondary, C(8, 16, 28), 125), g_themeTrimPrimary, 155, 2);

            int footY = H - 36;
            // Action 1: Cross -> Download
            drawPSButtonIcon(fb, 45.0f, (float)footY, 13.0f, 'X');
            drawTextHD(fb, 68, footY - 12, "DOWNLOAD", C(255, 255, 255), false);

            // Action 2: Square -> Search Keyboard
            drawPSButtonIcon(fb, 240.0f, (float)footY, 13.0f, 'S');
            drawTextHD(fb, 262, footY - 12, "SEARCH KEYBOARD", g_themeTrimPrimary, false);

            // Action 3: L1/R1 -> Switch Tab
            drawTextHD(fb, 520, footY - 12, "[L1 / R1] SWITCH TAB", C(226, 232, 240), false);

            // Action 4: L2/R2 -> Fast Scroll
            drawTextHD(fb, 840, footY - 12, "[L2 / R2] FAST SCROLL", C(167, 243, 208), false);

            // Action 5: Touchpad -> Song List
            drawTextHD(fb, 1220, footY - 12, "[TOUCHPAD] TRACKLIST", C(203, 213, 225), false);

            // Action 6: Circle -> Clear Search or Main Menu
            drawPSButtonIcon(fb, 1560.0f, (float)footY, 13.0f, 'O');
            bool isSearchingOrTab = (g_bridgeActiveTab != BRIDGE_CAT_FEATURED || !g_bridgeSearchInput.empty() || !g_bridgeLiveSearchResults.empty());
            drawTextHD(fb, 1582, footY - 12, isSearchingOrTab ? "CLEAR & STORE HOME" : "MAIN MENU", C(248, 113, 113), false);

            // --------------------------------------------------------
            // SLEEK DARK-GLASS ON-SCREEN SEARCH KEYBOARD (NO "PLAYSTATION KEYBOARD" HEADER)
            // --------------------------------------------------------
            if (g_bridgeKeyboardOpen) {
                rectAlpha(fb, 0, 0, W, H, C(4, 9, 20), 210);

                const int kbModalX = 210;
                const int kbModalY = 360;
                const int kbModalW = 1500;
                const int kbModalH = 590;

                // Outer PS4 dark-glass frame matching app theme
                borderRect(fb, kbModalX, kbModalY, kbModalW, kbModalH, 3,
                           lerpCol(g_themeBgSecondary, C(10, 18, 34), 120), g_themeTrimPrimary);
                hline(fb, kbModalX + 4, kbModalX + kbModalW - 4, kbModalY + 4, 2, g_themeTrimSecondary);

                // Search Input Field Box at top of keyboard modal (no redundant header label)
                borderRect(fb, kbModalX + 36, kbModalY + 26, kbModalW - 72, 68, 2,
                           C(6, 12, 24), g_themeTrimPrimary);
                static int s_kbBlink = 0;
                s_kbBlink++;
                std::string dispInput = g_bridgeSearchInput.empty()
                    ? std::string("Type song, artist, or charter to search Enchor.us...")
                    : (g_bridgeSearchInput + ((s_kbBlink % 40 < 20) ? "|" : ""));
                uint32_t inputTxtCol = g_bridgeSearchInput.empty() ? C(100, 116, 139) : C(255, 255, 255);
                drawTextHD(fb, kbModalX + 58, kbModalY + 44, dispInput.c_str(), inputTxtCol, true, kbModalW - 340);

                char matchBadge[64];
                snprintf(matchBadge, sizeof(matchBadge), "[R2] SEARCH");
                drawTextHDRight(fb, kbModalX + kbModalW - 56, kbModalY + 46, matchBadge, C(52, 211, 153), false);

                // 4x10 Key Grid (10 keys per row)
                const int kbStartX = kbModalX + 36;
                const int kbStartY = kbModalY + 114;
                const int keyW = 132;
                const int keyH = 72;
                const int gapX = 12;
                const int gapY = 12;

                for (int r = 0; r < 4; r++) {
                    for (int c = 0; c < 10; c++) {
                        int kx = kbStartX + c * (keyW + gapX);
                        int ky = kbStartY + r * (keyH + gapY);
                        bool isSel = (g_vkRow == r && g_vkCol == c);

                        if (isSel) {
                            borderRect(fb, kx, ky, keyW, keyH, 3, C(250, 250, 252), g_themeTrimPrimary);
                            rect(fb, kx + 4, ky + keyH - 8, keyW - 8, 4, g_themeTrimPrimary);
                        } else {
                            borderRect(fb, kx, ky, keyW, keyH, 2, C(15, 25, 44), C(45, 68, 102));
                        }

                        uint32_t txtCol = isSel ? C(14, 18, 28) : C(236, 242, 250);
                        drawTextHDCentered(fb, kx + keyW / 2, ky + 21, g_vkKeyGrid[r][c], txtCol, isSel);
                    }
                }

                // Bottom Action Row (4 buttons: SPACE, BACKSPACE, CLEAR & HOME, SEARCH ENCHOR.US)
                int actY = kbStartY + 4 * (keyH + gapY) + 4;
                int actWidths[4] = { 330, 330, 280, 452 };
                int curX = kbStartX;
                for (int i = 0; i < 4; i++) {
                    int bw = actWidths[i];
                    bool isSel = (g_vkRow == 4 && g_vkCol == i);
                    uint32_t fillCol = isSel ? C(250, 250, 252)
                                             : (i == 3 ? C(10, 52, 36) : C(15, 25, 44));
                    uint32_t brdCol  = isSel ? g_themeTrimPrimary
                                             : (i == 3 ? C(52, 211, 153) : C(56, 82, 122));
                    borderRect(fb, curX, actY, bw, keyH, isSel ? 3 : 2, fillCol, brdCol);

                    uint32_t txtCol = isSel ? C(14, 18, 28)
                                            : (i == 3 ? C(110, 231, 183) : C(226, 232, 240));
                    drawTextHDCentered(fb, curX + bw / 2, actY + 21, g_vkBottomLabels[i], txtCol, false, bw - 20);
                    curX += bw + gapX;
                }

                // Bottom Shortcut Legend Strip inside Keyboard Modal (non-overlapping layout)
                int legY = kbModalY + kbModalH - 42;
                drawPSButtonIcon(fb, (float)(kbModalX + 48), (float)(legY + 13), 12.0f, 'X');
                drawTextHD(fb, kbModalX + 68, legY, "SELECT", C(255, 255, 255), false);

                drawPSButtonIcon(fb, (float)(kbModalX + 240), (float)(legY + 13), 12.0f, 'S');
                drawTextHD(fb, kbModalX + 260, legY, "DELETE", g_themeTrimPrimary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 440), (float)(legY + 13), 12.0f, 'T');
                drawTextHD(fb, kbModalX + 460, legY, "SPACE", g_themeTrimSecondary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 630), (float)(legY + 13), 12.0f, 'O');
                drawTextHD(fb, kbModalX + 650, legY, "CLEAR / CLOSE", C(248, 113, 113), false);

                drawTextHDRight(fb, kbModalX + kbModalW - 44, legY, "[R2 / OPTIONS] SEARCH", C(52, 211, 153), false);
            }

            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 7: RHYTHMVERSE SONG STORE (https://rhythmverse.co/)
        // ====================================================================
        if (state == STATE_RHYTHMVERSE_STORE) {
            ensureMenuBackdropVideoOpen(false);
            initRhythmverseDefaultCatalog();

            if (g_rvNeedsCatalogRefresh.exchange(false)) {
                refreshRhythmverseInstalledFlags();
                catalog = discoverSongs();
            }

            std::vector<RhythmverseSongItem> rvSongsSnap;
            char rvStatusBannerSnap[256];
            pthread_mutex_lock(&g_rvMutex);
            rvSongsSnap = g_rvSongs;
            snprintf(rvStatusBannerSnap, sizeof(rvStatusBannerSnap), "%s", g_rvStatusBanner);
            pthread_mutex_unlock(&g_rvMutex);

            int numRvSongs = (int)rvSongsSnap.size();
            if (g_rvCursor >= numRvSongs) g_rvCursor = std::max(0, numRvSongs - 1);

            int stickY = g_stickYDelta.exchange(0);
            int stickX = g_stickXDelta.exchange(0);

            if (g_rvKeyboardOpen) {
                if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                    int prevRow = g_rvVkRow;
                    g_rvVkRow = (g_rvVkRow - 1 + 5) % 5;
                    if (prevRow == 4 && g_rvVkRow < 4) g_rvVkCol = std::clamp(g_rvVkCol * 3 + 1, 0, 9);
                    else if (prevRow < 4 && g_rvVkRow == 4) g_rvVkCol = std::clamp(g_rvVkCol / 3, 0, 3);
                }
                if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                    int prevRow = g_rvVkRow;
                    g_rvVkRow = (g_rvVkRow + 1) % 5;
                    if (prevRow < 4 && g_rvVkRow == 4) g_rvVkCol = std::clamp(g_rvVkCol / 3, 0, 3);
                    else if (prevRow == 4 && g_rvVkRow == 4) g_rvVkCol = std::clamp(g_rvVkCol * 3 + 1, 0, 9);
                }
                if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) {
                    if (g_rvVkRow < 4) g_rvVkCol = (g_rvVkCol - 1 + 10) % 10;
                    else g_rvVkCol = (g_rvVkCol - 1 + 4) % 4;
                }
                if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) {
                    if (g_rvVkRow < 4) g_rvVkCol = (g_rvVkCol + 1) % 10;
                    else g_rvVkCol = (g_rvVkCol + 1) % 4;
                }

                if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (g_rvVkRow < 4) {
                        if (g_rvSearchInput.size() < 42) g_rvSearchInput += g_vkKeyGrid[g_rvVkRow][g_rvVkCol];
                    } else {
                        if (g_rvVkCol == 0) { if (g_rvSearchInput.size() < 42) g_rvSearchInput += ' '; }
                        else if (g_rvVkCol == 1) { if (!g_rvSearchInput.empty()) g_rvSearchInput.pop_back(); }
                        else if (g_rvVkCol == 2) { g_rvKeyboardOpen = false; resetRhythmverseStoreToFeaturedHome(); }
                        else if (g_rvVkCol == 3) { g_rvKeyboardOpen = false; startRhythmverseAsyncSearch(g_rvSearchInput, 1); }
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) { if (!g_rvSearchInput.empty()) g_rvSearchInput.pop_back(); }
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) { if (g_rvSearchInput.size() < 42) g_rvSearchInput += ' '; }
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (!g_rvSearchInput.empty()) g_rvSearchInput.clear();
                    else { g_rvKeyboardOpen = false; resetRhythmverseStoreToFeaturedHome(); }
                }
                if ((pressed & ORBIS_PAD_BUTTON_OPTIONS) || (pressed & ORBIS_PAD_BUTTON_R2)) {
                    g_rvKeyboardOpen = false;
                    startRhythmverseAsyncSearch(g_rvSearchInput, 1);
                }
            } else {
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (g_rvActiveTab != RV_CAT_FEATURED || !g_rvSearchInput.empty() || !g_rvLiveSearchResults.empty()) {
                        resetRhythmverseStoreToFeaturedHome();
                    } else {
                        if (g_catalogDirty.exchange(false)) catalog = discoverSongs();
                        g_appState.store(STATE_MAIN_MENU);
                        flip();
                        continue;
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_TOUCH_PAD) {
                    if (catalog.empty() || g_catalogDirty.exchange(false)) catalog = discoverSongs();
                    g_appState.store(STATE_TRACKLIST);
                    flip();
                    continue;
                }

                // Single-page continuous scroll down to the end of results
                if (((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) && numRvSongs > 0) {
                    g_rvCursor = std::max(0, g_rvCursor - 1);
                }
                if (((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) && numRvSongs > 0) {
                    g_rvCursor = std::min(numRvSongs - 1, g_rvCursor + 1);
                }
                if (((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) && numRvSongs > 0) {
                    g_rvCursor = std::max(0, g_rvCursor - 8);
                }
                if (((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) && numRvSongs > 0) {
                    g_rvCursor = std::min(numRvSongs - 1, g_rvCursor + 8);
                }

                auto switchToRvTab = [&](int newTab) {
                    g_rvActiveTab = ((newTab % NUM_RV_CATEGORIES) + NUM_RV_CATEGORIES) % NUM_RV_CATEGORIES;
                    if (g_rvActiveTab == RV_CAT_FEATURED) {
                        resetRhythmverseStoreToFeaturedHome();
                    } else if (g_rvActiveTab == RV_CAT_LIVE) {
                        if (g_rvLiveSearchResults.empty()) {
                            startRhythmverseAsyncSearch(g_rvSearchInput, 1);
                        } else {
                            filterRhythmverseLocalCatalog(g_rvSearchInput);
                        }
                    } else if (g_rvActiveTab == RV_CAT_INSTALLED) {
                        filterRhythmverseLocalCatalog("");
                    }
                };

                if ((pressed & ORBIS_PAD_BUTTON_L1) || stickX < 0) switchToRvTab(g_rvActiveTab - 1);
                if ((pressed & ORBIS_PAD_BUTTON_R1) || stickX > 0) switchToRvTab(g_rvActiveTab + 1);

                // [L2 / R2]: Fast Page-Up / Page-Down Scroll (14 rows) along the single continuous results page
                if ((pressed & ORBIS_PAD_BUTTON_L2) && numRvSongs > 0) {
                    g_rvCursor = std::max(0, g_rvCursor - 14);
                }
                if ((pressed & ORBIS_PAD_BUTTON_R2) && numRvSongs > 0) {
                    g_rvCursor = std::min(numRvSongs - 1, g_rvCursor + 14);
                }

                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    g_rvVkRow = 1; g_rvVkCol = 0; g_rvKeyboardOpen = true;
                }
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    if (g_rvActiveTab != RV_CAT_FEATURED || !g_rvSearchInput.empty() || !g_rvLiveSearchResults.empty()) {
                        resetRhythmverseStoreToFeaturedHome();
                    } else {
                        g_rvVkRow = 1; g_rvVkCol = 0; g_rvKeyboardOpen = true;
                    }
                }

                if ((pressed & ORBIS_PAD_BUTTON_CROSS) && numRvSongs > 0 && !g_rvIsDownloading.load()) {
                    refreshRhythmverseInstalledFlags();
                    RhythmverseSongItem chosen = rvSongsSnap[g_rvCursor];
                    if (isRhythmverseSongInstalledOnDisk(chosen.artist, chosen.name)) {
                        pthread_mutex_lock(&g_rvMutex);
                        snprintf(g_rvStatusBanner, sizeof(g_rvStatusBanner),
                                 "ALREADY INSTALLED! Delete in Tracklist [OPTIONS] first if you want to reinstall.");
                        pthread_mutex_unlock(&g_rvMutex);
                    } else {
                        startRhythmverseAsyncDownload(chosen);
                    }
                }
            }

            pthread_mutex_lock(&g_rvMutex);
            rvSongsSnap = g_rvSongs;
            snprintf(rvStatusBannerSnap, sizeof(rvStatusBannerSnap), "%s", g_rvStatusBanner);
            pthread_mutex_unlock(&g_rvMutex);
            numRvSongs = (int)rvSongsSnap.size();
            if (g_rvCursor >= numRvSongs) g_rvCursor = std::max(0, numRvSongs - 1);

            renderMenuBackdrop(fb);

            // ================================================================
            // LEFT COLUMN: CLEAN HEADERLESS RHYTHMVERSE SONG LIST (x = 45..1195, y = 26..906)
            // ================================================================
            const int wheelX = 45;
            const int wheelW = 1150;

            if (numRvSongs <= 0) {
                drawLiquidGlassModal(fb, wheelX + 20, 360, wheelW - 40, 190, g_themeTrimPrimary, g_themeTrimSecondary);
                drawTextHDCentered(fb, wheelX + wheelW / 2, 405,
                                   g_rvIsSearching.load() ? "SEARCHING RHYTHMVERSE DATABASE..." : "NO CHARTS IN THIS VIEW",
                                   g_rvIsSearching.load() ? C(253, 224, 71) : C(248, 113, 113), true, wheelW - 100);
                drawTextHDCentered(fb, wheelX + wheelW / 2, 472,
                                   "Press [SQUARE] to search Rhythmverse or [O] to return to Featured Home",
                                   C(226, 232, 240), false, wheelW - 100);
            } else {
                const int visibleRows = 16;
                int startIdx = g_rvCursor - 7;
                if (startIdx + visibleRows > numRvSongs) startIdx = numRvSongs - visibleRows;
                if (startIdx < 0) startIdx = 0;

                int wheelY = 26;
                for (int r = 0; r < visibleRows && (startIdx + r) < numRvSongs; r++) {
                    int idx = startIdx + r;
                    const RhythmverseSongItem& item = rvSongsSnap[idx];
                    bool isSel = (idx == g_rvCursor);
                    int rowH = 51;
                    bool isInstalled = item.installed;

                    const char* statusTag = isInstalled ? "INSTALLED" : "[X] GET";
                    std::string lenStr = formatBridgeLengthMMSS(item.songLengthMs);

                    if (isSel) {
                        drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.12f,
                                          C(250, 250, 252), g_themeTrimPrimary, 3);
                        drawLiquidGlassBox(fb, wheelX + 8, wheelY + 8, 10, rowH - 16, 5,
                                           isInstalled ? C(16, 185, 129) : g_themeTrimPrimary,
                                           C(255, 255, 255), 235, 1);
                        vlineAlpha(fb, wheelX + 390, wheelY + 10, wheelY + rowH - 10, 2, C(148, 163, 184), 160);
                        vlineAlpha(fb, wheelX + wheelW - 225, wheelY + 10, wheelY + rowH - 10, 1, C(148, 163, 184), 160);

                        drawTextHD(fb, wheelX + 28, wheelY + 12, item.artist.c_str(), C(12, 18, 28), false, 350);
                        drawTextHD(fb, wheelX + 404, wheelY + 12, item.name.c_str(), C(12, 18, 28), false, 505);

                        drawTextHDRight(fb, wheelX + wheelW - 100, wheelY + 12, statusTag,
                                        isInstalled ? C(5, 150, 105) : C(180, 83, 9), false, 118);
                        drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 12, lenStr.c_str(), C(30, 41, 59), false, 74);
                    } else {
                        drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.12f,
                                          lerpCol(g_themeBgSecondary, C(12, 24, 42), 130),
                                          isInstalled ? C(52, 211, 153) : g_themeTrimSecondary, 2);
                        vlineAlpha(fb, wheelX + 390, wheelY + 12, wheelY + rowH - 12, 1, C(148, 163, 184), 70);
                        vlineAlpha(fb, wheelX + wheelW - 225, wheelY + 12, wheelY + rowH - 12, 1, C(148, 163, 184), 70);

                        drawTextHD(fb, wheelX + 26, wheelY + 12, item.artist.c_str(),
                                   isInstalled ? C(167, 243, 208) : C(241, 245, 249), false, 350);
                        drawTextHD(fb, wheelX + 404, wheelY + 12, item.name.c_str(),
                                   C(203, 213, 225), false, 505);

                        drawTextHDRight(fb, wheelX + wheelW - 100, wheelY + 12, statusTag,
                                        isInstalled ? C(52, 211, 153) : g_themeTrimPrimary, false, 118);
                        drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 12, lenStr.c_str(), C(186, 200, 218), false, 74);
                    }
                    wheelY += rowH + 4;
                }
            }

            // ================================================================
            // RIGHT COLUMN: SELECTED SONG SHOWCASE & DOWNLOAD STATUS (x = 1225..1875, y = 26..906)
            // (No blank/placeholder album art in store — album art is viewed in Song Browser after download!)
            // ================================================================
            if (numRvSongs > 0) {
                const RhythmverseSongItem& sel = rvSongsSnap[g_rvCursor];
                std::string safeFolder = sanitizeFolderChars(sel.artist + " - " + sel.name);
                std::string targetFolder = "/data/GH/" + safeFolder;
                bool isInstalled = sel.installed;

                // 1. Expanded Liquid Glass Song Title & Artist Hero Card (x = 1225..1875, y = 26..176)
                drawLiquidGlassBox(fb, 1225, 26, 650, 150, 18,
                                   lerpCol(g_themeBgSecondary, C(12, 20, 36), 130), g_themeTrimPrimary, 170, 2);
                drawTextHDCentered(fb, 1550, 44, "SELECTED TRACK DETAILS", C(148, 163, 184), false, 610);
                drawTextHDCentered(fb, 1550, 82, sel.name.c_str(), C(255, 255, 255), true, 610);
                drawTextHDCentered(fb, 1550, 130, sel.artist.c_str(), g_themeTrimPrimary, false, 610);

                // 2. Expanded Two-Column Liquid Glass Metadata Bento Card (x = 1225..1875, y = 192..472)
                drawLiquidGlassBox(fb, 1225, 192, 650, 280, 18,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary, 160, 2);
                vlineAlpha(fb, 1550, 214, 450, 1, C(148, 163, 184), 95);

                drawTextHD(fb, 1246, 222, "Album:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 222, sel.album.c_str(), C(255, 255, 255), false, 196);

                drawTextHD(fb, 1246, 298, "Genre:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 298, sel.genre.c_str(), C(226, 232, 240), false, 196);

                drawTextHD(fb, 1246, 374, "Year:", C(148, 163, 184), false);
                drawTextHD(fb, 1340, 374, sel.year.c_str(), C(226, 232, 240), false, 196);

                drawTextHD(fb, 1568, 222, "Charter:", C(148, 163, 184), false);
                drawTextHD(fb, 1682, 222, sel.charter.c_str(), C(255, 255, 255), false, 178);

                drawTextHD(fb, 1568, 298, "Length:", C(148, 163, 184), false);
                std::string selLenStr = formatBridgeLengthMMSS(sel.songLengthMs);
                drawTextHD(fb, 1682, 298, selLenStr.c_str(), C(226, 232, 240), false, 178);

                drawTextHD(fb, 1568, 374, "Guitar:", C(148, 163, 184), false);
                char tierStr[48];
                snprintf(tierStr, sizeof(tierStr), "Tier %d / 6", std::clamp(sel.diffGuitar, 1, 6));
                drawTextHD(fb, 1682, 374, tierStr, g_themeTrimSecondary, false, 178);

                // 3. Expanded Full-Width Liquid Glass Download Progress & Status Card (x = 1225..1875, y = 488..792)
                drawLiquidGlassBox(fb, 1225, 488, 650, 304, 18,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130),
                                   isInstalled ? C(52, 211, 153) : g_themeTrimPrimary, 165, 2);

                if (g_rvIsDownloading.load()) {
                    int pct = g_rvDownloadProgress.load();
                    char dlHead[128];
                    snprintf(dlHead, sizeof(dlHead), "DOWNLOADING RHYTHMVERSE CHART: %d%%", pct);
                    drawTextHD(fb, 1248, 520, dlHead, C(253, 224, 71), false, 604);

                    drawLiquidGlassBox(fb, 1248, 578, 604, 34, 14, C(6, 12, 22), g_themeTrimPrimary, 200, 1);
                    int fillW = (pct * 596) / 100;
                    if (fillW > 0) {
                        drawLiquidGlassBox(fb, 1252, 582, std::max(12, fillW), 26, 10, C(16, 185, 129), C(167, 243, 208), 240, 1);
                    }

                    drawTextHD(fb, 1248, 642, rvStatusBannerSnap, C(226, 232, 240), false, 604);
                    drawTextHD(fb, 1248, 704, "Album artwork & chart assets unpack to Song Browser.", C(148, 163, 184), false, 604);
                } else {
                    const char* topStateTxt = isInstalled
                        ? "STATUS: INSTALLED IN /DATA/GH (READY TO PLAY)"
                        : "STATUS: READY TO DOWNLOAD ([X] INSTALL TO /DATA/GH)";
                    drawTextHD(fb, 1248, 520, topStateTxt,
                               isInstalled ? C(52, 211, 153) : C(253, 224, 71), false, 604);
                    drawTextHD(fb, 1248, 584, targetFolder.c_str(), C(186, 200, 218), false, 604);
                    drawTextHD(fb, 1248, 648, rvStatusBannerSnap, C(226, 232, 240), false, 604);
                    drawTextHD(fb, 1248, 712,
                               isInstalled
                                   ? "View full album artwork in the Song Browser."
                                   : "Download song to view album artwork in Song Browser.",
                               C(148, 163, 184), false, 604);
                }

                drawLiquidGlassBox(fb, 1225, 808, 650, 98, 16,
                                   lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary, 155, 2);
                const char* actTitles[4] = {
                    isInstalled ? "INSTALLED" : "[X] DOWNLOAD",
                    "[SQUARE]",
                    "[L2 / R2]",
                    "[O] / [TRI]"
                };
                const char* actSubs[4] = {
                    isInstalled ? "IN LIBRARY" : "GET CHART",
                    "SEARCH BAR",
                    "FAST SCROLL",
                    "HOME / CLEAR"
                };
                const uint32_t actCols[4] = {
                    isInstalled ? C(52, 211, 153) : C(253, 224, 71),
                    g_themeTrimPrimary,
                    C(52, 211, 153),
                    C(248, 113, 113)
                };
                for (int c = 0; c < 4; c++) {
                    int cellX = 1239 + c * 156;
                    bool isPrimary = (c == 0 && !isInstalled);
                    drawSlantedButton(fb, cellX, 821, 144, 72, 0.12f,
                                      isPrimary ? C(250, 250, 252) : lerpCol(g_themeBgSecondary, C(12, 24, 42), 135),
                                      actCols[c], isPrimary ? 3 : 2);
                    drawTextHDCentered(fb, cellX + 72, 828, actTitles[c],
                                       isPrimary ? C(14, 18, 28) : actCols[c], false, 130);
                    drawTextHDCentered(fb, cellX + 72, 858, actSubs[c],
                                       isPrimary ? C(30, 41, 59) : C(226, 232, 240), false, 130);
                }
            }

            // Bottom Floating Translucent Liquid Glass Navigation Dock
            drawLiquidGlassBox(fb, 24, H - 62, W - 48, 52, 16,
                               lerpCol(g_themeBgSecondary, C(8, 16, 28), 125), g_themeTrimPrimary, 155, 2);

            int footY = H - 36;
            drawPSButtonIcon(fb, 45.0f, (float)footY, 13.0f, 'X');
            drawTextHD(fb, 68, footY - 12, "DOWNLOAD", C(255, 255, 255), false);

            drawPSButtonIcon(fb, 240.0f, (float)footY, 13.0f, 'S');
            drawTextHD(fb, 262, footY - 12, "SEARCH KEYBOARD", g_themeTrimPrimary, false);

            drawTextHD(fb, 520, footY - 12, "[L1 / R1] SWITCH TAB", C(226, 232, 240), false);
            drawTextHD(fb, 840, footY - 12, "[L2 / R2] FAST SCROLL", C(167, 243, 208), false);
            drawTextHD(fb, 1220, footY - 12, "[TOUCHPAD] TRACKLIST", C(203, 213, 225), false);

            drawPSButtonIcon(fb, 1560.0f, (float)footY, 13.0f, 'O');
            bool isSearchingOrTab = (g_rvActiveTab != RV_CAT_FEATURED || !g_rvSearchInput.empty() || !g_rvLiveSearchResults.empty());
            drawTextHD(fb, 1582, footY - 12, isSearchingOrTab ? "CLEAR & STORE HOME" : "MAIN MENU", C(248, 113, 113), false);

            if (g_rvKeyboardOpen) {
                rectAlpha(fb, 0, 0, W, H, C(4, 9, 20), 210);

                const int kbModalX = 210, kbModalY = 360, kbModalW = 1500, kbModalH = 590;

                borderRect(fb, kbModalX, kbModalY, kbModalW, kbModalH, 3,
                           lerpCol(g_themeBgSecondary, C(10, 18, 34), 120), g_themeTrimPrimary);
                hline(fb, kbModalX + 4, kbModalX + kbModalW - 4, kbModalY + 4, 2, g_themeTrimSecondary);

                borderRect(fb, kbModalX + 36, kbModalY + 26, kbModalW - 72, 68, 2,
                           C(6, 12, 24), g_themeTrimPrimary);
                static int s_rvKbBlink = 0; s_rvKbBlink++;
                std::string dispInput = g_rvSearchInput.empty()
                    ? std::string("Type song, artist, or charter to search rhythmverse.co...")
                    : (g_rvSearchInput + ((s_rvKbBlink % 40 < 20) ? "|" : ""));
                uint32_t inputTxtCol = g_rvSearchInput.empty() ? C(100, 116, 139) : C(255, 255, 255);
                drawTextHD(fb, kbModalX + 58, kbModalY + 44, dispInput.c_str(), inputTxtCol, true, kbModalW - 340);

                drawTextHDRight(fb, kbModalX + kbModalW - 56, kbModalY + 46, "[R2] SEARCH", C(52, 211, 153), false);

                const int kbStartX = kbModalX + 36, kbStartY = kbModalY + 114;
                const int keyW = 132, keyH = 72, gapX = 12, gapY = 12;

                for (int r = 0; r < 4; r++) {
                    for (int c = 0; c < 10; c++) {
                        int kx = kbStartX + c * (keyW + gapX);
                        int ky = kbStartY + r * (keyH + gapY);
                        bool isSel = (g_rvVkRow == r && g_rvVkCol == c);

                        if (isSel) {
                            borderRect(fb, kx, ky, keyW, keyH, 3, C(250, 250, 252), g_themeTrimPrimary);
                            rect(fb, kx + 4, ky + keyH - 8, keyW - 8, 4, g_themeTrimPrimary);
                        } else {
                            borderRect(fb, kx, ky, keyW, keyH, 2, C(15, 25, 44), C(45, 68, 102));
                        }

                        uint32_t txtCol = isSel ? C(14, 18, 28) : C(236, 242, 250);
                        drawTextHDCentered(fb, kx + keyW / 2, ky + 21, g_vkKeyGrid[r][c], txtCol, isSel);
                    }
                }

                int actY = kbStartY + 4 * (keyH + gapY) + 4;
                int actWidths[4] = { 330, 330, 280, 452 };
                int curX = kbStartX;
                for (int i = 0; i < 4; i++) {
                    int bw = actWidths[i];
                    bool isSel = (g_rvVkRow == 4 && g_rvVkCol == i);
                    uint32_t fillCol = isSel ? C(250, 250, 252)
                                             : (i == 3 ? C(10, 52, 36) : C(15, 25, 44));
                    uint32_t brdCol  = isSel ? g_themeTrimPrimary
                                             : (i == 3 ? C(52, 211, 153) : C(56, 82, 122));
                    borderRect(fb, curX, actY, bw, keyH, isSel ? 3 : 2, fillCol, brdCol);

                    uint32_t txtCol = isSel ? C(14, 18, 28)
                                            : (i == 3 ? C(110, 231, 183) : C(226, 232, 240));
                    drawTextHDCentered(fb, curX + bw / 2, actY + 21, g_rvVkBottomLabels[i], txtCol, false, bw - 20);
                    curX += bw + gapX;
                }

                // Bottom Shortcut Legend Strip inside Keyboard Modal (non-overlapping layout)
                int legY = kbModalY + kbModalH - 42;
                drawPSButtonIcon(fb, (float)(kbModalX + 48), (float)(legY + 13), 12.0f, 'X');
                drawTextHD(fb, kbModalX + 68, legY, "SELECT", C(255, 255, 255), false);

                drawPSButtonIcon(fb, (float)(kbModalX + 240), (float)(legY + 13), 12.0f, 'S');
                drawTextHD(fb, kbModalX + 260, legY, "DELETE", g_themeTrimPrimary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 440), (float)(legY + 13), 12.0f, 'T');
                drawTextHD(fb, kbModalX + 460, legY, "SPACE", g_themeTrimSecondary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 630), (float)(legY + 13), 12.0f, 'O');
                drawTextHD(fb, kbModalX + 650, legY, "CLEAR / CLOSE", C(248, 113, 113), false);

                drawTextHDRight(fb, kbModalX + kbModalW - 44, legY, "[R2 / OPTIONS] SEARCH", C(52, 211, 153), false);
            }

            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 8: MYLIVEWALLPAPERS.COM LIVE BACKGROUND STORE (Build v1.56)
        // Live 12,135+ Wallpaper Search, Real Frame Previews & 1080p60 MP4 Downloader
        // ====================================================================
        if (state == STATE_MYLIVEWALLPAPERS_STORE) {
            ensureMenuBackdropVideoOpen(false);
            ensureMlwPreviewWorkerRunning();

            static bool g_mlwSidebarFocused = false;
            static int  g_mlwSidebarCursor  = 0;
            const int totalSidebarItems = 1 + NUM_MLW_RESOLUTIONS + NUM_MLW_CATEGORIES; // 22 items

            int stickY = g_stickYDelta.exchange(0);
            int stickX = g_stickXDelta.exchange(0);

            pthread_mutex_lock(&g_mlwMutex);
            std::vector<MlwWallpaperItem> mlwSnapshot = g_mlwItems;
            int curPage = g_mlwSearchPage;
            int totPages = std::max(1, g_mlwTotalPages);
            pthread_mutex_unlock(&g_mlwMutex);
            int totalItems = (int)mlwSnapshot.size();

            // Handle On-Screen Search Virtual Keyboard
            if (g_mlwVkOpen) {
                if (pressed & ORBIS_PAD_BUTTON_UP)    g_mlwVkRow = (g_mlwVkRow + 4) % 5;
                if (pressed & ORBIS_PAD_BUTTON_DOWN)  g_mlwVkRow = (g_mlwVkRow + 1) % 5;
                if (pressed & ORBIS_PAD_BUTTON_LEFT) {
                    int maxCols = (g_mlwVkRow == 4) ? 4 : 10;
                    g_mlwVkCol = (g_mlwVkCol + maxCols - 1) % maxCols;
                }
                if (pressed & ORBIS_PAD_BUTTON_RIGHT) {
                    int maxCols = (g_mlwVkRow == 4) ? 4 : 10;
                    g_mlwVkCol = (g_mlwVkCol + 1) % maxCols;
                }
                if (stickY < 0) g_mlwVkRow = (g_mlwVkRow + 4) % 5;
                if (stickY > 0) g_mlwVkRow = (g_mlwVkRow + 1) % 5;
                if (stickX < 0) {
                    int maxCols = (g_mlwVkRow == 4) ? 4 : 10;
                    g_mlwVkCol = (g_mlwVkCol + maxCols - 1) % maxCols;
                }
                if (stickX > 0) {
                    int maxCols = (g_mlwVkRow == 4) ? 4 : 10;
                    g_mlwVkCol = (g_mlwVkCol + 1) % maxCols;
                }

                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    size_t len = strlen(g_mlwVkBuffer);
                    if (len < sizeof(g_mlwVkBuffer) - 2) {
                        g_mlwVkBuffer[len] = ' ';
                        g_mlwVkBuffer[len + 1] = '\0';
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    size_t len = strlen(g_mlwVkBuffer);
                    if (len > 0) g_mlwVkBuffer[len - 1] = '\0';
                }
                if ((pressed & ORBIS_PAD_BUTTON_R2) || (pressed & ORBIS_PAD_BUTTON_OPTIONS)) {
                    g_mlwSearchQuery = g_mlwVkBuffer;
                    g_mlwVkOpen = false;
                    applyMlwFilters();
                }
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    g_mlwVkOpen = false;
                }
                if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (g_mlwVkRow < 4) {
                        char c = g_vkKeyGrid[g_mlwVkRow][g_mlwVkCol][0];
                        size_t len = strlen(g_mlwVkBuffer);
                        if (len < sizeof(g_mlwVkBuffer) - 2) {
                            g_mlwVkBuffer[len] = c;
                            g_mlwVkBuffer[len + 1] = '\0';
                        }
                    } else {
                        // Bottom row: [0]=SPACE, [1]=BACKSPACE, [2]=CLEAR, [3]=SEARCH
                        if (g_mlwVkCol == 0) {
                            size_t len = strlen(g_mlwVkBuffer);
                            if (len < sizeof(g_mlwVkBuffer) - 2) {
                                g_mlwVkBuffer[len] = ' ';
                                g_mlwVkBuffer[len + 1] = '\0';
                            }
                        } else if (g_mlwVkCol == 1) {
                            size_t len = strlen(g_mlwVkBuffer);
                            if (len > 0) g_mlwVkBuffer[len - 1] = '\0';
                        } else if (g_mlwVkCol == 2) {
                            g_mlwVkBuffer[0] = '\0';
                            g_mlwSearchQuery.clear();
                            applyMlwFilters();
                        } else if (g_mlwVkCol == 3) {
                            g_mlwSearchQuery = g_mlwVkBuffer;
                            g_mlwVkOpen = false;
                            applyMlwFilters();
                        }
                    }
                }
            } else {
                // Interactive Left Sidebar + 3x3 Grid Navigation via Thumbstick / D-Pad (X to Confirm)
                // Sidebar items: [0] = Search Bar, [1..5] = Resolutions (0..4), [6..21] = Categories (0..15)
                if (totalItems == 0) {
                    g_mlwSidebarFocused = true;
                }

                // [L1] / [R1]: Navigate Live Website Pages (1 .. 434+)
                if (pressed & ORBIS_PAD_BUTTON_L1) {
                    if (g_mlwSearchPage > 1) {
                        g_mlwSearchPage--;
                        g_mlwCursor = 0;
                        startMlwLiveCatalogFetch();
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_R1) {
                    if (g_mlwSearchPage < totPages) {
                        g_mlwSearchPage++;
                        g_mlwCursor = 0;
                        startMlwLiveCatalogFetch();
                    }
                }

                // Open Virtual Keyboard Search anytime with Square
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    g_mlwVkOpen = true;
                    g_mlwVkRow = 0;
                    g_mlwVkCol = 0;
                    strncpy(g_mlwVkBuffer, g_mlwSearchQuery.c_str(), sizeof(g_mlwVkBuffer) - 1);
                }

                // Random Wallpaper Selection
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    if (totalItems > 0) {
                        g_mlwSidebarFocused = false;
                        g_mlwCursor = rand() % totalItems;
                    }
                }

                if (g_mlwSidebarFocused) {
                    if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                        g_mlwSidebarCursor = (g_mlwSidebarCursor - 1 + totalSidebarItems) % totalSidebarItems;
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                        g_mlwSidebarCursor = (g_mlwSidebarCursor + 1) % totalSidebarItems;
                    }
                    if (((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) && totalItems > 0) {
                        g_mlwSidebarFocused = false;
                    }
                    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                        if (totalItems > 0) {
                            g_mlwSidebarFocused = false;
                        } else if (!g_mlwSearchQuery.empty()) {
                            g_mlwSearchQuery.clear();
                            g_mlwVkBuffer[0] = '\0';
                            applyMlwFilters();
                        } else {
                            g_appState.store(STATE_MAIN_MENU);
                            flip();
                            continue;
                        }
                    }
                    if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        if (g_mlwSidebarCursor == 0) {
                            g_mlwVkOpen = true;
                            g_mlwVkRow = 0;
                            g_mlwVkCol = 0;
                            strncpy(g_mlwVkBuffer, g_mlwSearchQuery.c_str(), sizeof(g_mlwVkBuffer) - 1);
                        } else if (g_mlwSidebarCursor >= 1 && g_mlwSidebarCursor < 1 + NUM_MLW_RESOLUTIONS) {
                            g_mlwSelectedResIdx = g_mlwSidebarCursor - 1;
                            applyMlwFilters();
                        } else {
                            int catIdx = g_mlwSidebarCursor - (1 + NUM_MLW_RESOLUTIONS);
                            if (catIdx >= 0 && catIdx < NUM_MLW_CATEGORIES) {
                                g_mlwSelectedCatIdx = catIdx;
                                applyMlwFilters();
                            }
                        }
                    }
                } else {
                    // Navigation inside MyLiveWallpapers 3x3 macOS App Store Grid
                    if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) {
                        if (totalItems == 0 || (g_mlwCursor % 3) == 0) {
                            g_mlwSidebarFocused = true;
                        } else {
                            g_mlwCursor--;
                        }
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) {
                        if (totalItems > 0) g_mlwCursor = (g_mlwCursor + 1) % totalItems;
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                        if (totalItems > 0) {
                            g_mlwCursor = (g_mlwCursor >= 3) ? (g_mlwCursor - 3) : std::max(0, totalItems - 1);
                        }
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                        if (totalItems > 0) {
                            g_mlwCursor = (g_mlwCursor + 3 < totalItems) ? (g_mlwCursor + 3) : 0;
                        }
                    }

                    // Return or Clear Search
                    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                        if (!g_mlwSearchQuery.empty()) {
                            g_mlwSearchQuery.clear();
                            g_mlwVkBuffer[0] = '\0';
                            applyMlwFilters();
                        } else {
                            g_appState.store(STATE_MAIN_MENU);
                            flip();
                            continue;
                        }
                    }

                    // Download / Activate Background
                    if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        if (totalItems > 0 && g_mlwCursor >= 0 && g_mlwCursor < totalItems) {
                            const auto& item = mlwSnapshot[g_mlwCursor];
                            if (item.downloaded && !item.localFilePath.empty()) {
                                g_selectedBgUserPath = item.localFilePath;
                                g_menuBgVideoEnabled = true;
                                ensureMenuBackdropVideoOpen(true);
                                snprintf(g_mlwStatusBanner, sizeof(g_mlwStatusBanner),
                                         "ACTIVE BACKGROUND: %s (READY IN ALL MENUS & HIGHWAY!)", item.title.c_str());
                            } else {
                                if (!g_mlwDownloading.load()) {
                                    startMlwAsyncDownload(item);
                                }
                            }
                        }
                    }
                }
            }

            // Live 1080p60 Video Backdrop (Crisp full-HD visibility behind macOS 26/27 Liquid Glass)
            renderMenuBackdrop(fb, 76);

                // =========================================================================
                // TOP HEADER: SONG BROWSER SLANTED CAPSULES (Exact Match to Quickplay UI)
                // =========================================================================
                // 1. Left Slanted Capsule: Store Title & Total Live Wallpapers
                drawSlantedBox(fb, 18, 10, 620, 54, -14,
                               lerpCol(g_themeBgSecondary, C(16, 22, 44), 125),
                               C(168, 85, 247), 225, 2);
                drawTextHD(fb, 36, 14, "MYLIVEWALLPAPERS STORE", C(255, 255, 255), false, 580);
                char topSub[128];
                snprintf(topSub, sizeof(topSub), "LIVE CATALOG: %d WALLPAPERS  •  PAGE %d OF %d",
                         g_mlwTotalResults, curPage, totPages);
                drawTextHD(fb, 36, 37, topSub, C(196, 181, 253), false, 580);

                // 2. Center Slanted Capsule: Active Search Query / Live Status
                drawSlantedBox(fb, 654, 10, 610, 54, -14,
                               lerpCol(g_themeBgSecondary, C(10, 20, 38), 130),
                               g_themeTrimPrimary, 225, 2);
                if (!g_mlwSearchQuery.empty()) {
                    char qBadge[128];
                    snprintf(qBadge, sizeof(qBadge), "SEARCH FILTER: \"%s\" ([O] CLEAR)", g_mlwSearchQuery.c_str());
                    drawTextHDCentered(fb, 959, 24, qBadge, C(250, 204, 21), false, 570);
                } else {
                    drawTextHDCentered(fb, 959, 24, g_mlwStatusBanner, C(224, 242, 254), false, 570);
                }

                // 3. Right Slanted Capsule: Active Resolution & Category Indicators
                drawSlantedBox(fb, 1280, 10, 622, 54, -14,
                               lerpCol(g_themeBgSecondary, C(16, 22, 44), 125),
                               C(56, 189, 248), 225, 2);
                char fltBadge[128];
                snprintf(fltBadge, sizeof(fltBadge), "RES: %s   •   CAT: %s   •   %s",
                         g_mlwResolutions[g_mlwSelectedResIdx].code,
                         g_mlwCategories[g_mlwSelectedCatIdx].name,
                         g_mlwSidebarFocused ? "SIDEBAR ACTIVE" : "GRID ACTIVE");
                drawTextHDCentered(fb, 1591, 24, fltBadge, C(240, 249, 255), false, 590);

                // =========================================================================
                // LEFT SIDEBAR: INTERACTIVE macOS 26/27 LIQUID GLASS NAVIGATION (x=18..278)
                // =========================================================================
                const int sideX = 18, sideY = 72, sideW = 260, sideH = 936;
                drawLiquidGlassBox(fb, sideX, sideY, sideW, sideH, 18,
                                   lerpCol(g_themeBgSecondary, C(8, 14, 28), 145),
                                   g_mlwSidebarFocused ? g_themeTrimPrimary : C(139, 92, 246),
                                   205, g_mlwSidebarFocused ? 3 : 2);

                // Search Bar Pill inside macOS Sidebar (Sidebar Cursor == 0)
                bool isSearchFocused = (g_mlwSidebarFocused && g_mlwSidebarCursor == 0);
                drawLiquidGlassBox(fb, sideX + 12, sideY + 14, sideW - 24, 40, 10,
                                   isSearchFocused ? C(250, 250, 252) : C(14, 22, 42),
                                   isSearchFocused ? g_themeTrimPrimary : C(56, 189, 248),
                                   230, isSearchFocused ? 2 : 1);
                drawTextHD(fb, sideX + 20, sideY + 21,
                           g_mlwSearchQuery.empty() ? (isSearchFocused ? "[X] Open Search..." : "Search Store...") : g_mlwSearchQuery.c_str(),
                           isSearchFocused ? C(12, 18, 30) : (g_mlwSearchQuery.empty() ? C(148, 163, 184) : C(250, 204, 21)),
                           false, sideW - 36);

                // Resolution Section Header (Sidebar Cursor 1 .. 5)
                drawTextHD(fb, sideX + 16, sideY + 66, "RESOLUTION", C(168, 85, 247), false, sideW - 32);
                for (int r = 0; r < NUM_MLW_RESOLUTIONS; r++) {
                    bool isResSel = (r == g_mlwSelectedResIdx);
                    bool isResFoc = (g_mlwSidebarFocused && g_mlwSidebarCursor == (1 + r));
                    int ry = sideY + 94 + r * 34;
                    if (isResFoc) {
                        drawLiquidGlassBox(fb, sideX + 10, ry, sideW - 20, 30, 8,
                                           C(250, 250, 252), g_themeTrimPrimary, 245, 2);
                    } else if (isResSel) {
                        drawLiquidGlassBox(fb, sideX + 10, ry, sideW - 20, 30, 8,
                                           C(88, 28, 135), C(216, 180, 254), 225, 1);
                    }
                    uint32_t resTxtCol = isResFoc ? C(12, 18, 30) : (isResSel ? C(255, 255, 255) : C(186, 200, 218));
                    drawTextHD(fb, sideX + 20, ry + 3, g_mlwResolutions[r].label, resTxtCol, false, sideW - 36);
                }

                // Categories Section Header (Sidebar Cursor 6 .. 21)
                drawTextHD(fb, sideX + 16, sideY + 276, "CATEGORIES", C(56, 189, 248), false, sideW - 32);
                for (int c = 0; c < NUM_MLW_CATEGORIES; c++) {
                    bool isCatSel = (c == g_mlwSelectedCatIdx);
                    bool isCatFoc = (g_mlwSidebarFocused && g_mlwSidebarCursor == (1 + NUM_MLW_RESOLUTIONS + c));
                    int cy = sideY + 304 + c * 32;
                    if (cy + 28 > sideY + sideH - 12) break;
                    if (isCatFoc) {
                        drawLiquidGlassBox(fb, sideX + 10, cy, sideW - 20, 28, 8,
                                           C(250, 250, 252), g_themeTrimPrimary, 245, 2);
                    } else if (isCatSel) {
                        drawLiquidGlassBox(fb, sideX + 10, cy, sideW - 20, 28, 8,
                                           C(14, 116, 144), C(103, 232, 249), 225, 1);
                    }
                    uint32_t catTxtCol = isCatFoc ? C(12, 18, 30) : (isCatSel ? C(255, 255, 255) : C(186, 200, 218));
                    drawTextHD(fb, sideX + 20, cy + 2, g_mlwCategories[c].name, catTxtCol, false, sideW - 36);
                }

            // =========================================================================
            // CENTER + RIGHT: macOS APP STORE FEATURED BANNER & 3x3 SEPARATED CARDS GRID
            // =========================================================================
            const int mainX = 294, mainY = 72, mainW = 1608, heroH = 176;
            double animTime = (double)g_frameId / 60.0;

            // 1. Top Featured Spotlight Hero Card (Shows Selected Wallpaper + Live Size & Specs)
            drawLiquidGlassBox(fb, mainX, mainY, mainW, heroH, 18,
                               lerpCol(g_themeBgSecondary, C(12, 18, 38), 140),
                               C(168, 85, 247), 210, 2);

            if (totalItems > 0 && g_mlwCursor >= 0 && g_mlwCursor < totalItems) {
                const auto& curItem = mlwSnapshot[g_mlwCursor];
                bool isThisDownloading = (g_mlwDownloading.load() && g_mlwDownloadingTitle == curItem.title);

                // Large 16:9 Real Decoded Preview inside Hero Card (Left: 276x152)
                drawWallpaperPhotoPreview(fb, mainX + 14, mainY + 12, 276, 152, curItem, animTime);

                // macOS App Store Eyebrow Tag + Title + Metadata
                drawTextHD(fb, mainX + 306, mainY + 14, "SPOTLIGHT LIVE WALLPAPER  •  1080P DIRECT STREAM",
                           C(56, 189, 248), false, 840);
                drawTextHD(fb, mainX + 306, mainY + 38, curItem.title.c_str(),
                           C(255, 255, 255), true, 840);

                // Separated Spec Badges (Category • Resolution • File Size • Output)
                char specLine[256];
                const char* sizeStr = curItem.sizeLabel.empty() ? "1080p MP4" : curItem.sizeLabel.c_str();
                snprintf(specLine, sizeof(specLine),
                         "Category: %s   •   Source: %s   •   File Size: %s   •   Output: 1080p60 H.264",
                         curItem.category.c_str(), curItem.resolution.c_str(), sizeStr);
                drawTextHD(fb, mainX + 306, mainY + 80, specLine, C(196, 181, 253), false, 840);

                // Widened File Size & Resolution Pill Badges inside Hero Banner (Zero truncation!)
                drawLiquidGlassBox(fb, mainX + 306, mainY + 116, 196, 36, 8,
                                   C(18, 28, 52), C(56, 189, 248), 220, 1);
                char szBadge[64];
                snprintf(szBadge, sizeof(szBadge), "SIZE: %s", sizeStr);
                drawTextHDCentered(fb, mainX + 306 + 98, mainY + 121, szBadge, C(224, 242, 254), false, 184);

                drawLiquidGlassBox(fb, mainX + 512, mainY + 116, 206, 36, 8,
                                   C(28, 20, 56), C(168, 85, 247), 220, 1);
                drawTextHDCentered(fb, mainX + 512 + 103, mainY + 121,
                                   "1080P60 DIRECT", C(233, 213, 255), false, 194);

                drawLiquidGlassBox(fb, mainX + 728, mainY + 116, 210, 36, 8,
                                   C(14, 24, 42), C(52, 211, 153), 220, 1);
                drawTextHDCentered(fb, mainX + 728 + 105, mainY + 121,
                                   "LOCKED 60 FPS", C(167, 243, 208), false, 198);

                // Right Side of Hero Banner: Widened Primary Action Pill (actW = 420)
                const int actW = 420, actH = 132;
                const int actX = mainX + mainW - actW - 16, actY = mainY + 22;
                drawLiquidGlassBox(fb, actX, actY, actW, actH, 16,
                                   C(10, 16, 32), C(56, 189, 248), 205, 2);

                if (isThisDownloading) {
                    int progPct = g_mlwDownloadProgressPct.load();
                    char dlTitle[64];
                    snprintf(dlTitle, sizeof(dlTitle), "DOWNLOADING %d%%", progPct);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 16, dlTitle, C(250, 204, 21), false, actW - 32);

                    const int pbX = actX + 24, pbY = actY + 50, pbW = actW - 48, pbH = 26;
                    drawLiquidGlassBox(fb, pbX, pbY, pbW, pbH, 8, C(6, 12, 24), C(56, 189, 248), 220, 1);
                    int fillW = (pbW - 6) * progPct / 100;
                    if (fillW > 0) {
                        drawLiquidGlassBox(fb, pbX + 3, pbY + 3, fillW, pbH - 6, 6,
                                           C(168, 85, 247), C(233, 213, 255), 240, 1);
                    }
                    drawTextHDCentered(fb, actX + actW / 2, actY + 86,
                                       "Saving to /data/GH_backgrounds/",
                                       C(148, 163, 184), false, actW - 24);
                } else if (curItem.downloaded) {
                    bool isActiveBg = (g_selectedBgUserPath == curItem.localFilePath);
                    drawLiquidGlassBox(fb, actX + 20, actY + 16, actW - 40, 56, 14,
                                       isActiveBg ? C(6, 95, 70) : C(14, 116, 144),
                                       isActiveBg ? C(52, 211, 153) : C(103, 232, 249), 235, 2);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 31,
                                       isActiveBg ? "ACTIVE BACKGROUND" : "[X] APPLY BACKGROUND",
                                       C(255, 255, 255), false, actW - 52);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 86,
                                       "Saved in /data/GH_backgrounds/",
                                       C(167, 243, 208), false, actW - 24);
                } else {
                    drawLiquidGlassBox(fb, actX + 20, actY + 16, actW - 40, 56, 14,
                                       C(76, 29, 149), C(192, 132, 252), 235, 2);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 31,
                                       "[X] GET 1080P MP4",
                                       C(255, 255, 255), false, actW - 52);
                    drawTextHDCentered(fb, actX + actW / 2, actY + 86,
                                       "Direct 1080p60 H.264 Stream",
                                       C(216, 180, 254), false, actW - 24);
                }
            }

            // 2. 3x3 Separated macOS App Store Cards Grid (9 Cards per Page View)
            const int gridY = 260;
            const int cols = 3, rows = 3;
            const int cardsPerView = cols * rows; // 9 cards visible at once
            const int gapX = 16, gapY = 18;
            const int cardW = (mainW - (cols - 1) * gapX) / cols; // 525 px
            const int cardH = 236;

            int gridPageStart = (g_mlwCursor / cardsPerView) * cardsPerView;

            if (totalItems == 0) {
                drawLiquidGlassBox(fb, mainX, gridY, mainW, 744, 18,
                                   lerpCol(g_themeBgSecondary, C(8, 14, 26), 140),
                                   C(139, 92, 246), 180, 2);
                drawTextHDCentered(fb, mainX + mainW / 2, gridY + 340,
                                   g_mlwSearching.load()
                                       ? "Searching mylivewallpapers.com live catalog..."
                                       : "No wallpapers match active filters. Press [CIRCLE] to clear search.",
                                   C(196, 181, 253), false, mainW - 80);
            } else {
                for (int slot = 0; slot < cardsPerView; slot++) {
                    int itemIdx = gridPageStart + slot;
                    if (itemIdx >= totalItems) break;

                    int r = slot / cols;
                    int c = slot % cols;
                    int cx = mainX + c * (cardW + gapX);
                    int cy = gridY + r * (cardH + gapY);

                    const auto& it = mlwSnapshot[itemIdx];
                    bool isSel = (itemIdx == g_mlwCursor);
                    bool isThisDownloading = (g_mlwDownloading.load() && g_mlwDownloadingTitle == it.title);

                    // Separated macOS App Store Card Container with Clean Glass Border
                    uint32_t cardBg = isSel ? lerpCol(C(32, 20, 62), C(58, 28, 110), 165)
                                            : lerpCol(g_themeBgSecondary, C(10, 16, 32), 145);
                    uint32_t cardBdr = isSel ? C(56, 189, 248) : C(68, 52, 118);
                    drawLiquidGlassBox(fb, cx, cy, cardW, cardH, 16,
                                       cardBg, cardBdr, isSel ? 235 : 190, isSel ? 3 : 1);

                    // Top Accent Highlight Line on Selected Card
                    if (isSel) {
                        hline(fb, cx + 14, cx + cardW - 14, cy + 3, 2, C(167, 243, 208));
                    }

                    // Left Side of Card: Real Decoded 16:9 Wallpaper Video Frame (200x128)
                    drawWallpaperPhotoThumbnail(fb, cx + 12, cy + 12, 200, 128, it);

                    // Right Side of Card: Wallpaper Title, Category, Resolution & File Size Badges (289px wide)
                    int infoX = cx + 224;
                    int infoW = cardW - 236;

                    char rankBuf[48];
                    snprintf(rankBuf, sizeof(rankBuf), "#%d  •  %s",
                             (curPage - 1) * 28 + itemIdx + 1, it.category.c_str());
                    drawTextHD(fb, infoX, cy + 12, rankBuf,
                               isSel ? C(56, 189, 248) : C(148, 163, 184), false, infoW);

                    // Title uses standard font height with 289px room
                    drawTextHD(fb, infoX, cy + 38, it.title.c_str(),
                               C(255, 255, 255), false, infoW);

                    // Resolution Pill Badge (128px wide)
                    drawLiquidGlassBox(fb, infoX, cy + 70, 128, 28, 6,
                                       C(20, 28, 54), C(168, 85, 247), 210, 1);
                    drawTextHDCentered(fb, infoX + 64, cy + 72,
                                       "1080P60", C(233, 213, 255), false, 118);

                    // Real File Size Pill Badge (148px wide)
                    const char* cardSize = it.sizeLabel.empty() ? "1080p MP4" : it.sizeLabel.c_str();
                    drawLiquidGlassBox(fb, infoX + 136, cy + 70, 148, 28, 6,
                                       C(14, 28, 48), C(56, 189, 248), 210, 1);
                    drawTextHDCentered(fb, infoX + 136 + 74, cy + 72, cardSize,
                                       C(224, 242, 254), false, 138);

                    // Stream Quality Subtitle
                    drawTextHD(fb, infoX, cy + 106,
                               it.downloaded ? "Installed • Ready" : "Direct H.264 MP4",
                               it.downloaded ? C(52, 211, 153) : C(148, 163, 184), false, infoW);

                    // Bottom Separator Divider
                    hline(fb, cx + 12, cx + cardW - 12, cy + 154, 1,
                          isSel ? C(88, 110, 165) : C(36, 46, 72));

                    // Card Footer: Concise Status Text on Left (Zero truncation!)
                    drawTextHD(fb, cx + 16, cy + 176,
                               it.downloaded ? "INSTALLED IN BG" : "READY TO GET",
                               it.downloaded ? C(52, 211, 153) : C(148, 163, 184), false, 320);

                    // Card Footer: Button on Right (148px wide, regular HD font so label fits cleanly!)
                    int btnW = 148, btnH = 42;
                    int btnX = cx + cardW - btnW - 14, btnY = cy + 166;
                    if (isThisDownloading) {
                        char dlPct[32];
                        snprintf(dlPct, sizeof(dlPct), "DL %d%%", g_mlwDownloadProgressPct.load());
                        drawLiquidGlassBox(fb, btnX, btnY, btnW, btnH, 10,
                                           C(120, 53, 15), C(251, 191, 36), 230, 2);
                        drawTextHDCentered(fb, btnX + btnW / 2, btnY + 9, dlPct, C(254, 240, 138), false, btnW - 14);
                    } else if (it.downloaded) {
                        bool isActiveBg = (g_selectedBgUserPath == it.localFilePath);
                        drawLiquidGlassBox(fb, btnX, btnY, btnW, btnH, 10,
                                           isActiveBg ? C(6, 95, 70) : C(14, 68, 92),
                                           isActiveBg ? C(52, 211, 153) : C(56, 189, 248), 230, 2);
                        drawTextHDCentered(fb, btnX + btnW / 2, btnY + 9,
                                           isActiveBg ? "ACTIVE" : "[X] APPLY",
                                           C(255, 255, 255), false, btnW - 14);
                    } else {
                        drawLiquidGlassBox(fb, btnX, btnY, btnW, btnH, 10,
                                           isSel ? C(76, 29, 149) : C(22, 30, 58),
                                           isSel ? C(192, 132, 252) : C(96, 165, 250), 225, isSel ? 2 : 1);
                        drawTextHDCentered(fb, btnX + btnW / 2, btnY + 9,
                                           isSel ? "[X] GET" : "GET",
                                           C(255, 255, 255), false, btnW - 14);
                    }
                }
            }

            // =========================================================================
            // BOTTOM NAVIGATION DOCK (Clean Song Browser Pill Footer - Avoids GoldHEN FPS)
            // =========================================================================
            drawLiquidGlassBox(fb, 18, H - 56, W - 36, 46, 14,
                               lerpCol(g_themeBgSecondary, C(8, 16, 28), 130), C(168, 85, 247), 185, 2);

            int footY = H - 33;
            // Shifted start to x=160 to prevent any collision with GoldHEN FPS display (x=20..140)
            drawPSButtonIcon(fb, 160.0f, (float)footY, 13.0f, 'X');
            drawTextHD(fb, 182, footY - 12, "CONFIRM / GET BG", C(255, 255, 255), false);

            drawPSButtonIcon(fb, 435.0f, (float)footY, 13.0f, 'S');
            drawTextHD(fb, 457, footY - 12, "SEARCH STORE", g_themeTrimPrimary, false);

            drawTextHD(fb, 695, footY - 12, "[STICK/DPAD] SIDEBAR & GRID", C(167, 243, 208), false);
            drawTextHD(fb, 1085, footY - 12, "[L1/R1] PAGE", C(250, 204, 21), false);

            drawPSButtonIcon(fb, 1330.0f, (float)footY, 13.0f, 'T');
            drawTextHD(fb, 1352, footY - 12, "SURPRISE ME", C(233, 213, 255), false);

            drawPSButtonIcon(fb, 1620.0f, (float)footY, 13.0f, 'O');
            bool isSearching = !g_mlwSearchQuery.empty();
            drawTextHD(fb, 1642, footY - 12, isSearching ? "CLEAR SEARCH" : "MAIN MENU", C(248, 113, 113), false);

            // Sleek macOS 26/27 Liquid Glass On-Screen Virtual Keyboard Modal
            if (g_mlwVkOpen) {
                rectAlpha(fb, 0, 0, W, H, C(4, 9, 20), 215);

                const int kbModalX = 210, kbModalY = 360, kbModalW = 1500, kbModalH = 590;
                drawLiquidGlassModal(fb, kbModalX, kbModalY, kbModalW, kbModalH, C(168, 85, 247), g_themeTrimPrimary, g_themeBgSecondary);

                drawLiquidGlassBox(fb, kbModalX + 36, kbModalY + 26, kbModalW - 72, 68, 14,
                                   C(6, 12, 24), C(168, 85, 247), 225, 2);
                static int s_mlwBlink = 0;
                s_mlwBlink++;
                std::string dispInput = (strlen(g_mlwVkBuffer) == 0)
                    ? std::string("Search wallpapers (Anime, Nature, Cyberpunk, 1080p, etc.)...")
                    : (std::string(g_mlwVkBuffer) + ((s_mlwBlink % 40 < 20) ? "|" : ""));
                uint32_t inputTxtCol = (strlen(g_mlwVkBuffer) == 0) ? C(100, 116, 139) : C(255, 255, 255);
                drawTextHD(fb, kbModalX + 58, kbModalY + 44, dispInput.c_str(), inputTxtCol, false, kbModalW - 340);

                drawTextHDRight(fb, kbModalX + kbModalW - 56, kbModalY + 46, "[R2] SEARCH", C(52, 211, 153), false);

                const int kbStartX = kbModalX + 36, kbStartY = kbModalY + 114;
                const int keyW = 132, keyH = 72, gapX = 12, gapY = 12;

                for (int r = 0; r < 4; r++) {
                    for (int c = 0; c < 10; c++) {
                        int kx = kbStartX + c * (keyW + gapX);
                        int ky = kbStartY + r * (keyH + gapY);
                        bool isSel = (g_mlwVkRow == r && g_mlwVkCol == c);

                        if (isSel) {
                            borderRect(fb, kx, ky, keyW, keyH, 3, C(250, 250, 252), C(168, 85, 247));
                            rect(fb, kx + 4, ky + keyH - 8, keyW - 8, 4, C(168, 85, 247));
                        } else {
                            borderRect(fb, kx, ky, keyW, keyH, 2, C(15, 25, 44), C(45, 68, 102));
                        }

                        uint32_t txtCol = isSel ? C(14, 18, 28) : C(236, 242, 250);
                        drawTextHDCentered(fb, kx + keyW / 2, ky + 21, g_vkKeyGrid[r][c], txtCol, isSel);
                    }
                }

                int actY = kbStartY + 4 * (keyH + gapY) + 4;
                int actWidths[4] = { 330, 330, 280, 452 };
                int curX = kbStartX;
                for (int i = 0; i < 4; i++) {
                    int bw = actWidths[i];
                    bool isSel = (g_mlwVkRow == 4 && g_mlwVkCol == i);
                    uint32_t fillCol = isSel ? C(250, 250, 252)
                                             : (i == 3 ? C(48, 16, 78) : C(15, 25, 44));
                    uint32_t brdCol  = isSel ? C(168, 85, 247)
                                             : (i == 3 ? C(192, 132, 252) : C(56, 82, 122));
                    borderRect(fb, curX, actY, bw, keyH, isSel ? 3 : 2, fillCol, brdCol);

                    uint32_t txtCol = isSel ? C(14, 18, 28)
                                            : (i == 3 ? C(233, 213, 255) : C(226, 232, 240));
                    drawTextHDCentered(fb, curX + bw / 2, actY + 21, g_mlwVkBottomLabels[i], txtCol, false, bw - 20);
                    curX += bw + gapX;
                }

                int legY = kbModalY + kbModalH - 42;
                drawPSButtonIcon(fb, (float)(kbModalX + 48), (float)(legY + 13), 12.0f, 'X');
                drawTextHD(fb, kbModalX + 68, legY, "SELECT", C(255, 255, 255), false);

                drawPSButtonIcon(fb, (float)(kbModalX + 240), (float)(legY + 13), 12.0f, 'S');
                drawTextHD(fb, kbModalX + 260, legY, "DELETE", g_themeTrimPrimary, false);

                drawPSButtonIcon(fb, (float)(kbModalX + 440), (float)(legY + 13), 12.0f, 'T');
                drawTextHD(fb, kbModalX + 460, legY, "SPACE", C(168, 85, 247), false);

                drawPSButtonIcon(fb, (float)(kbModalX + 630), (float)(legY + 13), 12.0f, 'O');
                drawTextHD(fb, kbModalX + 650, legY, "CLEAR / CLOSE", C(248, 113, 113), false);

                drawTextHDRight(fb, kbModalX + kbModalW - 44, legY, "[R2 / OPTIONS] SEARCH", C(52, 211, 153), false);
            }


            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 1: CLONE HERO TRACKLIST + SONG OPTIONS / DELETE MENU (v1.36)
        // ====================================================================
        if (state == STATE_TRACKLIST) {
            ensureMenuBackdropVideoOpen(false);
            static bool g_alphaSidebarFocused   = false;
            static int  g_alphaSidebarCursor    = 0;
            static bool showSongOptionsModal    = false;
            static int  songOptionsCursor       = 0;
            static bool confirmDeleteSongPrompt = false;
            static bool confirmDeleteBulkPrompt = false;
            static std::set<int> g_checkedSongIndices;
            static int  s_lastTracklistState    = -1;

            if (s_lastTracklistState != state) {
                showDiffModal = false;
                showSongOptionsModal = false;
                confirmDeleteSongPrompt = false;
                confirmDeleteBulkPrompt = false;
                g_alphaSidebarFocused = false;
                s_lastTracklistState = state;
            }

            // Compute bucket counts & first song index for each of the 28 buckets (#, A..Z, ?)
            int bucketCounts[NUM_ALPHA_BUCKETS] = {0};
            int bucketFirstSong[NUM_ALPHA_BUCKETS];
            for (int b = 0; b < NUM_ALPHA_BUCKETS; b++) bucketFirstSong[b] = -1;
            for (size_t i = 0; i < catalog.size(); i++) {
                int b = getSongAlphaBucket(catalog[i]);
                if (b >= 0 && b < NUM_ALPHA_BUCKETS) {
                    bucketCounts[b]++;
                    if (bucketFirstSong[b] < 0) bucketFirstSong[b] = (int)i;
                }
            }

            auto jumpToAlphaBucket = [&](int targetBucket) {
                targetBucket = ((targetBucket % NUM_ALPHA_BUCKETS) + NUM_ALPHA_BUCKETS) % NUM_ALPHA_BUCKETS;
                g_alphaSidebarCursor = targetBucket;
                if (catalog.empty()) return;
                if (bucketFirstSong[targetBucket] >= 0) {
                    selectedSong = bucketFirstSong[targetBucket];
                    selectedChapterIdx = 0;
                } else {
                    for (int step = 1; step < NUM_ALPHA_BUCKETS; step++) {
                        int cand = (targetBucket + step) % NUM_ALPHA_BUCKETS;
                        if (bucketFirstSong[cand] >= 0) {
                            selectedSong = bucketFirstSong[cand];
                            selectedChapterIdx = 0;
                            break;
                        }
                    }
                }
            };

            int stickY = g_stickYDelta.exchange(0);
            int stickX = g_stickXDelta.exchange(0);

            // ----------------------------------------------------------------
            // MODAL A: SONG OPTIONS SUB-MENU (OPENED VIA [OPTIONS] ON SONG)
            // Allows actually deleting single songs or bulk checked songs from /data/GH!
            // ----------------------------------------------------------------
            if (showSongOptionsModal && !catalog.empty()) {
                if (confirmDeleteBulkPrompt) {
                    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                        confirmDeleteBulkPrompt = false;
                    } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        int delCount = 0;
                        std::vector<SongEntry> toDel;
                        for (int idx : g_checkedSongIndices) {
                            if (idx >= 0 && idx < (int)catalog.size()) toDel.push_back(catalog[idx]);
                        }
                        for (const auto& se : toDel) {
                            if (deleteSongFolderFromDisk(se)) delCount++;
                        }
                        g_checkedSongIndices.clear();
                        confirmDeleteBulkPrompt = false;
                        showSongOptionsModal = false;
                        catalog = discoverSongs();
                        refreshBridgeInstalledFlags();
                        selectedSong = 0;
                        scanBannerTimer = 220;
                        snprintf(scanBannerText, sizeof(scanBannerText),
                                 "BULK DELETED %d SONGS FROM /DATA/GH! (%d SONGS REMAINING)",
                                 delCount, (int)catalog.size());
                    }
                } else if (confirmDeleteSongPrompt) {
                    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                        confirmDeleteSongPrompt = false;
                    } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        SongEntry toDelete = catalog[selectedSong];
                        std::string deletedTitle = toDelete.artist + " - " + toDelete.title;
                        bool ok = deleteSongFolderFromDisk(toDelete);
                        g_checkedSongIndices.erase(selectedSong);
                        confirmDeleteSongPrompt = false;
                        showSongOptionsModal = false;
                        catalog = discoverSongs();
                        refreshBridgeInstalledFlags();
                        if (selectedSong >= (int)catalog.size()) {
                            selectedSong = std::max(0, (int)catalog.size() - 1);
                        }
                        scanBannerTimer = 210;
                        if (ok) {
                            snprintf(scanBannerText, sizeof(scanBannerText),
                                     "DELETED SONG FILES FROM STORAGE: %s", deletedTitle.c_str());
                        } else {
                            snprintf(scanBannerText, sizeof(scanBannerText),
                                     "CANNOT DELETE BUILT-IN / READ-ONLY TRACK: %s", deletedTitle.c_str());
                        }
                    }
                } else {
                    int numOpts = 5;
                    if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                        songOptionsCursor = (songOptionsCursor - 1 + numOpts) % numOpts;
                    }
                    if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                        songOptionsCursor = (songOptionsCursor + 1) % numOpts;
                    }
                    // Allow Left/Right D-Pad or Thumbstick to toggle Song Browser Style in-place and immediately update the label!
                    if (g_checkedSongIndices.empty() && songOptionsCursor == 1 &&
                        ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0)) {
                        g_songBrowserStyle = (g_songBrowserStyle == 0) ? 1 : 0;
                        saveUserSettings();
                        scanBannerTimer = 150;
                        snprintf(scanBannerText, sizeof(scanBannerText), "BROWSER STYLE: %s",
                                 (g_songBrowserStyle == 1) ? "APP-TILE GRID (NETFLIX / STREMIO)" : "CLASSIC WHEEL LIST");
                    }
                    if (pressed & (ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_OPTIONS)) {
                        showSongOptionsModal = false;
                    } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        if (g_checkedSongIndices.empty()) {
                            if (songOptionsCursor == 0) {
                                // Play Song (Open Difficulty Selector)
                                showSongOptionsModal = false;
                                showDiffModal = true;
                            } else if (songOptionsCursor == 1) {
                                // Switch Song Browser Style (App Icon Tiles vs Classic Wheel)
                                g_songBrowserStyle = (g_songBrowserStyle == 0) ? 1 : 0;
                                saveUserSettings();
                                scanBannerTimer = 150;
                                snprintf(scanBannerText, sizeof(scanBannerText), "BROWSER STYLE: %s",
                                         (g_songBrowserStyle == 1) ? "APP-TILE GRID (NETFLIX / STREMIO)" : "CLASSIC WHEEL LIST");
                            } else if (songOptionsCursor == 2) {
                                // Randomize Highway Theme
                                fretboardTheme = pickRandomHighwayIndex(fretboardTheme);
                                saveUserSettings();
                                showSongOptionsModal = false;
                                scanBannerTimer = 150;
                                snprintf(scanBannerText, sizeof(scanBannerText), "HIGHWAY: [%d/%d] %s",
                                         fretboardTheme + 1, numHighways(), highwayName(fretboardTheme));
                            } else if (songOptionsCursor == 3) {
                                // Delete Song Folder & Files from PS4 Storage
                                confirmDeleteSongPrompt = true;
                            } else if (songOptionsCursor == 4) {
                                showSongOptionsModal = false;
                            }
                        } else {
                            if (songOptionsCursor == 0) {
                                showSongOptionsModal = false;
                                showDiffModal = true;
                            } else if (songOptionsCursor == 1) {
                                confirmDeleteBulkPrompt = true;
                            } else if (songOptionsCursor == 2) {
                                g_checkedSongIndices.clear();
                                showSongOptionsModal = false;
                            } else if (songOptionsCursor == 3) {
                                confirmDeleteSongPrompt = true;
                            } else if (songOptionsCursor == 4) {
                                showSongOptionsModal = false;
                            }
                        }
                    }
                }
            }
            // ----------------------------------------------------------------
            // MODAL B: DIFFICULTY SELECTOR POP-UP
            // ----------------------------------------------------------------
            else if (showDiffModal && !catalog.empty()) {
                if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                    selectedDiff = (selectedDiff + 3) % 4;
                }
                if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                    selectedDiff = (selectedDiff + 1) % 4;
                }
                if (pressed & (ORBIS_PAD_BUTTON_L2 | ORBIS_PAD_BUTTON_TRIANGLE)) { // L2 ou jaune (guitare)
                    g_tapMode.store(!g_tapMode.load());
                }
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    showDiffModal = false;
                } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    recordSongPlayed(catalog[selectedSong]);
                    SongEntry launchedSong = catalog[selectedSong];
                    std::string launchedKey = launchedSong.statKey();
                    double customStart = 0.0;
                    if (selectedChapterIdx > 0 && selectedChapterIdx <= (int)launchedSong.chapters.size()) {
                        customStart = launchedSong.chapters[selectedChapterIdx - 1].time;
                    }
                    if (g_songSortMode != SORT_AZ) {
                        sortSongCatalog(catalog, g_songSortMode);
                        for (size_t k = 0; k < catalog.size(); k++) {
                            if (catalog[k].statKey() == launchedKey) {
                                selectedSong = (int)k;
                                break;
                            }
                        }
                    }
                    showDiffModal = false;
                    startSongSession(launchedSong, selectedDiff, customStart, chart, g);
                    prevGameFlubEvents = 0;
                    pauseSectionCursor = 0;
                    cachedSectionIdx = 0;
                    flip();
                    continue;
                }
            } else {
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                    if (g_alphaSidebarFocused) {
                        g_alphaSidebarFocused = false;
                    } else {
                        showDiffModal = false;
                        showSongOptionsModal = false;
                        g_appState.store(STATE_MAIN_MENU);
                        flip();
                        continue;
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    catalog = discoverSongs();
                    refreshBridgeInstalledFlags();
                    ensureMenuBackdropVideoOpen(true);
                    selectedSong = 0;
                    scanBannerTimer = 180;
                    snprintf(scanBannerText, sizeof(scanBannerText), "RE-SCANNED /DATA/GH: %d SONGS READY!", (int)catalog.size());
                }
                // SQUARE Button: Toggle Selection Checkbox for Multi-Delete
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    if (g_checkedSongIndices.count(selectedSong)) {
                        g_checkedSongIndices.erase(selectedSong);
                    } else {
                        g_checkedSongIndices.insert(selectedSong);
                    }
                }

                if (pressed & (ORBIS_PAD_BUTTON_R2 | ORBIS_PAD_BUTTON_TOUCH_PAD)) {
                    g_songSortMode = (g_songSortMode + 1) % 4;
                    sortSongCatalog(catalog, g_songSortMode);
                    selectedSong = 0;
                    selectedChapterIdx = 0;
                    saveUserSettings();
                    scanBannerTimer = 150;
                    snprintf(scanBannerText, sizeof(scanBannerText), "SORTED SONGS BY: %s",
                             g_songSortNames[g_songSortMode]);
                }

                // OPTIONS Key on Song Title: Open Song Options / Delete Song Sub-Menu
                if ((pressed & ORBIS_PAD_BUTTON_OPTIONS) && !catalog.empty()) {
                    showSongOptionsModal = true;
                    confirmDeleteSongPrompt = false;
                    songOptionsCursor = 0;
                }

                if (!catalog.empty()) {
                    if (g_alphaSidebarFocused) {
                        if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0)   jumpToAlphaBucket(g_alphaSidebarCursor - 1);
                        if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) jumpToAlphaBucket(g_alphaSidebarCursor + 1);
                        if (pressed & ORBIS_PAD_BUTTON_L1)   jumpToAlphaBucket(g_alphaSidebarCursor - 5);
                        if (pressed & ORBIS_PAD_BUTTON_R1)   jumpToAlphaBucket(g_alphaSidebarCursor + 5);
                        if ((pressed & (ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX > 0) {
                            g_alphaSidebarFocused = false;
                            scanBannerTimer = 110;
                            snprintf(scanBannerText, sizeof(scanBannerText), "JUMPED TO: %s (%d SONGS)",
                                     g_alphaBucketFullNames[g_alphaSidebarCursor], bucketCounts[g_alphaSidebarCursor]);
                        }
                    } else if (effectiveSongBrowserStyle() == 1) {
                        // 2D Grid Navigation for Netflix / Stremio / Hulu 4x3 App-Tile Browser
                        const int GRID_COLS = 4;
                        int totalSongs = (int)catalog.size();
                        // Guitare USB : le strum avance / recule d'une case (pas besoin de gauche / droite)
                        if (g_ghConnected.load() && (pressed & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN))) {
                            int step = (pressed & ORBIS_PAD_BUTTON_UP) ? -1 : 1;
                            selectedSong = (selectedSong + step + totalSongs) % totalSongs;
                            selectedChapterIdx = 0;
                            g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                            pressed &= ~(ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN);
                        }
                        if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                            if (selectedSong >= GRID_COLS) {
                                selectedSong -= GRID_COLS;
                            } else {
                                // Wrap to bottom row in same column
                                int colIdx = selectedSong % GRID_COLS;
                                int lastRowStart = ((totalSongs - 1) / GRID_COLS) * GRID_COLS;
                                selectedSong = std::min(totalSongs - 1, lastRowStart + colIdx);
                            }
                            selectedChapterIdx = 0;
                            g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                        }
                        if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                            if (selectedSong + GRID_COLS < totalSongs) {
                                selectedSong += GRID_COLS;
                            } else {
                                int colIdx = selectedSong % GRID_COLS;
                                selectedSong = std::min(totalSongs - 1, colIdx);
                            }
                            selectedChapterIdx = 0;
                            g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                        }
                        if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) {
                            if ((selectedSong % GRID_COLS) > 0 && selectedSong > 0) {
                                selectedSong--;
                                selectedChapterIdx = 0;
                                g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                            } else {
                                g_alphaSidebarFocused = true;
                                g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                            }
                        }
                        if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) {
                            if (selectedSong + 1 < totalSongs) {
                                selectedSong++;
                                selectedChapterIdx = 0;
                                g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                            }
                        }
                        if (pressed & ORBIS_PAD_BUTTON_L2) {
                            g_tapMode.store(!g_tapMode.load());
                        }
                        if (pressed & ORBIS_PAD_BUTTON_L1) {
                            int curB = getSongAlphaBucket(catalog[selectedSong]);
                            for (int step = 1; step <= NUM_ALPHA_BUCKETS; step++) {
                                int prevB = (curB - step + NUM_ALPHA_BUCKETS) % NUM_ALPHA_BUCKETS;
                                if (bucketFirstSong[prevB] >= 0) {
                                    selectedSong = bucketFirstSong[prevB];
                                    selectedChapterIdx = 0;
                                    g_alphaSidebarCursor = prevB;
                                    scanBannerTimer = 100;
                                    snprintf(scanBannerText, sizeof(scanBannerText), "INDEX JUMP: [%s] %s",
                                             g_alphaBucketShortLabels[prevB], g_alphaBucketFullNames[prevB]);
                                    break;
                                }
                            }
                        }
                        if (pressed & ORBIS_PAD_BUTTON_R1) {
                            int curB = getSongAlphaBucket(catalog[selectedSong]);
                            for (int step = 1; step <= NUM_ALPHA_BUCKETS; step++) {
                                int nextB = (curB + step) % NUM_ALPHA_BUCKETS;
                                if (bucketFirstSong[nextB] >= 0) {
                                    selectedSong = bucketFirstSong[nextB];
                                    selectedChapterIdx = 0;
                                    g_alphaSidebarCursor = nextB;
                                    scanBannerTimer = 100;
                                    snprintf(scanBannerText, sizeof(scanBannerText), "INDEX JUMP: [%s] %s",
                                             g_alphaBucketShortLabels[nextB], g_alphaBucketFullNames[nextB]);
                                    break;
                                }
                            }
                        }
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            showDiffModal = true;
                        }
                    } else {
                        if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0) {
                            selectedSong = (selectedSong - 1 + (int)catalog.size()) % (int)catalog.size();
                            selectedChapterIdx = 0;
                            g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                        }
                        if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) {
                            selectedSong = (selectedSong + 1) % (int)catalog.size();
                            selectedChapterIdx = 0;
                            g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                        }
                        if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) {
                            g_alphaSidebarFocused = true;
                            g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                        }
                        if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) {
                            selectedSong = std::min((int)catalog.size() - 1, selectedSong + 8);
                            selectedChapterIdx = 0;
                            g_alphaSidebarCursor = getSongAlphaBucket(catalog[selectedSong]);
                        }
                        if (pressed & ORBIS_PAD_BUTTON_L2) {
                            g_tapMode.store(!g_tapMode.load());
                        }
                        if (pressed & ORBIS_PAD_BUTTON_L1) {
                            int curB = getSongAlphaBucket(catalog[selectedSong]);
                            for (int step = 1; step <= NUM_ALPHA_BUCKETS; step++) {
                                int prevB = (curB - step + NUM_ALPHA_BUCKETS) % NUM_ALPHA_BUCKETS;
                                if (bucketFirstSong[prevB] >= 0) {
                                    selectedSong = bucketFirstSong[prevB];
                                    selectedChapterIdx = 0;
                                    g_alphaSidebarCursor = prevB;
                                    scanBannerTimer = 100;
                                    snprintf(scanBannerText, sizeof(scanBannerText), "INDEX JUMP: [%s] %s",
                                             g_alphaBucketShortLabels[prevB], g_alphaBucketFullNames[prevB]);
                                    break;
                                }
                            }
                        }
                        if (pressed & ORBIS_PAD_BUTTON_R1) {
                            int curB = getSongAlphaBucket(catalog[selectedSong]);
                            for (int step = 1; step <= NUM_ALPHA_BUCKETS; step++) {
                                int nextB = (curB + step) % NUM_ALPHA_BUCKETS;
                                if (bucketFirstSong[nextB] >= 0) {
                                    selectedSong = bucketFirstSong[nextB];
                                    selectedChapterIdx = 0;
                                    g_alphaSidebarCursor = nextB;
                                    scanBannerTimer = 100;
                                    snprintf(scanBannerText, sizeof(scanBannerText), "INDEX JUMP: [%s] %s",
                                             g_alphaBucketShortLabels[nextB], g_alphaBucketFullNames[nextB]);
                                    break;
                                }
                            }
                        }
                        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                            showDiffModal = true;
                        }
                    }
                }
            }

            // Live 1080p MP4 Background Video or Custom Theme Gradient Backdrop
            renderMenuBackdrop(fb);

            // ================================================================
            // 3-CARD FLOATING LIQUID GLASS HEADER CAPSULES (y = 12..64)
            // ================================================================

            // Card 1: Slanted Parallelogram Song Library Counter & Sort Order (x = 45..625)
            drawSlantedButton(fb, 45, 13, 580, 50, 0.14f,
                              lerpCol(g_themeBgSecondary, C(12, 24, 42), 130), g_themeTrimPrimary, 2);
            char countStr[96];
            snprintf(countStr, sizeof(countStr), "SONG %d / %d   •   SORT: %s",
                     catalog.empty() ? 0 : (selectedSong + 1), (int)catalog.size(),
                     g_songSortNames[g_songSortMode]);
            drawTextHDCentered(fb, 335, 25, countStr, C(255, 255, 255), false, 540);

            // Card 2: Slanted Parallelogram Active Highway Theme Readout (x = 645..1345)
            drawSlantedButton(fb, 645, 13, 700, 50, 0.14f,
                              lerpCol(g_themeBgSecondary, C(12, 24, 42), 130), g_themeTrimSecondary, 2);
            char hwyHeader[96];
            snprintf(hwyHeader, sizeof(hwyHeader), "HIGHWAY [%d/%d]: %s   •   %s",
                     fretboardTheme + 1, numHighways(), highwayName(fretboardTheme),
                     g_tapMode.load() ? "ALL-TAPS" : "STRUM MODE");
            drawTextHDCentered(fb, 995, 25, hwyHeader, g_themeTrimSecondary, false, 660);

            // Card 3: Slanted Parallelogram Setlist Library & View Badge (x = 1365..1875)
            drawSlantedButton(fb, 1365, 13, 510, 50, 0.14f,
                              lerpCol(g_themeBgPrimary, C(14, 28, 52), 130), g_themeTrimPrimary, 2);
            char rightHeader[96];
            snprintf(rightHeader, sizeof(rightHeader), "%s   •   %s",
                     (effectiveSongBrowserStyle() == 1) ? "APP TILE GRID" : "CLASSIC WHEEL", BUILD_FULL_STR);
            drawTextHDCentered(fb, 1620, 25, rightHeader, g_themeTrimPrimary, false, 470);

            // ================================================================
            // INTERACTIVE A-Z + # (0-9) + @ (SYM) + ? (UNK) QUICK-JUMP SIDEBAR
            // ================================================================
            const int sbX = 14, sbY = 86, sbW = 46, sbH = 834;
            borderRect(fb, sbX, sbY, sbW, sbH, g_alphaSidebarFocused ? 3 : 2,
                       lerpCol(g_themeBgSecondary, C(8, 14, 26), 130),
                       g_alphaSidebarFocused ? C(253, 224, 71) : g_themeTrimPrimary);

            int curSongBucket = catalog.empty() ? 0 : getSongAlphaBucket(catalog[selectedSong]);
            int activeBucket = g_alphaSidebarFocused ? g_alphaSidebarCursor : curSongBucket;

            for (int b = 0; b < NUM_ALPHA_BUCKETS; b++) {
                int extraGap = (b >= 1 ? 6 : 0) + (b >= 27 ? 6 : 0);
                int slotY = sbY + 6 + b * 28 + extraGap;
                bool isSelBucket = (b == activeBucket);
                bool hasSongs = (bucketCounts[b] > 0);

                if (b == 1 || b == 27) {
                    hline(fb, sbX + 5, sbX + sbW - 5, slotY - 4, 1, g_themeTrimSecondary);
                }

                if (isSelBucket) {
                    uint32_t pillFill = g_alphaSidebarFocused ? C(253, 224, 71) : C(250, 250, 252);
                    rect(fb, sbX + 4, slotY, sbW - 8, 24, pillFill);
                    rect(fb, sbX + 4, slotY, 4, 24, g_themeTrimPrimary);
                    drawTextCentered(fb, sbX + sbW / 2, slotY + 4, 1, g_alphaBucketShortLabels[b], C(14, 18, 28));
                } else {
                    uint32_t txtCol = hasSongs ? (b == 0 || b == 27 ? g_themeTrimSecondary : C(226, 232, 240)) : C(71, 85, 105);
                    drawTextCentered(fb, sbX + sbW / 2, slotY + 4, 1, g_alphaBucketShortLabels[b], txtCol);
                    if (hasSongs) {
                        rect(fb, sbX + sbW - 7, slotY + 10, 3, 4, g_themeTrimPrimary);
                    }
                }
            }

            if (effectiveSongBrowserStyle() == 1) {
                // ================================================================
                // MODE 1: NETFLIX / STREMIO / HULU APP-TILE GRID BROWSER (4x3 TILES)
                // Compact, high-contrast app tiles showing Album Cover, Artist,
                // Song Title, File Type, Song Length, 3D Gold Stars & Note Counts!
                // ================================================================
                const int gridStartX = 74;
                const int gridFullW  = 1812;
                if (catalog.empty()) {
                    drawSlantedButton(fb, gridStartX + 260, 440, gridFullW - 520, 140, 0.14f,
                                      lerpCol(g_themeBgSecondary, C(12, 24, 42), 135), g_themeTrimPrimary, 2);
                    drawTextHDCentered(fb, gridStartX + gridFullW / 2, 466, "NO SONGS FOUND IN /DATA/GH", C(248, 113, 113), true);
                    drawTextHDCentered(fb, gridStartX + gridFullW / 2, 518, "Download charts in Bridge Song Store or press [TRIANGLE] to rescan", C(203, 213, 225), false);
                } else {
                    const SongEntry& cur = catalog[selectedSong];
                    const char* curFmt = cur.audioFormatLabel.empty() ? "OGG" : cur.audioFormatLabel.c_str();

                    // 1. Top Stremio / Netflix Spotlight Hero Banner (x = 74..1886, y = 72..172)
                    borderRect(fb, gridStartX, 72, gridFullW, 100, 2,
                               lerpCol(g_themeBgSecondary, C(10, 18, 34), 145), g_themeTrimPrimary);
                    rect(fb, gridStartX + 2, 74, 6, 96, diffCols[selectedDiff]);

                    // Spotlight Left: Focused Song Title, Artist, Album/Year/Charter
                    drawTextHD(fb, gridStartX + 20, 79, cur.title.c_str(), C(255, 255, 255), true, 880);
                    char spotSub[256];
                    snprintf(spotSub, sizeof(spotSub), "%s   •   %s (%s)   •   Charter: %s",
                             cur.artist.c_str(), cur.album.c_str(), cur.year.c_str(), cur.charter.c_str());
                    drawTextHD(fb, gridStartX + 20, 112, spotSub, g_themeTrimPrimary, false, 880);

                    char spotStats[160];
                    if (cur.bestScore > 0) {
                        char scComma[32];
                        formatCommaScoreBuf(cur.bestScore, scComma, sizeof(scComma));
                        snprintf(spotStats, sizeof(spotStats), "HIGH SCORE: %s   •   STREAK: %d   •   ACC: %d%%   •   GENRE: %s",
                                 scComma, cur.bestStreak, cur.bestAccuracy, cur.genre.c_str());
                        drawTextHD(fb, gridStartX + 20, 141, spotStats, C(253, 224, 71), false, 880);
                    } else {
                        snprintf(spotStats, sizeof(spotStats), "UNPLAYED TRACK   •   GENRE: %s   •   PRESS [X] TO SELECT DIFFICULTY & PLAY",
                                 cur.genre.c_str());
                        drawTextHD(fb, gridStartX + 20, 141, spotStats, C(186, 200, 218), false, 880);
                    }

                    // Spotlight Center: Audio Format Badge, Length Badge & 5x 3D Gold Stars
                    vline(fb, 976, 80, 164, 1, C(36, 54, 82));
                    borderRect(fb, 992, 82, 164, 34, 2, C(8, 38, 32), C(52, 211, 153));
                    char fmtHero[48];
                    snprintf(fmtHero, sizeof(fmtHero), "TYPE: %s", curFmt);
                    drawTextHDCentered(fb, 1074, 87, fmtHero, C(110, 231, 183), false, 152);

                    borderRect(fb, 1166, 82, 164, 34, 2, C(14, 26, 48), g_themeTrimSecondary);
                    char lenHero[48];
                    snprintf(lenHero, sizeof(lenHero), "TIME: %s", cur.lengthStr.c_str());
                    drawTextHDCentered(fb, 1248, 87, lenHero, C(255, 255, 255), false, 152);

                    int earnedHeroStars = std::clamp(cur.bestStars, 0, 5);
                    for (int s = 0; s < 5; s++) {
                        drawSmallStarAA(fb, 1018.0f + s * 36.0f, 142.0f, 13.0f, C(202, 138, 4), g_themeTrimSecondary, (s < earnedHeroStars));
                    }
                    char starHeroTxt[32];
                    snprintf(starHeroTxt, sizeof(starHeroTxt), "%d/5*%s", earnedHeroStars, cur.isFullCombo ? " FC" : "");
                    drawTextHD(fb, 1204, 130, starHeroTxt, g_themeTrimSecondary, false, 125);

                    // Spotlight Right: 4 Compact Difficulty Note Count Pills (x = 1346..1874)
                    vline(fb, 1342, 80, 164, 1, C(36, 54, 82));
                    const char* shortDiffNames[4] = { "EASY", "MED", "HARD", "EXPERT" };
                    for (int d = 0; d < 4; d++) {
                        int dx = 1356 + d * 130;
                        bool isCurDiff = (d == selectedDiff);
                        borderRect(fb, dx, 82, 122, 80, isCurDiff ? 3 : 1,
                                   isCurDiff ? C(250, 250, 252) : C(12, 22, 38),
                                   diffCols[d]);
                        drawTextHDCentered(fb, dx + 61, 90, shortDiffNames[d],
                                           isCurDiff ? C(14, 18, 28) : diffCols[d], false, 110);
                        char dnBuf[32];
                        snprintf(dnBuf, sizeof(dnBuf), "%d", cur.diffNoteCounts[d]);
                        drawTextHDCentered(fb, dx + 61, 124, dnBuf,
                                           isCurDiff ? C(30, 41, 59) : C(226, 232, 240), false, 110);
                    }

                    // 2. 4x3 Netflix / Stremio App-Tile Grid (12 Tiles Visible, y = 182..920)
                    const int GRID_COLS = 4;
                    const int GRID_ROWS = 3;
                    const int tileW = 441;
                    const int tileH = 238;
                    const int gapX  = 16;
                    const int gapY  = 12;

                    int totalRows = ((int)catalog.size() + GRID_COLS - 1) / GRID_COLS;
                    int curRow    = selectedSong / GRID_COLS;
                    int startRow  = curRow - 1;
                    if (startRow + GRID_ROWS > totalRows) startRow = totalRows - GRID_ROWS;
                    if (startRow < 0) startRow = 0;

                    for (int r = 0; r < GRID_ROWS; r++) {
                        int rowIdx = startRow + r;
                        if (rowIdx >= totalRows) break;
                        int ty = 182 + r * (tileH + gapY);

                        for (int c = 0; c < GRID_COLS; c++) {
                            int idx = rowIdx * GRID_COLS + c;
                            if (idx >= (int)catalog.size()) break;

                            int tx = gridStartX + c * (tileW + gapX);
                            const SongEntry& se = catalog[idx];
                            bool isSel = (idx == selectedSong);
                            bool isChecked = (g_checkedSongIndices.count(idx) > 0);

                            // App Tile Card Surface & Focus Frame
                            uint32_t cardBg = isSel
                                ? lerpCol(g_themeBgPrimary, C(24, 44, 78), 165)
                                : lerpCol(g_themeBgSecondary, C(10, 18, 32), 145);
                            uint32_t cardBrd = isSel
                                ? C(255, 255, 255)
                                : (isChecked ? C(52, 211, 153) : C(38, 56, 86));

                            if (isSel) {
                                // Outer focus glow frame
                                borderRect(fb, tx - 2, ty - 2, tileW + 4, tileH + 4, 2, C(12, 24, 44), g_themeTrimPrimary);
                            }
                            borderRect(fb, tx, ty, tileW, tileH, isSel ? 3 : 1, cardBg, cardBrd);

                            // Top accent strip on focused tile
                            if (isSel) {
                                rect(fb, tx + 3, ty + 3, tileW - 6, 4, diffCols[selectedDiff]);
                            }

                            // A. 136x136 Album Cover Art on Top-Left of Tile (tx + 10, ty + 10)
                            const int covX = tx + 10;
                            const int covY = ty + 10;
                            drawSongTileAlbumCover(fb, covX, covY, se, isSel);

                            // Multi-delete selection checkbox badge in top-left corner of cover
                            if (isChecked || isSel) {
                                borderRect(fb, covX + 4, covY + 4, 24, 24, 2,
                                           isChecked ? C(6, 78, 59) : C(10, 18, 32),
                                           isChecked ? C(52, 211, 153) : C(148, 163, 184));
                                if (isChecked) {
                                    drawTextHD(fb, covX + 9, covY + 3, "X", C(110, 231, 183), true);
                                }
                            }

                            // Track index pill at bottom-right of album cover
                            char idxPill[24];
                            snprintf(idxPill, sizeof(idxPill), "#%d", idx + 1);
                            rectAlpha(fb, covX + TILE_ART_SZ - 46, covY + TILE_ART_SZ - 22, 42, 18, C(6, 10, 20), 215);
                            drawTextCentered(fb, covX + TILE_ART_SZ - 25, covY + TILE_ART_SZ - 19, 1, idxPill, C(226, 232, 240));

                            // B. Right-Side Compact Metadata Stack (tx + 156 .. tx + 431, width = 275px)
                            const int metaX = tx + 156;
                            const int metaW = 275;
                            const char* fmtBadge = se.audioFormatLabel.empty() ? "OGG" : se.audioFormatLabel.c_str();
                            const char* shortFmt = fmtBadge;
                            if (strcmp(fmtBadge, "MULTI-OPUS") == 0) shortFmt = "M-OPUS";
                            else if (strcmp(fmtBadge, "MULTI-OGG") == 0) shortFmt = "M-OGG";
                            else if (strcmp(fmtBadge, "MULTI-MP3") == 0) shortFmt = "M-MP3";
                            else if (strcmp(fmtBadge, "MULTI-FLAC") == 0) shortFmt = "M-FLAC";
                            else if (strcmp(fmtBadge, "MULTI-WAV") == 0) shortFmt = "M-WAV";

                            // Row 1 (ty + 10): File Type Badge Pill + Song Length Badge Pill
                            borderRect(fb, metaX, ty + 10, 128, 30, 1, C(8, 38, 32), C(52, 211, 153));
                            drawTextHDCentered(fb, metaX + 64, ty + 13, shortFmt, C(110, 231, 183), false, 118);

                            borderRect(fb, metaX + 136, ty + 10, 137, 30, 1, C(14, 26, 48), g_themeTrimPrimary);
                            drawTextHDCentered(fb, metaX + 204, ty + 13, se.lengthStr.c_str(), C(255, 255, 255), false, 126);

                            // Row 2 (ty + 46): 5x 3D Gold Stars + Rating Tag
                            int earnedStars = std::clamp(se.bestStars, 0, 5);
                            for (int s = 0; s < 5; s++) {
                                drawSmallStarAA(fb, (float)(metaX + 14 + s * 28), (float)(ty + 60), 10.5f,
                                                C(202, 138, 4), g_themeTrimSecondary, (s < earnedStars));
                            }
                            if (se.isFullCombo) {
                                drawTextHDRight(fb, metaX + metaW - 4, ty + 47, "FC!", C(253, 224, 71), true, 110);
                            } else if (earnedStars > 0) {
                                char stTxt[24];
                                snprintf(stTxt, sizeof(stTxt), "%d/5*", earnedStars);
                                drawTextHDRight(fb, metaX + metaW - 4, ty + 47, stTxt, g_themeTrimSecondary, false, 110);
                            } else {
                                drawTextHDRight(fb, metaX + metaW - 4, ty + 47, "NEW", C(125, 211, 252), false, 110);
                            }

                            // Row 3 (ty + 80): Active Difficulty Note Count
                            char noteRowBuf[64];
                            snprintf(noteRowBuf, sizeof(noteRowBuf), "%s: %d NOTES",
                                     diffNames[selectedDiff], se.diffNoteCounts[selectedDiff]);
                            drawTextHD(fb, metaX, ty + 80, noteRowBuf, diffCols[selectedDiff], false, metaW);

                            // Row 4 (ty + 112): High Score or Genre + Year
                            if (se.bestScore > 0) {
                                char bestComma[32];
                                formatCommaScoreBuf(se.bestScore, bestComma, sizeof(bestComma));
                                char bestLine[64];
                                snprintf(bestLine, sizeof(bestLine), "BEST: %s (%d%%)", bestComma, se.bestAccuracy);
                                drawTextHD(fb, metaX, ty + 112, bestLine, C(253, 224, 71), false, metaW);
                            } else {
                                char genreLine[96];
                                snprintf(genreLine, sizeof(genreLine), "%s • %s",
                                         se.genre.empty() ? "Rock" : se.genre.c_str(),
                                         se.year.empty() ? "2024" : se.year.c_str());
                                drawTextHD(fb, metaX, ty + 112, genreLine, C(186, 200, 218), false, metaW);
                            }

                            // C. Full-Width Bottom Song Title & Artist Banner (ty + 152 .. ty + 234)
                            int botBannerY = ty + 152;
                            rect(fb, tx + 4, botBannerY, tileW - 8, tileH - 156,
                                 isSel ? C(245, 248, 255) : C(8, 14, 26));
                            hline(fb, tx + 4, tx + tileW - 5, botBannerY, 1,
                                  isSel ? g_themeTrimPrimary : C(34, 50, 76));

                            // Song Title (Full 418px width, crisp & bold)
                            drawTextHD(fb, tx + 12, botBannerY + 8, se.title.c_str(),
                                       isSel ? C(10, 14, 24) : C(255, 255, 255), isSel, tileW - 24);

                            // Artist Name (Full 418px width)
                            drawTextHD(fb, tx + 12, botBannerY + 42, se.artist.c_str(),
                                       isSel ? C(15, 118, 110) : g_themeTrimPrimary, false, tileW - 24);
                        }
                    }
                }
            } else {
                // ================================================================
                // MODE 0: ORIGINAL CLASSIC WHEEL LIST + RIGHT SHOWCASE CARD
                // ================================================================
                const int wheelX = 74;
                const int wheelW = 1120;
                if (catalog.empty()) {
                    drawSlantedButton(fb, wheelX + 60, 460, wheelW - 120, 130, 0.14f,
                                      lerpCol(g_themeBgSecondary, C(12, 24, 42), 135), g_themeTrimPrimary, 2);
                    drawTextHDCentered(fb, 634, 482, "NO SONGS FOUND IN /DATA/GH", C(248, 113, 113), true);
                    drawTextHDCentered(fb, 634, 534, "Download charts in Bridge Song Store or press [TRIANGLE] to rescan", C(203, 213, 225), false);
                } else {
                    const int visibleRows = 12;
                    int startIdx = selectedSong - 5;
                    if (startIdx + visibleRows > (int)catalog.size()) startIdx = (int)catalog.size() - visibleRows;
                    if (startIdx < 0) startIdx = 0;

                    int wheelY = 86;
                    int lastGroupBucket = -1;

                    for (int r = 0; r < visibleRows && (startIdx + r) < (int)catalog.size(); r++) {
                        int idx = startIdx + r;
                        const SongEntry& se = catalog[idx];
                        bool isSel = (idx == selectedSong);

                        if (g_songSortMode == SORT_AZ) {
                            int b = getSongAlphaBucket(se);
                            if (b != lastGroupBucket && r > 0 && wheelY < 900) {
                                lastGroupBucket = b;
                                char secBuf[128];
                                snprintf(secBuf, sizeof(secBuf), "[%s]   •   %s   ([OPTIONS] SONG MENU / DELETE)",
                                         g_alphaBucketShortLabels[b], g_alphaBucketFullNames[b]);
                                drawSlantedButton(fb, wheelX, wheelY, wheelW, 30, 0.14f,
                                                  lerpCol(g_themeBgSecondary, C(10, 18, 30), 130), g_themeTrimSecondary, 2);
                                drawTextHDCentered(fb, wheelX + wheelW / 2, wheelY + 4, secBuf, g_themeTrimSecondary, false, wheelW - 40);
                                wheelY += 34;
                            } else if (r == 0) {
                                lastGroupBucket = b;
                                char secBuf[128];
                                snprintf(secBuf, sizeof(secBuf), "[%s]   •   %s   ([OPTIONS] SONG MENU / DELETE)",
                                         g_alphaBucketShortLabels[b], g_alphaBucketFullNames[b]);
                                drawSlantedButton(fb, wheelX, wheelY, wheelW, 30, 0.14f,
                                                  lerpCol(g_themeBgSecondary, C(10, 18, 30), 130), g_themeTrimPrimary, 2);
                                drawTextHDCentered(fb, wheelX + wheelW / 2, wheelY + 4, secBuf, g_themeTrimPrimary, false, wheelW - 40);
                                wheelY += 34;
                            }
                        } else if (r == 0 && wheelY < 900) {
                            char secBuf[128];
                            snprintf(secBuf, sizeof(secBuf), "SORTED BY: %s   •   [R2] CHANGE SORT   •   [OPTIONS] SONG MENU",
                                     g_songSortNames[g_songSortMode]);
                            drawSlantedButton(fb, wheelX, wheelY, wheelW, 30, 0.14f,
                                              lerpCol(g_themeBgSecondary, C(10, 18, 30), 130), g_themeTrimPrimary, 2);
                            drawTextHDCentered(fb, wheelX + wheelW / 2, wheelY + 4, secBuf, g_themeTrimPrimary, false, wheelW - 40);
                            wheelY += 34;
                        }

                        int rowH = 52;
                        const char* fmtBadge = se.audioFormatLabel.empty() ? "OGG" : se.audioFormatLabel.c_str();
                        char rightMetaBuf[64];
                        if (se.bestStars > 0 || se.bestScore > 0) {
                            snprintf(rightMetaBuf, sizeof(rightMetaBuf), "[%s]  %d/5*", fmtBadge, se.bestStars);
                        } else {
                            snprintf(rightMetaBuf, sizeof(rightMetaBuf), "[%s]", fmtBadge);
                        }

                        bool isChecked = (g_checkedSongIndices.count(idx) > 0);

                        if (isSel) {
                            drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.14f,
                                              C(250, 250, 252), g_themeTrimPrimary, 3);
                            drawSlantedButton(fb, wheelX + 6, wheelY + 6, 12, rowH - 12, 0.14f,
                                              diffCols[selectedDiff], diffCols[selectedDiff], 1);
                            vline(fb, wheelX + 360, wheelY + 10, wheelY + rowH - 10, 2, C(148, 163, 184));
                            vline(fb, wheelX + wheelW - 255, wheelY + 10, wheelY + rowH - 10, 1, C(148, 163, 184));

                            borderRect(fb, wheelX + 24, wheelY + 15, 20, 20, 2,
                                       isChecked ? C(16, 185, 129) : C(220, 226, 235),
                                       isChecked ? C(52, 211, 153) : C(100, 116, 139));
                            if (isChecked) {
                                drawTextHD(fb, wheelX + 28, wheelY + 15, "X", C(16, 185, 129), true);
                            }

                            drawTextHD(fb, wheelX + 54, wheelY + 13, se.artist.c_str(), C(14, 18, 28), false, 296);
                            drawTextHD(fb, wheelX + 374, wheelY + 13, se.title.c_str(), C(14, 18, 28), false, 480);

                            drawTextHDRight(fb, wheelX + wheelW - 92, wheelY + 13, rightMetaBuf,
                                            (se.bestStars > 0) ? C(180, 83, 9) : C(15, 118, 110), false, 156);
                            drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 13, se.lengthStr.c_str(), C(30, 41, 59), false, 70);
                        } else {
                            uint32_t fmtBadgeCol = (se.bestStars > 0)
                                ? (se.isFullCombo ? C(253, 224, 71) : C(52, 211, 153))
                                : C(125, 211, 252);
                            drawSlantedButton(fb, wheelX, wheelY, wheelW, rowH, 0.14f,
                                              lerpCol(g_themeBgSecondary, C(12, 24, 42), 130),
                                              g_themeTrimSecondary, 2);
                            vline(fb, wheelX + 360, wheelY + 12, wheelY + rowH - 12, 1, C(36, 54, 82));
                            vline(fb, wheelX + wheelW - 255, wheelY + 12, wheelY + rowH - 12, 1, C(36, 54, 82));

                            borderRect(fb, wheelX + 24, wheelY + 15, 20, 20, 1,
                                       isChecked ? C(16, 185, 129) : C(22, 34, 52),
                                       isChecked ? C(52, 211, 153) : C(50, 68, 92));
                            if (isChecked) {
                                drawTextHD(fb, wheelX + 28, wheelY + 15, "X", C(52, 211, 153), true);
                            }

                            drawTextHD(fb, wheelX + 54, wheelY + 13, se.artist.c_str(),
                                       isChecked ? C(167, 243, 208) : C(226, 232, 240), false, 296);
                            drawTextHD(fb, wheelX + 374, wheelY + 13, se.title.c_str(), C(186, 200, 218), false, 480);

                            drawTextHDRight(fb, wheelX + wheelW - 92, wheelY + 13, rightMetaBuf, fmtBadgeCol, false, 156);
                            drawTextHDRight(fb, wheelX + wheelW - 16, wheelY + 13, se.lengthStr.c_str(), C(148, 163, 184), false, 70);
                        }
                        wheelY += rowH + 4;
                    }
                }

                // RIGHT COLUMN: SHOWCASE CARD (x = 1230..1850)
                if (!catalog.empty()) {
                    const SongEntry& cur = catalog[selectedSong];

                    const int boxX = 1360;
                    const int boxY = 88;
                    borderRect(fb, boxX - 4, boxY - 4, ALBUM_BOX_W + 8, ALBUM_BOX_H + 8, 2,
                               lerpCol(g_themeBgSecondary, C(15, 23, 42), 120), g_themeTrimPrimary);

                    if (getCachedAlbumArt(cur.albumArtPath)) {
                        for (int row = 0; row < ALBUM_BOX_H; row++) {
                            memcpy(fb + (size_t)(boxY + row) * W + boxX,
                                   g_cachedAlbumArtPixels + (size_t)row * ALBUM_BOX_W,
                                   (size_t)ALBUM_BOX_W * 4);
                        }
                        hline(fb, boxX, boxX + ALBUM_BOX_W - 1, boxY, 1, g_themeTrimPrimary);
                        hline(fb, boxX, boxX + ALBUM_BOX_W - 1, boxY + ALBUM_BOX_H - 1, 1, C(15, 23, 42));
                    } else {
                        gradRectV(fb, boxX, boxY, ALBUM_BOX_W, ALBUM_BOX_H, g_themeBgPrimary, g_themeBgSecondary);
                        float vcx = (float)(boxX + ALBUM_BOX_W / 2);
                        float vcy = (float)(boxY + ALBUM_BOX_H / 2);
                        fillEllipseAA(fb, vcx, vcy, 132.0f, 132.0f, C(12, 16, 24));
                        fillEllipseAA(fb, vcx, vcy, 126.0f, 126.0f, C(28, 36, 52));
                        fillEllipseAA(fb, vcx, vcy, 96.0f, 96.0f, C(16, 22, 34));
                        fillEllipseAA(fb, vcx, vcy, 44.0f, 44.0f, g_themeTrimPrimary);
                        fillEllipseAA(fb, vcx, vcy, 38.0f, 38.0f, C(15, 23, 42));
                        fillEllipseAA(fb, vcx, vcy, 10.0f, 10.0f, C(226, 232, 240));
                        drawTextHDCentered(fb, boxX + ALBUM_BOX_W / 2, boxY + 20, cur.artist.c_str(), C(186, 200, 218), false, 330);
                        drawTextHDCentered(fb, boxX + ALBUM_BOX_W / 2, boxY + ALBUM_BOX_H - 36, cur.album.c_str(), g_themeTrimPrimary, false, 330);
                    }

                    drawSlantedButton(fb, 1230, 458, 620, 80, 0.12f,
                                      lerpCol(g_themeBgSecondary, C(12, 20, 36), 130), g_themeTrimPrimary, 2);
                    drawTextHDCentered(fb, 1540, 466, cur.title.c_str(), C(255, 255, 255), false, 580);
                    drawTextHDCentered(fb, 1540, 500, cur.artist.c_str(), g_themeTrimPrimary, false, 580);

                    borderRect(fb, 1230, 546, 620, 132, 2,
                               lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary);
                    vline(fb, 1540, 554, 670, 1, C(36, 54, 82));

                    drawTextHD(fb, 1246, 558, "Album:", C(148, 163, 184), false);
                    drawTextHD(fb, 1336, 558, cur.album.c_str(), C(255, 255, 255), false, 194);

                    drawTextHD(fb, 1246, 596, "Genre:", C(148, 163, 184), false);
                    drawTextHD(fb, 1336, 596, cur.genre.c_str(), C(226, 232, 240), false, 194);

                    drawTextHD(fb, 1246, 634, "Year:", C(148, 163, 184), false);
                    drawTextHD(fb, 1336, 634, cur.year.c_str(), C(226, 232, 240), false, 194);

                    drawTextHD(fb, 1554, 558, "Charter:", C(148, 163, 184), false);
                    drawTextHD(fb, 1668, 558, cur.charter.c_str(), C(255, 255, 255), false, 168);

                    drawTextHD(fb, 1554, 596, "Length:", C(148, 163, 184), false);
                    drawTextHD(fb, 1668, 596, cur.lengthStr.c_str(), C(226, 232, 240), false, 168);

                    drawTextHD(fb, 1554, 634, "Format:", C(148, 163, 184), false);
                    const char* curFmt = cur.audioFormatLabel.empty() ? "OGG" : cur.audioFormatLabel.c_str();
                    drawTextHD(fb, 1668, 634, curFmt, C(52, 211, 153), false, 168);

                    borderRect(fb, 1230, 686, 620, 128, 2,
                               lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimPrimary);
                    vline(fb, 1554, 694, 806, 1, C(36, 54, 82));

                    if (cur.bestScore > 0) {
                        char bestScoreComma[32];
                        formatCommaScoreBuf(cur.bestScore, bestScoreComma, sizeof(bestScoreComma));
                        char hsBuf[64];
                        snprintf(hsBuf, sizeof(hsBuf), "HIGH SCORE: %s", bestScoreComma);
                        drawTextHD(fb, 1246, 696, hsBuf, C(253, 224, 71), false, 300);

                        char streakAccBuf[64];
                        snprintf(streakAccBuf, sizeof(streakAccBuf), "STREAK: %d  |  ACC: %d%%",
                                 cur.bestStreak, cur.bestAccuracy);
                        drawTextHD(fb, 1246, 734, streakAccBuf, C(52, 211, 153), false, 300);
                    } else {
                        drawTextHD(fb, 1246, 696, "HIGH SCORE: 0 (UNPLAYED)", C(148, 163, 184), false, 300);
                        drawTextHD(fb, 1246, 734, "STREAK: 0 NOTES  |  ACC: 0%", C(100, 116, 139), false, 300);
                    }

                    char playsNotesBuf[64];
                    snprintf(playsNotesBuf, sizeof(playsNotesBuf), "EXPERT: %d NOTES  |  PLAYS: %d",
                             cur.diffNoteCounts[3], cur.playCount);
                    drawTextHD(fb, 1246, 772, playsNotesBuf, C(203, 213, 225), false, 300);

                    int earnedStars = std::clamp(cur.bestStars, 0, 5);
                    for (int s = 0; s < 5; s++) {
                        float starCx = 1604.0f + s * 48.0f;
                        float starCy = 730.0f;
                        drawSmallStarAA(fb, starCx, starCy, 15.0f, C(202, 138, 4), g_themeTrimSecondary, (s < earnedStars));
                    }
                    char starLabelBuf[64];
                    if (earnedStars == 0 && cur.bestScore == 0) {
                        snprintf(starLabelBuf, sizeof(starLabelBuf), "0 / 5 GOLD STARS");
                        drawTextHDCentered(fb, 1700, 772, starLabelBuf, C(148, 163, 184), false, 275);
                    } else {
                        snprintf(starLabelBuf, sizeof(starLabelBuf), "%d / 5 GOLD STARS%s",
                                 earnedStars, cur.isFullCombo ? " (FC!)" : "");
                        drawTextHDCentered(fb, 1700, 772, starLabelBuf, g_themeTrimSecondary, false, 275);
                    }

                    borderRect(fb, 1230, 824, 620, 88, 2,
                               lerpCol(g_themeBgSecondary, C(10, 18, 32), 130), g_themeTrimSecondary);
                    for (int d = 0; d < 4; d++) {
                        int cellX = 1244 + d * 150;
                        bool isCurDiff = (d == selectedDiff);
                        drawSlantedButton(fb, cellX, 834, 138, 68, 0.12f,
                                          isCurDiff ? C(250, 250, 252) : lerpCol(g_themeBgSecondary, C(12, 24, 42), 135),
                                          diffCols[d], isCurDiff ? 3 : 2);
                        drawTextHDCentered(fb, cellX + 69, 840, diffNames[d],
                                           isCurDiff ? C(14, 18, 28) : diffCols[d], false, 124);
                        char dnBuf[32];
                        snprintf(dnBuf, sizeof(dnBuf), "%d", cur.diffNoteCounts[d]);
                        drawTextHDCentered(fb, cellX + 69, 868, dnBuf,
                                           isCurDiff ? C(30, 41, 59) : C(226, 232, 240), false, 124);
                    }
                }
            }

            if (g_alphaSidebarFocused) {
                int callY = std::clamp(sbY + 6 + activeBucket * 28 + (activeBucket >= 1 ? 6 : 0) + (activeBucket >= 27 ? 6 : 0) - 10, 92, 860);
                drawSlantedButton(fb, sbX + sbW + 8, callY, 440, 48, 0.14f, C(12, 22, 38), C(253, 224, 71), 2);
                char callBuf[96];
                snprintf(callBuf, sizeof(callBuf), "QUICK JUMP: [%s] %s  (%d SONGS)",
                         g_alphaBucketShortLabels[activeBucket],
                         g_alphaBucketFullNames[activeBucket],
                         bucketCounts[activeBucket]);
                drawTextHD(fb, sbX + sbW + 24, callY + 12, callBuf, C(253, 224, 71), false, 405);
            }

            // Bottom Floating Translucent Liquid Glass Dock with DualShock 4 Button Icons
            drawLiquidGlassBox(fb, 24, H - 62, W - 48, 52, 16,
                               lerpCol(g_themeBgSecondary, C(8, 16, 28), 115), g_themeTrimPrimary, 155, 2);
            drawPSButtonIcon(fb, 80.0f, (float)(H - 36), 13.0f, 'X');
            drawTextHD(fb, 102, H - 48, "PLAY", C(255, 255, 255), false);

            drawPSButtonIcon(fb, 255.0f, (float)(H - 32), 13.0f, 'S');
            char selBtnBuf[48];
            if (g_checkedSongIndices.empty()) {
                snprintf(selBtnBuf, sizeof(selBtnBuf), "CHECK/SELECT");
            } else {
                snprintf(selBtnBuf, sizeof(selBtnBuf), "CHECK (%zu SEL)", g_checkedSongIndices.size());
            }
            drawTextHD(fb, 277, H - 46, selBtnBuf, g_checkedSongIndices.empty() ? g_themeTrimPrimary : C(52, 211, 153), false);

            drawPSButtonIcon(fb, 545.0f, (float)(H - 32), 13.0f, 'T');
            drawTextHD(fb, 567, H - 46, "RESCAN", g_themeTrimSecondary, false);
            char tracklistHudBuf[160];
            snprintf(tracklistHudBuf, sizeof(tracklistHudBuf), "[OPTIONS] MENU / VIEW   [R2] SORT: %s   [L1/R1] A-Z JUMP",
                     g_songSortNames[g_songSortMode]);
            drawTextHD(fb, 720, H - 46, tracklistHudBuf, C(52, 211, 153), false, 880);
            drawPSButtonIcon(fb, 1650.0f, (float)(H - 32), 13.0f, 'O');
            drawTextHD(fb, 1672, H - 46, "MAIN MENU", C(248, 113, 113), false);

            if (scanBannerTimer > 0) {
                scanBannerTimer--;
                drawSlantedButton(fb, 480, 946, 960, 52, 0.14f, C(6, 42, 28), C(52, 211, 153), 2);
                drawTextHDCentered(fb, 960, 958, scanBannerText, C(167, 243, 208), false, 920);
            }

            // ================================================================
            // SONG OPTIONS / DELETE SUB-MENU MODAL ([OPTIONS] ON SONG TITLE)
            // ================================================================
            if (showSongOptionsModal && !catalog.empty()) {
                const SongEntry& cur = catalog[selectedSong];
                rectAlpha(fb, 0, 0, W, H, C(3, 8, 18), 210);

                const int mw = 940;
                const int mh = 610;
                const int mx = (W - mw) / 2;
                const int my = (H - mh) / 2;

                borderRect(fb, mx, my, mw, mh, 3, lerpCol(g_themeBgSecondary, C(12, 22, 38), 115), g_themeTrimPrimary);
                hline(fb, mx + 4, mx + mw - 4, my + 4, 2, g_themeTrimSecondary);

                drawTextHDCentered(fb, W / 2, my + 22, "SONG OPTIONS & MANAGEMENT", C(255, 255, 255), true);
                drawTextHDCentered(fb, W / 2, my + 68, cur.title.c_str(), g_themeTrimPrimary, false, mw - 80);

                char metaSub[160];
                snprintf(metaSub, sizeof(metaSub), "%s   •   FORMAT: %s   •   LENGTH: %s",
                         cur.artist.c_str(),
                         cur.audioFormatLabel.empty() ? "OGG" : cur.audioFormatLabel.c_str(),
                         cur.lengthStr.c_str());
                drawTextHDCentered(fb, W / 2, my + 98, metaSub, C(186, 200, 218), false, mw - 80);

                if (confirmDeleteBulkPrompt) {
                    borderRect(fb, mx + 56, my + 150, mw - 112, 310, 3, C(36, 10, 18), C(248, 113, 113));
                    char bulkTitle[128];
                    snprintf(bulkTitle, sizeof(bulkTitle), "PERMANENTLY BULK DELETE %zu SONGS FROM PS4 STORAGE?", g_checkedSongIndices.size());
                    drawTextHDCentered(fb, W / 2, my + 180, bulkTitle, C(248, 113, 113), true, mw - 140);
                    drawTextHDCentered(fb, W / 2, my + 230,
                                       "This will permanently delete all selected song folders and chart files from /data/GH.",
                                       C(253, 224, 71), false, mw - 150);
                    drawTextHDCentered(fb, W / 2, my + 270,
                                       "You can reinstall any song anytime from the Enchor.us Bridge Store.",
                                       C(203, 213, 225), false, mw - 150);

                    drawSlantedButton(fb, mx + 110, my + 370, 330, 56, 0.14f, C(220, 38, 38), C(255, 255, 255), 3);
                    drawTextHDCentered(fb, mx + 275, my + 384, "[X] CONFIRM BULK DELETE", C(255, 255, 255), false, 300);

                    drawSlantedButton(fb, mx + 500, my + 370, 330, 56, 0.14f, C(15, 25, 44), g_themeTrimPrimary, 2);
                    drawTextHDCentered(fb, mx + 665, my + 384, "[O] CANCEL & KEEP SONGS", C(226, 232, 240), false, 300);
                } else if (confirmDeleteSongPrompt) {
                    borderRect(fb, mx + 56, my + 150, mw - 112, 310, 3, C(36, 10, 18), C(248, 113, 113));
                    drawTextHDCentered(fb, W / 2, my + 180, "PERMANENTLY DELETE SONG DATA FROM PS4?", C(248, 113, 113), true, mw - 140);
                    drawTextHDCentered(fb, W / 2, my + 230, cur.folder().c_str(), C(253, 224, 71), false, mw - 150);
                    drawTextHDCentered(fb, W / 2, my + 270,
                                       "This removes the song folder and all audio/chart files from /data/GH.",
                                       C(226, 232, 240), false, mw - 150);
                    drawTextHDCentered(fb, W / 2, my + 306,
                                       "You can reinstall this song anytime from the Enchor.us Bridge Store.",
                                       C(148, 163, 184), false, mw - 150);

                    drawSlantedButton(fb, mx + 110, my + 370, 330, 56, 0.14f, C(220, 38, 38), C(255, 255, 255), 3);
                    drawTextHDCentered(fb, mx + 275, my + 384, "[X] CONFIRM DELETE", C(255, 255, 255), false, 300);

                    drawSlantedButton(fb, mx + 500, my + 370, 330, 56, 0.14f, C(15, 25, 44), g_themeTrimPrimary, 2);
                    drawTextHDCentered(fb, mx + 665, my + 384, "[O] KEEP SONG", C(226, 232, 240), false, 300);
                } else {
                    int numOpts = 5;
                    std::string optLabels[5];
                    uint32_t optCols[5];

                    if (g_checkedSongIndices.empty()) {
                        optLabels[0] = "PLAY SONG (SELECT DIFFICULTY)";
                        optLabels[1] = (g_songBrowserStyle == 1)
                            ? "BROWSER LAYOUT: < APP-TILE GRID >   [LEFT/RIGHT/X]"
                            : "BROWSER LAYOUT: < CLASSIC WHEEL LIST >   [LEFT/RIGHT/X]";
                        optLabels[2] = "RANDOMIZE HIGHWAY THEME";
                        optLabels[3] = "DELETE SONG FROM PS4 STORAGE (/DATA/GH)";
                        optLabels[4] = "BACK TO TRACKLIST";
                        optCols[0] = C(52, 211, 153);
                        optCols[1] = C(56, 189, 248);
                        optCols[2] = g_themeTrimPrimary;
                        optCols[3] = C(248, 113, 113);
                        optCols[4] = C(148, 163, 184);
                    } else {
                        char bulkBtnStr[128];
                        snprintf(bulkBtnStr, sizeof(bulkBtnStr), "DELETE ALL CHECKED SONGS (%zu SONGS FROM PS4 DISK)", g_checkedSongIndices.size());
                        optLabels[0] = "PLAY SONG (SELECT DIFFICULTY)";
                        optLabels[1] = bulkBtnStr;
                        optLabels[2] = "CLEAR / UNCHECK ALL SONGS";
                        optLabels[3] = "DELETE THIS CURRENT SONG FROM PS4 STORAGE";
                        optLabels[4] = "BACK TO TRACKLIST";
                        optCols[0] = C(52, 211, 153);
                        optCols[1] = C(248, 113, 113);
                        optCols[2] = C(253, 224, 71);
                        optCols[3] = C(248, 113, 113);
                        optCols[4] = C(148, 163, 184);
                    }

                    int optRowH = 56;
                    int optPitch = 68;

                    for (int o = 0; o < numOpts; o++) {
                        int ry = my + 148 + o * optPitch;
                        bool isSel = (o == songOptionsCursor);
                        drawSlantedButton(fb, mx + 56, ry, mw - 112, optRowH, 0.14f,
                                          isSel ? C(250, 250, 252) : lerpCol(g_themeBgSecondary, C(12, 24, 42), 135),
                                          optCols[o], isSel ? 3 : 2);
                        drawTextHDCentered(fb, W / 2, ry + (optRowH - 28) / 2, optLabels[o].c_str(),
                                           isSel ? C(14, 18, 28) : optCols[o], isSel, mw - 150);
                    }
                }

                drawPSButtonIcon(fb, (float)(mx + 200), (float)(my + mh - 36), 13.0f, 'X');
                drawTextHD(fb, mx + 222, my + mh - 50, "CONFIRM OPTION", C(52, 211, 153), false);
                drawPSButtonIcon(fb, (float)(mx + 570), (float)(my + mh - 36), 13.0f, 'O');
                drawTextHD(fb, mx + 592, my + mh - 50, "CLOSE MENU", C(248, 113, 113), false);
            }

            // ================================================================
            // POST-TRACK-SELECTION DIFFICULTY POP-UP MODAL (WITH AUDIO FORMAT)
            // ================================================================
            if (showDiffModal && !catalog.empty()) {
                const SongEntry& cur = catalog[selectedSong];
                rectAlpha(fb, 0, 0, W, H, C(3, 8, 18), 205);

                const int mw = 900;
                const int mh = 620;
                const int mx = (W - mw) / 2;
                const int my = (H - mh) / 2;

                borderRect(fb, mx, my, mw, mh, 3, lerpCol(g_themeBgSecondary, C(12, 22, 38), 115), g_themeTrimPrimary);
                hline(fb, mx + 4, mx + mw - 4, my + 4, 2, g_themeTrimSecondary);

                drawTextHDCentered(fb, W / 2, my + 22, "SELECT DIFFICULTY", C(255, 255, 255), true);
                drawTextHDCentered(fb, W / 2, my + 78, cur.title.c_str(), g_themeTrimPrimary, false, mw - 80);

                char diffSubHeader[160];
                snprintf(diffSubHeader, sizeof(diffSubHeader), "%s   •   AUDIO FORMAT: %s   •   %s",
                         cur.artist.c_str(),
                         cur.audioFormatLabel.empty() ? "OGG" : cur.audioFormatLabel.c_str(),
                         cur.lengthStr.c_str());
                drawTextHDCentered(fb, W / 2, my + 110, diffSubHeader, C(186, 200, 218), false, mw - 80);

                for (int d = 0; d < 4; d++) {
                    int ry = my + 156 + d * 90;
                    bool isSel = (d == selectedDiff);

                    if (isSel) {
                        drawSlantedButton(fb, mx + 48, ry, mw - 96, 74, 0.16f,
                                          C(250, 250, 252), diffCols[d], 3);
                        drawSlantedButton(fb, mx + 58, ry + 10, 14, 54, 0.16f,
                                          diffCols[d], diffCols[d], 1);
                        drawTextHD(fb, mx + 88, ry + 10, diffNames[d], C(14, 18, 28), false);
                        drawTextHD(fb, mx + 88, ry + 38, diffDescs[d], C(51, 65, 85), false, 500);

                        char notePill[48];
                        snprintf(notePill, sizeof(notePill), "%d NOTES", cur.diffNoteCounts[d]);
                        drawTextHDRight(fb, mx + mw - 72, ry + 22, notePill, C(14, 18, 28), false);
                    } else {
                        drawSlantedButton(fb, mx + 48, ry, mw - 96, 74, 0.16f,
                                          lerpCol(g_themeBgSecondary, C(12, 24, 42), 135), diffCols[d], 2);
                        drawSlantedButton(fb, mx + 58, ry + 12, 10, 50, 0.16f,
                                          diffCols[d], diffCols[d], 1);
                        drawTextHD(fb, mx + 88, ry + 10, diffNames[d], diffCols[d], false);
                        drawTextHD(fb, mx + 88, ry + 38, diffDescs[d], C(186, 200, 218), false, 500);

                        char notePill[48];
                        snprintf(notePill, sizeof(notePill), "%d NOTES", cur.diffNoteCounts[d]);
                        drawTextHDRight(fb, mx + mw - 72, ry + 22, notePill, C(226, 232, 240), false);
                    }
                }

                drawPSButtonIcon(fb, (float)(mx + 145), (float)(my + mh - 38), 14.0f, 'X');
                drawTextHD(fb, mx + 168, my + mh - 52, "START GIG NOW", C(52, 211, 153), false);

                drawPSButtonIcon(fb, (float)(mx + 440), (float)(my + mh - 38), 14.0f, 'O');
                drawTextHD(fb, mx + 464, my + mh - 52, "BACK TO SETLIST", C(248, 113, 113), false);

                drawTextHDRight(fb, mx + mw - 48, my + mh - 52,
                                g_tapMode.load() ? "[L2/TRIANGLE] TAP: ON" : "[L2/TRIANGLE] STRUM", g_themeTrimPrimary, false);
            }

            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 4: AUTHENTIC GUITAR HERO "GIG SUMMARY / SHOW RESULTS" SCREEN
        // ====================================================================
        if (state == STATE_RESULTS) {
            if (pressed & ORBIS_PAD_BUTTON_UP) {
                resultsCursor = (resultsCursor - 1 + 3) % 3;
            }
            if (pressed & ORBIS_PAD_BUTTON_DOWN) {
                resultsCursor = (resultsCursor + 1) % 3;
            }
            if (resultsCursor == 2 && (pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT))) {
                int delta = (pressed & ORBIS_PAD_BUTTON_LEFT) ? 3 : 1;
                selectedDiff = (selectedDiff + delta) % 4;
            }
            if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                if (!catalog.empty()) {
                    songOutroFrames = 0;
                    startSongSession(catalog[selectedSong], selectedDiff, 0.0, chart, g);
                    prevGameFlubEvents = 0;
                    cachedSectionIdx = 0;
                }
                flip();
                continue;
            }
            if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
                showDiffModal = false;
                songOutroFrames = 0;
                ensureMenuBackdropVideoOpen(true);
                g_appState.store(STATE_TRACKLIST);
                flip();
                continue;
            }
            if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                if (resultsCursor == 0) {
                    showDiffModal = false;
                    songOutroFrames = 0;
                    ensureMenuBackdropVideoOpen(true);
                    g_appState.store(STATE_TRACKLIST);
                    flip();
                    continue;
                } else if (resultsCursor == 1) {
                    if (!catalog.empty()) {
                        songOutroFrames = 0;
                        startSongSession(catalog[selectedSong], selectedDiff, 0.0, chart, g);
                        prevGameFlubEvents = 0;
                        cachedSectionIdx = 0;
                    }
                    flip();
                    continue;
                } else if (resultsCursor == 2) {
                    selectedDiff = (selectedDiff + 1) % 4;
                }
            }

            // Live 1080p60 Video Backdrop with macOS 26/27 spatial glass ambient tint matching active theme
            renderMenuBackdrop(fb, 42);
            rectAlpha(fb, 0, 0, W, H, lerpCol(g_themeBgPrimary, C(4, 8, 18), 140), 72);

            uint32_t themeGlassBase = lerpCol(g_themeBgSecondary, C(10, 18, 36), 110);
            uint32_t themeCardFill  = lerpCol(g_themeBgSecondary, C(14, 24, 46), 120);

            // Top Liquid Glass Hero Banner ("SONG COMPLETE  •  PERFORMANCE SUMMARY")
            drawLiquidGlassModal(fb, 90, 28, W - 180, 118, g_themeTrimPrimary, g_themeTrimSecondary, themeGlassBase);
            fillEllipseAA(fb, 130.0f, 60.0f, 11.0f, 11.0f, C(52, 211, 153), 85);
            fillEllipseAA(fb, 130.0f, 60.0f, 6.0f, 6.0f, C(167, 243, 208), 255);
            drawTextHD(fb, 150, 42, "SONG COMPLETE  •  PERFORMANCE SUMMARY", g_themeTrimPrimary, true, 1200);
            char songSub[256];
            snprintf(songSub, sizeof(songSub), "%s  —  %s", chart.title.c_str(), chart.artist.c_str());
            drawTextHD(fb, 130, 94, songSub, g_themeFontPrimary, false, 1220);

            // Difficulty & Lead Instrument Glass Pill on Right of Header
            drawLiquidGlassBox(fb, W - 404, 44, 288, 86, 18, themeCardFill, diffCols[selectedDiff], 215, 2);
            rectAlpha(fb, W - 384, 47, 248, 2, C(255, 255, 255), 180);
            drawTextHDCentered(fb, W - 260, 54, diffNames[selectedDiff], diffCols[selectedDiff], false, 260);
            drawTextHDCentered(fb, W - 260, 90, "LEAD 5-FRET GUITAR", g_themeFontSecondary, false, 260);

            int totalJudged = g.notesHit + g.misses;
            int pct = (totalJudged > 0) ? (g.notesHit * 100) / totalJudged : 100;
            bool isFullCombo = (totalJudged > 0 && g.misses == 0 && g.overstrums == 0);
            int stars = g.getStarRating();

            // Left Column (x = 90..1060): Liquid Glass Trophy & Bento Stats Showcase
            drawLiquidGlassModal(fb, 90, 160, 970, 586, g_themeTrimPrimary, g_themeTrimSecondary, themeGlassBase);

            // Dedicated Frosted Glass Star Showcase Tray inside Left Modal (516px wide, properly scaled 3D stars!)
            drawLiquidGlassBox(fb, 122, 184, 516, 104, 18, lerpCol(themeCardFill, C(8, 14, 28), 120), g_themeTrimPrimary, 195, 2);
            rectAlpha(fb, 142, 187, 476, 2, C(255, 255, 255), 175);
            for (int s = 0; s < 5; s++) {
                int sx = 186 + s * 97;
                int sy = 236;
                bool earned = (s < stars);
                if (earned) {
                    uint32_t auraCol = isFullCombo ? C(253, 224, 71) : g_themeTrimPrimary;
                    fillEllipseAA(fb, (float)sx, (float)sy, 38.0f, 38.0f, auraCol, 68);
                    fillEllipseAA(fb, (float)sx, (float)sy, 26.0f, 26.0f, C(253, 224, 71), 110);
                    uint32_t outerC = isFullCombo ? C(234, 179, 8) : C(217, 119, 6);
                    uint32_t innerC = isFullCombo ? C(255, 252, 205) : C(253, 224, 71);
                    drawGoldStarEmblemScaled(fb, sx, sy, 0.56f, 1.0, outerC, innerC, C(24, 28, 40));
                } else {
                    drawGoldStarEmblemScaled(fb, sx, sy, 0.52f, 0.0, C(55, 68, 92), C(30, 41, 59), C(15, 23, 42));
                }
            }

            // Widened Iridescent Performance Rank Glass Card (w = 376px, zero text overlap or clipping!)
            const char* rankTitle = (isFullCombo) ? "FULL COMBO!" :
                                    (pct >= 98)   ? "GRANDMASTER" :
                                    (stars >= 5)  ? "5-STAR PRO" :
                                    (stars == 4)  ? "LEAD AXEMAN" :
                                    (stars == 3)  ? "STAGE ROCKER" : "RISING STAR";
            uint32_t rankCol = isFullCombo ? C(253, 224, 71) : (stars >= 5 ? C(52, 211, 153) : g_themeTrimPrimary);
            drawLiquidGlassBox(fb, 652, 184, 376, 104, 18, themeCardFill, rankCol, 220, 2);
            rectAlpha(fb, 674, 187, 332, 2, C(255, 255, 255), 185);
            drawLiquidGlassBox(fb, 676, 198, 328, 28, 8, lerpCol(g_themeBgPrimary, C(8, 14, 28), 150), rankCol, 200, 1);
            drawTextHDCentered(fb, 840, 200, "PERFORMANCE RANK", g_themeFontSecondary, false, 310);
            drawTextHDCentered(fb, 840, 240, rankTitle, rankCol, true, 348);

            // Final Score Odometer Liquid Glass Hero Card
            char scFormatted[32];
            formatCommaScoreBuf(g.score, scFormatted, sizeof(scFormatted));
            drawLiquidGlassBox(fb, 122, 304, 906, 94, 18, lerpCol(themeCardFill, C(6, 12, 26), 130), g_themeTrimPrimary, 215, 2);
            rectAlpha(fb, 146, 307, 858, 2, C(255, 255, 255), 175);
            drawLiquidGlassBox(fb, 136, 322, 10, 58, 5, C(253, 224, 71), C(255, 255, 255), 245, 1);
            drawTextHD(fb, 164, 336, "FINAL GIG SCORE", g_themeFontPrimary, false);
            drawTextHDRight(fb, 998, 322, scFormatted, C(253, 224, 71), true);

            // 4-Row Colorful Bento Stats Breakdown Cards with Right-Aligned Glass Value Pills
            char valHit[64], valAcc[64], valStreak[64], valOver[64];
            snprintf(valHit, sizeof(valHit), "%d / %d NOTES", g.notesHit, totalJudged);
            snprintf(valAcc, sizeof(valAcc), "%d%% PRECISION", pct);
            snprintf(valStreak, sizeof(valStreak), "%d NOTE STREAK", g.maxCombo);
            snprintf(valOver, sizeof(valOver), "%d OVER  •  %d MISS", g.overstrums, g.misses);

            const char* statLabels[4] = {
                "NOTES HIT",
                "NOTE ACCURACY",
                "PEAK COMBO STREAK",
                "CLEANLINESS & MISSES"
            };
            const char* statVals[4] = { valHit, valAcc, valStreak, valOver };
            const uint32_t statColors[4] = {
                g_themeTrimPrimary,
                (pct >= 95) ? C(52, 211, 153) : C(250, 204, 21),
                C(192, 132, 252),
                (g.misses == 0 && g.overstrums == 0) ? C(52, 211, 153) : C(248, 113, 113)
            };

            for (int r = 0; r < 4; r++) {
                int ry = 414 + r * 76;
                drawLiquidGlassBox(fb, 122, ry, 906, 64, 16, themeCardFill, statColors[r], 195, 2);
                drawLiquidGlassBox(fb, 136, ry + 12, 8, 40, 4, statColors[r], C(255, 255, 255), 245, 1);
                drawTextHD(fb, 162, ry + 18, statLabels[r], g_themeFontPrimary, false);
                drawLiquidGlassBox(fb, 668, ry + 10, 344, 44, 12, lerpCol(g_themeBgPrimary, C(6, 12, 24), 160), statColors[r], 215, 1);
                drawTextHDCentered(fb, 840, ry + 18, statVals[r], statColors[r], false, 324);
            }

            // Right Column (x = 1084..1830): macOS 26/27 Section-by-Section Accuracy Analytics
            drawLiquidGlassModal(fb, 1084, 160, 746, 586, g_themeTrimPrimary, g_themeTrimSecondary, themeGlassBase);
            drawTextHDCentered(fb, 1457, 182, "SECTION ACCURACY ANALYTICS", g_themeTrimSecondary, false, 680);
            hlineAlpha(fb, 1118, 1796, 222, 2, g_themeTrimPrimary, 135);

            int maxSecRows = 7;
            int numSecs = (int)chart.sections.size();
            if (numSecs > 0) {
                int step = std::max(1, (numSecs + maxSecRows - 1) / maxSecRows);
                int rowDrawn = 0;
                for (int sIdx = 0; sIdx < numSecs && rowDrawn < maxSecRows; sIdx += step, rowDrawn++) {
                    double t0 = chart.sections[sIdx].time;
                    double t1 = (sIdx + step < numSecs) ? chart.sections[sIdx + step].time : 999999.0;
                    int sHit = 0, sTot = 0;
                    for (const auto& n : chart.notes) {
                        if (n.time >= t0 && n.time < t1) {
                            if (n.hit || n.missed) {
                                sTot++;
                                if (n.hit) sHit++;
                            }
                        }
                    }
                    int sPct = (sTot > 0) ? (sHit * 100) / sTot : 100;
                    int sy = 238 + rowDrawn * 69;
                    uint32_t barCol = (sPct == 100) ? C(253, 224, 71) : (sPct >= 90 ? C(52, 211, 153) : g_themeTrimPrimary);
                    drawLiquidGlassBox(fb, 1114, sy, 686, 58, 14, themeCardFill, barCol, 190, 1);
                    drawTextHD(fb, 1136, sy + 15, chart.sections[sIdx].name.c_str(), g_themeFontPrimary, false, 355);

                    // Sleek Glowing Capsule Progress Bar + Percentage
                    int barX = 1504, barY = sy + 19, barW = 164, barH = 20;
                    drawLiquidGlassBox(fb, barX, barY, barW, barH, 9, C(6, 12, 24), C(64, 92, 135), 210, 1);
                    int fillW = ((barW - 6) * sPct) / 100;
                    if (fillW > 0) {
                        drawLiquidGlassBox(fb, barX + 3, barY + 3, std::max(8, fillW), barH - 6, 7, barCol, C(255, 255, 255), 240, 1);
                    }

                    char sPctBuf[16];
                    snprintf(sPctBuf, sizeof(sPctBuf), "%d%%", sPct);
                    drawTextHDRight(fb, 1782, sy + 15, sPctBuf, barCol, false);
                }
            } else {
                double songDur = chart.notes.empty() ? 120.0 : (chart.notes.back().time + 1.0);
                for (int seg = 0; seg < 5; seg++) {
                    double t0 = (songDur * seg) / 5.0;
                    double t1 = (songDur * (seg + 1)) / 5.0;
                    int sHit = 0, sTot = 0;
                    for (const auto& n : chart.notes) {
                        if (n.time >= t0 && n.time <= t1 && (n.hit || n.missed)) {
                            sTot++;
                            if (n.hit) sHit++;
                        }
                    }
                    int sPct = (sTot > 0) ? (sHit * 100) / sTot : 100;
                    int sy = 244 + seg * 78;
                    uint32_t barCol = (sPct == 100) ? C(253, 224, 71) : (sPct >= 90 ? C(52, 211, 153) : g_themeTrimPrimary);
                    drawLiquidGlassBox(fb, 1114, sy, 686, 62, 14, themeCardFill, barCol, 190, 1);
                    char segName[48];
                    snprintf(segName, sizeof(segName), "STAGE SEGMENT %d", seg + 1);
                    drawTextHD(fb, 1136, sy + 17, segName, g_themeFontPrimary, false);

                    int barX = 1504, barY = sy + 21, barW = 164, barH = 20;
                    drawLiquidGlassBox(fb, barX, barY, barW, barH, 9, C(6, 12, 24), C(64, 92, 135), 210, 1);
                    int fillW = ((barW - 6) * sPct) / 100;
                    if (fillW > 0) {
                        drawLiquidGlassBox(fb, barX + 3, barY + 3, std::max(8, fillW), barH - 6, 7, barCol, C(255, 255, 255), 240, 1);
                    }

                    char sPctBuf[16];
                    snprintf(sPctBuf, sizeof(sPctBuf), "%d%%", sPct);
                    drawTextHDRight(fb, 1782, sy + 17, sPctBuf, barCol, false);
                }
            }

            // Bottom Interactive macOS 26/27 Liquid Glass Post-Show Menu (3 Floating Capsules)
            std::string diffBtnLabel = std::string("DIFFICULTY: < ") + diffNames[selectedDiff] + " >";
            const char* resMenu[3] = {
                "CONTINUE TO SETLIST",
                "REPLAY SONG",
                diffBtnLabel.c_str()
            };
            for (int m = 0; m < 3; m++) {
                int bx = 90 + m * 590;
                int by = 764;
                int bw = 560;
                int bh = 74;
                bool isSel = (m == resultsCursor);
                if (isSel) {
                    drawSlantedButton(fb, bx, by, bw, bh, 0.14f, C(250, 250, 252), g_themeTrimPrimary, 3);
                    drawLiquidGlassBox(fb, bx + 16, by + 14, 10, bh - 28, 5, g_themeTrimPrimary, C(255, 255, 255), 245, 1);
                    drawTextHDCentered(fb, bx + bw / 2, by + 22, resMenu[m], C(12, 18, 30), false, bw - 50);
                } else {
                    drawSlantedButton(fb, bx, by, bw, bh, 0.14f,
                                      themeCardFill, g_themeTrimSecondary, 2);
                    drawTextHDCentered(fb, bx + bw / 2, by + 22, resMenu[m], g_themeFontPrimary, false, bw - 50);
                }
            }

            // Floating Translucent Glass Footer Dock
            drawLiquidGlassBox(fb, 24, H - 62, W - 48, 52, 16,
                               themeGlassBase, g_themeTrimPrimary, 195, 2);
            drawTextHDCentered(fb, W / 2, H - 48,
                               "[UP/DOWN] SELECT ACTION   [X] CONFIRM   [SQUARE] INSTANT REPLAY   [O] SETLIST BROWSER",
                               g_themeTrimSecondary, false, 1840);
            flip();
            continue;
        }

        // ====================================================================
        // SCREEN 2 & 3: IN-GAME 1080P60 CLONE HERO STAGE & PAUSE MENU
        // ====================================================================
        double now = songTime();
        double highwayDur = diffHighwayDur[selectedDiff];
        int held = g_held.load();
        float whammyAmt = g_whammyAmount.load();

        if (state == STATE_PLAYING) {
            if (pressed & ORBIS_PAD_BUTTON_OPTIONS) {
                pauseCursor = 0;
                g_appState.store(STATE_PAUSED);
                state = STATE_PAUSED;
            } else {
                // R1 Skip Intro / Long Wait (> 2.5s to next note)
                if (pressed & ORBIS_PAD_BUTTON_R1) {
                    for (size_t i = g.first; i < chart.notes.size(); i++) {
                        if (!chart.notes[i].hit && !chart.notes[i].missed && chart.notes[i].time > now) {
                            if (chart.notes[i].time - now > 2.5) {
                                double targetSec = std::max(0.0, chart.notes[i].time - 1.8);
                                g.seekTo(targetSec);
                                requestSeekSec(targetSec);
                                cachedSectionIdx = 0;
                            }
                            break;
                        }
                    }
                }
                // R2 (or custom Star Power mask) activates Star Power when >= 50%
                if ((pressed & g_laneMasks[5].load()) || g_ghStarPowerRequest.exchange(false)) g.activateStarPower(now);

                // Bot Autoplay: If enabled, automatically strum/tap notes when they cross the hit line!
                if (g_botAutoplay.load()) {
                    for (size_t ni = 0; ni < chart.notes.size(); ni++) {
                        const Note& n = chart.notes[ni];
                        if (n.hit || n.missed) continue;
                        double diff = n.time - now;
                        if (diff > 0.040) break;
                        if (std::abs(diff) <= 0.025) {
                            g.strum(now, n.mask, n.mask, true);
                        }
                    }
                    if (g.starPower >= 50.0f) {
                        g.activateStarPower(now);
                    }
                }
                // Note: Mid-gameplay Tap/Strum swap and Audio Sync latency adjustments
                // are now exclusively managed in the Pause Menu and Settings screen per user specifications.

                uint32_t t = g_tail.load();
                while (t != g_head.load()) {
                    Ev e = g_ring[t % 256];
                    char mb[8];
                    inputLogf("%9.3f  STRUM  %-7s %-4s frettes=%s", e.t,
                              e.src == 1 ? "guitare" : e.src == 2 ? "manette" : "tap",
                              e.dir == 1 ? "haut" : e.dir == 2 ? "bas" : "-", inputLogMask(e.held, mb));
                    g.strum(e.t, e.held, e.justPressed, e.isTap);
                    t++;
                }
                g_tail.store(t);
                g.update(now, held, g_tapMode.load(), whammyAmt);
                // Resultats du jugement (touche / ratee / coup dans le vide) -> journal
                for (const Game::LogEv& le : g.logEvents) {
                    char mb[8], hb[8];
                    if (le.kind == 0)
                        inputLogf("%9.3f    -> TOUCHE  note %9.3f %s%s  ecart %+4.0f ms", le.t, le.noteTime,
                                  inputLogMask(le.mask, mb), le.hopo ? " HOPO" : "", (le.t - le.noteTime) * 1000.0);
                    else if (le.kind == 1)
                        inputLogf("%9.3f    -> RATEE   note %9.3f %s%s  (frettes tenues=%s)", le.t, le.noteTime,
                                  inputLogMask(le.mask, mb), le.hopo ? " HOPO" : "", inputLogMask(held, hb));
                    else if (le.kind == 3)
                        inputLogf("%9.3f    -> coup ignore (HOPO %s deja joue aux frettes)", le.t, inputLogMask(le.mask, mb));
                    else
                        inputLogf("%9.3f    -> COUP DANS LE VIDE (aucune note a jouer avec ces frettes)", le.t);
                }
                g.logEvents.clear();

                // Sync Guitar Hero miss/overstrum flub sound & guitar stem muting to audio thread
                g_guitarStemMuted.store(g.guitarMuted);
                if (g.flubEvents > prevGameFlubEvents) {
                    prevGameFlubEvents = g.flubEvents;
                    g_flubTriggerSeq.fetch_add(1);
                }

                double lastNoteEnd = chart.notes.empty() ? 180.0 : (chart.notes.back().time + chart.notes.back().sustain + 1.8);
                double streamEnd = (double)g_totalFrames / RATE + 0.5;
                if (now > std::min(lastNoteEnd, streamEnd)) {
                    g_guitarStemMuted.store(false);
                    if (songOutroFrames == 0) {
                        // Trigger stadium crowd cheer & applause on song completion!
                        g_cheerTriggerSeq.fetch_add(1);
                        resultsCursor = 0;
                        // Measure and record highest score, Gold Stars (1..5), highest note streak, and accuracy!
                        if (!catalog.empty() && selectedSong >= 0 && selectedSong < (int)catalog.size()) {
                            int totalJudged = g.notesHit + g.misses;
                            int pct = (totalJudged > 0) ? (g.notesHit * 100) / totalJudged : 100;
                            bool isFC = (totalJudged > 0 && g.misses == 0 && g.overstrums == 0);
                            int earnedStars = g.getStarRating();
                            recordSongCompletionStats(catalog[selectedSong], g.score, earnedStars, g.maxCombo, pct, isFC);
                        }
                    }
                    songOutroFrames++;
                    // Celebrate on stage with crowd cheering for ~2.6 seconds (156 frames) or skip with X
                    if (songOutroFrames >= 156 || (pressed & ORBIS_PAD_BUTTON_CROSS)) {
                        songOutroFrames = 0;
                        g_appState.store(STATE_RESULTS);
                        flip();
                        continue;
                    }
                } else {
                    songOutroFrames = 0;
                }
            }
        } else if (state == STATE_PAUSED) {
            const int numPauseItems = 10;
            if ((pressed & ORBIS_PAD_BUTTON_OPTIONS) || (pressed & ORBIS_PAD_BUTTON_CIRCLE)) {
                g_tail.store(g_head.load());
                g_appState.store(STATE_PLAYING);
                state = STATE_PLAYING;
            } else {
                int stickY = g_stickYDelta.exchange(0);
                int stickX = g_stickXDelta.exchange(0);

                if ((pressed & ORBIS_PAD_BUTTON_UP) || stickY < 0)   pauseCursor = (pauseCursor - 1 + numPauseItems) % numPauseItems;
                if ((pressed & ORBIS_PAD_BUTTON_DOWN) || stickY > 0) pauseCursor = (pauseCursor + 1) % numPauseItems;

                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    g_mp4Player.switchRandomBackdropFromPool();
                }

                // 2. DIFFICULTY
                if (pauseCursor == 2 && ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0)) {
                    int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? 3 : 1;
                    selectedDiff = (selectedDiff + delta) % 4;
                    if (!catalog.empty()) {
                        startSongSession(catalog[selectedSong], selectedDiff, std::max(0.0, now - 1.5), chart, g);
                        prevGameFlubEvents = 0;
                        cachedSectionIdx = 0;
                    }
                    flip();
                    continue;
                }
                // 3. FRET INPUT MODE TOGGLE (TAP MODE / STRUM REQUIRED)
                if (pauseCursor == 3 && ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0)) {
                    g_tapMode.store(!g_tapMode.load());
                    saveUserSettings();
                }
                // 4. AUDIO SYNC OFFSET SLIDER (+/-250ms)
                if (pauseCursor == 4 && ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0)) {
                    int delta = ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) ? 5 : -5;
                    int cur = std::clamp(g_calibMs.load() + delta, -250, 250);
                    g_calibMs.store(cur);
                    saveUserSettings();
                }
                // 5. VIDEO OFFSET (+/-250 ms) : avance d'affichage des notes, visible en direct derriere le menu
                if (pauseCursor == 5 && ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) || stickX != 0)) {
                    int delta = ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) ? 5 : -5;
                    g_videoMs.store(std::clamp(g_videoMs.load() + delta, -250, 250));
                    saveUserSettings();
                }
                // 6. TIMING TOLERANCE (fenetres de jugement, appliquees tout de suite)
                if (pauseCursor == 6 && ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0)) {
                    int delta = ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0) ? 2 : 1;
                    g_timingTolerance.store((g_timingTolerance.load() + delta) % 3);
                    g.toleranceExtra = timingToleranceSec();
                    g.applyHitWindows();
                    saveUserSettings();
                }
                // 7. PRACTICE SECTION
                if (pauseCursor == 7 && !chart.sections.empty()) {
                    int sc = (int)chart.sections.size();
                    if ((pressed & ORBIS_PAD_BUTTON_LEFT) || stickX < 0)  pauseSectionCursor = (pauseSectionCursor - 1 + sc) % sc;
                    if ((pressed & ORBIS_PAD_BUTTON_RIGHT) || stickX > 0) pauseSectionCursor = (pauseSectionCursor + 1) % sc;
                    if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                        double targetSec = std::max(0.0, chart.sections[pauseSectionCursor].time - 1.5);
                        g.seekTo(targetSec);
                        requestSeekSec(targetSec);
                        prevGameFlubEvents = g.flubEvents;
                        cachedSectionIdx = 0;
                        g_tail.store(g_head.load());
                        g_appState.store(STATE_PLAYING);
                        flip();
                        continue;
                    }
                }
                // 8. BOT AUTOPLAY
                if (pauseCursor == 8 && ((pressed & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) || stickX != 0)) {
                    g_botAutoplay.store(!g_botAutoplay.load());
                }
                // Action Confirm
                if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (pauseCursor == 0) {
                        g_tail.store(g_head.load());
                        g_appState.store(STATE_PLAYING);
                    } else if (pauseCursor == 1) {
                        if (!catalog.empty()) {
                            startSongSession(catalog[selectedSong], selectedDiff, 0.0, chart, g);
                            prevGameFlubEvents = 0;
                            cachedSectionIdx = 0;
                        }
                    } else if (pauseCursor == 9) {
                        showDiffModal = false;
                        g_guitarStemMuted.store(false);
                        ensureMenuBackdropVideoOpen(true);
                        g_appState.store(STATE_TRACKLIST);
                        flip();
                        continue;
                    }
                }
            }
        }

        // Calibrage video : a partir d'ici on ne fait plus que dessiner. Les notes sont affichees
        // en avance de video_ms pour compenser le retard de l'ecran (le jugement, plus haut, reste
        // sur le temps audio + calib_ms).
        now += (double)g_videoMs.load() / 1000.0;

        // ====================================================================
        // 1. DIRECT MP4 VIDEO STREAM OR PRE-BAKED 1080P CONCERT STAGE RESTORE
        // ====================================================================
        bool overstrumFlash = (now - g.lastOverstrumTime) >= 0.0 && (now - g.lastOverstrumTime) < 0.12;
        int stageVariant = overstrumFlash ? 2 : (g.spActive ? 1 : 0);

        if (!g_mp4Player.updateAndBlitFullStage(now, fb, g_stageCacheFb[stageVariant],
                                                HORIZON_Y, HIT_Y, TOP_W, BOT_W,
                                                HUD_X, HUD_Y, HUD_W, ODO_Y, ODO_H,
                                                (fretboardTheme == 5))) {
            memcpy(fb, g_stageCacheFb[stageVariant], (size_t)W * H * 4);
        }

        double beatSec = 60.0 / (chart.bpm > 0 ? chart.bpm : 120.0);

        // O(1) Cached Current Song Section Header in Bottom-Right Corner (x = 1468, y = 1012, w = 424, h = 48)
        // Leaves the entire 1920px top of the screen 100% open for centered high-definition synced lyrics!
        const char* secLabel = chart.title.c_str();
        if (!chart.sections.empty()) {
            if (cachedSectionIdx >= chart.sections.size()) cachedSectionIdx = 0;
            while (cachedSectionIdx > 0 && chart.sections[cachedSectionIdx].time > now + 0.5) {
                cachedSectionIdx--;
            }
            while (cachedSectionIdx + 1 < chart.sections.size() && chart.sections[cachedSectionIdx + 1].time <= now + 0.5) {
                cachedSectionIdx++;
            }
            if (chart.sections[cachedSectionIdx].time <= now + 0.5) {
                secLabel = chart.sections[cachedSectionIdx].name.c_str();
            }
        }
        if (state != STATE_PAUSED) {
            drawLiquidGlassBox(fb, 1468, 1012, 424, 48, 12, C(8, 14, 26), g_themeTrimPrimary, 210, 2);
            fillEllipseAA(fb, 1490.0f, 1036.0f, 6.0f, 6.0f, C(56, 189, 248), 255);
            drawTextHD(fb, 1508, 1022, secLabel, C(253, 224, 71), false, 370);

            if (calibToastTimer > 0) {
                calibToastTimer--;
                borderRect(fb, 1468, 962, 424, 42, 2, C(12, 22, 38), g_themeTrimPrimary);
                drawTextHDCentered(fb, 1680, 971, calibToastText, g_themeTrimSecondary, false, 404);
            }
        }

        // ====================================================================
        // 2. SYNCHRONIZED MEASURE LINES & HELD GUITAR STRING GLOW
        // ====================================================================
        int firstBeat = (int)std::floor(now / (beatSec * 0.5));
        int lastBeat = (int)std::ceil((now + highwayDur) / (beatSec * 0.5));
        for (int bIdx = firstBeat; bIdx <= lastBeat; bIdx++) {
            double bt = bIdx * (beatSec * 0.5);
            double fp = 1.0 - (bt - now) / highwayDur;
            if (fp < 0.0 || fp > 1.25) continue;
            int curW = TOP_W + (int)((BOT_W - TOP_W) * fp);
            int curX0 = (W - curW) / 2;
            int curY = HORIZON_Y + (int)((HIT_Y - HORIZON_Y) * fp);
            if (bIdx % 8 == 0) {
                hlineAlpha(fb, curX0, curX0 + curW, curY, 3, C(210, 218, 230), 140);
            } else if (bIdx % 2 == 0) {
                hlineAlpha(fb, curX0, curX0 + curW, curY, 2, C(148, 163, 184), 85);
            } else {
                hlineAlpha(fb, curX0, curX0 + curW, curY, 1, C(100, 116, 139), 45);
            }
        }

        // Highlight only held guitar strings (unpressed strings are already in g_stageCacheFb)
        if (held != 0) {
            for (int y = HORIZON_Y; y < H; y++) {
                double p = (double)(y - HORIZON_Y) / (double)(HIT_Y - HORIZON_Y);
                int curW = TOP_W + (int)((BOT_W - TOP_W) * p);
                int curX0 = (W - curW) / 2;
                float laneW = (float)curW / 5.0f;
                uint32_t* row = fb + (size_t)y * W;
                for (int l = 0; l < 5; l++) {
                    if ((held >> l) & 1) {
                        int sx = curX0 + (int)((l + 0.5f) * laneW);
                        row[sx] = bright[l];
                        if (p > 0.45 && sx + 1 < W) row[sx + 1] = bright[l];
                    }
                }
            }
        }

        // ====================================================================
        // 3. PERSPECTIVE SUSTAIN TAILS, 3D FRET RECEPTORS, 3D NOTE GEMS & FLAMES
        // ====================================================================
        int activeLanesForDiff = (selectedDiff == 0) ? 3 : (selectedDiff == 1) ? 4 : 5;
        int hitX0 = (W - BOT_W) / 2;
        float hitLaneW = (float)BOT_W / 5.0f;

        // Horizontal Brushed-Chrome Strikeline Crossbar connecting all 5 receptors at the back (matches gems_2c24bf1c.jpg)
        int barY = HIT_Y - 14;
        hline(fb, hitX0 + 8, hitX0 + BOT_W - 8, barY - 3, 2, C(24, 30, 42));
        hline(fb, hitX0 + 8, hitX0 + BOT_W - 8, barY - 1, 2, C(226, 232, 240));
        hline(fb, hitX0 + 8, hitX0 + BOT_W - 8, barY + 1, 2, C(120, 132, 148));
        hline(fb, hitX0 + 8, hitX0 + BOT_W - 8, barY + 3, 2, C(16, 20, 28));

        // Pass A: Sustain Ribbons (with Whammy Sinusoidal Wiggle, Wide Fretboard Illumination & Plasma Core)
        bool activeSustainLane[5] = {false, false, false, false, false};
        for (size_t i = g.first; i < chart.notes.size(); i++) {
            const Note& n = chart.notes[i];
            double dt = n.time - now;
            if (dt > highwayDur + 0.05) break;
            if (n.sustain <= 0.0) continue;
            if (n.hit && !n.sustainActive && (now > n.time + n.sustain)) continue;

            double np = 1.0 - dt / highwayDur;
            double startP = n.hit ? 1.0 : std::max(0.0, np);
            double endP = std::max(0.0, 1.0 - ((n.time + n.sustain) - now) / highwayDur);
            if (startP <= endP) continue;

            int y1 = std::min(H - 1, HORIZON_Y + (int)((HIT_Y - HORIZON_Y) * startP));
            int y2 = std::max(HORIZON_Y, HORIZON_Y + (int)((HIT_Y - HORIZON_Y) * endP));

            for (int l = 0; l < 5; l++) {
                if (!(n.mask & (1 << l))) continue;
                bool deadTail = n.missed || (n.hit && !n.sustainActive);
                bool activelyHeldTail = n.hit && n.sustainActive && !n.missed && (now >= n.time) && (now <= n.time + n.sustain + 0.05);
                if (activelyHeldTail) activeSustainLane[l] = true;

                uint32_t tailOuter  = deadTail ? C(62, 66, 76) : ((g.spActive || n.isStarPower) ? C(14, 165, 233) : col[l]);
                uint32_t tailBright = (g.spActive || n.isStarPower) ? C(186, 248, 255) : bright[l];

                for (int sy = y2; sy < y1; sy++) {
                    double sp = (double)(sy - HORIZON_Y) / (double)(HIT_Y - HORIZON_Y);
                    int sw = TOP_W + (int)((BOT_W - TOP_W) * sp);
                    int sx0 = (W - sw) / 2;
                    float slw = (float)sw / 5.0f;
                    int cx = sx0 + (int)((l + 0.5f) * slw);

                    // Clone Hero / Guitar Hero Whammy Bar Sinusoidal Wiggle on Held Extended Notes (ONLY when whammy is deflected!)
                    if (activelyHeldTail && whammyAmt > 0.02f) {
                        float distFromReceptor = std::clamp(1.0f - (float)sp, 0.0f, 1.0f);
                        float pinEnv = fastSin(distFromReceptor * 3.14159265f * 0.85f);
                        float vibRate = 34.0f + whammyAmt * 24.0f;
                        float wiggleWave = fastSin((float)sy * 0.072f - (float)now * vibRate);
                        float whammyAmpPx = (whammyAmt * 0.30f) * slw * pinEnv;
                        cx += (int)(wiggleWave * whammyAmpPx);
                    }

                    float widthScale = activelyHeldTail ? (0.225f + whammyAmt * 0.065f) : 0.145f;
                    int halfW = std::max(4, (int)(slw * widthScale));
                    int coreW = std::max(2, activelyHeldTail ? (int)(halfW * 0.62f) : (int)(halfW * 0.38f));

                    // Rounded tip tapering at the top end of the sustain tail (y2..y2+10)
                    if (sy - y2 < 10) {
                        float tipScale = (float)std::sqrt((float)(sy - y2 + 1) / 10.0f);
                        halfW = std::max(2, (int)(halfW * tipScale));
                        coreW = std::max(1, (int)(coreW * tipScale));
                    }

                    uint32_t* row = fb + (size_t)sy * W;
                    if (deadTail) {
                        for (int px = std::max(0, cx - halfW); px < std::min(W, cx + halfW); px++) {
                            row[px] = lerpCol(row[px], tailOuter, 120);
                        }
                    } else if (activelyHeldTail) {
                        // Layer 1: Wide Real-Time Fretboard Illumination Pool around Held Extended Note
                        int glowW = std::max(halfW + 12, (int)(halfW * (3.1f + whammyAmt * 0.8f)));
                        float invGlowSpan = 1.0f / (float)std::max(1, glowW - halfW);
                        for (int px = std::max(0, cx - glowW); px < std::min(W, cx + glowW); px++) {
                            int dist = std::abs(px - cx);
                            if (dist >= halfW) {
                                float normG = (float)(glowW - dist) * invGlowSpan;
                                int a = (int)(normG * normG * 195.0f);
                                row[px] = lerpCol(row[px], tailBright, a);
                            }
                        }
                        // Layer 2: Dual-Harmonic Traveling Energy Wave along the Sustain Ribbon
                        float wave1 = fastSin((float)sy * 0.085f - (float)now * 44.0f);
                        float wave2 = fastCos((float)sy * 0.140f - (float)now * 68.0f);
                        float energy = 0.5f + 0.35f * wave1 + 0.15f * wave2;
                        uint32_t sheathCol = lerpCol(tailOuter, tailBright, 175 + (int)(energy * 80.0f));
                        float invHalfW = 1.0f / (float)std::max(1, halfW);
                        for (int px = std::max(0, cx - halfW); px < std::min(W, cx + halfW); px++) {
                            float edgeDist = (float)std::abs(px - cx) * invHalfW;
                            row[px] = lerpCol(sheathCol, C(255, 255, 255), (int)((1.0f - edgeDist) * 205.0f));
                        }
                        // Layer 3: Overdriven White-Hot Plasma Core Filament
                        for (int px = std::max(0, cx - coreW); px < std::min(W, cx + coreW); px++) {
                            row[px] = C(255, 255, 255);
                        }
                    } else {
                        // Approaching Sustain Note: Soft Fretboard Glow + Beveled Neon Ribbon + Bright White Filament
                        int glowW = std::max(halfW + 6, (int)(halfW * 1.85f));
                        for (int px = std::max(0, cx - glowW); px < std::min(W, cx + glowW); px++) {
                            int dist = std::abs(px - cx);
                            if (dist >= halfW) {
                                int a = ((glowW - dist) * 95) / std::max(1, glowW - halfW);
                                row[px] = lerpCol(row[px], tailOuter, a);
                            }
                        }
                        float invHalfW = 1.0f / (float)std::max(1, halfW);
                        for (int px = std::max(0, cx - halfW); px < std::min(W, cx + halfW); px++) {
                            float edgeDist = (float)std::abs(px - cx) * invHalfW;
                            row[px] = lerpCol(tailOuter, tailBright, (int)((1.0f - edgeDist) * 140.0f));
                        }
                        for (int px = std::max(0, cx - coreW); px < std::min(W, cx + coreW); px++) {
                            row[px] = C(255, 255, 255);
                        }
                    }
                }
            }
        }

        // Render the 5 3D Fret Receptors at HIT_Y (matches gems_2c24bf1c.jpg: unpressed dome, pressed 3D turret, or glowing sustain bowl)
        for (int l = 0; l < 5; l++) {
            float rxCenter = hitX0 + (l + 0.5f) * hitLaneW;
            bool isHeld = ((held >> l) & 1) != 0;
            bool laneEnabled = (l < activeLanesForDiff);
            double flameAge = now - g.laneFlameTime[l];
            bool isSustainedOrHit = activeSustainLane[l] || (flameAge >= 0.0 && flameAge <= 0.18);
            float radX = hitLaneW * 0.465f;
            float radY = radX * 0.425f;
            drawCloneHeroReceptor(fb, rxCenter, (float)HIT_Y, radX, radY, col[l], bright[l], isHeld, laneEnabled, isSustainedOrHit);
        }

        // Pass B: 3D Note Gems (Strum, HOPO, Star Power Stars, 3D Cylindrical Open Bars, & Missed Pass-Through)
        for (size_t i = g.first; i < chart.notes.size(); i++) {
            const Note& n = chart.notes[i];
            double dt = n.time - now;
            if (dt > highwayDur + 0.05) break;
            if (n.hit) continue;
            if (dt < -0.22) continue;

            double np = 1.0 - dt / highwayDur;
            if (np < 0.0 || np > 1.22) continue;

            int curW = TOP_W + (int)((BOT_W - TOP_W) * np);
            int curX0 = (W - curW) / 2;
            int curY = HORIZON_Y + (int)((HIT_Y - HORIZON_Y) * np);
            float laneW = (float)curW / 5.0f;

            if (n.mask & 32) {
                drawOpenNoteBar3D(fb, curX0, curW, curY, np, n.isStarPower || g.spActive, n.missed);
            } else {
                float gemRx = std::max(10.0f, laneW * 0.385f);
                float gemRy = std::max(6.0f, gemRx * 0.515f);
                for (int l = 0; l < 5; l++) {
                    if (!(n.mask & (1 << l))) continue;
                    float nx = curX0 + (l + 0.5f) * laneW;
                    uint32_t gemCol = g.spActive ? C(56, 189, 248) : col[l];
                    drawCloneHeroGem(fb, nx, (float)curY, gemRx, gemRy, gemCol, n.isHopo, n.isStarPower || g.spActive, n.missed);
                }
            }
        }

        // Pass C: Receptor Hit Flame Plumes (0.38s upward-shooting burst) & Sustain Active Electric Cyan Star Sparks
        for (int l = 0; l < 5; l++) {
            float rxCenter = hitX0 + (l + 0.5f) * hitLaneW;
            if (activeSustainLane[l]) {
                drawSustainActiveFlare(fb, rxCenter, (float)HIT_Y, now, g.spActive, col[l], bright[l], whammyAmt);
            }
            double flameAge = now - g.laneFlameTime[l];
            if (flameAge >= 0.0 && flameAge <= 0.38) {
                drawReceptorHitFlame(fb, rxCenter, (float)HIT_Y, flameAge, g.spActive, col[l], bright[l], now, l);
            }
        }

        // ====================================================================
        // 5. REDESIGNED CLONE HERO SCORE, STAR POWER & COMBO ODOMETER BOX HUD & LYRICS
        // ====================================================================
        if (state != STATE_PAUSED) {
            drawCloneHeroScoreBoxHUD(fb, g, chart, now);
            drawGameplayLyrics(fb, chart, now);

            // Post-Song Stadium Crowd Cheering Finale Banner (before transitioning to Gig Summary)
            if (songOutroFrames > 0) {
                int bannerW = 880, bannerH = 172;
                int bx = (W - bannerW) / 2, by = 316;
                drawLiquidGlassModal(fb, bx, by, bannerW, bannerH, C(253, 224, 71), g_themeTrimPrimary);
                bool fc = (g.notesHit > 0 && g.misses == 0 && g.overstrums == 0);
                drawTextHDCentered(fb, W / 2, by + 26, fc ? "FULL COMBO! CROWD GOES WILD!" : "SONG COMPLETE!", C(253, 224, 71), true, bannerW - 48);
                drawTextHDCentered(fb, W / 2, by + 92, "STADIUM OVATION  •  PREPARING GIG SUMMARY...", C(241, 245, 249), false, bannerW - 48);
                drawTextHDCentered(fb, W / 2, by + 126, "PRESS [X] TO CONTINUE", g_themeTrimPrimary, false, bannerW - 48);
            }

            // R1 Skip Intro Prompt (When > 3.0s until next note)
            for (size_t i = g.first; i < chart.notes.size(); i++) {
                if (!chart.notes[i].hit && !chart.notes[i].missed && chart.notes[i].time > now) {
                    if (chart.notes[i].time - now > 3.0) {
                        drawLiquidGlassBox(fb, W / 2 - 245, 216, 490, 48, 16, C(12, 20, 38), g_themeTrimPrimary, 165, 2);
                        drawTextHDCentered(fb, W / 2, 226, "PRESS R1 TO SKIP INTRO", g_themeTrimPrimary, false, 450);
                    }
                    break;
                }
            }
        }

        // ====================================================================
        // MACOS 26/27 SPATIAL LIQUID GLASS PAUSE STUDIO (STATE_PAUSED)
        // ====================================================================
        if (state == STATE_PAUSED) {
            // Spatial backdrop dim tinted with user's active theme so in-game 3D highway sits cleanly behind frosted glass
            uint32_t dimTint = lerpCol(g_themeBgPrimary, C(3, 6, 14), 175);
            rectAlpha(fb, 0, 0, W, H, dimTint, 224);

            uint32_t themeGlassBase = lerpCol(g_themeBgSecondary, C(10, 18, 36), 115);
            uint32_t themeCardFill  = lerpCol(g_themeBgSecondary, C(14, 24, 46), 120);

            // macOS 26/27 Translucent Frosted Glass Modal (1500 x 884 centered)
            const int pmX = 210;
            const int pmY = 88;
            const int pmW = 1500;
            const int pmH = 884;

            drawLiquidGlassModal(fb, pmX, pmY, pmW, pmH, g_themeTrimPrimary, g_themeTrimSecondary, themeGlassBase);

            // Top Floating Session Header Glass Card (y = pmY + 20 .. pmY + 144)
            drawLiquidGlassBox(fb, pmX + 26, pmY + 20, pmW - 52, 124, 18, themeCardFill, g_themeTrimPrimary, 215, 2);
            rectAlpha(fb, pmX + 52, pmY + 23, pmW - 104, 2, C(255, 255, 255), 175);
            // Pulsing Theme Accent Live Indicator Orb + Outer Halo
            fillEllipseAA(fb, (float)(pmX + 56), (float)(pmY + 48), 11.0f, 11.0f, g_themeTrimPrimary, 80);
            fillEllipseAA(fb, (float)(pmX + 56), (float)(pmY + 48), 6.0f, 6.0f, C(255, 255, 255), 255);
            drawTextHD(fb, pmX + 76, pmY + 32, "STUDIO SESSION PAUSED", g_themeTrimPrimary, true, 760);
            char pauseSongInfo[256];
            snprintf(pauseSongInfo, sizeof(pauseSongInfo), "%s  —  %s", chart.title.c_str(), chart.artist.c_str());
            drawTextHD(fb, pmX + 52, pmY + 76, pauseSongInfo, g_themeFontPrimary, false, 880);

            // Difficulty & Background Preset Glass Capsule on Top-Right (widened to 440px)
            const int capW = 440;
            drawLiquidGlassBox(fb, pmX + pmW - capW - 26, pmY + 32, capW, 58, 16,
                               lerpCol(g_themeBgPrimary, C(12, 20, 38), 135), diffCols[selectedDiff], 225, 2);
            char diffAndBgBuf[128];
            const char* rawBg = g_mp4Player.getActiveBackdropName();
            char cleanBg[64];
            snprintf(cleanBg, sizeof(cleanBg), "%s", rawBg);
            size_t bgLen = strlen(cleanBg);
            if (bgLen > 4 && strcmp(cleanBg + bgLen - 4, ".mp4") == 0) {
                cleanBg[bgLen - 4] = '\0';
            }
            snprintf(diffAndBgBuf, sizeof(diffAndBgBuf), "%s  •  BG: %s", diffNames[selectedDiff], cleanBg);
            drawTextHDCentered(fb, pmX + pmW - 26 - capW / 2, pmY + 47, diffAndBgBuf, diffCols[selectedDiff], false, capW - 24);

            // Live Glowing Song Timeline Conduit inside Header (y = pmY + 116)
            double totalSongDur = chart.notes.empty() ? 180.0 : std::max(10.0, chart.notes.back().time + chart.notes.back().sustain);
            int songPct = std::clamp((int)(( std::max(0.0, now) / totalSongDur ) * 100.0), 0, 100);
            int progX = pmX + 52, progY = pmY + 116, progW = pmW - 330, progH = 16;
            drawLiquidGlassBox(fb, progX, progY, progW, progH, 8, C(6, 12, 24), C(64, 96, 145), 205, 1);
            int progFill = ((progW - 6) * songPct) / 100;
            if (progFill > 0) {
                drawLiquidGlassBox(fb, progX + 3, progY + 3, std::max(8, progFill), progH - 6, 5, g_themeTrimPrimary, C(255, 255, 255), 245, 1);
            }

            char progTimeBuf[64];
            snprintf(progTimeBuf, sizeof(progTimeBuf), "%s / %s (%d%%)",
                     formatTimeMMSS(std::max(0.0, now)).c_str(),
                     formatTimeMMSS(totalSongDur).c_str(), songPct);
            drawTextHDRight(fb, pmX + pmW - 52, pmY + 108, progTimeBuf, g_themeTrimSecondary, false, 240);

            // Left Column (pmX + 34 .. pmX + 834): 8 macOS 26/27 Liquid Glass Action Capsules with Right Value Badges
            const char* itemLabels[10] = {
                "RESUME PERFORMANCE",
                "RESTART SONG FROM INTRO",
                "DIFFICULTY LEVEL",
                "FRET INPUT MODE",
                "AUDIO CALIBRATION",
                "VIDEO CALIBRATION",
                "TIMING TOLERANCE",
                "PRACTICE SECTION",
                "BOT AUTOPLAY",
                "QUIT TO SETLIST BROWSER"
            };

            std::string valDiff = std::string("< ") + diffNames[selectedDiff] + " >";
            std::string valMode = g_tapMode.load() ? "< TAP MODE (NO STRUM) >" : "< STRUM REQUIRED >";
            char valCalib[48];
            snprintf(valCalib, sizeof(valCalib), "< %+d ms >", g_calibMs.load());
            std::string valTol = std::string("< ") + timingToleranceName() + " >";
            char valVideo[48];
            snprintf(valVideo, sizeof(valVideo), "< %+d ms >", g_videoMs.load());
            std::string valSec = "< FULL SONG >";
            if (!chart.sections.empty()) {
                if (pauseSectionCursor >= (int)chart.sections.size()) pauseSectionCursor = 0;
                const Section& s = chart.sections[pauseSectionCursor];
                valSec = "< [" + formatTimeMMSS(s.time) + "] " + s.name + " >";
            }
            std::string valBot = g_botAutoplay.load() ? "< ON >" : "< OFF >";

            const char* itemBadges[10] = {
                "PLAY",
                "REPLAY",
                valDiff.c_str(),
                valMode.c_str(),
                valCalib,
                valVideo,
                valTol.c_str(),
                valSec.c_str(),
                valBot.c_str(),
                "EXIT"
            };

            for (int i = 0; i < 10; i++) {
                int bx = pmX + 34;
                int by = pmY + 158 + i * 68;
                int bw = 800;
                int bh = 60;
                bool sel = (i == pauseCursor);
                if (sel) {
                    drawSlantedButton(fb, bx, by, bw, bh, 0.14f, C(250, 250, 252), g_themeTrimPrimary, 3);
                    drawLiquidGlassBox(fb, bx + 14, by + 12, 10, bh - 24, 5, g_themeTrimPrimary, C(255, 255, 255), 245, 1);
                    drawTextHD(fb, bx + 38, by + 20, itemLabels[i], C(12, 18, 30), false, 410);
                    drawLiquidGlassBox(fb, bx + bw - 332, by + 11, 316, bh - 22, 12,
                                       lerpCol(g_themeBgPrimary, C(10, 18, 34), 120), g_themeTrimPrimary, 235, 2);
                    drawTextHDCentered(fb, bx + bw - 174, by + 20, itemBadges[i], g_themeTrimPrimary, false, 296);
                } else {
                    drawSlantedButton(fb, bx, by, bw, bh, 0.14f,
                                      themeCardFill, lerpCol(g_themeTrimSecondary, C(64, 92, 138), 140), 2);
                    drawTextHD(fb, bx + 34, by + 20, itemLabels[i], g_themeFontPrimary, false, 410);
                    drawLiquidGlassBox(fb, bx + bw - 332, by + 12, 316, bh - 24, 12,
                                       lerpCol(g_themeBgPrimary, C(6, 12, 24), 160), C(56, 82, 120), 190, 1);
                    drawTextHDCentered(fb, bx + bw - 174, by + 20, itemBadges[i], g_themeFontSecondary, false, 296);
                }
            }

            // Right Column (pmX + 862 .. pmX + pmW - 34): 4 Colorful Liquid Glass Live Telemetry Bento Cards
            int statX = pmX + 862;
            int statW = 604;
            int totalJudged = g.notesHit + g.misses;
            int accPct = (totalJudged > 0) ? (g.notesHit * 100) / totalJudged : 100;
            int curStars = g.getStarRating();

            char scBuf[32], streakBuf[64], accBuf[64], spBuf[64];
            formatCommaScoreBuf(g.score, scBuf, sizeof(scBuf));
            snprintf(streakBuf, sizeof(streakBuf), "%d STREAK  •  %dx MULTIPLIER", g.combo, g.mult());
            snprintf(accBuf, sizeof(accBuf), "%d%%  (%d / %d NOTES HIT)", accPct, g.notesHit, totalJudged);
            snprintf(spBuf, sizeof(spBuf), "%d / 5 STARS  •  OVERDRIVE: %d%%", curStars, (int)g.starPower);

            const char* cardTitles[4] = {
                "LIVE GIG SCORE",
                "COMBO STREAK & MULTIPLIER",
                "PRECISION & NOTE ACCURACY",
                "STAR RATING & STAR POWER"
            };
            const char* cardValues[4] = { scBuf, streakBuf, accBuf, spBuf };
            const uint32_t cardAccents[4] = {
                C(253, 224, 71),
                C(192, 132, 252),
                (accPct >= 95) ? C(52, 211, 153) : C(250, 204, 21),
                g_themeTrimPrimary
            };

            for (int c = 0; c < 4; c++) {
                int cy = pmY + 158 + c * 158;
                int ch = 142;
                drawLiquidGlassBox(fb, statX, cy, statW, ch, 18, themeCardFill, cardAccents[c], 198, 2);
                rectAlpha(fb, statX + 24, cy + 3, statW - 48, 2, C(255, 255, 255), 165);
                drawLiquidGlassBox(fb, statX + 14, cy + 18, 10, ch - 36, 5, cardAccents[c], C(255, 255, 255), 245, 1);
                drawTextHD(fb, statX + 40, cy + 18, cardTitles[c], g_themeFontSecondary, false, statW - 64);
                drawTextHD(fb, statX + 40, cy + 56, cardValues[c], cardAccents[c], (c == 0), statW - 64);

                // Card 0: Live 5-Star Mini Gold Star Emblems on the right side of Score Card
                if (c == 0) {
                    for (int s = 0; s < 5; s++) {
                        int sx = statX + statW - 216 + s * 42;
                        int sy = cy + 72;
                        if (s < curStars) {
                            drawGoldStarEmblemScaled(fb, sx, sy, 0.32f, 1.0, C(234, 179, 8), C(253, 224, 71), C(20, 26, 38));
                        } else {
                            drawGoldStarEmblemScaled(fb, sx, sy, 0.30f, 0.0, C(55, 68, 92), C(30, 41, 59), C(15, 23, 42));
                        }
                    }
                } else {
                    // Glowing progress meter bar inside cards 1, 2 & 3 (Multiplier Pips, Accuracy, Star Power)
                    int mPct = (c == 1) ? (g.multiplierPips() * 10) : ((c == 2) ? accPct : (int)g.starPower);
                    int mBarX = statX + 40, mBarY = cy + 108, mBarW = statW - 68, mBarH = 14;
                    drawLiquidGlassBox(fb, mBarX, mBarY, mBarW, mBarH, 7, C(6, 12, 22), C(52, 76, 112), 205, 1);
                    int mFill = ((mBarW - 4) * std::clamp(mPct, 0, 100)) / 100;
                    if (mFill > 0) {
                        drawLiquidGlassBox(fb, mBarX + 2, mBarY + 2, std::max(6, mFill), mBarH - 4, 5, cardAccents[c], C(255, 255, 255), 240, 1);
                    }
                }
            }

            // Bottom Pause Footer Capsule inside Liquid Glass Modal
            drawLiquidGlassBox(fb, pmX + 26, pmY + pmH - 72, pmW - 52, 52, 16, themeGlassBase, g_themeTrimPrimary, 205, 2);
            drawTextHDCentered(fb, W / 2, pmY + pmH - 60,
                               "[X] CONFIRM     [LEFT/RIGHT] ADJUST     [SQUARE] SWITCH BG VIDEO     [OPTIONS] RESUME",
                               g_themeTrimSecondary, false, pmW - 90);
        }

        flip();
    }
}

