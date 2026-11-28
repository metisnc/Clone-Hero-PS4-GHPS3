// ==============================================================================
// ui_studio.h - Interface "Studio" : palette, composants communs et ecrans refondus
//
// Principes : fond graphite sobre, une seule couleur d'accent (g_themeTrimPrimary, reglable
// par le theme), pas de cadre autour de chaque element (seule la selection est surlignee),
// hierarchie par la typographie (ui_text.h : DejaVu Sans normal / gras, plusieurs tailles).
//
// Inclus dans ps4_main.cpp apres les fonctions de dessin, la pochette (getCachedAlbumArt),
// les icones de boutons (drawPSButtonIcon) et le fond anime (renderMenuBackdrop).
// ==============================================================================
#ifndef UI_STUDIO_H
#define UI_STUDIO_H

// ---------------------------------------------------------------- Palette
static const uint32_t UI_BG0      = 0xFF0F1013u; // le plus sombre (bas de page)
static const uint32_t UI_BG1      = 0xFF17191Du; // fond de page
static const uint32_t UI_SURF     = 0xFF202328u; // cartes / panneaux
static const uint32_t UI_SURF_HI  = 0xFF2C3037u; // ligne selectionnee
static const uint32_t UI_LINE     = 0xFF343840u; // separateurs
static const uint32_t UI_TEXT     = 0xFFEDEFF3u; // texte principal
static const uint32_t UI_TEXT2    = 0xFFA3A9B5u; // texte secondaire
static const uint32_t UI_TEXT3    = 0xFF6E7480u; // details, aides
static const uint32_t UI_OK       = 0xFF3DD68Cu; // etat positif (guitare connectee)
static inline uint32_t uiAccent() { return g_themeTrimPrimary; }

static const int UI_MARGIN = 120; // marge laterale de toutes les pages

// ---------------------------------------------------------------- Formes
// Rectangle aux coins arrondis, anticrenele, avec transparence (alpha 0..256)
static void uiRoundRect(uint32_t* fb, int x, int y, int w, int h, int r, uint32_t col, int alpha = 256) {
    if (w <= 0 || h <= 0) return;
    r = std::max(0, std::min(r, std::min(w, h) / 2));
    for (int py = std::max(0, y); py < std::min(H, y + h); py++) {
        int ly = py - y;
        float cy = (ly < r) ? (float)(r - ly) - 0.5f : (ly >= h - r) ? (float)(ly - (h - r)) + 0.5f : 0.0f;
        uint32_t* row = fb + (size_t)py * W;
        for (int px = std::max(0, x); px < std::min(W, x + w); px++) {
            int lx = px - x;
            float cx = (lx < r) ? (float)(r - lx) - 0.5f : (lx >= w - r) ? (float)(lx - (w - r)) + 0.5f : 0.0f;
            int a = alpha;
            if (cx > 0.0f && cy > 0.0f) {
                float d = sqrtf(cx * cx + cy * cy) - (float)r;
                if (d >= 0.5f) continue;
                if (d > -0.5f) a = (int)(alpha * (0.5f - d));
            }
            row[px] = a >= 256 ? col : lerpCol(row[px], col, a);
        }
    }
}

static void uiDot(uint32_t* fb, int cx, int cy, int r, uint32_t col) {
    fillEllipseAA(fb, (float)cx, (float)cy, (float)r, (float)r, col);
}

// Fond de page : video de fond tres assombrie si elle est active, sinon degrade graphite
static void uiPageBackground(uint32_t* fb) {
    if (g_menuBgVideoEnabled && g_menuVideoModeActive && g_mp4Player.isDecodable) {
        renderMenuBackdrop(fb, 22);
        rectAlpha(fb, 0, 0, W, H, UI_BG1, 205);
    } else {
        gradRectV(fb, 0, 0, W, H, UI_BG1, UI_BG0);
    }
}

// ---------------------------------------------------------------- Aides de commandes
// Une aide = une touche + un libelle. Touches : 'X','O','T','S' (boutons / frettes),
// 'U' (haut/bas = strum a la guitare), 'L' (L1/R1 = bleu/orange), 'P' (Options/Start), 'R' (R2/PS).
struct UiHint { char key; const char* label; };

static int uiDrawKey(uint32_t* fb, int x, int cy, char key) {
    const int r = 15;
    switch (key) {
        case 'X': case 'O': case 'T': case 'S':
            drawPSButtonIcon(fb, (float)(x + r), (float)cy, (float)r, key);
            return 2 * r;
        case 'L':
            if (g_hdGuitarHints) {
                uiDot(fb, x + 11, cy, 11, g_hdGemCols[3]);
                uiDot(fb, x + 37, cy, 11, g_hdGemCols[4]);
                return 48;
            }
            break;
        default: break;
    }
    // Touches textuelles : petite pastille arrondie avec le nom
    const char* txt = key == 'U' ? (g_hdGuitarHints ? "STRUM" : "\xE2\x86\x91\xE2\x86\x93")
                    : key == 'L' ? "L1 R1" : key == 'P' ? (g_hdGuitarHints ? "START" : "OPTIONS")
                    : key == 'R' ? (g_hdGuitarHints ? "PS" : "R2") : "?";
    int tw = uiTextWidth(txt, UIF_SMALL_B);
    uiRoundRect(fb, x, cy - 15, tw + 20, 30, 8, UI_LINE);
    uiText(fb, x + 10, cy - uiLineHeight(UIF_SMALL_B) / 2, txt, UI_TEXT, UIF_SMALL_B);
    return tw + 20;
}

// Barre d'aide en bas de page (de gauche a droite a partir de x)
static void uiHintBar(uint32_t* fb, int x, int y, const UiHint* hints, int count) {
    int cy = y + 20;
    for (int i = 0; i < count; i++) {
        x += uiDrawKey(fb, x, cy, hints[i].key) + 10;
        x += uiText(fb, x, cy - uiLineHeight(UIF_SMALL) / 2, hints[i].label, UI_TEXT2, UIF_SMALL) + 40;
    }
}

// Etat de la guitare USB (pastille + texte), aligne a droite sur rightX
static void uiGuitarStatus(uint32_t* fb, int rightX, int y) {
    bool on = g_ghConnected.load();
    const char* txt = on ? "USB guitar connected" : "No USB guitar";
    int tw = uiTextWidth(txt, UIF_SMALL);
    uiText(fb, rightX, y, txt, on ? UI_TEXT2 : UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
    uiDot(fb, rightX - tw - 16, y + uiLineHeight(UIF_SMALL) / 2, 6, on ? UI_OK : UI_TEXT3);
}

// Pochette 360x360 (ou carre gris avec les initiales du titre si absente)
static void uiAlbumArt(uint32_t* fb, int x, int y, const std::string& artPath, const std::string& title) {
    if (!artPath.empty() && getCachedAlbumArt(artPath)) {
        for (int row = 0; row < ALBUM_BOX_H; row++) {
            int py = y + row;
            if ((unsigned)py >= (unsigned)H) continue;
            memcpy(fb + (size_t)py * W + x, g_cachedAlbumArtPixels + (size_t)row * ALBUM_BOX_W,
                   sizeof(uint32_t) * ALBUM_BOX_W);
        }
        return;
    }
    uiRoundRect(fb, x, y, ALBUM_BOX_W, ALBUM_BOX_H, 16, UI_SURF_HI);
    char ini[8] = {0};
    if (!title.empty()) ini[0] = (char)toupper((unsigned char)title[0]);
    uiText(fb, x + ALBUM_BOX_W / 2, y + ALBUM_BOX_H / 2 - uiLineHeight(UIF_TITLE) / 2, ini, UI_TEXT3,
           UIF_TITLE, UI_ALIGN_CENTER);
}

// Etoiles (0..5) : pleines en accent, vides en gris
static void uiStars(uint32_t* fb, int x, int y, int stars, int font = UIF_HEADING) {
    const char* full = "\xE2\x98\x85";
    int w = uiTextWidth(full, font);
    for (int i = 0; i < 5; i++) uiText(fb, x + i * (w + 6), y, full, i < stars ? uiAccent() : UI_LINE, font);
}

// ---------------------------------------------------------------- Menu principal
static void drawStudioMainMenu(uint32_t* fb, const std::vector<SongEntry>& catalog, int selectedSong, int cursor) {
    uiPageBackground(fb);

    // En-tete : nom de l'application + etat de la guitare
    uiText(fb, UI_MARGIN, 84, "Clone Hero", UI_TEXT, UIF_TITLE);
    uiText(fb, UI_MARGIN + 4, 84 + uiLineHeight(UIF_TITLE), "PS4 GUITAR EDITION", uiAccent(), UIF_SMALL_B);
    uiGuitarStatus(fb, W - UI_MARGIN, 100);

    // Menu : titre + description, seule l'entree selectionnee est surlignee
    char songsBuf[96];
    snprintf(songsBuf, sizeof(songsBuf), "%d songs in your library", (int)catalog.size());
    const char* titles[6] = { "Quickplay", "Enchor.us store", "Rhythmverse store",
                              "Animated backgrounds", "Settings", "Quit" };
    const char* subs[6] = { songsBuf, "Download community charts", "Download from rhythmverse.co",
                            "Live video backgrounds", "Calibration, language, display",
                            "Back to the PS4 home screen" };
    const int menuX = UI_MARGIN - 24, menuY = 250, rowH = 96, menuW = 620;
    for (int i = 0; i < 6; i++) {
        int y = menuY + i * rowH;
        bool sel = (i == cursor);
        if (sel) {
            uiRoundRect(fb, menuX, y, menuW, rowH - 12, 14, UI_SURF_HI);
            uiRoundRect(fb, menuX, y + 16, 6, rowH - 44, 3, uiAccent());
        }
        uiText(fb, menuX + 30, y + 10, titles[i], sel ? UI_TEXT : UI_TEXT2, UIF_HEADING, UI_ALIGN_LEFT, menuW - 50);
        uiText(fb, menuX + 30, y + 12 + uiLineHeight(UIF_HEADING), subs[i], sel ? UI_TEXT2 : UI_TEXT3, UIF_SMALL,
               UI_ALIGN_LEFT, menuW - 50);
    }

    // Vitrine : morceau selectionne (pochette, titre, artiste, records)
    const int cardX = 860, cardY = 250, cardW = W - UI_MARGIN - cardX, cardH = 560;
    uiRoundRect(fb, cardX, cardY, cardW, cardH, 20, UI_SURF);
    if (catalog.empty()) {
        uiText(fb, cardX + cardW / 2, cardY + cardH / 2 - 40, "No songs yet", UI_TEXT, UIF_HEADING, UI_ALIGN_CENTER);
        uiText(fb, cardX + cardW / 2, cardY + cardH / 2 + 10, "Add songs to /data/GH or use a store", UI_TEXT2,
               UIF_SMALL, UI_ALIGN_CENTER);
    } else {
        const SongEntry& s = catalog[std::clamp(selectedSong, 0, (int)catalog.size() - 1)];
        const int artX = cardX + 40, artY = cardY + 100;
        uiText(fb, cardX + 40, cardY + 36, "SELECTED SONG", uiAccent(), UIF_SMALL_B);
        uiAlbumArt(fb, artX, artY, s.albumArtPath, s.title);
        const int infoX = artX + ALBUM_BOX_W + 40, infoW = cardX + cardW - 40 - infoX;
        int y = artY;
        uiText(fb, infoX, y, s.title.c_str(), UI_TEXT, UIF_HEADING, UI_ALIGN_LEFT, infoW);
        y += uiLineHeight(UIF_HEADING) + 4;
        uiText(fb, infoX, y, s.artist.c_str(), UI_TEXT2, UIF_BODY, UI_ALIGN_LEFT, infoW);
        y += uiLineHeight(UIF_BODY) + 30;
        uiRoundRect(fb, infoX, y, infoW, 1, 0, UI_LINE);
        y += 26;
        if (s.playCount <= 0 && s.bestScore <= 0) {
            uiText(fb, infoX, y, "Not played yet", UI_TEXT3, UIF_BODY);
        } else {
            char buf[64];
            uiText(fb, infoX, y, "Best score", UI_TEXT3, UIF_SMALL);
            snprintf(buf, sizeof(buf), "%d", s.bestScore);
            uiText(fb, infoX + infoW, y, buf, UI_TEXT, UIF_BODY_B, UI_ALIGN_RIGHT);
            y += 44;
            uiText(fb, infoX, y, "Accuracy", UI_TEXT3, UIF_SMALL);
            snprintf(buf, sizeof(buf), "%d %%", s.bestAccuracy);
            uiText(fb, infoX + infoW, y, buf, UI_TEXT, UIF_BODY_B, UI_ALIGN_RIGHT);
            y += 44;
            uiText(fb, infoX, y, "Plays", UI_TEXT3, UIF_SMALL);
            snprintf(buf, sizeof(buf), "%d", s.playCount);
            uiText(fb, infoX + infoW, y, buf, UI_TEXT, UIF_BODY_B, UI_ALIGN_RIGHT);
            y += 56;
            uiStars(fb, infoX, y, s.bestStars);
        }
    }

    // Pied de page : aides + version
    static const UiHint hints[] = { {'X', "Select"}, {'U', "Navigate"}, {'S', "Change background"} };
    uiHintBar(fb, UI_MARGIN, H - 92, hints, 3);
    uiText(fb, W - UI_MARGIN, H - 84, BUILD_FULL_STR, UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
}

#endif // UI_STUDIO_H
