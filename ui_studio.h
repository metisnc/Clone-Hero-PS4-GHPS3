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

// ---------------------------------------------------------------- Fiche d'un morceau
// Couleurs des 4 difficultes (vert, jaune, orange, rouge : comme les frettes)
static const uint32_t UI_DIFF_COLS[4] = { 0xFF3DD68Cu, 0xFFF5C542u, 0xFFF08A3Cu, 0xFFEF5350u };
static const char* UI_DIFF_NAMES[4] = { "Easy", "Medium", "Hard", "Expert" };

// Ligne "Album · Annee · Genre" (elements vides ignores)
static std::string uiSongMeta(const SongEntry& s) {
    std::string out;
    for (const std::string* part : { &s.album, &s.year, &s.genre }) {
        if (part->empty()) continue;
        if (!out.empty()) out += "  \xC2\xB7  ";
        out += *part;
    }
    return out;
}

// Pastilles de difficulte : nom + nombre de notes ; selected = difficulte choisie (-1 : aucune)
// Sur une ligne si la place le permet, sinon en grille 2 x 2. Renvoie la hauteur occupee.
static int uiDifficultyChips(uint32_t* fb, int x, int y0, int w, const SongEntry& s, int selected) {
    const int gap = 12, chipH = 74;
    const bool grid = (w - 3 * gap) / 4 < 200;
    const int perRow = grid ? 2 : 4;
    const int chipW = (w - (perRow - 1) * gap) / perRow;
    for (int d = 0; d < 4; d++) {
        int cx = x + (d % perRow) * (chipW + gap);
        int y = y0 + (d / perRow) * (chipH + gap);
        bool has = s.diffNoteCounts[d] > 0;
        bool sel = (d == selected);
        uiRoundRect(fb, cx, y, chipW, chipH, 12, sel ? UI_SURF_HI : UI_BG1);
        if (sel) uiRoundRect(fb, cx, y + chipH - 5, chipW, 5, 2, UI_DIFF_COLS[d]);
        uiDot(fb, cx + 20, y + 24, 6, has ? UI_DIFF_COLS[d] : UI_LINE);
        uiText(fb, cx + 34, y + 10, UI_DIFF_NAMES[d], has ? UI_TEXT : UI_TEXT3, UIF_SMALL_B, UI_ALIGN_LEFT, chipW - 40);
        char buf[32];
        if (has) snprintf(buf, sizeof(buf), "%d notes", s.diffNoteCounts[d]);
        else snprintf(buf, sizeof(buf), "%s", "-");
        uiText(fb, cx + 20, y + 40, buf, UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, chipW - 26);
    }
    return grid ? 2 * chipH + gap : chipH;
}

// Statistiques personnelles : 3 colonnes (meilleur score, precision, etoiles) ou "Pas encore joue"
static void uiSongStats(uint32_t* fb, int x, int y, int w, const SongEntry& s) {
    if (s.playCount <= 0 && s.bestScore <= 0) {
        uiText(fb, x, y + 14, "Not played yet", UI_TEXT3, UIF_BODY);
        return;
    }
    char buf[48];
    const int colW = w / 3;
    uiText(fb, x, y, "Best score", UI_TEXT3, UIF_SMALL);
    snprintf(buf, sizeof(buf), "%d", s.bestScore);
    uiText(fb, x, y + 30, buf, UI_TEXT, UIF_BODY_B, UI_ALIGN_LEFT, colW - 10);
    uiText(fb, x + colW, y, "Accuracy", UI_TEXT3, UIF_SMALL);
    snprintf(buf, sizeof(buf), "%d %%", s.bestAccuracy);
    uiText(fb, x + colW, y + 30, buf, UI_TEXT, UIF_BODY_B);
    uiText(fb, x + 2 * colW, y, "Plays", UI_TEXT3, UIF_SMALL);
    snprintf(buf, sizeof(buf), "%d", s.playCount);
    uiText(fb, x + 2 * colW, y + 30, buf, UI_TEXT, UIF_BODY_B);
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
    const int cardX = 860, cardY = 250, cardW = W - UI_MARGIN - cardX, cardH = 670;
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
        y += uiLineHeight(UIF_BODY) + 6;
        uiText(fb, infoX, y, uiSongMeta(s).c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, infoW);
        y += uiLineHeight(UIF_SMALL) + 26;
        uiRoundRect(fb, infoX, y, infoW, 1, 0, UI_LINE);
        y += 24;
        uiSongStats(fb, infoX, y, infoW, s);
        if (s.bestStars > 0) uiStars(fb, infoX, y + 90, s.bestStars);
        // Difficultes disponibles, sous la pochette
        uiDifficultyChips(fb, cardX + 40, artY + ALBUM_BOX_H + 30, cardW - 80, s, -1);
    }

    // Pied de page : aides + version
    static const UiHint hints[] = { {'X', "Select"}, {'U', "Navigate"}, {'S', "Change background"} };
    uiHintBar(fb, UI_MARGIN, H - 92, hints, 3);
    uiText(fb, W - UI_MARGIN, H - 84, BUILD_FULL_STR, UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
}

// ---------------------------------------------------------------- Liste des morceaux
struct UiSongListState {
    int selectedSong;
    int selectedDiff;
    const std::set<int>* checked;   // morceaux coches (selection multiple)
    const char* sortName;
    bool sortedAZ;
    const int* bucketCounts;        // [NUM_ALPHA_BUCKETS]
    bool sidebarFocused;
    int sidebarCursor;
    char* bannerText;               // message temporaire (ex. "ANALYSE TERMINEE")
    int* bannerTimer;
};

static void drawStudioSongList(uint32_t* fb, const std::vector<SongEntry>& catalog, const UiSongListState& st) {
    uiPageBackground(fb);
    const int total = (int)catalog.size();
    const int sel = total ? std::clamp(st.selectedSong, 0, total - 1) : 0;

    // ----- En-tete
    const int listX = UI_MARGIN + 20, listW = 1020;
    uiText(fb, listX, 56, "Quickplay", UI_TEXT, UIF_HEADING);
    char buf[160];
    snprintf(buf, sizeof(buf), "%d / %d", total ? sel + 1 : 0, total);
    int cw = uiText(fb, listX + uiTextWidth("Quickplay", UIF_HEADING) + 24, 68, buf, UI_TEXT3, UIF_SMALL);
    snprintf(buf, sizeof(buf), "Sort: %s", st.sortName);
    uiText(fb, listX + listW, 68, buf, UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
    (void)cw;
    uiGuitarStatus(fb, W - UI_MARGIN, 68);

    // ----- Index alphabetique (colonne de gauche)
    {
        const int sx = 62, sy = 140, step = 29;
        int cur = total ? getSongAlphaBucket(catalog[sel]) : -1;
        int focus = st.sidebarFocused ? st.sidebarCursor : cur;
        for (int b = 0; b < NUM_ALPHA_BUCKETS; b++) {
            int y = sy + b * step;
            bool has = st.bucketCounts[b] > 0;
            if (b == focus) uiRoundRect(fb, sx - 20, y - 2, 40, step - 2, 8, st.sidebarFocused ? uiAccent() : UI_SURF_HI);
            uint32_t col = (b == focus) ? (st.sidebarFocused ? UI_BG0 : uiAccent()) : has ? UI_TEXT3 : UI_LINE;
            uiText(fb, sx, y, g_alphaBucketShortLabels[b], col, UIF_SMALL_B, UI_ALIGN_CENTER);
        }
    }

    // ----- Liste
    const int top = 130, bottom = 960;
    if (total == 0) {
        uiText(fb, listX + listW / 2, 440, "No songs yet", UI_TEXT, UIF_HEADING, UI_ALIGN_CENTER);
        uiText(fb, listX + listW / 2, 500, "Add songs to /data/GH or use a store", UI_TEXT2, UIF_SMALL, UI_ALIGN_CENTER);
    } else {
        const int rowH = 74, headH = 46;
        // Hauteur occupee de "from" jusqu'a "to" inclus (separateurs de lettre compris)
        auto spanHeight = [&](int from, int to) {
            int h = 0;
            int prev = from > 0 ? getSongAlphaBucket(catalog[from - 1]) : -1;
            for (int i = from; i <= to; i++) {
                if (st.sortedAZ) {
                    int b = getSongAlphaBucket(catalog[i]);
                    if (b != prev) { h += headH; prev = b; }
                }
                h += rowH;
            }
            return h;
        };
        // Fenetre visible : la selection reste vers le tiers superieur...
        int first = std::max(0, sel - 3);
        // ...mais on avance tant que la ligne selectionnee depasserait le bas
        while (first < sel && spanHeight(first, sel) > bottom - top) first++;
        // ...et on remonte si la fin de liste laisse du vide
        while (first > 0 && spanHeight(first - 1, total - 1) <= bottom - top) first--;
        while (first < sel && spanHeight(first, sel) > bottom - top) first++;
        int y = top;
        int prevBucket = first > 0 ? getSongAlphaBucket(catalog[first - 1]) : -1;
        for (int i = first; i < total && y + rowH <= bottom; i++) {
            const SongEntry& s = catalog[i];
            if (st.sortedAZ) { // separateur de lettre
                int b = getSongAlphaBucket(s);
                if (b != prevBucket) {
                    if (y + headH + rowH > bottom) break;
                    uiText(fb, listX + 24, y + 12, g_alphaBucketShortLabels[b], uiAccent(), UIF_SMALL_B);
                    uiRoundRect(fb, listX + 60, y + 25, listW - 84, 1, 0, UI_LINE);
                    y += headH;
                    prevBucket = b;
                }
            }
            bool isSel = (i == sel);
            if (isSel) {
                uiRoundRect(fb, listX, y, listW, rowH - 6, 12, UI_SURF_HI);
                uiRoundRect(fb, listX, y + 14, 5, rowH - 34, 2, uiAccent());
            }
            int tx = listX + 24;
            if (st.checked && !st.checked->empty()) { // case a cocher (selection multiple)
                bool on = st.checked->count(i) > 0;
                uiRoundRect(fb, tx, y + 23, 22, 22, 5, on ? uiAccent() : UI_LINE);
                if (!on) uiRoundRect(fb, tx + 2, y + 25, 18, 18, 4, isSel ? UI_SURF_HI : UI_BG1);
                tx += 38;
            }
            const int rightW = 190;
            uiText(fb, tx, y + 7, s.title.c_str(), isSel ? UI_TEXT : UI_TEXT, UIF_BODY_B, UI_ALIGN_LEFT,
                   listX + listW - rightW - tx);
            uiText(fb, tx, y + 39, s.artist.c_str(), isSel ? UI_TEXT2 : UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT,
                   listX + listW - rightW - tx);
            // A droite : etoiles obtenues (ou duree)
            if (s.bestStars > 0) {
                uiStars(fb, listX + listW - 170, y + 18, s.bestStars, UIF_SMALL_B);
            } else if (!s.lengthStr.empty()) {
                uiText(fb, listX + listW - 24, y + 22, s.lengthStr.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
            }
            y += rowH;
        }
    }

    // ----- Fiche du morceau selectionne (colonne de droite)
    const int cardX = listX + listW + 50, cardY = 130, cardW = W - UI_MARGIN - cardX, cardH = 830;
    uiRoundRect(fb, cardX, cardY, cardW, cardH, 20, UI_SURF);
    if (total) {
        const SongEntry& s = catalog[sel];
        const int pad = 36;
        int artX = cardX + (cardW - ALBUM_BOX_W) / 2;
        uiAlbumArt(fb, artX, cardY + pad, s.albumArtPath, s.title);
        int x = cardX + pad, w = cardW - 2 * pad;
        int y = cardY + pad + ALBUM_BOX_H + 26;
        uiText(fb, x, y, s.title.c_str(), UI_TEXT, UIF_HEADING, UI_ALIGN_LEFT, w);
        y += uiLineHeight(UIF_HEADING) + 2;
        uiText(fb, x, y, s.artist.c_str(), UI_TEXT2, UIF_BODY, UI_ALIGN_LEFT, w);
        y += uiLineHeight(UIF_BODY) + 4;
        std::string meta = uiSongMeta(s);
        if (!s.lengthStr.empty()) meta += (meta.empty() ? "" : "  \xC2\xB7  ") + s.lengthStr;
        uiText(fb, x, y, meta.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, w);
        y += uiLineHeight(UIF_SMALL) + 22;
        uiSongStats(fb, x, y, w, s);
        uiDifficultyChips(fb, x, cardY + cardH - pad - (2 * 74 + 12), w, s, st.selectedDiff);
    }

    // ----- Message temporaire
    if (st.bannerTimer && *st.bannerTimer > 0) {
        (*st.bannerTimer)--;
        int tw = uiTextWidth(st.bannerText, UIF_BODY) + 60;
        uiRoundRect(fb, W / 2 - tw / 2, 890, tw, 56, 14, UI_SURF_HI);
        uiText(fb, W / 2, 890 + 14, st.bannerText, UI_TEXT, UIF_BODY, UI_ALIGN_CENTER);
    }

    // ----- Aides
    static const UiHint hints[] = {
        {'X', "Play"}, {'U', "Navigate"}, {'L', "Letter"}, {'R', "Sort"},
        {'P', "Song options"}, {'T', "Rescan"}, {'O', "Back"}
    };
    uiHintBar(fb, UI_MARGIN, H - 92, hints, 7);
}

#endif // UI_STUDIO_H
