// Themes de jeu : notes, boutons, piste et interface tires de packs de themes PC, element par element.
//
// Format des packs (Frets on Fire / FoFiX / Phase Shift), un dossier par theme dans /data/GH/themes/<nom>/ :
//   notes.png        5 colonnes (vert, rouge, jaune, bleu, orange) x 5 lignes (Guitar Hero) ou 6 lignes (Rock Band)
//   fretbuttons.png  5 colonnes x 3 lignes (repos, appuye, touche)
//   side_bars.png, center_lines.png, bpm_measure / bpm_beat / bpm_halfbeat.png   rails, cordes, barres de mesure
//   rock_low / rock_med / rock_hi.png + rock_arr.png                            cadran de rock + aiguille
//   splight.png      lampe Star Power (eteinte, chargee, active)
//   mult.png (+ rockmeter.png)                                                  tubes du multiplicateur (+ boitier)
//   hitflamesanimation.png                                                      flamme animee sur fond noir
//   tails/tailN.png, tails/taileN.png                                           trainees (0 ratee, 1..5, 6 Star Power)
//   hud/score.txt + hud/panel.png, counter.png, digits_l/d.png, stars.png, dots.png   score, serie et etoiles
//     (prepares sur PC depuis les images et polices du theme : chiffres dessines depuis score.ttf / streak.ttf)
//
// Chaque element du jeu peut venir d'un theme different (ou rester en rendu Studio) : reglages, onglet Pistes.
// Les images ne sont jamais incluses dans le jeu : chaque joueur depose ses packs sur sa PS4.
//
// Qualite : chaque planche est preparee au chargement en une serie de tailles (x 0,75 a chaque fois, moyenne de
// surface depuis l'original) ; le dessin part de la taille juste au-dessus, avec un filtrage bilineaire.
// Les elements de taille fixe (boutons, lampes, multiplicateur, cadran) sont prepares a leur taille exacte
// d'affichage puis simplement copies a chaque image.
#pragma once
#include <dirent.h>
#include <string>
#include <vector>
#include <map>
#include <unordered_map>

static const char* NOTE_THEMES_DIR = "/data/GH/themes";

// ---------------------------------------------------------------- Elements reglables separement
enum ThemeElem { TE_NOTES, TE_FRETS, TE_TRACK, TE_ROCK, TE_SP, TE_MULT, TE_FLAMES, TE_TAILS, TE_SOUNDS, TE_STAGE, TE_SCORE, TE_COUNT };
static const char* g_themeElemKeys[TE_COUNT]  = { "notes", "frets", "track", "rock", "sp", "mult", "flames", "tails", "sounds", "stage", "score" };
static const char* g_themeElemLabels[TE_COUNT] = { "Notes", "Fret buttons", "Rails, strings and beat lines",
                                                   "Rock meter", "Star Power", "Multiplier", "Hit effect",
                                                   "Sustain tails", "Sounds", "Stage background", "Score and stars" };

// ---------------------------------------------------------------- Planches
struct ThemeLevel { int w = 0, h = 0; std::vector<uint32_t> px; };   // (255 - alpha) << 24 | couleur premultipliee
struct ThemeSheet {
    std::vector<ThemeLevel> lv;     // lv[0] = original, puis x 0,75 a chaque niveau
    bool ok() const { return !lv.empty() && !lv[0].px.empty(); }
    int w0() const { return lv.empty() ? 0 : lv[0].w; }
    int h0() const { return lv.empty() ? 0 : lv[0].h; }
};

// Mise en page du score (hud/score.txt) : cadres en fractions de l'image (x0, y0, x1, y1), cases en paires x0, x1
struct ThemeScoreLayout {
    bool ok = false;
    float panelW = 300.0f, counterW = 200.0f, starSize = 44.0f;
    float scoreRect[4] = {0, 0, 0, 0}, multRect[4] = {0, 0, 0, 0}, counterRect[4] = {0, 0, 0, 0}, dotsRect[4] = {0, 0, 0, 0};
    bool hasMult = false, hasCounter = false, hasDots = false, hasHousing = false;
    float housingW = 260.0f, housingRect[4] = {0, 0, 0, 0};    // score dans le boitier du multiplicateur (GH III)
    std::vector<float> scoreCells, multCells, counterCells;
    std::string scoreInk = "L", multInk = "L", counterInk = "L";   // L chiffres clairs, D chiffres sombres (par case)
    float wl[12] = {0}, wd[12] = {0};                              // largeur de chaque signe (fraction de sa case)
};

struct NoteTheme {
    std::string name;
    unsigned loadedMask = 0;                      // elements charges (bits ThemeElem)
    ThemeSheet notes, frets;
    ThemeSheet sideBars, centerLines, bpmMeasure, bpmBeat, bpmHalf;
    float sideBarsEdge = 0.026f;                  // largeur d'un rail dans side_bars.png (fraction de la largeur)
    ThemeSheet rockFace[3], rockNeedle;
    ThemeSheet spLight;
    ThemeSheet multHousing, multTubes;
    ThemeSheet flameAnim, hitGlow;                // flamme animee, lueur (hitglow.png)
    ThemeSheet tail[7], tailEnd[7];
    ThemeSheet scorePanel, scoreCounter, digitsL, digitsD, scoreStars, scoreDots;
    ThemeScoreLayout scoreLay;
};

static std::vector<std::string> g_noteThemeNames;         // dossiers trouves dans /data/GH/themes
static std::vector<unsigned> g_noteThemeElemMask;         // elements fournis par chaque theme (meme ordre)
static std::string g_themeElemSel[TE_COUNT];               // theme choisi pour chaque element ("" = Studio)
static std::map<std::string, NoteTheme> g_themeLoaded;     // themes charges (adresses stables)
static const NoteTheme* g_themeFor[TE_COUNT] = { nullptr };
static const NoteTheme g_emptyTheme;
static int g_themeGemLaneHint = 0;                         // corde de la note en cours de dessin (Star Power active)

static inline const NoteTheme& TH(int e) { return g_themeFor[e] ? *g_themeFor[e] : g_emptyTheme; }
static inline bool themeElemOn(int e) { return g_themeFor[e] != nullptr; }

static bool themeFileExists(const std::string& p) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

// Elements fournis par un dossier de theme (d'apres les fichiers presents)
static unsigned themeDirElemMask(const std::string& base) {
    unsigned m = 0;
    if (themeFileExists(base + "/notes.png")) m |= 1u << TE_NOTES;
    if (themeFileExists(base + "/fretbuttons.png")) m |= 1u << TE_FRETS;
    if (themeFileExists(base + "/side_bars.png") || themeFileExists(base + "/center_lines.png") ||
        themeFileExists(base + "/bpm_measure.png")) m |= 1u << TE_TRACK;
    if (themeFileExists(base + "/rock_low.png") || themeFileExists(base + "/rock_med.png") ||
        themeFileExists(base + "/rock_hi.png")) m |= 1u << TE_ROCK;
    if (themeFileExists(base + "/splight.png")) m |= 1u << TE_SP;
    if (themeFileExists(base + "/mult.png")) m |= 1u << TE_MULT;
    if (themeFileExists(base + "/hitflamesanimation.png") || themeFileExists(base + "/hitglow.png")) m |= 1u << TE_FLAMES;
    if (themeFileExists(base + "/tails/tail1.png")) m |= 1u << TE_TAILS;
    if (themeFileExists(base + "/sounds/guitscw1.ogg") || themeFileExists(base + "/sounds/starpower.ogg")) m |= 1u << TE_SOUNDS;
    if (themeFileExists(base + "/hud/score.txt") && themeFileExists(base + "/hud/panel.png")) m |= 1u << TE_SCORE;
    if (DIR* sd = opendir((base + "/stages").c_str())) {          // decors de scene : au moins une image
        struct dirent* se;
        while ((se = readdir(sd)) != nullptr) {
            std::string f = se->d_name;
            if (f.size() > 4 && (f.compare(f.size() - 4, 4, ".png") == 0 || f.compare(f.size() - 4, 4, ".jpg") == 0)) { m |= 1u << TE_STAGE; break; }
        }
        closedir(sd);
    }
    return m;
}

static uint64_t g_themeScanUs = 0;
static void scanNoteThemesNow();
// Liste des themes : relue au plus toutes les 3 s (chaque lecture ouvre une quinzaine de fichiers par theme)
static void scanNoteThemes() {
    uint64_t now = (uint64_t)sceKernelGetProcessTime();
    if (g_themeScanUs && now - g_themeScanUs < 3000000ull) return;
    g_themeScanUs = now;
    scanNoteThemesNow();
}
static void scanNoteThemesNow() {
    g_noteThemeNames.clear();
    g_noteThemeElemMask.clear();
    DIR* d = opendir(NOTE_THEMES_DIR);
    if (!d) return;
    struct dirent* e;
    std::vector<std::string> names;
    while ((e = readdir(d)) != nullptr) {
        if (e->d_name[0] == '.') continue;
        names.push_back(e->d_name);
    }
    closedir(d);
    std::sort(names.begin(), names.end());
    for (const auto& n : names) {
        unsigned m = themeDirElemMask(std::string(NOTE_THEMES_DIR) + "/" + n);
        if (m) { g_noteThemeNames.push_back(n); g_noteThemeElemMask.push_back(m); }
    }
}

// ---------------------------------------------------------------- Reechantillonnage de surface
// Zone (x0, y0, cw, ch) d'une image premultipliee reechantillonnee en ow x oh : moyenne ponderee des pixels
// couverts (separable) quand on reduit, interpolation bilineaire quand on agrandit.
static std::vector<uint32_t> themeAreaResample(const uint32_t* src, int sw, int sh,
                                               float x0, float y0, float cw, float ch, int ow, int oh) {
    std::vector<uint32_t> out((size_t)ow * oh, 0xFF000000u);
    if (ow <= 0 || oh <= 0 || sw <= 0 || sh <= 0) return out;
    // 1) Horizontal : chaque colonne de sortie = moyenne des colonnes source couvertes (4 canaux en float)
    std::vector<float> tmp((size_t)ow * sh * 4);
    float sx = cw / ow;
    for (int ox = 0; ox < ow; ox++) {
        float a = x0 + ox * sx, b = a + sx;
        if (sx < 1.0f) { float c = (a + b) * 0.5f - 0.5f; a = c; b = c + 1.0f; }   // agrandissement : bilineaire
        int ia = (int)std::floor(a), ib = (int)std::ceil(b);
        for (int y = 0; y < sh; y++) {
            float acc[4] = {0, 0, 0, 0}, wsum = 0;
            const uint32_t* row = src + (size_t)y * sw;
            for (int x = ia; x < ib; x++) {
                float wgt = std::min((float)x + 1.0f, b) - std::max((float)x, a);
                if (wgt <= 0.0f) continue;
                uint32_t p = row[std::clamp(x, 0, sw - 1)];
                acc[0] += wgt * (p >> 24); acc[1] += wgt * ((p >> 16) & 0xFF);
                acc[2] += wgt * ((p >> 8) & 0xFF); acc[3] += wgt * (p & 0xFF);
                wsum += wgt;
            }
            float* t = &tmp[((size_t)y * ow + ox) * 4];
            float inv = wsum > 0 ? 1.0f / wsum : 0.0f;
            if (wsum > 0) { t[0] = acc[0] * inv; t[1] = acc[1] * inv; t[2] = acc[2] * inv; t[3] = acc[3] * inv; }
            else { t[0] = 255; t[1] = t[2] = t[3] = 0; }
        }
    }
    // 2) Vertical
    float sy = ch / oh;
    for (int oy = 0; oy < oh; oy++) {
        float a = y0 + oy * sy, b = a + sy;
        if (sy < 1.0f) { float c = (a + b) * 0.5f - 0.5f; a = c; b = c + 1.0f; }
        int ia = (int)std::floor(a), ib = (int)std::ceil(b);
        for (int ox = 0; ox < ow; ox++) {
            float acc[4] = {0, 0, 0, 0}, wsum = 0;
            for (int y = ia; y < ib; y++) {
                float wgt = std::min((float)y + 1.0f, b) - std::max((float)y, a);
                if (wgt <= 0.0f) continue;
                const float* t = &tmp[((size_t)std::clamp(y, 0, sh - 1) * ow + ox) * 4];
                acc[0] += wgt * t[0]; acc[1] += wgt * t[1]; acc[2] += wgt * t[2]; acc[3] += wgt * t[3];
                wsum += wgt;
            }
            if (wsum <= 0) continue;
            float inv = 1.0f / wsum;
            auto c8 = [](float v) { return (uint32_t)std::clamp((int)(v + 0.5f), 0, 255); };
            out[(size_t)oy * ow + ox] = (c8(acc[0] * inv) << 24) | (c8(acc[1] * inv) << 16) |
                                        (c8(acc[2] * inv) << 8) | c8(acc[3] * inv);
        }
    }
    return out;
}

// Charge une planche PNG en alpha premultiplie, puis prepare les tailles reduites (x 0,75 a chaque fois)
// Agrandissement x2 de haute qualite (Lanczos 3, separable, canaux premultiplies) puis renforcement leger de la
// nettete des contours (masque flou). Ne cree pas de detail, mais evite le flou quand l'image s'affiche plus grand
// que sa taille d'origine (notes pres des boutons, boutons de frettes...).
static ThemeLevel themeUpscale2xSharp(const ThemeLevel& s) {
    const int ow = s.w * 2, oh = s.h * 2;
    auto lanczos = [](float x) -> float {
        x = std::fabs(x);
        if (x < 1e-5f) return 1.0f;
        if (x >= 3.0f) return 0.0f;
        const float pi = 3.14159265f;
        return 3.0f * std::sin(pi * x) * std::sin(pi * x / 3.0f) / (pi * pi * x * x);
    };
    // Poids pour une position de sortie (2 phases seulement en x2)
    float wPh[2][6];
    for (int ph = 0; ph < 2; ph++) {
        float center = (ph + 0.5f) / 2.0f - 0.5f;      // position source de la sortie (2i + ph)
        float sum = 0;
        for (int k = 0; k < 6; k++) { wPh[ph][k] = lanczos((float)(k - 2) - center); sum += wPh[ph][k]; }
        for (int k = 0; k < 6; k++) wPh[ph][k] /= sum;
    }
    auto ch = [](uint32_t p, int c) -> float { return (float)((p >> (24 - 8 * c)) & 0xFF); };   // c : 0 invA, 1 r, 2 g, 3 b
    // Horizontal
    std::vector<float> tmp((size_t)ow * s.h * 4);
    for (int y = 0; y < s.h; y++) {
        const uint32_t* row = s.px.data() + (size_t)y * s.w;
        for (int ox = 0; ox < ow; ox++) {
            int base = ox / 2, ph = ox & 1;
            float acc[4] = {0, 0, 0, 0};
            for (int k = 0; k < 6; k++) {
                uint32_t p = row[std::clamp(base + k - 2, 0, s.w - 1)];
                for (int c = 0; c < 4; c++) acc[c] += wPh[ph][k] * ch(p, c);
            }
            float* d = &tmp[((size_t)y * ow + ox) * 4];
            for (int c = 0; c < 4; c++) d[c] = acc[c];
        }
    }
    // Vertical
    std::vector<float> up((size_t)ow * oh * 4);
    for (int oy = 0; oy < oh; oy++) {
        int base = oy / 2, ph = oy & 1;
        for (int ox = 0; ox < ow; ox++) {
            float acc[4] = {0, 0, 0, 0};
            for (int k = 0; k < 6; k++) {
                const float* sp = &tmp[((size_t)std::clamp(base + k - 2, 0, s.h - 1) * ow + ox) * 4];
                for (int c = 0; c < 4; c++) acc[c] += wPh[ph][k] * sp[c];
            }
            float* d = &up[((size_t)oy * ow + ox) * 4];
            for (int c = 0; c < 4; c++) d[c] = acc[c];
        }
    }
    // Masque flou (3x3) : contours renforces de 45 %, puis couleurs ramenees dans l'opacite (premultiplie)
    ThemeLevel out;
    out.w = ow; out.h = oh;
    out.px.resize((size_t)ow * oh);
    for (int y = 0; y < oh; y++) {
        for (int x = 0; x < ow; x++) {
            float v[4];
            for (int c = 0; c < 4; c++) {
                float sum = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                        sum += up[((size_t)std::clamp(y + dy, 0, oh - 1) * ow + std::clamp(x + dx, 0, ow - 1)) * 4 + c];
                float cv = up[((size_t)y * ow + x) * 4 + c];
                v[c] = cv + 0.45f * (cv - sum / 9.0f);
            }
            int invA = std::clamp((int)(v[0] + 0.5f), 0, 255);
            int amax = 255 - invA;                       // une couleur premultipliee ne depasse pas l'opacite
            uint32_t r = (uint32_t)std::clamp((int)(v[1] + 0.5f), 0, amax);
            uint32_t g = (uint32_t)std::clamp((int)(v[2] + 0.5f), 0, amax);
            uint32_t b = (uint32_t)std::clamp((int)(v[3] + 0.5f), 0, amax);
            out.px[(size_t)y * ow + x] = ((uint32_t)invA << 24) | (r << 16) | (g << 8) | b;
        }
    }
    return out;
}

// hq : agrandie x2 au chargement (images qui s'affichent en grand ; ignore pour les tres grandes planches)
static bool loadThemeSheet(const std::string& path, ThemeSheet& out, bool hq = false) {
    out = ThemeSheet();
    int w = 0, h = 0, ch = 0;
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &ch, 4);
    if (!data) return false;
    ThemeLevel l0;
    l0.w = w; l0.h = h;
    l0.px.resize((size_t)w * h);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        unsigned a = data[i * 4 + 3];
        unsigned r = data[i * 4] * a / 255, g = data[i * 4 + 1] * a / 255, b = data[i * 4 + 2] * a / 255;
        l0.px[i] = ((255u - a) << 24) | (r << 16) | (g << 8) | b;
    }
    stbi_image_free(data);
    if (hq && (size_t)w * h <= 600000) {
        l0 = themeUpscale2xSharp(l0);
        w = l0.w; h = l0.h;
    }
    out.lv.push_back(std::move(l0));
    float f = 0.75f;
    for (int i = 1; i < 12; i++, f *= 0.75f) {
        int nw = (int)std::lround(w * f), nh = (int)std::lround(h * f);
        if (nw < 8 || nh < 4) break;
        ThemeLevel l;
        l.w = nw; l.h = nh;
        const ThemeLevel& pv = out.lv.back();   // a partir du niveau precedent (x 0,75) : bien plus rapide
        l.px = themeAreaResample(pv.px.data(), pv.w, pv.h, 0, 0, (float)pv.w, (float)pv.h, nw, nh);
        out.lv.push_back(std::move(l));
    }
    return true;
}

// Mise en page du score : lignes "cle=valeurs" (nombres separes par des virgules)
static void loadThemeScoreLayout(const std::string& path, ThemeScoreLayout& L) {
    L = ThemeScoreLayout();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return;
    char line[512];
    auto nums = [](const char* v, float* out, int maxN) {
        int n = 0;
        while (*v && n < maxN) {
            char* end = nullptr;
            float x = strtof(v, &end);
            if (end == v) break;
            out[n++] = x;
            v = end;
            while (*v == ',' || *v == ' ') v++;
        }
        return n;
    };
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        std::string key = line, val = eq + 1;
        while (!val.empty() && (val.back() == '\n' || val.back() == '\r' || val.back() == ' ')) val.pop_back();
        float tmp[32];
        int n = nums(val.c_str(), tmp, 32);
        auto cells = [&](std::vector<float>& c) { c.assign(tmp, tmp + (n & ~1)); };
        if (key == "panel_w" && n) L.panelW = tmp[0];
        else if (key == "counter_w" && n) L.counterW = tmp[0];
        else if (key == "star_size" && n) L.starSize = tmp[0];
        else if (key == "score_rect" && n == 4) memcpy(L.scoreRect, tmp, sizeof(L.scoreRect));
        else if (key == "mult_rect" && n == 4) { memcpy(L.multRect, tmp, sizeof(L.multRect)); L.hasMult = true; }
        else if (key == "counter_rect" && n == 4) { memcpy(L.counterRect, tmp, sizeof(L.counterRect)); L.hasCounter = true; }
        else if (key == "dots_rect" && n == 4) { memcpy(L.dotsRect, tmp, sizeof(L.dotsRect)); L.hasDots = true; }
        else if (key == "housing_rect" && n == 4) { memcpy(L.housingRect, tmp, sizeof(L.housingRect)); L.hasHousing = true; }
        else if (key == "housing_w" && n) L.housingW = tmp[0];
        else if (key == "score_cells") cells(L.scoreCells);
        else if (key == "mult_cells") cells(L.multCells);
        else if (key == "counter_cells") cells(L.counterCells);
        else if (key == "score_ink") L.scoreInk = val;
        else if (key == "mult_ink") L.multInk = val;
        else if (key == "counter_ink") L.counterInk = val;
        else if (key == "digits_l_w" && n == 12) memcpy(L.wl, tmp, sizeof(L.wl));
        else if (key == "digits_d_w" && n == 12) memcpy(L.wd, tmp, sizeof(L.wd));
    }
    fclose(f);
    L.ok = L.scoreRect[2] > L.scoreRect[0] && L.wl[0] > 0.0f;
    if (L.wd[0] <= 0.0f) memcpy(L.wd, L.wl, sizeof(L.wd));
}

// ---------------------------------------------------------------- Chargement par element
static void loadThemeElem(NoteTheme& t, int e) {
    if (t.loadedMask & (1u << e)) return;
    t.loadedMask |= 1u << e;
    const std::string base = std::string(NOTE_THEMES_DIR) + "/" + t.name;
    switch (e) {
        case TE_NOTES: loadThemeSheet(base + "/notes.png", t.notes, true); break;
        case TE_FRETS: loadThemeSheet(base + "/fretbuttons.png", t.frets, true); break;
        case TE_TRACK:
            if (loadThemeSheet(base + "/side_bars.png", t.sideBars)) {
                // Largeur reelle d'un rail : premiere colonne transparente au milieu de l'image
                const ThemeLevel& s = t.sideBars.lv[0];
                const uint32_t* row = s.px.data() + (size_t)(s.h / 2) * s.w;
                int x = 0;
                while (x < s.w / 3 && (row[x] >> 24) < 250) x++;
                if (x > 0 && x < s.w / 3) t.sideBarsEdge = (float)x / (float)s.w;
            }
            loadThemeSheet(base + "/center_lines.png", t.centerLines);
            loadThemeSheet(base + "/bpm_measure.png", t.bpmMeasure);
            loadThemeSheet(base + "/bpm_beat.png", t.bpmBeat);
            loadThemeSheet(base + "/bpm_halfbeat.png", t.bpmHalf);
            break;
        case TE_ROCK:
            loadThemeSheet(base + "/rock_low.png", t.rockFace[0], true);
            loadThemeSheet(base + "/rock_med.png", t.rockFace[1], true);
            loadThemeSheet(base + "/rock_hi.png", t.rockFace[2], true);
            loadThemeSheet(base + "/rock_arr.png", t.rockNeedle, true);
            break;
        case TE_SP: loadThemeSheet(base + "/splight.png", t.spLight, true); break;
        case TE_MULT:
            loadThemeSheet(base + "/mult.png", t.multTubes, true);
            loadThemeSheet(base + "/rockmeter.png", t.multHousing, true);
            break;
        case TE_FLAMES:
            loadThemeSheet(base + "/hitflamesanimation.png", t.flameAnim, true);
            loadThemeSheet(base + "/hitglow.png", t.hitGlow, true);
            break;
        case TE_TAILS:
            for (int i = 0; i < 7; i++) {
                loadThemeSheet(base + "/tails/tail" + std::to_string(i) + ".png", t.tail[i]);
                loadThemeSheet(base + "/tails/taile" + std::to_string(i) + ".png", t.tailEnd[i]);
            }
            break;
        case TE_SCORE:   // images deja agrandies (IA) : pas d'agrandissement au chargement
            loadThemeScoreLayout(base + "/hud/score.txt", t.scoreLay);
            loadThemeSheet(base + "/hud/panel.png", t.scorePanel);
            loadThemeSheet(base + "/hud/counter.png", t.scoreCounter);
            loadThemeSheet(base + "/hud/digits_l.png", t.digitsL);
            loadThemeSheet(base + "/hud/digits_d.png", t.digitsD);
            loadThemeSheet(base + "/hud/stars.png", t.scoreStars);
            loadThemeSheet(base + "/hud/dots.png", t.scoreDots);
            break;
        default: break;
    }
}

static std::unordered_map<uint64_t, ThemeLevel> g_themeExactCache;   // images a taille exacte (elements fixes)

// ---------------------------------------------------------------- Sons du theme
// Decodes au choix du theme (48 kHz stereo) ; le fil audio lit le jeu courant par un pointeur atomique.
// Un jeu remplace n'est libere que 5 s plus tard (aucun son n'est encore en lecture).
static std::string themeSelBase(const std::string& sel);   // defini plus bas (choix de flammes)
struct ThemeSoundSet {
    std::vector<std::vector<short>> miss;   // fausses notes (choisies au hasard)
    std::vector<short> sp;                  // activation de la Star Power
};
static std::atomic<ThemeSoundSet*> g_themeSounds{nullptr};
static std::vector<std::pair<uint64_t, ThemeSoundSet*>> g_themeSoundsRetired;
static std::string g_themeSoundsName;
static std::atomic<int> g_spSoundSeq{0};    // incremente a chaque activation de la Star Power

static std::vector<short> themeLoadOgg48k(const std::string& path) {
    std::vector<short> out;
    int err = 0;
    stb_vorbis* v = stb_vorbis_open_filename(path.c_str(), &err, nullptr);
    if (!v) return out;
    stb_vorbis_info info = stb_vorbis_get_info(v);
    std::vector<short> raw;
    short buf[4096];
    int got;
    while ((got = stb_vorbis_get_samples_short_interleaved(v, 2, buf, 4096)) > 0) raw.insert(raw.end(), buf, buf + got * 2);
    stb_vorbis_close(v);
    if (raw.empty() || info.sample_rate == 0) return out;
    size_t inFrames = raw.size() / 2;
    double step = (double)info.sample_rate / 48000.0;
    size_t outFrames = (size_t)(inFrames / step);
    out.resize(outFrames * 2);
    for (size_t i = 0; i < outFrames; i++) {                 // reechantillonnage lineaire vers 48 kHz
        double p = i * step;
        size_t a = (size_t)p, b = std::min(a + 1, inFrames - 1);
        float f = (float)(p - a);
        for (int c = 0; c < 2; c++)
            out[i * 2 + c] = (short)(raw[a * 2 + c] + (raw[b * 2 + c] - raw[a * 2 + c]) * f);
    }
    return out;
}

static void applyThemeSounds() {
    std::string name = themeSelBase(g_themeElemSel[TE_SOUNDS]);
    if (name == g_themeSoundsName && (name.empty() || g_themeSounds.load())) return;
    g_themeSoundsName = name;
    ThemeSoundSet* set = nullptr;
    if (!name.empty()) {
        set = new ThemeSoundSet();
        std::string base = std::string(NOTE_THEMES_DIR) + "/" + name + "/sounds/";
        for (int i = 1; i <= 9; i++) {
            std::vector<short> s = themeLoadOgg48k(base + "guitscw" + std::to_string(i) + ".ogg");
            if (!s.empty()) set->miss.push_back(std::move(s));
        }
        set->sp = themeLoadOgg48k(base + "starpower.ogg");
        if (set->miss.empty() && set->sp.empty()) { delete set; set = nullptr; }
    }
    ThemeSoundSet* old = g_themeSounds.exchange(set);
    uint64_t now = (uint64_t)sceKernelGetProcessTime();
    if (old) g_themeSoundsRetired.push_back({ now, old });
    for (auto it = g_themeSoundsRetired.begin(); it != g_themeSoundsRetired.end();) {
        if (now - it->first > 5000000ull) { delete it->second; it = g_themeSoundsRetired.erase(it); }
        else ++it;
    }
}

// Flammes : "" = Studio (aucune flamme, rendu d'origine), "#studio" = flammes dessinees par le jeu (a choisir
// soi-meme), "Nom" = flammes animees du theme, "Nom#glow" = lueur du theme. ("#none" : ancien choix, = Studio)
static const char* THEME_FLAMES_NONE = "#none";
static const char* THEME_FLAMES_STUDIO = "#studio";
static bool g_flamesNone = true, g_flamesGlow = false;   // Studio par defaut : pas de flamme
static std::string themeSelBase(const std::string& sel) {
    if (sel == THEME_FLAMES_NONE || sel == THEME_FLAMES_STUDIO) return std::string();
    size_t p = sel.find("#glow");
    return p == std::string::npos ? sel : sel.substr(0, p);
}
static bool themeHasFlameAnim(const std::string& name) { return themeFileExists(std::string(NOTE_THEMES_DIR) + "/" + name + "/hitflamesanimation.png"); }
static bool themeHasGlow(const std::string& name) { return themeFileExists(std::string(NOTE_THEMES_DIR) + "/" + name + "/hitglow.png"); }

// Applique les choix : charge ce qui manque, libere les themes plus utilises, vide les images preparees
// ---------------------------------------------------------------- Chargement en arriere-plan
// Les images d'un theme sont chargees et preparees par un fil separe : les reglages restent fluides.
// Un element s'affiche (sinon rendu Studio) des que ses images sont pretes. Un seul chargement a la fois.
struct ThemeLoadJob { std::string name; unsigned mask = 0; NoteTheme result; };
static ThemeLoadJob* g_themeJob = nullptr;
static std::atomic<bool> g_themeJobDone{false};
static pthread_t g_themeJobThread;
static unsigned g_themeUseTick = 0;
static std::map<std::string, unsigned> g_themeLastUse;    // pour garder les 2 themes quittes les plus recents

static void* themeJobMain(void* arg) {
    ThemeLoadJob* j = (ThemeLoadJob*)arg;
    j->result.name = j->name;
    for (int e = 0; e < TE_COUNT; e++) if (j->mask & (1u << e)) loadThemeElem(j->result, e);
    g_themeJobDone.store(true);
    return nullptr;
}

// Deplace les images d'un element d'un theme charge vers le theme en memoire
static void themeMoveElem(NoteTheme& d, NoteTheme& s, int e) {
    switch (e) {
        case TE_NOTES: d.notes = std::move(s.notes); break;
        case TE_FRETS: d.frets = std::move(s.frets); break;
        case TE_TRACK:
            d.sideBars = std::move(s.sideBars); d.centerLines = std::move(s.centerLines);
            d.bpmMeasure = std::move(s.bpmMeasure); d.bpmBeat = std::move(s.bpmBeat); d.bpmHalf = std::move(s.bpmHalf);
            d.sideBarsEdge = s.sideBarsEdge; break;
        case TE_ROCK: for (int i = 0; i < 3; i++) d.rockFace[i] = std::move(s.rockFace[i]); d.rockNeedle = std::move(s.rockNeedle); break;
        case TE_SP: d.spLight = std::move(s.spLight); break;
        case TE_MULT: d.multTubes = std::move(s.multTubes); d.multHousing = std::move(s.multHousing); break;
        case TE_FLAMES: d.flameAnim = std::move(s.flameAnim); d.hitGlow = std::move(s.hitGlow); break;
        case TE_TAILS: for (int i = 0; i < 7; i++) { d.tail[i] = std::move(s.tail[i]); d.tailEnd[i] = std::move(s.tailEnd[i]); } break;
        case TE_SCORE:
            d.scorePanel = std::move(s.scorePanel); d.scoreCounter = std::move(s.scoreCounter);
            d.digitsL = std::move(s.digitsL); d.digitsD = std::move(s.digitsD);
            d.scoreStars = std::move(s.scoreStars); d.scoreDots = std::move(s.scoreDots);
            d.scoreLay = s.scoreLay; break;
        default: break;
    }
    d.loadedMask |= 1u << e;
}

// Elements fournis par un theme : liste en cache, sinon lecture du dossier
static unsigned themeMaskOf(const std::string& name) {
    for (size_t i = 0; i < g_noteThemeNames.size(); i++) if (g_noteThemeNames[i] == name) return g_noteThemeElemMask[i];
    return themeDirElemMask(std::string(NOTE_THEMES_DIR) + "/" + name);
}

// Pointeurs de dessin : un element n'est actif que si ses images sont chargees
static void themeRefreshPointers() {
    for (int e = 0; e < TE_COUNT; e++) {
        g_themeFor[e] = nullptr;
        std::string base = themeSelBase(g_themeElemSel[e]);
        if (base.empty()) continue;
        auto it = g_themeLoaded.find(base);
        if (it != g_themeLoaded.end() && (it->second.loadedMask & (1u << e))) g_themeFor[e] = &it->second;
    }
}

// Lance le chargement du prochain element manquant (s'il n'y en a pas deja un en cours)
static void themeStartNextJob() {
    if (g_themeJob) return;
    for (int e = 0; e < TE_COUNT; e++) {
        std::string base = themeSelBase(g_themeElemSel[e]);
        if (base.empty()) continue;
        NoteTheme& t = g_themeLoaded[base];
        t.name = base;
        if (t.loadedMask & (1u << e)) continue;
        // Tous les elements manquants de ce theme dans le meme chargement
        unsigned mask = 0;
        for (int k = 0; k < TE_COUNT; k++)
            if (themeSelBase(g_themeElemSel[k]) == base && !(t.loadedMask & (1u << k)) && k != TE_SOUNDS) mask |= 1u << k;
        if (!mask) { t.loadedMask |= 1u << e; continue; }
        g_themeJob = new ThemeLoadJob();
        g_themeJob->name = base;
        g_themeJob->mask = mask;
        g_themeJobDone.store(false);
        if (pthread_create(&g_themeJobThread, nullptr, themeJobMain, g_themeJob) != 0) {
            themeJobMain(g_themeJob);   // pas de fil disponible : chargement direct
            pthread_t none{}; g_themeJobThread = none;
        }
        return;
    }
}

// A appeler a chaque image : integre un chargement termine. Renvoie les elements devenus disponibles.
static unsigned themeAsyncPoll() {
    if (!g_themeJob || !g_themeJobDone.load()) return 0;
    if (g_themeJobThread) pthread_join(g_themeJobThread, nullptr);
    g_themeJobThread = pthread_t{};
    ThemeLoadJob* j = g_themeJob;
    g_themeJob = nullptr;
    NoteTheme& d = g_themeLoaded[j->name];
    d.name = j->name;
    for (int e = 0; e < TE_COUNT; e++) if (j->mask & (1u << e)) themeMoveElem(d, j->result, e);
    unsigned done = j->mask;
    delete j;
    themeRefreshPointers();
    g_themeExactCache.clear();
    themeStartNextJob();
    return done;
}

// Attend la fin des chargements (demarrage du jeu, lancement d'un morceau)
static void themeWaitLoads() {
    for (int guard = 0; guard < 16 && g_themeJob; guard++) {
        if (g_themeJobThread) pthread_join(g_themeJobThread, nullptr);
        g_themeJobThread = pthread_t{};
        g_themeJobDone.store(true);
        themeAsyncPoll();
    }
}

static void applyThemeSelections() {
    if (g_themeElemSel[TE_FLAMES] == THEME_FLAMES_NONE) g_themeElemSel[TE_FLAMES].clear();
    g_flamesNone = g_themeElemSel[TE_FLAMES].empty();   // Studio : pas de flamme
    g_flamesGlow = g_themeElemSel[TE_FLAMES].find("#glow") != std::string::npos;
    g_themeUseTick++;
    for (int e = 0; e < TE_COUNT; e++) {
        std::string base = themeSelBase(g_themeElemSel[e]);
        if (base.empty()) continue;
        if (!themeMaskOf(base)) { g_themeElemSel[e].clear(); continue; }
        g_themeLoaded[base].name = base;
        g_themeLastUse[base] = g_themeUseTick;
    }
    // Themes quittes : les 2 plus recents restent en memoire (revenir dessus est immediat), les autres sont liberes
    std::vector<std::pair<unsigned, std::string>> unused;
    for (auto& kv : g_themeLoaded) {
        bool used = false;
        for (int e = 0; e < TE_COUNT; e++) if (themeSelBase(g_themeElemSel[e]) == kv.first) used = true;
        if (!used) unused.push_back({ g_themeLastUse[kv.first], kv.first });
    }
    std::sort(unused.begin(), unused.end());
    for (size_t i = 0; i + 2 < unused.size(); i++) { g_themeLoaded.erase(unused[i].second); g_themeLastUse.erase(unused[i].second); }
    themeRefreshPointers();
    g_themeExactCache.clear();
    applyThemeSounds();
    themeStartNextJob();
}

// Theme d'un element ("" = Studio) ; tous les elements a la fois avec selectAllThemeElems
static void selectThemeElem(int e, const std::string& name) { g_themeElemSel[e] = name; applyThemeSelections(); }
static std::string themeExpectedSel(const std::string& name, int e) {
    if (name.empty()) return std::string();
    bool provides = false;
    for (size_t i = 0; i < g_noteThemeNames.size(); i++)
        if (g_noteThemeNames[i] == name && (g_noteThemeElemMask[i] & (1u << e))) provides = true;
    if (!provides) return std::string();
    if (e == TE_FLAMES && !themeHasFlameAnim(name)) return name + "#glow";   // pas de flamme animee : sa lueur
    return name;
}
static void selectAllThemeElems(const std::string& name) {
    for (int e = 0; e < TE_COUNT; e++) g_themeElemSel[e] = themeExpectedSel(name, e);
    applyThemeSelections();
}

// ---------------------------------------------------------------- Dessin
static inline uint32_t themeLerp4(uint32_t a, uint32_t b, uint32_t f) {
    uint32_t ag = (a >> 8) & 0x00FF00FFu, arb = a & 0x00FF00FFu;
    uint32_t bg = (b >> 8) & 0x00FF00FFu, brb = b & 0x00FF00FFu;
    return (((arb * (256 - f) + brb * f) >> 8) & 0x00FF00FFu) | ((ag * (256 - f) + bg * f) & 0xFF00FF00u);
}

// Melange d'un pixel premultiplie : normal, grise (grey 0..1) ou en ajout de lumiere (additive)
static inline void themePutPx(uint32_t& d, uint32_t sp, float grey, bool additive) {
    uint32_t invA = sp >> 24;
    if (invA >= 255) return;
    if (grey > 0.0f) {
        uint32_t r = (sp >> 16) & 0xFF, g = (sp >> 8) & 0xFF, b = sp & 0xFF;
        uint32_t l = (r * 77 + g * 151 + b * 28) >> 8;
        l = (uint32_t)(l * (1.0f - 0.45f * grey));
        auto mix = [&](uint32_t c) { return (uint32_t)(c + (l - (float)c) * grey); };
        sp = (sp & 0xFF000000u) | (mix(r) << 16) | (mix(g) << 8) | mix(b);
    }
    if (additive) {
        uint32_t r = std::min(255u, ((d >> 16) & 0xFF) + ((sp >> 16) & 0xFF));
        uint32_t g = std::min(255u, ((d >> 8) & 0xFF) + ((sp >> 8) & 0xFF));
        uint32_t b = std::min(255u, (d & 0xFF) + (sp & 0xFF));
        d = 0xFF000000u | (r << 16) | (g << 8) | b;
        return;
    }
    if (invA == 0) { d = 0xFF000000u | sp; return; }
    uint32_t rb = (((d & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu;
    uint32_t g  = (((d & 0x0000FF00u) * invA) >> 8) & 0x0000FF00u;
    d = (0xFF000000u | (sp & 0x00FFFFFFu)) + (rb | g);
}

// Niveau de la planche le plus petit qui reste plus grand que l'affichage (reduction <= 1,33 ensuite)
static int themePickLevel(const ThemeSheet& sh, float srcPerDst0) {
    int lvl = 0;
    float f = 1.0f;
    while (lvl + 1 < (int)sh.lv.size() && srcPerDst0 * f * 0.75f >= 1.0f) { f *= 0.75f; lvl++; }
    return lvl;
}

// Case (col, row) d'une grille cols x rows, centree sur (cx, cy), large de dstW pixels (taille quelconque)
static void drawThemeCell(uint32_t* fb, const ThemeSheet& sh, int cols, int rows, int col, int row,
                          float cx, float cy, float dstW, float grey = 0.0f, bool additive = false) {
    if (!sh.ok() || dstW < 2.0f) return;
    const float cellW0 = (float)sh.w0() / cols, cellH0 = (float)sh.h0() / rows;
    const int lvl = themePickLevel(sh, cellW0 / dstW);
    const ThemeLevel& L = sh.lv[lvl];
    const float ls = (float)L.w / (float)sh.w0();                 // echelle du niveau
    const float cellW = cellW0 * ls, cellH = cellH0 * ((float)L.h / (float)sh.h0());
    const float sx0 = col * cellW, sy0 = row * cellH;
    const float k = cellW / dstW;                                  // pixels source par pixel ecran
    const float dstH = cellH / k;
    const int x0 = std::max(0, (int)std::floor(cx - dstW * 0.5f)), x1 = std::min(W - 1, (int)std::ceil(cx + dstW * 0.5f));
    const int y0 = std::max(0, (int)std::floor(cy - dstH * 0.5f)), y1 = std::min(H - 1, (int)std::ceil(cy + dstH * 0.5f));
    const int cxMin = (int)std::floor(sx0), cxMax = std::min(L.w - 1, (int)std::ceil(sx0 + cellW) - 1);
    const int cyMin = (int)std::floor(sy0), cyMax = std::min(L.h - 1, (int)std::ceil(sy0 + cellH) - 1);
    const uint32_t* spr = L.px.data();
    static int s_ix[W]; static uint16_t s_fx[W]; static uint8_t s_m[W];
    for (int px = x0; px <= x1; px++) {
        float u = sx0 + ((float)px + 0.5f - (cx - dstW * 0.5f)) * k - 0.5f;
        int ix = (int)std::floor(u);
        s_ix[px] = ix; s_fx[px] = (uint16_t)((u - ix) * 256.0f);
        s_m[px] = (uint8_t)((ix >= cxMin && ix <= cxMax ? 1 : 0) | (ix + 1 >= cxMin && ix + 1 <= cxMax ? 2 : 0));
    }
    const uint32_t T = 0xFF000000u;
    for (int py = y0; py <= y1; py++) {
        float v = sy0 + ((float)py + 0.5f - (cy - dstH * 0.5f)) * k - 0.5f;
        int iy = (int)std::floor(v);
        uint32_t fy = (uint32_t)((v - iy) * 256.0f);
        bool in0 = iy >= cyMin && iy <= cyMax, in1 = iy + 1 >= cyMin && iy + 1 <= cyMax;
        if (!in0 && !in1) continue;
        const uint32_t* r0 = spr + (size_t)std::clamp(iy, 0, L.h - 1) * L.w;
        const uint32_t* r1 = spr + (size_t)std::clamp(iy + 1, 0, L.h - 1) * L.w;
        uint32_t* drow = fb + (size_t)py * W;
        for (int px = x0; px <= x1; px++) {
            int ix = s_ix[px]; uint8_t m = s_m[px];
            if (!m) continue;
            uint32_t t00 = (in0 && (m & 1)) ? r0[ix] : T, t10 = (in0 && (m & 2)) ? r0[ix + 1] : T;
            uint32_t t01 = (in1 && (m & 1)) ? r1[ix] : T, t11 = (in1 && (m & 2)) ? r1[ix + 1] : T;
            if ((t00 & t10 & t01 & t11) >= T) continue;
            themePutPx(drow[px], themeLerp4(themeLerp4(t00, t10, s_fx[px]), themeLerp4(t01, t11, s_fx[px]), fy), grey, additive);
        }
    }
}

// Meme case, preparee une fois a la taille exacte (moyenne de surface depuis l'original) puis copiee :
// pour les elements de taille fixe (boutons, lampes, multiplicateur, cadran, flammes)
static void drawThemeCellExact(uint32_t* fb, const ThemeSheet& sh, int cols, int rows, int col, int row,
                               float cx, float cy, float dstW, float grey = 0.0f, bool additive = false, int clipY0 = -100000) {
    if (!sh.ok() || dstW < 2.0f) return;
    const float cellW0 = (float)sh.w0() / cols, cellH0 = (float)sh.h0() / rows;
    const int ow = std::max(1, (int)std::lround(dstW));
    const int oh = std::max(1, (int)std::lround(dstW * cellH0 / cellW0));
    uint64_t key = ((uint64_t)(uintptr_t)&sh * 1000003ull) ^ ((uint64_t)col << 40) ^ ((uint64_t)row << 48) ^
                   ((uint64_t)cols << 56) ^ ((uint64_t)ow << 16) ^ (uint64_t)rows;
    auto it = g_themeExactCache.find(key);
    if (it == g_themeExactCache.end()) {
        if (g_themeExactCache.size() > 400) g_themeExactCache.clear();
        ThemeLevel L;
        L.w = ow; L.h = oh;
        L.px = themeAreaResample(sh.lv[0].px.data(), sh.w0(), sh.h0(), col * cellW0, row * cellH0, cellW0, cellH0, ow, oh);
        it = g_themeExactCache.emplace(key, std::move(L)).first;
    }
    const ThemeLevel& L = it->second;
    int dx0 = (int)std::lround(cx - ow * 0.5f), dy0 = (int)std::lround(cy - oh * 0.5f);
    for (int j = 0; j < oh; j++) {
        int py = dy0 + j;
        if ((unsigned)py >= (unsigned)H || py < clipY0) continue;
        uint32_t* drow = fb + (size_t)py * W;
        const uint32_t* srow = L.px.data() + (size_t)j * ow;
        int i0 = std::max(0, -dx0), i1 = std::min(ow, W - dx0);
        for (int i = i0; i < i1; i++) themePutPx(drow[dx0 + i], srow[i], grey, additive);
    }
}

// Note a partir du theme. lane : 0..4, ou -1 pour une note pendant la Star Power active (cyan).
static bool themeDrawGem(uint32_t* fb, float cx, float cy, float rx, int lane, bool isHopo, bool isStarPower, bool isMissed) {
    const NoteTheme& t = TH(TE_NOTES);
    if (!t.notes.ok()) return false;
    // Lignes deduites de la forme de la planche (cases carrees) :
    //   5 lignes (Guitar Hero) : 0 note, 1 HOPO, 2 Star Power, 3 Star Power HOPO, 4 Star Power active (2 cases)
    //   6 lignes (Rock Band)   : 0 note, 1 HOPO, 2 Star Power active, 3 active HOPO, 4 Star Power, 5 Star Power HOPO
    const ThemeSheet& sh = t.notes;
    int rows = std::max(1, (int)std::lround((double)sh.h0() * 5.0 / sh.w0()));
    int col, row;
    if (rows >= 6) {
        int l = lane >= 0 ? lane : std::clamp(g_themeGemLaneHint, 0, 4);
        if (lane < 0)         row = isHopo ? 3 : 2;
        else if (isStarPower) row = isHopo ? 5 : 4;
        else                  row = isHopo ? 1 : 0;
        col = l;
    } else if (lane < 0) { col = isHopo ? 1 : 0; row = std::min(4, rows - 1); }
    else                 { col = lane; row = std::min(rows - 1, isStarPower ? (isHopo ? 3 : 2) : (isHopo ? 1 : 0)); }
    // La note occupe ~87 % de sa case : la case fait 2,5 rayons de large
    drawThemeCell(fb, sh, 5, rows, col, row, cx, cy, rx * 2.5f, isMissed ? 1.0f : 0.0f);
    return true;
}

// Bouton de frette a partir du theme (taille fixe : prepare a la taille exacte)
static bool themeDrawFret(uint32_t* fb, float cx, float cy, float rx, int lane, bool isHeld, bool laneEnabled, bool isHit) {
    const NoteTheme& t = TH(TE_FRETS);
    if (!t.frets.ok() || lane < 0 || lane > 4) return false;
    int row = !laneEnabled ? 0 : (isHeld ? 1 : (isHit ? 2 : 0));
    drawThemeCellExact(fb, t.frets, 5, 3, lane, row, cx, cy, rx / 0.465f, laneEnabled ? 0.0f : 0.85f);
    return true;
}

// Pixel premultiplie melange dans le fond, avec une opacite supplementaire (0..256)
static inline void themeBlend(uint32_t& d, uint32_t sp, int extraAlpha256) {
    uint32_t a = 255u - (sp >> 24);
    if (a == 0) return;
    if (extraAlpha256 < 256) {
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
    const ThemeLevel& L = s.lv[0];
    const int w = L.w, h = L.h;
    float x = std::clamp(u, 0.0f, 1.0f) * (w - 1), y = std::clamp(v, 0.0f, 1.0f) * (h - 1);
    int ix = std::min((int)x, std::max(0, w - 2)), iy = std::min((int)y, std::max(0, h - 2));
    uint32_t fx = (uint32_t)((x - ix) * 256.0f), fy = (uint32_t)((y - iy) * 256.0f);
    const uint32_t* p0 = L.px.data() + (size_t)iy * w;
    const uint32_t* p1 = p0 + (h > 1 ? w : 0);
    int ix1 = w > 1 ? ix + 1 : ix;
    return themeLerp4(themeLerp4(p0[ix], p0[ix1], fx), themeLerp4(p1[ix], p1[ix1], fx), fy);
}

// Une ligne de l'ecran (y) couverte par une planche etiree de xl a xr ; v = position verticale dans l'image.
// Le niveau de taille est choisi d'apres la largeur ; colonnes en virgule fixe (pas de calcul flottant par pixel).
static void themeDrawRowStrip(uint32_t* fb, const ThemeSheet& s, int y, float xl, float xr, float v, int fade256) {
    if (!s.ok() || xr - xl < 2.0f || (unsigned)y >= (unsigned)H) return;
    const int lvl = themePickLevel(s, (float)s.w0() / (xr - xl));
    const ThemeLevel& L = s.lv[lvl];
    float fyF = std::clamp(v, 0.0f, 1.0f) * (L.h - 1);
    int iy = std::min((int)fyF, std::max(0, L.h - 2));
    uint32_t fy = (uint32_t)((fyF - iy) * 256.0f);
    const uint32_t* r0 = L.px.data() + (size_t)iy * L.w;
    const uint32_t* r1 = r0 + (L.h > 1 ? L.w : 0);
    uint32_t* row = fb + (size_t)y * W;
    int a = std::max(0, (int)std::floor(xl)), b = std::min(W - 1, (int)std::ceil(xr));
    // u en 16.16 : position dans le niveau choisi
    const float scale = (float)(L.w - 1) / (xr - xl);
    int64_t uFix = (int64_t)((((float)a + 0.5f - xl) * scale) * 65536.0f);
    const int64_t du = (int64_t)(scale * 65536.0f);
    const int64_t uMax = (int64_t)(L.w - 1) << 16;
    for (int px = a; px <= b; px++, uFix += du) {
        if (uFix < 0 || uFix > uMax) continue;
        int ix = (int)(uFix >> 16);
        int ix1 = std::min(ix + 1, L.w - 1);
        uint32_t fx = (uint32_t)((uFix >> 8) & 0xFF);
        themeBlend(row[px], themeLerp4(themeLerp4(r0[ix], r0[ix1], fx), themeLerp4(r1[ix], r1[ix1], fx), fy), fade256);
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
static bool themeDrawRockMeter(uint32_t* fb, float cx, float topY, float width, float rock01) {
    const NoteTheme& t = TH(TE_ROCK);
    int face = rock01 < 0.30f ? 0 : (rock01 < 0.55f ? 1 : 2);
    const ThemeSheet& f = t.rockFace[face].ok() ? t.rockFace[face] : (t.rockFace[1].ok() ? t.rockFace[1] : t.rockFace[2]);
    if (!f.ok()) return false;
    float height = f.h0() * (width / (float)f.w0());
    drawThemeCellExact(fb, f, 1, 1, 0, 0, cx, topY + height * 0.5f, width);
    // Aiguille : pivot au centre de rock_arr.png, a 70 % de la hauteur du cadran, longueur ~47 % de sa largeur,
    // angle de -65 deg (vide) a +65 deg (plein)
    const ThemeSheet& n = t.rockNeedle;
    if (!n.ok()) return true;
    float pivX = cx, pivY = topY + height * 0.70f;
    float nScale = (width * 0.47f) / (n.h0() * 0.5f);
    float ang = (-65.0f + 130.0f * std::clamp(rock01, 0.0f, 1.0f)) * 3.14159265f / 180.0f;
    float ca = std::cos(ang), sa = std::sin(ang);
    float halfW = n.w0() * 0.5f * nScale, halfH = n.h0() * 0.5f * nScale;
    int r = (int)std::ceil(std::sqrt(halfW * halfW + halfH * halfH)) + 2;
    for (int py = std::max(0, (int)pivY - r); py <= std::min(H - 1, (int)pivY + r); py++) {
        uint32_t* row = fb + (size_t)py * W;
        for (int px = std::max(0, (int)pivX - r); px <= std::min(W - 1, (int)pivX + r); px++) {
            float dx = (float)px + 0.5f - pivX, dy = (float)py + 0.5f - pivY;
            float lx = ( dx * ca + dy * sa) / nScale;
            float ly = (-dx * sa + dy * ca) / nScale;
            float u = (lx + n.w0() * 0.5f) / (float)n.w0(), v = (ly + n.h0() * 0.5f) / (float)n.h0();
            if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) continue;
            themeBlend(row[px], themeSample(n, u, v), 256);
        }
    }
    return true;
}

// Jauge de Star Power du theme : 6 lampes (splight.png : eteinte / chargee / active) le long du rail droit
template <typename CxFn>
static bool themeDrawSpLights(uint32_t* fb, CxFn cxAt, float top, float bot, float sp01, bool active) {
    const NoteTheme& t = TH(TE_SP);
    if (!t.spLight.ok()) return false;
    const ThemeSheet& s = t.spLight;
    float seg = (bot - top) / 6.0f;
    float cellAspect = (float)s.h0() / ((float)s.w0() / 3.0f);
    float w = std::min(seg / cellAspect * 1.05f, 34.0f);
    for (int i = 0; i < 6; i++) {
        float cy = bot - (i + 0.5f) * seg;
        bool lit = sp01 * 6.0f >= (float)i + 0.5f;
        drawThemeCellExact(fb, s, 3, 1, lit ? (active ? 2 : 1) : 0, 0, cxAt(cy), cy, w);
    }
    return true;
}

// Multiplicateur du theme : boitier (rockmeter.png, si c'est un boitier a anneau) et tube lumineux
// (mult.png, 8 cases : x1, x2, x3, x4, puis x2, x4, x6, x8 pendant la Star Power)
static bool themeDrawMultiplier(uint32_t* fb, float cx, float cy, int mult, bool spActive, float scale = 1.0f) {
    const NoteTheme& t = TH(TE_MULT);
    if (!t.multTubes.ok()) return false;
    int idx = spActive ? (mult >= 8 ? 7 : mult >= 6 ? 6 : mult >= 4 ? 5 : 4) : std::clamp(mult, 1, 4) - 1;
    float tubeCx = cx, tubeCy = cy, tubeW = 92.0f * scale;
    const ThemeSheet& hs = t.multHousing;
    // Le boitier a anneau (Guitar Hero III) est presque carre ; les panneaux de score (GH I / II) ne servent pas ici
    bool housing = hs.ok() && std::fabs((float)hs.h0() / hs.w0() - 0.97f) < 0.05f;
    if (housing) {
        float hw = 150.0f * scale, hh = hw * (float)hs.h0() / (float)hs.w0();
        drawThemeCellExact(fb, hs, 1, 1, 0, 0, cx, cy, hw);
        tubeCx = cx + (0.475f - 0.5f) * hw;
        tubeCy = cy + (0.585f - 0.5f) * hh;
        tubeW = hw * 0.62f;
    }
    drawThemeCellExact(fb, t.multTubes, 1, 8, 0, idx, tubeCx, tubeCy, tubeW);
    return true;
}

// ---------------------------------------------------------------- Score, serie et etoiles du theme
// Texte dans un cadre de l'image (ox, oy, iw, ih a l'ecran) : une case par chiffre (alignes a droite, cases vides
// a gauche, ou remplies de 0 si pad), ou texte libre aligne a droite qui se resserre s'il deborde
static void themeScoreText(uint32_t* fb, const NoteTheme& t, float ox, float oy, float iw, float ih, const float* rect,
                           const std::vector<float>& cells, const std::string& ink, const char* text, bool pad) {
    const ThemeScoreLayout& L = t.scoreLay;
    const float rx0 = ox + rect[0] * iw, ry0 = oy + rect[1] * ih, rx1 = ox + rect[2] * iw, ry1 = oy + rect[3] * ih;
    const float cy = (ry0 + ry1) * 0.5f, dstH = (ry1 - ry0) * 0.92f;
    auto idxOf = [](char c) { return c == ',' ? 10 : (c == 'x' ? 11 : (c >= '0' && c <= '9' ? c - '0' : -1)); };
    auto sheetFor = [&](int cell, const float*& wv) -> const ThemeSheet& {
        char k = ink.empty() ? 'L' : ink[std::min((int)ink.size() - 1, std::max(0, cell))];
        if (ink.size() == 1) k = ink[0];
        bool dark = (k == 'D' || k == 'd') && t.digitsD.ok();
        wv = dark ? L.wd : L.wl;
        return dark ? t.digitsD : t.digitsL;
    };
    int n = (int)strlen(text);
    const int nc = (int)cells.size() / 2;
    if (nc > 0 && n <= nc) {
        std::string s(text);
        if (pad) s = std::string(nc - n, '0') + s;
        n = (int)s.size();
        for (int i = 0; i < n; i++) {
            int c = nc - n + i, k = idxOf(s[i]);
            if (k < 0) continue;
            const float* wv;
            const ThemeSheet& sh = sheetFor(c, wv);
            float cellW = dstH * ((float)sh.w0() / 12.0f) / (float)sh.h0();
            float cx = ox + (cells[2 * c] + cells[2 * c + 1]) * 0.5f * iw;
            drawThemeCellExact(fb, sh, 12, 1, k, 0, cx, cy, cellW);
        }
        return;
    }
    const float* wv;
    const ThemeSheet& sh = sheetFor(0, wv);
    float cellW = dstH * ((float)sh.w0() / 12.0f) / (float)sh.h0();
    float total = 0.0f;
    for (int i = 0; i < n; i++) { int k = idxOf(text[i]); if (k >= 0) total += wv[k] * cellW; }
    if (total <= 0.0f) return;
    float sc = std::min(1.0f, (rx1 - rx0) / total);
    float x = rx1 - total * sc;
    for (int i = 0; i < n; i++) {
        int k = idxOf(text[i]);
        if (k < 0) continue;
        float adv = wv[k] * cellW * sc;
        drawThemeCellExact(fb, sh, 12, 1, k, 0, x + adv * 0.5f, cy, cellW * sc);
        x += adv;
    }
}

// ---------------------------------------------------------------- Disposition d'origine de chaque jeu
// hud/screen.txt (coordonnees d'un ecran 1920 x 1080) : place du score, de la jauge de rock et des lampes de
// Star Power comme dans le jeu d'origine. Sans ce fichier (Studio), la disposition Studio est gardee.
//   score_pos=x,y   score_mode=up (x = gauche, y = bas, le bloc monte) ou down (x = droite, y = haut)
//   rock_pos=cx,bas,largeur      sp_on_rock=1 (lampes posees sur la jauge de rock, Guitar Hero III)
struct ThemeScreen {
    bool loaded = false, hasScore = false, scoreDown = false, hasRock = false, spOnRock = false;
    float scoreX = 0, scoreY = 0, rockCx = 0, rockBottom = 0, rockW = 0;
};
static std::map<std::string, ThemeScreen> g_themeScreens;
static const ThemeScreen& themeScreenOf(int e) {
    static const ThemeScreen none;
    if (!g_themeFor[e]) return none;
    const std::string& name = g_themeFor[e]->name;
    ThemeScreen& s = g_themeScreens[name];
    if (s.loaded) return s;
    s.loaded = true;
    FILE* f = fopen((std::string(NOTE_THEMES_DIR) + "/" + name + "/hud/screen.txt").c_str(), "rb");
    if (!f) return s;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        float a = 0, b = 0, c = 0;
        if (sscanf(line, "score_pos=%f,%f", &a, &b) == 2) { s.hasScore = true; s.scoreX = a; s.scoreY = b; }
        else if (strncmp(line, "score_mode=down", 15) == 0) s.scoreDown = true;
        else if (sscanf(line, "rock_pos=%f,%f,%f", &a, &b, &c) == 3) { s.hasRock = true; s.rockCx = a; s.rockBottom = b; s.rockW = c; }
        else if (strncmp(line, "sp_on_rock=1", 12) == 0) s.spOnRock = true;
    }
    fclose(f);
    return s;
}

// Jauge de rock : place d'origine du theme (bas de l'ecran) ; derniere position dessinee gardee pour les lampes
static float g_themeRockCx = 0, g_themeRockTop = 0, g_themeRockW = 0;
static void themeRockPlace(float& cx, float& top, float& width) {
    const ThemeScreen& s = themeScreenOf(TE_ROCK);
    const NoteTheme& t = TH(TE_ROCK);
    const ThemeSheet& f = t.rockFace[1].ok() ? t.rockFace[1] : (t.rockFace[2].ok() ? t.rockFace[2] : t.rockFace[0]);
    if (s.hasRock && f.ok()) {
        cx = s.rockCx; width = s.rockW;
        top = s.rockBottom - width * f.h0() / f.w0();
    }
    g_themeRockCx = cx; g_themeRockTop = top; g_themeRockW = width;
}

// Lampes de Star Power posees sur la jauge de rock (Guitar Hero III) : 6 lampes cote a cote au-dessus du cadran
static bool themeDrawSpOnRock(uint32_t* fb, float sp01, bool active) {
    if (!g_themeFor[TE_SP] || g_themeFor[TE_SP] != g_themeFor[TE_ROCK] || !themeScreenOf(TE_SP).spOnRock) return false;
    const ThemeSheet& s = TH(TE_SP).spLight;
    if (!s.ok() || g_themeRockW <= 0.0f) return false;
    float lw = g_themeRockW * 0.105f;
    float lh = lw * s.h0() / (s.w0() / 3.0f);
    for (int i = 0; i < 6; i++) {
        float lcx = g_themeRockCx + (i - 2.5f) * lw * 1.08f;
        bool lit = sp01 * 6.0f >= (float)i + 0.5f;
        drawThemeCellExact(fb, s, 3, 1, lit ? (active ? 2 : 1) : 0, 0, lcx, g_themeRockTop - lh * 0.30f, lw);
    }
    return true;
}

// Boitier du multiplicateur du meme theme qui sert de panneau de score (Guitar Hero III : score dans la fenetre
// du haut, multiplicateur dans l'anneau)
static bool themeScoreUsesHousing() {
    const NoteTheme& t = TH(TE_SCORE);
    return t.scoreLay.hasHousing && g_themeFor[TE_SCORE] == g_themeFor[TE_MULT] && TH(TE_MULT).multHousing.ok() &&
           TH(TE_MULT).multTubes.ok();
}
// Le panneau de score du theme montre deja le multiplicateur : pas de second multiplicateur
static bool themeScoreShowsMult() {
    return g_themeFor[TE_SCORE] && g_themeFor[TE_SCORE] == g_themeFor[TE_MULT] &&
           (TH(TE_SCORE).scoreLay.hasMult || themeScoreUsesHousing());
}
static float g_themeScoreRight = 0.0f, g_themeScoreBottom = 0.0f;   // position Studio du bloc score en jeu (HUD)

// Panneau utilise (planche, largeur a l'echelle 1, cadre du score)
static const ThemeSheet& themeScorePanel(float& w1, const float*& rect) {
    const NoteTheme& t = TH(TE_SCORE);
    if (themeScoreUsesHousing()) { w1 = t.scoreLay.housingW; rect = t.scoreLay.housingRect; return TH(TE_MULT).multHousing; }
    w1 = t.scoreLay.panelW; rect = t.scoreLay.scoreRect;
    return t.scorePanel;
}

// Taille du bloc score (panneau + etoiles + compteur de serie) a l'echelle 1
static bool themeScoreHudSize(float& w, float& h) {
    const NoteTheme& t = TH(TE_SCORE);
    const ThemeScoreLayout& L = t.scoreLay;
    if (!L.ok || !t.scorePanel.ok() || !t.digitsL.ok()) return false;
    float pw1; const float* rect;
    const ThemeSheet& P = themeScorePanel(pw1, rect);
    w = std::max(pw1, 5.0f * (L.starSize + 4.0f));
    h = pw1 * P.h0() / P.w0() + 6.0f + L.starSize;
    if (L.hasCounter && t.scoreCounter.ok()) {
        w = std::max(w, L.counterW);
        h += 6.0f + L.counterW * t.scoreCounter.h0() / t.scoreCounter.w0();
    }
    return true;
}

// Bloc score du theme : panneau (score, multiplicateur et points de progression si le theme les prevoit),
// 5 etoiles (dorees a partir de 6) et compteur de serie.
//   mode 0 : (ax, ay) = coin bas droit, le bloc monte (panneau en bas), aligne a droite
//   mode 1 : (ax, ay) = coin bas gauche, le bloc monte, aligne a gauche
//   mode 2 : (ax, ay) = coin haut droit, le bloc descend (panneau en haut), aligne a droite
static bool themeDrawScoreHud(uint32_t* fb, float ax, float ay, float scale, int score, int mult, int combo,
                              int pips, int stars, double starProg, bool spActive = false, int mode = 0) {
    const NoteTheme& t = TH(TE_SCORE);
    const ThemeScoreLayout& L = t.scoreLay;
    if (!L.ok || !t.scorePanel.ok() || !t.digitsL.ok()) return false;
    float pw1; const float* rect;
    const ThemeSheet& P = themeScorePanel(pw1, rect);
    const bool housing = themeScoreUsesHousing();
    const float pw = pw1 * scale, ph = pw * P.h0() / P.w0();
    const bool down = (mode == 2), leftAl = (mode == 1);
    auto xOf = [&](float w) { return leftAl ? ax : ax - w; };     // bord gauche d'un element de largeur w
    const float px = xOf(pw), py = down ? ay : ay - ph;
    drawThemeCellExact(fb, P, 1, 1, 0, 0, px + pw * 0.5f, py + ph * 0.5f, pw);
    if (housing) {   // tube du multiplicateur dans l'anneau (memes reperes que themeDrawMultiplier)
        int idx = spActive ? (mult >= 8 ? 7 : mult >= 6 ? 6 : mult >= 4 ? 5 : 4) : std::clamp(mult, 1, 4) - 1;
        drawThemeCellExact(fb, TH(TE_MULT).multTubes, 1, 8, 0, idx, px + 0.475f * pw, py + 0.585f * ph, pw * 0.62f);
    }
    if (!housing && L.hasDots && t.scoreDots.ok()) {
        int row = pips >= 10 ? 2 : (pips >= 5 ? 1 : 0);
        const float* d = L.dotsRect;
        drawThemeCellExact(fb, t.scoreDots, 1, 3, 0, row, px + (d[0] + d[2]) * 0.5f * pw, py + (d[1] + d[3]) * 0.5f * ph, (d[2] - d[0]) * pw);
    }
    char buf[32];
    const bool cells = !housing && !L.scoreCells.empty();
    if (cells) snprintf(buf, sizeof(buf), "%d", std::max(0, score));
    else {
        char raw[24]; snprintf(raw, sizeof(raw), "%d", std::max(0, score));
        int len = (int)strlen(raw), o = 0;
        for (int i = 0; i < len && o < 30; i++) { buf[o++] = raw[i]; if ((len - 1 - i) % 3 == 0 && i < len - 1) buf[o++] = ','; }
        buf[o] = 0;
    }
    static const std::vector<float> noCells;
    themeScoreText(fb, t, px, py, pw, ph, rect, cells ? L.scoreCells : noCells, L.scoreInk, buf, true);
    if (!housing && L.hasMult) {
        snprintf(buf, sizeof(buf), "x%d", std::clamp(mult, 1, 9));
        themeScoreText(fb, t, px, py, pw, ph, L.multRect, L.multCells, L.multInk, buf, false);
    }
    // Etoiles : gagnees, etoile suivante qui se remplit par le bas, dorees a partir de 6
    const float ss = L.starSize * scale, gap = 4.0f * scale;
    const float sy = down ? py + ph + 6.0f * scale : py - 6.0f * scale - ss;
    if (t.scoreStars.ok()) {
        const float rowW = 5.0f * ss + 4.0f * gap, rx = xOf(rowW);
        for (int i = 0; i < 5; i++) {
            float scx = rx + i * (ss + gap) + ss * 0.5f, scy = sy + ss * 0.5f;
            int col = stars >= 6 ? 2 : (i < stars ? 1 : 0);
            drawThemeCellExact(fb, t.scoreStars, 3, 1, col, 0, scx, scy, ss);
            if (stars < 5 && i == stars && starProg > 0.02)
                drawThemeCellExact(fb, t.scoreStars, 3, 1, 1, 0, scx, scy, ss, 0.0f, false,
                                   (int)std::lround(sy + ss * (1.0 - std::clamp(starProg, 0.0, 1.0))));
        }
    }
    if (L.hasCounter && t.scoreCounter.ok()) {
        const ThemeSheet& Cn = t.scoreCounter;
        float cw = L.counterW * scale, chh = cw * Cn.h0() / Cn.w0();
        float cx = xOf(cw), cy = down ? sy + ss + 6.0f * scale : sy - 6.0f * scale - chh;
        drawThemeCellExact(fb, Cn, 1, 1, 0, 0, cx + cw * 0.5f, cy + chh * 0.5f, cw);
        snprintf(buf, sizeof(buf), "%d", std::max(0, combo));
        themeScoreText(fb, t, cx, cy, cw, chh, L.counterRect, L.counterCells, L.counterInk, buf, false);
    }
    return true;
}

// Bloc score en jeu : place d'origine du theme (hud/screen.txt), sinon a gauche de la piste (place Studio)
static bool themeDrawScoreHudInGame(uint32_t* fb, int score, int mult, int combo, int pips, int stars, double prog, bool spActive) {
    float sw = 0, sh = 0;
    if (!themeScoreHudSize(sw, sh)) return false;
    const ThemeScreen& s = themeScreenOf(TE_SCORE);
    if (s.hasScore)
        return themeDrawScoreHud(fb, s.scoreX, s.scoreY, 1.0f, score, mult, combo, pips, stars, prog, spActive, s.scoreDown ? 2 : 1);
    if (g_themeScoreRight <= 0.0f) return false;
    float sc = std::min(1.0f, std::min((g_themeScoreBottom - 40.0f) / sh, (g_themeScoreRight - 24.0f) / sw));
    return themeDrawScoreHud(fb, g_themeScoreRight, g_themeScoreBottom, sc, score, mult, combo, pips, stars, prog, spActive, 0);
}

// Effet Studio d'une note touchee : halo de la couleur de la note qui s'elargit au-dessus du bouton, et anneau
// fin qui part vers l'exterieur ; le tout s'estompe en 0,3 s (ajout de lumiere, bords lisses)
static void studioHitGlow(uint32_t* fb, float cx, float cy, float laneW, double age, uint32_t col) {
    if (age < 0.0 || age > 0.30) return;
    float k = (float)(age / 0.30);
    float fade = 1.0f - k * k;                                         // reste vif plus longtemps, s'eteint a la fin
    // Tout reste dans le bouton : rayon du bouton = 0,465 x largeur de corde, ovale de rapport 0,425
    const float btnR = laneW * 0.465f, ratio = 0.425f;
    float rx = btnR * 0.80f;                                                // halo, a l'interieur du bouton
    float ringR = btnR * (0.25f + 0.62f * k), ringW = 2.5f + 2.5f * (1.0f - k);   // anneau : du centre au bord
    float ext = btnR + 2.0f;
    uint32_t cr = (col >> 16) & 0xFF, cg = (col >> 8) & 0xFF, cb = col & 0xFF;
    int x0 = std::max(0, (int)(cx - ext)), x1 = std::min(W - 1, (int)(cx + ext));
    int y0 = std::max(0, (int)(cy - ext * ratio)), y1 = std::min(H - 1, (int)(cy + ext * ratio));
    for (int py = y0; py <= y1; py++) {
        uint32_t* row = fb + (size_t)py * W;
        float dy = ((float)py + 0.5f - cy) / ratio;                          // ovale du bouton (perspective)
        for (int px = x0; px <= x1; px++) {
            float dx = (float)px + 0.5f - cx;
            float d = std::sqrt(dx * dx + dy * dy);
            float hd = d / rx;
            float halo = hd < 1.0f ? (1.0f - hd * hd) : 0.0f;              // doux au centre, nul au bord
            float rd = std::fabs(d - ringR);
            float ring = rd < ringW ? (1.0f - rd / ringW) : 0.0f;
            float a = std::min(1.0f, (halo * 1.5f + ring * 0.9f) * fade);   // halo bien visible
            if (a <= 0.01f) continue;
            uint32_t add = (uint32_t)(a * 255.0f);
            uint32_t d0 = row[px];
            // couleur de la note eclaircie vers le blanc au centre du halo
            uint32_t wr = std::min(255u, cr + (uint32_t)((255 - cr) * halo * 0.65f));
            uint32_t wg = std::min(255u, cg + (uint32_t)((255 - cg) * halo * 0.65f));
            uint32_t wb = std::min(255u, cb + (uint32_t)((255 - cb) * halo * 0.65f));
            uint32_t r = std::min(255u, ((d0 >> 16) & 0xFF) + ((wr * add) >> 8));
            uint32_t g = std::min(255u, ((d0 >> 8) & 0xFF) + ((wg * add) >> 8));
            uint32_t b = std::min(255u, (d0 & 0xFF) + ((wb * add) >> 8));
            row[px] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

// Lueur du theme (image en niveaux de gris sur fond noir) ajoutee en lumiere, teintee a la couleur de la frette
static void themeGlowAt(uint32_t* fb, const ThemeSheet& g, float cx, float cy, float size, float inten, uint32_t tint) {
    if (!g.ok() || size < 2.0f || inten <= 0.0f) return;
    int lvl = themePickLevel(g, (float)g.w0() / size);
    const ThemeLevel& L = g.lv[lvl];
    int x0 = std::max(0, (int)(cx - size * 0.5f)), x1 = std::min(W - 1, (int)(cx + size * 0.5f));
    int y0 = std::max(0, (int)(cy - size * 0.5f)), y1 = std::min(H - 1, (int)(cy + size * 0.5f));
    uint32_t tr = (tint >> 16) & 0xFF, tg = (tint >> 8) & 0xFF, tb = tint & 0xFF;
    for (int py = y0; py <= y1; py++) {
        float v = ((float)py + 0.5f - (cy - size * 0.5f)) / size * (L.h - 1);
        int iy = std::clamp((int)v, 0, L.h - 1);
        uint32_t* row = fb + (size_t)py * W;
        const uint32_t* srow = L.px.data() + (size_t)iy * L.w;
        for (int px = x0; px <= x1; px++) {
            float u = ((float)px + 0.5f - (cx - size * 0.5f)) / size * (L.w - 1);
            uint32_t sp = srow[std::clamp((int)u, 0, L.w - 1)];
            uint32_t lum = (((sp >> 16) & 0xFF) * 77 + ((sp >> 8) & 0xFF) * 151 + (sp & 0xFF) * 28) >> 8;
            lum = (uint32_t)(lum * inten);
            if (!lum) continue;
            uint32_t d = row[px];
            uint32_t r = std::min(255u, ((d >> 16) & 0xFF) + ((lum * (tr + 255) / 2) >> 8));
            uint32_t gg = std::min(255u, ((d >> 8) & 0xFF) + ((lum * (tg + 255) / 2) >> 8));
            uint32_t b = std::min(255u, (d & 0xFF) + ((lum * (tb + 255) / 2) >> 8));
            row[px] = 0xFF000000u | (r << 16) | (gg << 8) | b;
        }
    }
}

// Flamme du theme au-dessus d'un bouton touche : animation sur fond noir (ajout de lumiere). age : 0 .. 0,38 s.
static bool themeDrawHitFlame(uint32_t* fb, float cx, float baseY, float laneW, double age, uint32_t tint) {
    if (g_flamesNone) {                            // Studio : lueur de la couleur de la note (pas de flamme)
        studioHitGlow(fb, cx, baseY, laneW, age, tint);
        return true;
    }
    const NoteTheme& t = TH(TE_FLAMES);
    if (g_flamesGlow) {
        // Lueur : eclat a la couleur de la frette, qui grandit et s'estompe en 0,25 s (ajout de lumiere)
        const ThemeSheet& g = t.hitGlow;
        if (!g.ok() || age > 0.25) return g.ok();
        float k = (float)(age / 0.25);
        themeGlowAt(fb, g, cx, baseY - laneW * 0.12f, laneW * (0.9f + 0.7f * k), (1.0f - k) * (1.0f - k), tint);
        return true;
    }
    if (!t.flameAnim.ok()) return false;
    const ThemeSheet& s = t.flameAnim;
    int frames = std::max(1, (int)std::lround((double)s.w0() / (s.h0() * 0.5)));   // cases de 1 x 2
    int f = std::clamp((int)(age / 0.38 * frames), 0, frames - 1);
    float w = laneW * 0.95f;
    float h = w * (float)s.h0() / ((float)s.w0() / frames);
    drawThemeCellExact(fb, s, frames, 1, f, 0, cx, baseY - h * 0.5f + h * 0.12f, w, 0.0f, true);
    return true;
}

// Une ligne de trainee de note tenue (k : 0 ratee, 1..5 cordes, 6 Star Power).
// endV : 0 pour le corps, sinon position (0..1) dans l'embout arrondi du bout de la trainee.
static bool themeTailRow(uint32_t* fb, int k, int y, float xl, float xr, float endV) {
    const NoteTheme& t = TH(TE_TAILS);
    if (k < 0 || k > 6 || !t.tail[k].ok()) return false;
    if (endV > 0.0f && t.tailEnd[k].ok()) themeDrawRowStrip(fb, t.tailEnd[k], y, xl, xr, 1.0f - endV, 256);
    else themeDrawRowStrip(fb, t.tail[k], y, xl, xr, 0.5f, 256);
    return true;
}

// Le theme fournit-il cet element ? (d'apres le dernier parcours de /data/GH/themes)
static bool themeProvides(const std::string& name, int e) {
    for (size_t i = 0; i < g_noteThemeNames.size(); i++)
        if (g_noteThemeNames[i] == name) return (g_noteThemeElemMask[i] & (1u << e)) != 0;
    return false;
}

// Theme de jeu complet affiche dans les reglages : "" = Studio partout ; sinon le nom du theme, et
// custom = vrai seulement si un element a ete change a la main (un element que le theme ne fournit pas
// et qui reste en Studio ne compte pas)
static std::string themeWholeName(bool& custom) {
    custom = false;
    std::string cand;
    for (int e = 0; e < TE_COUNT && cand.empty(); e++) cand = themeSelBase(g_themeElemSel[e]);
    if (cand.empty()) { custom = !g_themeElemSel[TE_FLAMES].empty(); return cand; }
    for (int e = 0; e < TE_COUNT; e++)
        if (g_themeElemSel[e] != themeExpectedSel(cand, e)) custom = true;
    return cand;
}

// Decor de scene du theme choisi pour un morceau : une image au hasard de <theme>/stages ("" si aucun)
static std::string themePickStageImage() {
    std::string name = themeSelBase(g_themeElemSel[TE_STAGE]);
    if (name.empty()) return std::string();
    std::string sdir = std::string(NOTE_THEMES_DIR) + "/" + name + "/stages";
    std::vector<std::string> imgs;
    if (DIR* d = opendir(sdir.c_str())) {
        struct dirent* e;
        while ((e = readdir(d)) != nullptr) {
            std::string f = e->d_name;
            if (f.size() > 4 && (f.compare(f.size() - 4, 4, ".png") == 0 || f.compare(f.size() - 4, 4, ".jpg") == 0))
                imgs.push_back(sdir + "/" + f);
        }
        closedir(d);
    }
    if (imgs.empty()) return std::string();
    return imgs[(size_t)((sceKernelGetProcessTime() / 1000) % imgs.size())];
}

// Effet pendant une note longue tenue (partie de Hit effect). Renvoie faux pour le rendu Studio : l'appelant
// dessine alors les etincelles Studio. Theme avec flammes : la flamme reste allumee en boucle ;
// theme avec lueur : la lueur pulse doucement.
static bool themeDrawHoldEffect(uint32_t* fb, float cx, float baseY, float laneW, double now, uint32_t tint) {
    if (g_flamesNone || g_themeElemSel[TE_FLAMES] == THEME_FLAMES_STUDIO) return false;
    const NoteTheme& t = TH(TE_FLAMES);
    if (g_flamesGlow) {
        if (!t.hitGlow.ok()) return false;
        float pulse = 0.5f + 0.5f * std::sin((float)now * 9.0f);
        themeGlowAt(fb, t.hitGlow, cx, baseY - laneW * 0.12f, laneW * (1.0f + 0.15f * pulse), 0.55f + 0.35f * pulse, tint);
        return true;
    }
    if (!t.flameAnim.ok()) return false;
    const ThemeSheet& s = t.flameAnim;
    int frames = std::max(1, (int)std::lround((double)s.w0() / (s.h0() * 0.5)));
    // Boucle sur le milieu de l'animation (flamme haute), 14 images par seconde
    int a = std::min(frames - 1, frames / 3), b = std::max(a + 1, frames - frames / 4);
    int f = a + (int)((int64_t)(now * 14.0) % (b - a));
    float w = laneW * 0.95f;
    float h = w * (float)s.h0() / ((float)s.w0() / frames);
    drawThemeCellExact(fb, s, frames, 1, f, 0, cx, baseY - h * 0.5f + h * 0.12f, w, 0.0f, true);
    return true;
}
