// Themes de notes : notes et boutons de frettes charges depuis /data/GH/themes/<nom>/
//
// Format des packs de themes PC (Frets on Fire / FoFiX / Phase Shift) :
//   notes.png       : 5 colonnes (vert, rouge, jaune, bleu, orange) x 5 lignes
//                     0 = note a gratter, 1 = HOPO, 2 = Star Power, 3 = Star Power HOPO,
//                     4 = notes pendant la Star Power active (colonne 0 = a gratter, 1 = HOPO)
//   fretbuttons.png : 5 colonnes x 3 lignes (0 = repos, 1 = appuye, 2 = touche / note tenue)
//
// Les images ne sont jamais incluses dans le jeu : chaque joueur depose ses packs sur sa PS4.
// Chaque planche est convertie une fois en alpha premultiplie avec 3 niveaux de reduction (1, 1/2, 1/4),
// puis dessinee avec un filtrage bilineaire dans le niveau le plus proche : nette de pres comme au loin.
#pragma once
#include <dirent.h>
#include <string>
#include <vector>

static const char* NOTE_THEMES_DIR = "/data/GH/themes";

struct ThemeSheet {
    int w[3] = {0, 0, 0}, h[3] = {0, 0, 0};
    std::vector<uint32_t> px[3];   // (255 - alpha) << 24 | couleur premultipliee, comme les sprites des notes
    bool ok() const { return !px[0].empty(); }
};

struct NoteTheme {
    std::string name;      // nom du dossier
    bool loaded = false;
    ThemeSheet notes, frets;
    ThemeSheet sideBars, centerLines;              // rails et cordes de la piste (facultatifs)
    ThemeSheet bpmMeasure, bpmBeat, bpmHalf;       // barres de mesure, de temps et de demi-temps (facultatives)
    float sideBarsEdge = 0.026f;                   // largeur d'un rail dans side_bars.png (fraction de la largeur)
    ThemeSheet rockFace[3];                        // jauge de rock : rock_low / rock_med / rock_hi.png (facultatives)
    ThemeSheet rockNeedle;                         // aiguille : rock_arr.png (pivot au centre de l'image)
    ThemeSheet spLight;                            // splight.png : lampe Star Power (eteinte, chargee, active)
    ThemeSheet multHousing, multTubes;             // rockmeter.png (boitier) et mult.png (x1..x4, puis x2..x8 en Star Power)
    ThemeSheet flameAnim;                          // hitflamesanimation.png : 13 images de flamme sur fond noir
    ThemeSheet tail[7], tailEnd[7];                // tails/tailN.png et tailEN.png : 0 ratee, 1..5 cordes, 6 Star Power
};

static std::vector<std::string> g_noteThemeNames;   // dossiers trouves dans /data/GH/themes
static std::string g_noteThemeSelected;             // "" = rendu Studio (dessine par le jeu)
static NoteTheme g_noteTheme;                        // theme charge (si g_noteThemeSelected n'est pas vide)
static int g_themeGemLaneHint = 0;                   // corde de la note en cours de dessin (Star Power active)

static bool themeFileExists(const std::string& p) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

static void scanNoteThemes() {
    g_noteThemeNames.clear();
    DIR* d = opendir(NOTE_THEMES_DIR);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
        if (e->d_name[0] == '.') continue;
        std::string base = std::string(NOTE_THEMES_DIR) + "/" + e->d_name;
        if (themeFileExists(base + "/notes.png") || themeFileExists(base + "/fretbuttons.png"))
            g_noteThemeNames.push_back(e->d_name);
    }
    closedir(d);
    std::sort(g_noteThemeNames.begin(), g_noteThemeNames.end());
}

// Charge une planche PNG en alpha premultiplie + 2 niveaux reduits par moyenne 2x2
static bool loadThemeSheet(const std::string& path, ThemeSheet& out) {
    int w = 0, h = 0, ch = 0;
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &ch, 4);
    if (!data) return false;
    out.w[0] = w; out.h[0] = h;
    out.px[0].resize((size_t)w * h);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        unsigned a = data[i * 4 + 3];
        unsigned r = data[i * 4] * a / 255, g = data[i * 4 + 1] * a / 255, b = data[i * 4 + 2] * a / 255;
        out.px[0][i] = ((255u - a) << 24) | (r << 16) | (g << 8) | b;
    }
    stbi_image_free(data);
    for (int l = 1; l < 3; l++) {
        int pw = out.w[l - 1], ph = out.h[l - 1];
        int nw = std::max(1, pw / 2), nh = std::max(1, ph / 2);
        out.w[l] = nw; out.h[l] = nh;
        out.px[l].resize((size_t)nw * nh);
        const std::vector<uint32_t>& s = out.px[l - 1];
        for (int y = 0; y < nh; y++) {
            for (int x = 0; x < nw; x++) {
                unsigned sa = 0, sr = 0, sg = 0, sb = 0;
                for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
                    uint32_t p = s[(size_t)std::min(ph - 1, 2 * y + j) * pw + std::min(pw - 1, 2 * x + i)];
                    sa += p >> 24; sr += (p >> 16) & 0xFF; sg += (p >> 8) & 0xFF; sb += p & 0xFF;
                }
                out.px[l][(size_t)y * nw + x] = ((sa / 4) << 24) | ((sr / 4) << 16) | ((sg / 4) << 8) | (sb / 4);
            }
        }
    }
    return true;
}

// Selectionne un theme ("" = Studio). Renvoie faux si le dossier n'a aucune planche lisible.
static bool selectNoteTheme(const std::string& name) {
    g_noteTheme = NoteTheme();
    g_noteThemeSelected = name;
    if (name.empty()) return true;
    std::string base = std::string(NOTE_THEMES_DIR) + "/" + name;
    g_noteTheme.name = name;
    bool n = loadThemeSheet(base + "/notes.png", g_noteTheme.notes);
    bool f = loadThemeSheet(base + "/fretbuttons.png", g_noteTheme.frets);
    bool sb = loadThemeSheet(base + "/side_bars.png", g_noteTheme.sideBars);
    bool cl = loadThemeSheet(base + "/center_lines.png", g_noteTheme.centerLines);
    loadThemeSheet(base + "/bpm_measure.png", g_noteTheme.bpmMeasure);
    loadThemeSheet(base + "/bpm_beat.png", g_noteTheme.bpmBeat);
    loadThemeSheet(base + "/bpm_halfbeat.png", g_noteTheme.bpmHalf);
    loadThemeSheet(base + "/rock_low.png", g_noteTheme.rockFace[0]);
    loadThemeSheet(base + "/rock_med.png", g_noteTheme.rockFace[1]);
    loadThemeSheet(base + "/rock_hi.png", g_noteTheme.rockFace[2]);
    loadThemeSheet(base + "/rock_arr.png", g_noteTheme.rockNeedle);
    loadThemeSheet(base + "/splight.png", g_noteTheme.spLight);
    loadThemeSheet(base + "/rockmeter.png", g_noteTheme.multHousing);
    loadThemeSheet(base + "/mult.png", g_noteTheme.multTubes);
    loadThemeSheet(base + "/hitflamesanimation.png", g_noteTheme.flameAnim);
    for (int i = 0; i < 7; i++) {
        loadThemeSheet(base + "/tails/tail" + std::to_string(i) + ".png", g_noteTheme.tail[i]);
        loadThemeSheet(base + "/tails/taile" + std::to_string(i) + ".png", g_noteTheme.tailEnd[i]);
    }
    // Largeur reelle d'un rail : premiere colonne transparente au milieu de l'image en partant de la gauche
    if (sb) {
        const ThemeSheet& s = g_noteTheme.sideBars;
        const uint32_t* row = s.px[0].data() + (size_t)(s.h[0] / 2) * s.w[0];
        int x = 0;
        while (x < s.w[0] / 3 && (row[x] >> 24) < 250) x++;
        if (x > 0 && x < s.w[0] / 3) g_noteTheme.sideBarsEdge = (float)x / (float)s.w[0];
    }
    g_noteTheme.loaded = n || f || sb || cl;
    if (!g_noteTheme.loaded) { g_noteThemeSelected.clear(); g_noteTheme = NoteTheme(); }
    return g_noteTheme.loaded;
}

// Dessine la case (col, row) d'une grille cols x rows, centree sur (cx, cy), large de dstW pixels.
// grey : 0 = couleurs normales, 1 = grise et assombrie (note ratee, corde desactivee).
static void drawThemeCell(uint32_t* fb, const ThemeSheet& sh, int cols, int rows, int col, int row,
                          float cx, float cy, float dstW, float grey = 0.0f, bool additive = false) {
    if (!sh.ok() || dstW < 2.0f) return;
    float cellW0 = (float)sh.w[0] / cols, cellH0 = (float)sh.h[0] / rows;
    float scale = dstW / cellW0;                         // taille ecran / taille du niveau 0
    int lvl = scale < 0.30f ? 2 : (scale < 0.60f ? 1 : 0);
    const float lvlScale = (float)(1 << lvl);
    const int sw = sh.w[lvl], shh = sh.h[lvl];
    const uint32_t* spr = sh.px[lvl].data();
    float cellW = cellW0 / lvlScale, cellH = cellH0 / lvlScale;
    float sx0 = col * cellW, sy0 = row * cellH;          // coin de la case dans le niveau choisi
    float k = (cellW / dstW);                            // pixels source par pixel ecran
    float dstH = cellH / k;
    int x0 = std::max(0, (int)std::floor(cx - dstW * 0.5f)), x1 = std::min(W - 1, (int)std::ceil(cx + dstW * 0.5f));
    int y0 = std::max(0, (int)std::floor(cy - dstH * 0.5f)), y1 = std::min(H - 1, (int)std::ceil(cy + dstH * 0.5f));
    const int cxMin = (int)std::floor(sx0), cxMax = (int)std::ceil(sx0 + cellW) - 1;
    const int cyMin = (int)std::floor(sy0), cyMax = (int)std::ceil(sy0 + cellH) - 1;
    auto texel = [&](int x, int y) -> uint32_t {
        if (x < cxMin || x > cxMax || y < cyMin || y > cyMax || x >= sw || y >= shh) return 0xFF000000u;
        return spr[(size_t)y * sw + x];
    };
    auto lerp4 = [](uint32_t a, uint32_t b, uint32_t f) -> uint32_t {
        uint32_t ag = (a >> 8) & 0x00FF00FFu, arb = a & 0x00FF00FFu;
        uint32_t bg = (b >> 8) & 0x00FF00FFu, brb = b & 0x00FF00FFu;
        return (((arb * (256 - f) + brb * f) >> 8) & 0x00FF00FFu) | ((ag * (256 - f) + bg * f) & 0xFF00FF00u);
    };
    // Colonnes source pre-calculees une fois pour toute la case (au lieu d'un calcul flottant par pixel)
    static int s_ix[W];
    static uint16_t s_fx[W];
    static bool s_in[W];
    for (int px = x0; px <= x1; px++) {
        float u = sx0 + ((float)px + 0.5f - (cx - dstW * 0.5f)) * k - 0.5f;
        int ix = (int)std::floor(u);
        s_ix[px] = ix;
        s_fx[px] = (uint16_t)((u - ix) * 256.0f);
        s_in[px] = (ix >= cxMin && ix + 1 <= cxMax && ix + 1 < sw);
    }
    for (int py = y0; py <= y1; py++) {
        float v = sy0 + ((float)py + 0.5f - (cy - dstH * 0.5f)) * k - 0.5f;
        int iy = (int)std::floor(v);
        uint32_t fy = (uint32_t)((v - iy) * 256.0f);
        if (iy + 1 < cyMin || iy > cyMax) continue;
        uint32_t* row = fb + (size_t)py * W;
        const bool rowsIn = (iy >= cyMin && iy + 1 <= cyMax && iy + 1 < shh);
        const uint32_t* r0 = spr + (size_t)std::clamp(iy, 0, shh - 1) * sw;
        const uint32_t* r1 = spr + (size_t)std::clamp(iy + 1, 0, shh - 1) * sw;
        for (int px = x0; px <= x1; px++) {
            int ix = s_ix[px];
            uint32_t fx = s_fx[px];
            uint32_t t00, t10, t01, t11;
            if (rowsIn && s_in[px]) { t00 = r0[ix]; t10 = r0[ix + 1]; t01 = r1[ix]; t11 = r1[ix + 1]; }
            else { t00 = texel(ix, iy); t10 = texel(ix + 1, iy); t01 = texel(ix, iy + 1); t11 = texel(ix + 1, iy + 1); }
            if ((t00 & t10 & t01 & t11) >= 0xFF000000u) continue;
            uint32_t sp = lerp4(lerp4(t00, t10, fx), lerp4(t01, t11, fx), fy);
            uint32_t invA = sp >> 24;
            if (invA >= 255) continue;
            if (grey > 0.0f) {
                uint32_t r = (sp >> 16) & 0xFF, g = (sp >> 8) & 0xFF, b = sp & 0xFF;
                uint32_t l = (r * 77 + g * 151 + b * 28) >> 8;
                l = (uint32_t)(l * (1.0f - 0.45f * grey));
                auto mix = [&](uint32_t c) { return (uint32_t)(c + (l - (float)c) * grey); };
                sp = (sp & 0xFF000000u) | (mix(r) << 16) | (mix(g) << 8) | mix(b);
            }
            uint32_t d = row[px];
            if (additive) {   // lumiere ajoutee (images sur fond noir) : chaque canal sature a 255
                uint32_t r = std::min(255u, ((d >> 16) & 0xFF) + ((sp >> 16) & 0xFF));
                uint32_t gg = std::min(255u, ((d >> 8) & 0xFF) + ((sp >> 8) & 0xFF));
                uint32_t b = std::min(255u, (d & 0xFF) + (sp & 0xFF));
                row[px] = 0xFF000000u | (r << 16) | (gg << 8) | b;
                continue;
            }
            uint32_t rb = (((d & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu;
            uint32_t g  = (((d & 0x0000FF00u) * invA) >> 8) & 0x0000FF00u;
            row[px] = (0xFF000000u | (sp & 0x00FFFFFFu)) + (rb | g);
        }
    }
}

// Note a partir du theme. lane : 0..4, ou -1 pour une note pendant la Star Power active (cyan).
static bool themeDrawGem(uint32_t* fb, float cx, float cy, float rx, int lane, bool isHopo, bool isStarPower, bool isMissed) {
    if (!g_noteTheme.loaded || !g_noteTheme.notes.ok()) return false;
    // Nombre de lignes deduit de la forme de la planche (cases carrees) :
    //   5 lignes (themes Guitar Hero) : 0 note, 1 HOPO, 2 Star Power, 3 Star Power HOPO, 4 Star Power active (2 cases)
    //   6 lignes (themes Rock Band)   : 0 note, 1 HOPO, 2 Star Power active, 3 active HOPO, 4 Star Power, 5 Star Power HOPO
    const ThemeSheet& sh = g_noteTheme.notes;
    int rows = std::max(1, (int)std::lround((double)sh.h[0] * 5.0 / sh.w[0]));
    int col, row;
    if (rows >= 6) {
        // Star Power active : une case par couleur ; la vraie couleur vient de g_themeGemLaneHint
        int l = lane >= 0 ? lane : std::clamp(g_themeGemLaneHint, 0, 4);
        if (lane < 0)         row = isHopo ? 3 : 2;
        else if (isStarPower) row = isHopo ? 5 : 4;
        else                  row = isHopo ? 1 : 0;
        col = l;
    } else if (lane < 0) { col = isHopo ? 1 : 0; row = std::min(4, rows - 1); }
    else                 { col = lane; row = std::min(rows - 1, isStarPower ? (isHopo ? 3 : 2) : (isHopo ? 1 : 0)); }
    // La note du theme occupe ~87 % de sa case : la case fait 2,5 rayons de large
    drawThemeCell(fb, sh, 5, rows, col, row, cx, cy, rx * 2.5f, isMissed ? 1.0f : 0.0f);
    return true;
}

// Bouton de frette a partir du theme
static bool themeDrawFret(uint32_t* fb, float cx, float cy, float rx, int lane, bool isHeld, bool laneEnabled, bool isHit) {
    if (!g_noteTheme.loaded || !g_noteTheme.frets.ok() || lane < 0 || lane > 4) return false;
    int row = !laneEnabled ? 0 : (isHeld ? 1 : (isHit ? 2 : 0));
    // rx = 0,465 x largeur de corde ; la case du bouton fait la largeur de la corde
    drawThemeCell(fb, g_noteTheme.frets, 5, 3, lane, row, cx, cy, rx / 0.465f, laneEnabled ? 0.0f : 0.85f);
    return true;
}

// Pixel premultiplie (format des planches) melange dans le fond, avec une opacite supplementaire (0..256)
static inline void themeBlend(uint32_t& d, uint32_t sp, int extraAlpha256) {
    uint32_t a = 255u - (sp >> 24);
    if (a == 0) return;
    if (extraAlpha256 < 256) {
        // reduit couleur premultipliee et opacite dans la meme proportion
        uint32_t rb = (((sp & 0x00FF00FFu) * (uint32_t)extraAlpha256) >> 8) & 0x00FF00FFu;
        uint32_t g  = (((sp & 0x0000FF00u) * (uint32_t)extraAlpha256) >> 8) & 0x0000FF00u;
        sp = rb | g; a = (a * (uint32_t)extraAlpha256) >> 8;
    }
    uint32_t inv = 255u - a;
    uint32_t rb = (((d & 0x00FF00FFu) * inv) >> 8) & 0x00FF00FFu;
    uint32_t g  = (((d & 0x0000FF00u) * inv) >> 8) & 0x0000FF00u;
    d = 0xFF000000u | ((sp & 0x00FFFFFFu) + (rb | g));
}

// Echantillon bilineaire du niveau 0 d'une planche (u, v dans 0..1)
static inline uint32_t themeSample(const ThemeSheet& s, float u, float v) {
    const int w = s.w[0], h = s.h[0];
    float x = std::clamp(u, 0.0f, 1.0f) * (w - 1), y = std::clamp(v, 0.0f, 1.0f) * (h - 1);
    int ix = std::min((int)x, w - 2 < 0 ? 0 : w - 2), iy = std::min((int)y, h - 2 < 0 ? 0 : h - 2);
    uint32_t fx = (uint32_t)((x - ix) * 256.0f), fy = (uint32_t)((y - iy) * 256.0f);
    const uint32_t* p0 = s.px[0].data() + (size_t)iy * w;
    const uint32_t* p1 = p0 + (h > 1 ? w : 0);
    int ix1 = w > 1 ? ix + 1 : ix;
    auto lerp4 = [](uint32_t a, uint32_t b, uint32_t f) -> uint32_t {
        uint32_t ag = (a >> 8) & 0x00FF00FFu, arb = a & 0x00FF00FFu;
        uint32_t bg = (b >> 8) & 0x00FF00FFu, brb = b & 0x00FF00FFu;
        return (((arb * (256 - f) + brb * f) >> 8) & 0x00FF00FFu) | ((ag * (256 - f) + bg * f) & 0xFF00FF00u);
    };
    return lerp4(lerp4(p0[ix], p0[ix1], fx), lerp4(p1[ix], p1[ix1], fx), fy);
}

// Une ligne de la piste (y) couverte par une planche etiree de xl a xr ; v = position verticale dans l'image.
// fade256 : fondu vers l'horizon (comme la piste).
static void themeDrawRowStrip(uint32_t* fb, const ThemeSheet& s, int y, float xl, float xr, float v, int fade256) {
    if (!s.ok() || xr - xl < 2.0f || (unsigned)y >= (unsigned)H) return;
    uint32_t* row = fb + (size_t)y * W;
    int a = std::max(0, (int)std::floor(xl)), b = std::min(W - 1, (int)std::ceil(xr));
    float inv = 1.0f / (xr - xl);
    for (int px = a; px <= b; px++) {
        float u = ((float)px + 0.5f - xl) * inv;
        if (u < 0.0f || u > 1.0f) continue;
        themeBlend(row[px], themeSample(s, u, v), fade256);
    }
}

// Barre de mesure du theme : la planche est etiree sur la largeur de la piste et sur thick pixels de haut
static void themeDrawBeatLine(uint32_t* fb, const ThemeSheet& s, float xl, float xr, float yTop, float thick, int alpha256) {
    if (!s.ok() || thick <= 0.0f) return;
    for (int y = (int)std::floor(yTop); y <= (int)std::ceil(yTop + thick); y++) {
        float cov = std::min((float)y + 1.0f, yTop + thick) - std::max((float)y, yTop);
        if (cov <= 0.0f) continue;
        float v = ((float)y + 0.5f - yTop) / thick;
        themeDrawRowStrip(fb, s, y, xl, xr, std::clamp(v, 0.0f, 1.0f), (int)(alpha256 * std::min(1.0f, cov)));
    }
}

// Jauge de rock du theme : cadran (rouge / jaune / vert selon la forme) + aiguille qui pivote.
// cx, topY : centre horizontal et haut du cadran ; width : largeur du cadran a l'ecran ; rock01 : 0..1.
// Renvoie faux si le theme n'a pas de cadran (la jauge Studio est alors dessinee).
static bool themeDrawRockMeter(uint32_t* fb, float cx, float topY, float width, float rock01) {
    if (!g_noteTheme.loaded) return false;
    int face = rock01 < 0.30f ? 0 : (rock01 < 0.55f ? 1 : 2);
    const ThemeSheet& f = g_noteTheme.rockFace[face].ok() ? g_noteTheme.rockFace[face]
                        : (g_noteTheme.rockFace[1].ok() ? g_noteTheme.rockFace[1] : g_noteTheme.rockFace[2]);
    if (!f.ok()) return false;
    float scale = width / (float)f.w[0];
    float height = f.h[0] * scale;
    drawThemeCell(fb, f, 1, 1, 0, 0, cx, topY + height * 0.5f, width);
    // Aiguille : pivot au centre de rock_arr.png, place a 70 % de la hauteur du cadran ;
    // longueur ramenee a ~47 % de la largeur du cadran ; angle de -65 deg (vide) a +65 deg (plein)
    const ThemeSheet& n = g_noteTheme.rockNeedle;
    if (!n.ok()) return true;
    float pivX = cx, pivY = topY + height * 0.70f;
    float nScale = (width * 0.47f) / (n.h[0] * 0.5f);
    float ang = (-65.0f + 130.0f * std::clamp(rock01, 0.0f, 1.0f)) * 3.14159265f / 180.0f;
    float ca = std::cos(ang), sa = std::sin(ang);
    float halfW = n.w[0] * 0.5f * nScale, halfH = n.h[0] * 0.5f * nScale;
    int r = (int)std::ceil(std::sqrt(halfW * halfW + halfH * halfH)) + 2;
    for (int py = std::max(0, (int)pivY - r); py <= std::min(H - 1, (int)pivY + r); py++) {
        uint32_t* row = fb + (size_t)py * W;
        for (int px = std::max(0, (int)pivX - r); px <= std::min(W - 1, (int)pivX + r); px++) {
            // Rotation inverse : pixel ecran -> position dans l'image de l'aiguille
            float dx = (float)px + 0.5f - pivX, dy = (float)py + 0.5f - pivY;
            float lx = ( dx * ca + dy * sa) / nScale;
            float ly = (-dx * sa + dy * ca) / nScale;
            float u = (lx + n.w[0] * 0.5f) / (float)n.w[0], v = (ly + n.h[0] * 0.5f) / (float)n.h[0];
            if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) continue;
            themeBlend(row[px], themeSample(n, u, v), 256);
        }
    }
    return true;
}

// Jauge de Star Power du theme : 6 lampes (splight.png : eteinte / chargee / active) le long du rail droit.
// cxAt(y) donne le centre de la jauge a la hauteur y ; top / bot : bornes verticales.
template <typename CxFn>
static bool themeDrawSpLights(uint32_t* fb, CxFn cxAt, float top, float bot, float sp01, bool active) {
    if (!g_noteTheme.loaded || !g_noteTheme.spLight.ok()) return false;
    const ThemeSheet& s = g_noteTheme.spLight;
    float seg = (bot - top) / 6.0f;
    float cellAspect = (float)s.h[0] / ((float)s.w[0] / 3.0f);   // hauteur / largeur d'une lampe
    float w = std::min(seg / cellAspect * 1.05f, 34.0f);
    for (int i = 0; i < 6; i++) {
        float cy = bot - (i + 0.5f) * seg;
        bool lit = sp01 * 6.0f >= (float)i + 0.5f;
        int frame = lit ? (active ? 2 : 1) : 0;
        drawThemeCell(fb, s, 3, 1, frame, 0, cxAt(cy), cy, w);
    }
    return true;
}

// Multiplicateur du theme : boitier (rockmeter.png) et tube lumineux (mult.png, 8 cases verticales :
// x1, x2, x3, x4, puis x2, x4, x6, x8 pendant la Star Power) place dans l'anneau du boitier.
static bool themeDrawMultiplier(uint32_t* fb, float cx, float cy, int mult, bool spActive) {
    if (!g_noteTheme.loaded || !g_noteTheme.multTubes.ok()) return false;
    int idx;
    if (spActive) idx = mult >= 8 ? 7 : mult >= 6 ? 6 : mult >= 4 ? 5 : 4;
    else          idx = std::clamp(mult, 1, 4) - 1;
    float tubeCx = cx, tubeCy = cy, tubeW = 92.0f;
    const ThemeSheet& hs = g_noteTheme.multHousing;
    if (hs.ok()) {
        // Boitier de 150 px de large ; anneau centre a (47,5 %, 58,5 %) de l'image, 62 % de sa largeur
        float hw = 150.0f, hh = hw * (float)hs.h[0] / (float)hs.w[0];
        drawThemeCell(fb, hs, 1, 1, 0, 0, cx, cy, hw);
        tubeCx = cx + (0.475f - 0.5f) * hw;
        tubeCy = cy + (0.585f - 0.5f) * hh;
        tubeW = hw * 0.62f;
    }
    drawThemeCell(fb, g_noteTheme.multTubes, 1, 8, 0, idx, tubeCx, tubeCy, tubeW);
    return true;
}

// Flamme du theme au-dessus d'un bouton touche : animation sur fond noir (ajout de lumiere),
// base de la flamme posee sur baseY. age : 0 .. 0,38 s.
static bool themeDrawHitFlame(uint32_t* fb, float cx, float baseY, float laneW, double age) {
    if (!g_noteTheme.loaded || !g_noteTheme.flameAnim.ok()) return false;
    const ThemeSheet& s = g_noteTheme.flameAnim;
    int frames = std::max(1, (int)std::lround((double)s.w[0] / (s.h[0] * 0.5)));   // cases de 1 x 2
    int f = std::clamp((int)(age / 0.38 * frames), 0, frames - 1);
    float w = laneW * 0.95f;
    float h = w * (float)s.h[0] / ((float)s.w[0] / frames);
    drawThemeCell(fb, s, frames, 1, f, 0, cx, baseY - h * 0.5f + h * 0.12f, w, 0.0f, true);
    return true;
}

// Une ligne de trainee de note tenue avec la texture du theme (k : 0 ratee, 1..5 cordes, 6 Star Power).
// endV : 0 pour le corps, sinon position (0..1) dans l'embout arrondi du bout de la trainee.
static bool themeTailRow(uint32_t* fb, int k, int y, float xl, float xr, float endV) {
    if (!g_noteTheme.loaded || k < 0 || k > 6 || !g_noteTheme.tail[k].ok()) return false;
    if (endV > 0.0f && g_noteTheme.tailEnd[k].ok())
        themeDrawRowStrip(fb, g_noteTheme.tailEnd[k], y, xl, xr, 1.0f - endV, 256);   // embout retourne : arrondi vers le haut
    else
        themeDrawRowStrip(fb, g_noteTheme.tail[k], y, xl, xr, 0.5f, 256);
    return true;
}
