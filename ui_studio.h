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
    const int x0 = std::max(0, x), x1 = std::min(W, x + w);
    if (x0 >= x1) return;
    // Bande droite d'une ligne : remplissage simple (le calcul d'anticrenelage ne sert qu'aux coins)
    auto span = [&](uint32_t* row, int a, int b) {
        a = std::max(a, x0); b = std::min(b, x1);
        if (alpha >= 256) for (int px = a; px < b; px++) row[px] = col;
        else for (int px = a; px < b; px++) row[px] = lerpCol(row[px], col, alpha);
    };
    auto corner = [&](uint32_t* row, int a, int b, float cy) {
        a = std::max(a, x0); b = std::min(b, x1);
        for (int px = a; px < b; px++) {
            int lx = px - x;
            float cx = (lx < r) ? (float)(r - lx) - 0.5f : (float)(lx - (w - r)) + 0.5f;
            float d = sqrtf(cx * cx + cy * cy) - (float)r;
            if (d >= 0.5f) continue;
            int ca = d > -0.5f ? (int)(alpha * (0.5f - d)) : alpha;
            row[px] = ca >= 256 ? col : lerpCol(row[px], col, ca);
        }
    };
    for (int py = std::max(0, y); py < std::min(H, y + h); py++) {
        int ly = py - y;
        uint32_t* row = fb + (size_t)py * W;
        if (ly >= r && ly < h - r) { span(row, x, x + w); continue; }
        float cy = (ly < r) ? (float)(r - ly) - 0.5f : (float)(ly - (h - r)) + 0.5f;
        corner(row, x, x + r, cy);
        span(row, x + r, x + w - r);
        corner(row, x + w - r, x + w, cy);
    }
}

static void uiDot(uint32_t* fb, int cx, int cy, int r, uint32_t col) {
    fillEllipseAA(fb, (float)cx, (float)cy, (float)r, (float)r, col);
}

// Fond de page : video de fond tres assombrie si elle est active, sinon degrade graphite
static void uiPageBackground(uint32_t* fb) {
    // Une seule passe plein ecran : la video est teintee directement en graphite (equivalent de
    // l'ancien assombrissement en 2 passes, environ 82 % de graphite)
    if (g_menuBgVideoEnabled && g_menuVideoModeActive && g_mp4Player.isDecodable) {
        double t = (double)g_audioTicks.load() / (double)RATE;
        if (g_mp4Player.updateAndBlitMenuBackdrop(t, fb, UI_BG1, UI_BG1, 210)) return;
    }
    gradRectV(fb, 0, 0, W, H, UI_BG1, UI_BG0);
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
                    : key == 'R' ? (g_hdGuitarHints ? "PS" : "R2")
                    : key == 'H' ? "\xE2\x86\x90\xE2\x86\x92" : "?";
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

// ---------------------------------------------------------------- Valeurs de reglage
// Les valeurs arrivent sous l'ancienne forme texte : "< VALEUR >" (choix gauche / droite) ou
// "[PRESS X TO ...]" (action). Elles sont converties en vrais controles : valeur entre 2 fleches fines
// (sur la ligne selectionnee), ou bouton avec l'icone X ; les anciennes valeurs en majuscules sont
// reecrites en clair et traduites.
struct UiValue {
    int kind = 0;          // 0 texte, 1 choix (fleches), 2 action (bouton X)
    std::string text;      // valeur ou libelle du bouton
    std::string counter;   // "3/21" pour les listes, affiche discretement a gauche
    std::string note;      // texte discret devant un bouton ("Calibre")
};

struct UiValueAlias { const char* en; const char* niceEn; const char* niceFr; };
static const UiValueAlias g_uiValueAliases[] = {
    { "ON", "On", "Activé" },
    { "OFF", "Off", "Désactivé" },
    { "ON (RANDOM PER SONG)", "Random each song", "Au hasard à chaque morceau" },
    { "OFF (KEEP SELECTED)", "Keep the selected one", "Garder celle choisie" },
    { "ON (SONG MP4 OVERRIDES DEFAULT)", "Song video first", "Vidéo du morceau en priorité" },
    { "OFF (ALWAYS USE SELECTED BG)", "Always the selected one", "Toujours celle choisie" },
    { "ON (1080P LIVE VIDEO)", "Animated video", "Vidéo animée" },
    { "OFF (STATIC GRADIENT)", "Still background", "Fond fixe" },
    { "ON (GUITAR HERO FLUBS)", "On", "Activé" },
    { "OFF (SILENT MISS)", "Off", "Désactivé" },
    { "ON (HIGH FIDELITY APPLAUSE)", "On", "Activé" },
    { "OFF (MANUAL PLAY)", "Off", "Désactivé" },
    { "BOT AUTOPLAY ON", "On", "Activé" },
    { "ALL-TAPS ON", "Tap (all notes)", "Tap (toutes les notes)" },
    { "STANDARD STRUM & HOPO", "Strum & HOPO", "Grattage et HOPO" },
    { "APP-TILE GRID (NETFLIX / STREMIO)", "Tile grid", "Grille de vignettes" },
    { "CLASSIC WHEEL LIST", "List", "Liste" },
    { "FULL SONG", "Full song", "Morceau entier" },
    { "R2 TRIGGER / TOUCHPAD", "R2 / touchpad", "R2 / pavé tactile" },
    { "SOLID ASPHALT (100%)", "Opaque", "Opaque" },
    { "TRANSLUCENT GLASS (80%)", "Translucent (80 %)", "Transparente (80 %)" },
    { "SHOWN", "Shown", "Affichées" },
    { "HIDDEN", "Hidden", "Masquées" },
};
// Actions : libelle court du bouton, et note discrete eventuelle
struct UiActionAlias { const char* en; const char* btnEn; const char* btnFr; const char* noteEn; const char* noteFr; };
static const UiActionAlias g_uiActionAliases[] = {
    { "PRESS X TO RESTORE DEFAULT", "Restore", "Restaurer", "", "" },
    { "PRESS X TO OPEN VIEWER", "Open", "Ouvrir", "", "" },
    { "PRESS X TO RESCAN MP4S", "Refresh", "Actualiser", "", "" },
    { "PRESS X TO AUDITION FLUB SFX", "Listen", "Écouter", "", "" },
    { "PRESS X TO RESCAN STORAGE", "Refresh", "Actualiser", "", "" },
    { "PRESS X TO START", "Start", "Commencer", "", "" },
    { "AUTO - PRESS X TO CALIBRATE", "Calibrate", "Calibrer", "Automatic", "Automatique" },
    { "CALIBRATED - PRESS X TO REDO", "Redo", "Refaire", "Calibrated", "Calibré" },
    { "NO USB GUITAR", "", "", "No USB guitar", "Pas de guitare USB" },
};

static UiValue uiParseValue(const char* raw) {
    UiValue v;
    if (!raw) return v;
    std::string s(raw);
    const bool fr = (g_language == LANG_FR);
    if (s.size() >= 4 && s.compare(0, 2, "< ") == 0) {
        size_t end = s.find(" >", 2);
        if (end != std::string::npos) {
            v.kind = 1;
            std::string inner = s.substr(2, end - 2);
            bool found = false;
            for (const auto& a : g_uiValueAliases) {
                if (inner == a.en) { v.text = fr ? a.niceFr : a.niceEn; found = true; break; }
            }
            if (!found) {
                // Traduction de la forme complete (motifs "< TEINTE : %d° >" etc.), puis on retire les chevrons
                std::string t = hdTr(("< " + inner + " >").c_str());
                if (t.size() >= 4 && t.compare(0, 2, "< ") == 0 && t.compare(t.size() - 2, 2, " >") == 0) inner = t.substr(2, t.size() - 4);
                v.text = inner;
            }
            // Valeur entierement en majuscules (sans accent) : en minuscules avec majuscule initiale,
            // en gardant les sigles courts (USB, MP4...) et les mots contenant des chiffres
            {
                // Lettres minuscules presentes ? (ASCII, ou accentuees UTF-8 : C3 A0..BF)
                bool hasLower = false;
                for (size_t k = 0; k < v.text.size(); k++) {
                    unsigned char c = (unsigned char)v.text[k];
                    if (c >= 'a' && c <= 'z') hasLower = true;
                    if (c == 0xC3 && k + 1 < v.text.size() && (unsigned char)v.text[k + 1] >= 0xA0) hasLower = true;
                }
                if (!hasLower) {
                    // Mot par mot : lettres apres la premiere en minuscules (accents compris, C3 80..9E -> +0x20) ;
                    // les mots de 3 lettres ou moins (USB, MP4, GH...) restent en majuscules
                    std::string& t = v.text;
                    size_t i = 0;
                    bool firstWord = true;   // seul le premier mot garde sa majuscule
                    while (i < t.size()) {
                        while (i < t.size() && !((t[i] >= 'A' && t[i] <= 'Z') || (unsigned char)t[i] == 0xC3)) i++;
                        size_t j = i; int letters = 0;
                        while (j < t.size() && ((t[j] >= 'A' && t[j] <= 'Z') || (unsigned char)t[j] == 0xC3)) {
                            j += ((unsigned char)t[j] == 0xC3) ? 2 : 1; letters++;
                        }
                        if (letters > 0 && letters < 4) firstWord = false;
                        if (letters >= 4) {
                            size_t k = firstWord ? i + (((unsigned char)t[i] == 0xC3) ? 2 : 1) : i;
                            firstWord = false;
                            while (k < j) {
                                if ((unsigned char)t[k] == 0xC3 && k + 1 < j) {
                                    unsigned char b = (unsigned char)t[k + 1];
                                    if (b >= 0x80 && b <= 0x9E && b != 0x97) t[k + 1] = (char)(b + 0x20);
                                    k += 2;
                                } else { t[k] = (char)(t[k] - 'A' + 'a'); k++; }
                            }
                        }
                        i = j;
                    }
                    // Noms propres a garder avec leurs majuscules
                    const char* names[][2] = { { "Guitar Hero", "Guitar Hero" }, { "Rock Band", "Rock Band" } };
                    for (auto& nm : names) {
                        std::string low = nm[0];
                        for (char& c : low) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                        for (size_t p = 0; p + low.size() <= t.size(); p++) {
                            bool eq = true;
                            for (size_t q = 0; q < low.size() && eq; q++) {
                                char c = t[p + q]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                                if (c != low[q]) eq = false;
                            }
                            if (eq) t.replace(p, low.size(), nm[1]);
                        }
                    }
                }
            }
            // Compteur en tete : "[3/21] Nom" -> compteur "3/21", texte "Nom"
            if (!v.text.empty() && v.text[0] == '[') {
                size_t cb = v.text.find(']');
                if (cb != std::string::npos) {
                    v.counter = v.text.substr(1, cb - 1);
                    v.text = v.text.substr(cb + 1);
                    while (!v.text.empty() && v.text[0] == ' ') v.text.erase(0, 1);
                }
            }
            return v;
        }
    }
    if (s.size() >= 3 && s.front() == '[' && s.back() == ']') {
        std::string inner = s.substr(1, s.size() - 2);
        for (const auto& a : g_uiActionAliases) {
            if (inner == a.en) {
                v.kind = a.btnEn[0] ? 2 : 0;
                v.text = a.btnEn[0] ? (fr ? a.btnFr : a.btnEn) : (fr ? a.noteFr : a.noteEn);
                if (a.btnEn[0]) v.note = fr ? a.noteFr : a.noteEn;
                return v;
            }
        }
        std::string t = hdTr(raw);
        if (t.size() >= 2 && t.front() == '[' && t.back() == ']') t = t.substr(1, t.size() - 2);
        v.text = t;
        return v;
    }
    v.text = hdTr(raw);
    return v;
}

// Petite fleche fine (dir -1 = gauche, +1 = droite), centree sur (cx, cy)
static void uiChevron(uint32_t* fb, int cx, int cy, int dir, uint32_t col) {
    int px[3] = { cx - 3 * dir, cx + 4 * dir, cx - 3 * dir };
    int py[3] = { cy - 8, cy, cy + 8 };
    for (int sgm = 0; sgm < 2; sgm++)
        for (int k = 0; k <= 12; k++)
            uiDot(fb, px[sgm] + (px[sgm + 1] - px[sgm]) * k / 12, py[sgm] + (py[sgm + 1] - py[sgm]) * k / 12, 2, col);
}

// Dessine une valeur alignee a droite sur rightX, centree verticalement sur cy ; renvoie sa largeur
static int uiDrawValue(uint32_t* fb, int rightX, int cy, const UiValue& v, bool sel, int maxW, bool draw = true) {
    const int font = sel ? UIF_BODY_B : UIF_BODY;
    const int ty = cy - uiLineHeight(font) / 2;
    if (v.kind == 2) {
        // Bouton : icone X + libelle court ; note discrete a gauche
        int lw = uiTextWidth(v.text.c_str(), UIF_SMALL_B);
        int bw = 30 + 10 + lw + 32, bh = 42;
        int bx = rightX - bw;
        if (draw) {
            uiRoundRect(fb, bx, cy - bh / 2, bw, bh, 12, sel ? uiAccent() : UI_SURF_HI);
            uiDrawKey(fb, bx + 12, cy, 'X');
            uiTextRaw(fb, bx + 12 + 30 + 10, cy - uiLineHeight(UIF_SMALL_B) / 2, v.text.c_str(), sel ? UI_BG0 : UI_TEXT, UIF_SMALL_B);
        }
        int w = bw;
        if (!v.note.empty()) {
            int nw = uiTextWidth(v.note.c_str(), UIF_SMALL);
            if (draw) uiTextRaw(fb, bx - 16, cy - uiLineHeight(UIF_SMALL) / 2, v.note.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
            w += 16 + nw;
        }
        return w;
    }
    if (v.kind == 1) {
        // Valeur entre 2 fleches (les fleches n'apparaissent que sur la ligne selectionnee)
        const int arrowW = 22;
        int textRight = rightX - arrowW - 4;
        int tw = std::min(uiTextWidth(v.text.c_str(), font), std::max(40, maxW - 2 * arrowW - 60));
        int textLeft = textRight - tw;
        if (draw) {
            uiTextRaw(fb, textRight, ty, v.text.c_str(), sel ? UI_TEXT : UI_TEXT2, font, UI_ALIGN_RIGHT, tw + 2);
            if (sel) {
                uiChevron(fb, rightX - arrowW / 2, cy, +1, uiAccent());
                uiChevron(fb, textLeft - arrowW / 2 - 4, cy, -1, uiAccent());
            }
        }
        int w = (textRight - textLeft) + 2 * arrowW + 8;
        if (!v.counter.empty()) {
            int cw = uiTextWidth(v.counter.c_str(), UIF_SMALL);
            if (draw) uiTextRaw(fb, textLeft - arrowW - 12, cy - uiLineHeight(UIF_SMALL) / 2, v.counter.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
            w += cw + 12;
        }
        return w;
    }
    int tw = std::min(uiTextWidth(v.text.c_str(), font), maxW);
    if (draw) uiTextRaw(fb, rightX, ty, v.text.c_str(), sel ? UI_TEXT : UI_TEXT2, font, UI_ALIGN_RIGHT, maxW);
    return tw;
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
    // Decodage differe : une pochette n'est chargee qu'une fois la selection stable quelques images,
    // sinon le defilement rapide decode une image (10 a 50 ms) a chaque morceau survole.
    static std::string s_pending;
    static int s_stable = 0;
    bool ready = (artPath == g_cachedAlbumArtPath);
    if (!ready && !artPath.empty()) {
        if (artPath == s_pending) s_stable++;
        else { s_pending = artPath; s_stable = 0; }
        ready = (s_stable >= 6);
    }
    if (!artPath.empty() && ready && getCachedAlbumArt(artPath)) {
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

// ---------------------------------------------------------------- Logo (PNG integre, decode une fois)
// Pixels RGBA du logo, decodes une seule fois (nullptr si le decodage a echoue)
static const unsigned char* uiLogoPixels(int* w, int* h) {
    static unsigned char* s_px = nullptr;
    static int s_w = 0, s_h = 0;
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        int ch = 0;
        s_px = stbi_load_from_memory(g_logoPng, (int)g_logoPngLen, &s_w, &s_h, &ch, 4);
    }
    *w = s_w; *h = s_h;
    return s_px;
}

// Dessine le logo avec son alpha, centre sur cx ; renvoie sa hauteur (0 si le decodage a echoue).
static int uiDrawLogo(uint32_t* fb, int cx, int y) {
    int s_w = 0, s_h = 0;
    const unsigned char* s_px = uiLogoPixels(&s_w, &s_h);
    if (!s_px) return 0;
    int x = cx - s_w / 2;
    for (int j = 0; j < s_h; j++) {
        int py = y + j;
        if ((unsigned)py >= (unsigned)H) continue;
        uint32_t* row = fb + (size_t)py * W;
        const unsigned char* src = s_px + (size_t)j * s_w * 4;
        for (int i = 0; i < s_w; i++) {
            int px = x + i;
            if ((unsigned)px >= (unsigned)W) continue;
            int a = src[i * 4 + 3];
            if (a == 0) continue;
            uint32_t c = C(src[i * 4], src[i * 4 + 1], src[i * 4 + 2]);
            row[px] = a >= 255 ? c : lerpCol(row[px], c, a);
        }
    }
    return s_h;
}

// ---------------------------------------------------------------- Menu principal
// Menu d'accueil : 4 entrees ; "Boutiques" ouvre un sous-menu (Enchor.us, Rhythmverse, fonds animes)
static const int MAIN_MENU_ITEMS = 4;      // 0 Partie rapide, 1 Boutiques, 2 Reglages, 3 Quitter
static const int MAIN_MENU_STORES = 1;
static const int STORE_SUBMENU_ITEMS = 3;  // 0 Enchor.us, 1 Rhythmverse, 2 Fonds animes

static void drawStudioMainMenu(uint32_t* fb, const std::vector<SongEntry>& catalog, int selectedSong, int cursor,
                               bool subOpen = false, int subCursor = 0) {
    uiPageBackground(fb);

    // En-tete : logo et edition centres l'un sur l'autre, etat de la guitare a droite
    {
        const char* edition = "PS4 GUITAR EDITION";
        int edW = uiTextWidth(edition, UIF_SMALL_B);
        int lw = 0, lh = 0;
        uiLogoPixels(&lw, &lh);
        int colW = std::max(edW, lw);
        int cx = UI_MARGIN + colW / 2;
        int logoH = uiDrawLogo(fb, cx, 30);
        if (logoH > 0) {
            uiText(fb, cx, 30 + logoH + 8, edition, uiAccent(), UIF_SMALL_B, UI_ALIGN_CENTER);
        } else {
            uiText(fb, UI_MARGIN, 84, "Clone Hero", UI_TEXT, UIF_TITLE);
            uiText(fb, UI_MARGIN + 4, 84 + uiLineHeight(UIF_TITLE), edition, uiAccent(), UIF_SMALL_B);
        }
    }
    uiGuitarStatus(fb, W - UI_MARGIN, 100);

    // Menu : titres seuls, seule l'entree selectionnee est surlignee ; sous-menu des boutiques deplie en retrait
    const char* titles[MAIN_MENU_ITEMS] = { "Quickplay", "Stores", "Settings", "Quit" };
    const char* subTitles[STORE_SUBMENU_ITEMS] = { "Enchor.us store", "Rhythmverse store", "Animated backgrounds" };
    const int menuX = UI_MARGIN - 24, menuW = 620, rowH = 86, subRowH = 66;
    int y = 250;
    for (int i = 0; i < MAIN_MENU_ITEMS; i++) {
        bool sel = (i == cursor) && !(subOpen && i == MAIN_MENU_STORES);
        bool parentOfOpen = subOpen && i == MAIN_MENU_STORES;
        if (sel) {
            uiRoundRect(fb, menuX, y, menuW, rowH - 12, 14, UI_SURF_HI);
            uiRoundRect(fb, menuX, y + 18, 6, rowH - 48, 3, uiAccent());
        }
        uiText(fb, menuX + 30, y + (rowH - 12 - uiLineHeight(UIF_HEADING)) / 2, titles[i],
               (sel || parentOfOpen) ? UI_TEXT : UI_TEXT2, UIF_HEADING, UI_ALIGN_LEFT, menuW - 90);
        if (i == MAIN_MENU_STORES) {
            // Chevron : > ferme, v ouvert
            int chx = menuX + menuW - 44, chy = y + (rowH - 12) / 2;
            uint32_t chc = (sel || parentOfOpen) ? UI_TEXT2 : UI_TEXT3;
            // 3 points du chevron, relies par des segments epais (points ronds tous les pixels)
            int px[3], py[3];
            if (parentOfOpen) { px[0] = chx - 8; py[0] = chy - 4; px[1] = chx; py[1] = chy + 4; px[2] = chx + 8; py[2] = chy - 4; }
            else              { px[0] = chx - 4; py[0] = chy - 8; px[1] = chx + 4; py[1] = chy; px[2] = chx - 4; py[2] = chy + 8; }
            for (int sgm = 0; sgm < 2; sgm++)
                for (int k = 0; k <= 12; k++)
                    uiDot(fb, px[sgm] + (px[sgm + 1] - px[sgm]) * k / 12, py[sgm] + (py[sgm + 1] - py[sgm]) * k / 12, 2, chc);
        }
        y += rowH;
        if (parentOfOpen) {
            for (int j = 0; j < STORE_SUBMENU_ITEMS; j++) {
                bool ssel = (j == subCursor);
                int sx = menuX + 40;
                if (ssel) {
                    uiRoundRect(fb, sx, y, menuW - 40, subRowH - 10, 12, UI_SURF_HI);
                    uiRoundRect(fb, sx, y + 14, 5, subRowH - 38, 3, uiAccent());
                }
                uiText(fb, sx + 28, y + (subRowH - 10 - uiLineHeight(UIF_BODY_B)) / 2, subTitles[j],
                       ssel ? UI_TEXT : UI_TEXT2, UIF_BODY_B, UI_ALIGN_LEFT, menuW - 100);
                y += subRowH;
            }
            y += 8;
        }
    }

    // Vitrine : morceau selectionne (pochette, titre, artiste, records)
    const int cardX = 860, cardY = 250, cardW = W - UI_MARGIN - cardX, cardH = 610;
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
        uiTextRaw(fb, infoX, y, s.title.c_str(), UI_TEXT, UIF_HEADING, UI_ALIGN_LEFT, infoW);
        y += uiLineHeight(UIF_HEADING) + 4;
        uiTextRaw(fb, infoX, y, s.artist.c_str(), UI_TEXT2, UIF_BODY, UI_ALIGN_LEFT, infoW);
        y += uiLineHeight(UIF_BODY) + 6;
        uiTextRaw(fb, infoX, y, uiSongMeta(s).c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, infoW);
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
    static const UiHint subHints[] = { {'X', "Select"}, {'U', "Navigate"}, {'O', "Back"} };
    if (subOpen) uiHintBar(fb, UI_MARGIN, H - 92, subHints, 3);
    else         uiHintBar(fb, UI_MARGIN, H - 92, hints, 3);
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
                if (h > bottom - top) return h; // inutile d aller plus loin : on compare a la hauteur visible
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
            uiTextRaw(fb, tx, y + 7, s.title.c_str(), isSel ? UI_TEXT : UI_TEXT, UIF_BODY_B, UI_ALIGN_LEFT,
                   listX + listW - rightW - tx);
            uiTextRaw(fb, tx, y + 39, s.artist.c_str(), isSel ? UI_TEXT2 : UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT,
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
        uiTextRaw(fb, x, y, s.title.c_str(), UI_TEXT, UIF_HEADING, UI_ALIGN_LEFT, w);
        y += uiLineHeight(UIF_HEADING) + 2;
        uiTextRaw(fb, x, y, s.artist.c_str(), UI_TEXT2, UIF_BODY, UI_ALIGN_LEFT, w);
        y += uiLineHeight(UIF_BODY) + 4;
        std::string meta = uiSongMeta(s);
        if (!s.lengthStr.empty()) meta += (meta.empty() ? "" : "  \xC2\xB7  ") + s.lengthStr;
        uiTextRaw(fb, x, y, meta.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, w);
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

// ---------------------------------------------------------------- Fenetres et lignes d'option
// Voile sur l'ecran + panneau centre ; renvoie la position du panneau
static void uiModal(uint32_t* fb, int w, int h, int* outX, int* outY) {
    rectAlpha(fb, 0, 0, W, H, UI_BG0, 200);
    int x = (W - w) / 2, y = (H - h) / 2;
    uiRoundRect(fb, x, y, w, h, 24, UI_SURF);
    *outX = x; *outY = y;
}

// Ligne d'option : libelle a gauche, valeur a droite ; danger = texte rouge (suppression)
static void uiOptionRow(uint32_t* fb, int x, int y, int w, int h, const char* label, const char* value,
                        bool sel, bool danger = false, uint32_t barCol = 0) {
    if (sel) {
        uiRoundRect(fb, x, y, w, h, 12, UI_SURF_HI);
        uiRoundRect(fb, x, y + 12, 5, h - 24, 2, barCol ? barCol : uiAccent());
    }
    const uint32_t red = 0xFFEF5350u;
    int ty = y + (h - uiLineHeight(UIF_BODY)) / 2;
    UiValue v;
    int valueW = 0;
    if (value && *value) {
        v = uiParseValue(value);
        valueW = std::min(uiDrawValue(fb, x + w - 20, y + h / 2, v, sel, w / 2, false) + 10, w / 2);
    }
    uiText(fb, x + 26, ty, label, danger ? red : (sel ? UI_TEXT : UI_TEXT2), sel ? UIF_BODY_B : UIF_BODY,
           UI_ALIGN_LEFT, w - 60 - valueW);
    if (valueW) uiDrawValue(fb, x + w - 20, y + h / 2, v, sel, w / 2);
}

// Bouton horizontal (ecran de resultats, confirmations)
static void uiButton(uint32_t* fb, int x, int y, int w, int h, const char* label, bool sel, bool danger = false) {
    const uint32_t red = 0xFFEF5350u;
    uiRoundRect(fb, x, y, w, h, 14, sel ? (danger ? red : uiAccent()) : UI_SURF_HI);
    uiText(fb, x + w / 2, y + (h - uiLineHeight(UIF_BODY_B)) / 2, label, sel ? UI_BG0 : UI_TEXT, UIF_BODY_B,
           UI_ALIGN_CENTER, w - 30);
}

// ---------------------------------------------------------------- Choix de la difficulte
static void drawStudioDifficultyModal(uint32_t* fb, const SongEntry& s, int selectedDiff, bool tapMode) {
    int x, y;
    const int w = 900, h = 640;
    uiModal(fb, w, h, &x, &y);
    uiText(fb, x + 48, y + 40, "Choose difficulty", UI_TEXT, UIF_HEADING);
    uiTextRaw(fb, x + 48, y + 92, s.title.c_str(), UI_TEXT2, UIF_BODY_B, UI_ALIGN_LEFT, w - 96);
    uiTextRaw(fb, x + 48, y + 128, s.artist.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, w - 96);
    static const char* descs[4] = { "3 frets, relaxed speed", "4 frets", "5 frets", "Full chart with chords" };
    for (int d = 0; d < 4; d++) {
        int ry = y + 180 + d * 88;
        bool sel = (d == selectedDiff), has = s.diffNoteCounts[d] > 0;
        if (sel) {
            uiRoundRect(fb, x + 32, ry, w - 64, 76, 12, UI_SURF_HI);
            uiRoundRect(fb, x + 32, ry + 14, 5, 48, 2, UI_DIFF_COLS[d]);
        }
        uiDot(fb, x + 72, ry + 38, 9, has ? UI_DIFF_COLS[d] : UI_LINE);
        uiText(fb, x + 98, ry + 8, UI_DIFF_NAMES[d], has ? UI_TEXT : UI_TEXT3, UIF_BODY_B);
        uiText(fb, x + 98, ry + 42, descs[d], UI_TEXT3, UIF_SMALL);
        char buf[32];
        if (has) snprintf(buf, sizeof(buf), "%d notes", s.diffNoteCounts[d]);
        else snprintf(buf, sizeof(buf), "%s", "Not available");
        uiText(fb, x + w - 60, ry + 24, buf, sel ? UI_TEXT : UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
    }
    const UiHint hints[] = { {'X', "Start"}, {'T', tapMode ? "Tap mode: on" : "Tap mode: off"}, {'O', "Back"} };
    uiHintBar(fb, x + 48, y + h - 74, hints, 3);
}

// ---------------------------------------------------------------- Options du morceau
struct UiSongOptions {
    const SongEntry* song;
    int cursor;
    bool bulk;              // des morceaux sont coches
    size_t checkedCount;
    bool gridLayout;        // affichage actuel de la liste
    bool confirmSingle;     // confirmation de suppression d'un morceau
    bool confirmBulk;       // confirmation de suppression des morceaux coches
};

static void drawStudioSongOptions(uint32_t* fb, const UiSongOptions& o) {
    int x, y;
    const int w = 900, h = 620;
    uiModal(fb, w, h, &x, &y);
    const SongEntry& s = *o.song;
    uiText(fb, x + 48, y + 40, "Song options", UI_TEXT, UIF_HEADING);
    uiTextRaw(fb, x + 48, y + 92, s.title.c_str(), UI_TEXT2, UIF_BODY_B, UI_ALIGN_LEFT, w - 96);
    uiTextRaw(fb, x + 48, y + 128, s.artist.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, w - 96);
    char buf[128];
    if (o.confirmSingle || o.confirmBulk) {
        const uint32_t red = 0xFFEF5350u;
        if (o.confirmBulk) snprintf(buf, sizeof(buf), "Delete %zu songs from the PS4?", o.checkedCount);
        else snprintf(buf, sizeof(buf), "%s", "Delete this song from the PS4?");
        uiText(fb, x + w / 2, y + 220, buf, red, UIF_HEADING, UI_ALIGN_CENTER, w - 96);
        uiText(fb, x + w / 2, y + 280, "Its folder, audio and chart files will be removed from /data/GH.", UI_TEXT2,
               UIF_SMALL, UI_ALIGN_CENTER, w - 96);
        uiText(fb, x + w / 2, y + 312, "You can download it again from a store later.", UI_TEXT3, UIF_SMALL,
               UI_ALIGN_CENTER, w - 96);
        uiButton(fb, x + 120, y + 400, 300, 64, "Delete", true, true);
        uiButton(fb, x + w - 420, y + 400, 300, 64, "Keep", false);
        const UiHint hints[] = { {'X', "Delete"}, {'O', "Keep"} };
        uiHintBar(fb, x + 48, y + h - 74, hints, 2);
        return;
    }
    const char* labels[5];
    const char* values[5] = { "", "", "", "", "" };
    bool danger[5] = { false, false, false, false, false };
    if (!o.bulk) {
        labels[0] = "Play"; labels[1] = "Song list layout"; labels[2] = "Random highway";
        labels[3] = "Delete this song from the PS4"; labels[4] = "Back to the song list";
        values[1] = o.gridLayout ? "Grid" : "List";
        danger[3] = true;
    } else {
        snprintf(buf, sizeof(buf), "Delete the %zu checked songs", o.checkedCount);
        labels[0] = "Play"; labels[1] = buf; labels[2] = "Uncheck all songs";
        labels[3] = "Delete this song from the PS4"; labels[4] = "Back to the song list";
        danger[1] = danger[3] = true;
    }
    for (int i = 0; i < 5; i++)
        uiOptionRow(fb, x + 32, y + 180 + i * 72, w - 64, 64, labels[i], values[i], i == o.cursor, danger[i]);
    const UiHint hints[] = { {'X', "Confirm"}, {'O', "Close"} };
    uiHintBar(fb, x + 48, y + h - 74, hints, 2);
}

// ---------------------------------------------------------------- Pause
static void drawStudioPause(uint32_t* fb, const Chart& chart, const Game& g, int selectedDiff, int cursor,
                            const char* const* labels, const char* const* badges, int count, double now) {
    rectAlpha(fb, 0, 0, W, H, UI_BG0, 215);
    const int x = 160, y = 90, w = W - 320, h = 900;
    uiRoundRect(fb, x, y, w, h, 24, UI_SURF);

    // En-tete : titre, morceau, difficulte, progression
    uiText(fb, x + 48, y + 36, "Paused", UI_TEXT, UIF_HEADING);
    char buf[256];
    snprintf(buf, sizeof(buf), "%s  \xC2\xB7  %s", chart.title.c_str(), chart.artist.c_str());
    uiTextRaw(fb, x + 48, y + 88, buf, UI_TEXT2, UIF_BODY, UI_ALIGN_LEFT, w - 420);
    uiDot(fb, x + w - 250, y + 58, 8, UI_DIFF_COLS[std::clamp(selectedDiff, 0, 3)]);
    uiText(fb, x + w - 230, y + 44, UI_DIFF_NAMES[std::clamp(selectedDiff, 0, 3)], UI_TEXT, UIF_BODY_B);
    double total = chart.notes.empty() ? 180.0 : std::max(10.0, chart.notes.back().time + chart.notes.back().sustain);
    float prog = (float)std::clamp(now / total, 0.0, 1.0);
    uiRoundRect(fb, x + 48, y + 140, w - 96, 6, 3, UI_LINE);
    uiRoundRect(fb, x + 48, y + 140, std::max(6, (int)((w - 96) * prog)), 6, 3, uiAccent());

    // Colonne de gauche : options
    const int listW = 900;
    for (int i = 0; i < count; i++)
        uiOptionRow(fb, x + 32, y + 176 + i * 62, listW, 56, labels[i], badges[i], i == cursor,
                    i == count - 1 ? false : false);

    // Colonne de droite : performance en cours
    const int sx = x + 32 + listW + 48, sw = x + w - 48 - sx;
    int sy = y + 186;
    int judged = g.notesHit + g.misses;
    int acc = judged > 0 ? (g.notesHit * 100) / judged : 100;
    char score[32];
    formatCommaScoreBuf(g.score, score, sizeof(score));
    uiText(fb, sx, sy, "Score", UI_TEXT3, UIF_SMALL);
    uiText(fb, sx, sy + 26, score, UI_TEXT, UIF_TITLE, UI_ALIGN_LEFT, sw);
    sy += 100;
    uiStars(fb, sx, sy, g.getStarRating());
    sy += 80;
    struct { const char* label; char value[48]; } rows[3];
    rows[0].label = "Combo";       snprintf(rows[0].value, 48, "%d  (x%d)", g.combo, g.mult());
    rows[1].label = "Accuracy";    snprintf(rows[1].value, 48, "%d %%", acc);
    rows[2].label = "Star Power";  snprintf(rows[2].value, 48, "%d %%", (int)g.starPower);
    for (auto& r : rows) {
        uiRoundRect(fb, sx, sy, sw, 1, 0, UI_LINE);
        uiText(fb, sx, sy + 22, r.label, UI_TEXT3, UIF_SMALL);
        uiText(fb, sx + sw, sy + 18, r.value, UI_TEXT, UIF_BODY_B, UI_ALIGN_RIGHT);
        sy += 80;
    }

    // A la guitare, les reglages se font aux frettes bleue / orange (L1 / R1)
    const UiHint hints[] = { {'X', "Confirm"}, {g_hdGuitarHints ? 'L' : 'H', "Adjust"}, {'S', "Change background"}, {'P', "Resume"} };
    uiHintBar(fb, x + 48, y + h - 74, hints, 4);
}

// ---------------------------------------------------------------- Resultats
static void drawStudioResults(uint32_t* fb, const Chart& chart, const Game& g, int selectedDiff, int cursor) {
    uiPageBackground(fb);
    const int judged = g.notesHit + g.misses;
    const int acc = judged > 0 ? (g.notesHit * 100) / judged : 100;
    const bool fc = judged > 0 && g.misses == 0 && g.overstrums == 0;
    const int stars = g.getStarRating();
    const int d = std::clamp(selectedDiff, 0, 3);

    // En-tete
    uiText(fb, UI_MARGIN, 70, fc ? "Full combo!" : "Song complete", fc ? uiAccent() : UI_TEXT, UIF_HEADING);
    char buf[256];
    snprintf(buf, sizeof(buf), "%s  \xC2\xB7  %s", chart.title.c_str(), chart.artist.c_str());
    uiTextRaw(fb, UI_MARGIN, 120, buf, UI_TEXT2, UIF_BODY, UI_ALIGN_LEFT, 1200);
    uiDot(fb, W - UI_MARGIN - uiTextWidth(UI_DIFF_NAMES[d], UIF_BODY_B) - 20, 92, 8, UI_DIFF_COLS[d]);
    uiText(fb, W - UI_MARGIN, 76, UI_DIFF_NAMES[d], UI_TEXT, UIF_BODY_B, UI_ALIGN_RIGHT);

    // Carte de gauche : score, etoiles, statistiques
    const int lx = UI_MARGIN, ly = 190, lw = 820, lh = 560;
    uiRoundRect(fb, lx, ly, lw, lh, 20, UI_SURF);
    char score[32];
    formatCommaScoreBuf(g.score, score, sizeof(score));
    uiText(fb, lx + 48, ly + 40, "Score", UI_TEXT3, UIF_SMALL);
    uiText(fb, lx + 48, ly + 68, score, UI_TEXT, UIF_TITLE);
    uiStars(fb, lx + 48, ly + 150, stars);
    const char* rank = fc ? "Full combo" : stars >= 5 ? "Five stars" : stars == 4 ? "Great show" : stars == 3 ? "Good show" : "Keep practicing";
    uiText(fb, lx + lw - 48, ly + 158, rank, uiAccent(), UIF_BODY_B, UI_ALIGN_RIGHT);
    struct { const char* label; char value[48]; } st[4];
    st[0].label = "Notes hit";    snprintf(st[0].value, 48, "%d / %d", g.notesHit, judged);
    st[1].label = "Accuracy";     snprintf(st[1].value, 48, "%d %%", acc);
    st[2].label = "Best streak";  snprintf(st[2].value, 48, "%d", g.maxCombo);
    st[3].label = "Missed / overstrums"; snprintf(st[3].value, 48, "%d / %d", g.misses, g.overstrums);
    for (int i = 0; i < 4; i++) {
        int cx = lx + 48 + (i % 2) * ((lw - 96) / 2), cy = ly + 250 + (i / 2) * 140;
        uiText(fb, cx, cy, st[i].label, UI_TEXT3, UIF_SMALL);
        uiText(fb, cx, cy + 32, st[i].value, UI_TEXT, UIF_HEADING);
    }

    // Carte de droite : precision par section
    const int rx = lx + lw + 40, rw = W - UI_MARGIN - rx;
    uiRoundRect(fb, rx, ly, rw, lh, 20, UI_SURF);
    uiText(fb, rx + 40, ly + 40, "Accuracy by section", UI_TEXT, UIF_BODY_B);
    const int maxRows = 8;
    int numSecs = (int)chart.sections.size();
    int segs = numSecs > 0 ? std::min(maxRows, numSecs) : 5;
    int stepSecs = numSecs > 0 ? std::max(1, (numSecs + maxRows - 1) / maxRows) : 1;
    double songDur = chart.notes.empty() ? 120.0 : chart.notes.back().time + 1.0;
    int row = 0;
    for (int k = 0; k < segs; k++) {
        double t0, t1;
        std::string name;
        if (numSecs > 0) {
            int si = k * stepSecs;
            if (si >= numSecs) break;
            t0 = chart.sections[si].time;
            t1 = (si + stepSecs < numSecs) ? chart.sections[si + stepSecs].time : 1e9;
            name = chart.sections[si].name;
        } else {
            t0 = songDur * k / 5.0; t1 = songDur * (k + 1) / 5.0;
            snprintf(buf, sizeof(buf), "Part %d", k + 1);
            name = buf;
        }
        int hit = 0, tot = 0;
        for (const auto& n : chart.notes)
            if (n.time >= t0 && n.time < t1 && (n.hit || n.missed)) { tot++; if (n.hit) hit++; }
        int p = tot ? hit * 100 / tot : 100;
        int yy = ly + 100 + row * 54;
        uiTextRaw(fb, rx + 40, yy, name.c_str(), UI_TEXT2, UIF_SMALL, UI_ALIGN_LEFT, rw - 330);
        int bx = rx + rw - 270, bw = 170;
        uiRoundRect(fb, bx, yy + 10, bw, 8, 4, UI_LINE);
        uiRoundRect(fb, bx, yy + 10, std::max(8, bw * p / 100), 8, 4, p == 100 ? uiAccent() : p >= 90 ? UI_OK : UI_TEXT3);
        snprintf(buf, sizeof(buf), "%d %%", p);
        uiText(fb, rx + rw - 40, yy, buf, UI_TEXT, UIF_SMALL_B, UI_ALIGN_RIGHT);
        row++;
    }

    // Actions
    char diffLabel[64];
    snprintf(diffLabel, sizeof(diffLabel), "%s  < %s >", hdTr("Difficulty"), hdTr(UI_DIFF_NAMES[d]));
    const char* actions[3] = { "Continue", "Replay", diffLabel };
    const int bw = (W - 2 * UI_MARGIN - 2 * 30) / 3;
    for (int i = 0; i < 3; i++) uiButton(fb, UI_MARGIN + i * (bw + 30), 800, bw, 76, actions[i], i == cursor);

    const UiHint hints[] = { {'X', "Confirm"}, {'U', "Navigate"}, {'S', "Replay"}, {'O', "Song list"} };
    uiHintBar(fb, UI_MARGIN, H - 92, hints, 4);
}

// ---------------------------------------------------------------- Reglages
// En-tete : titre + onglets (pastilles), etat de la guitare
// Onglets des reglages affiches, dans cet ordre (6 = Skin de jeu ; 0 = ancien onglet Themes, retire : la direction
// artistique est figee)
static const int NUM_SETTINGS_TABS = 6;
static const int SETTINGS_TAB_ORDER[NUM_SETTINGS_TABS] = { 1, 2, 6, 3, 4, 5 };
static int settingsTabStep(int cur, int dir) {
    int pos = 0;
    for (int i = 0; i < NUM_SETTINGS_TABS; i++) if (SETTINGS_TAB_ORDER[i] == cur) pos = i;
    return SETTINGS_TAB_ORDER[(pos + dir + NUM_SETTINGS_TABS) % NUM_SETTINGS_TABS];
}

static void drawStudioSettingsHeader(uint32_t* fb, int activeTab) {
    uiPageBackground(fb);
    uiText(fb, 80, 30, "Settings", UI_TEXT, UIF_HEADING);
    uiGuitarStatus(fb, W - 80, 42);
    static const char* tabs[7] = { "Themes", "Videos", "Highways", "Audio", "Game", "Guide", "Themes" };
    int x = 80;
    const int y = 82, h = 40;
    x += uiDrawKey(fb, x, y + h / 2, 'L') + 16; // L1/R1 (bleu/orange a la guitare) : onglet precedent / suivant
    for (int ti = 0; ti < NUM_SETTINGS_TABS; ti++) {
        const int t = SETTINGS_TAB_ORDER[ti];
        int tw = uiTextWidth(tabs[t], UIF_BODY_B) + 44;
        bool act = (t == activeTab);
        if (act) uiRoundRect(fb, x, y, tw, h, 20, UI_SURF_HI);
        uiText(fb, x + tw / 2, y + (h - uiLineHeight(UIF_BODY_B)) / 2, tabs[t], act ? UI_TEXT : UI_TEXT3, UIF_BODY_B,
               UI_ALIGN_CENTER);
        if (act) uiRoundRect(fb, x + 18, y + h - 4, tw - 36, 3, 1, uiAccent());
        x += tw + 8;
    }
}

// Texte coupe en lignes dans une largeur donnee (mots entiers) ; renvoie la hauteur occupee
static int uiTextWrapped(uint32_t* fb, int x, int y, int w, const char* s, uint32_t col, int font, int lineGap = 6) {
    std::string t = hdTr(s);
    std::string line, word;
    int lh = uiLineHeight(font) + lineGap, yy = y;
    auto flush = [&]() { if (!line.empty()) { uiTextRaw(fb, x, yy, line.c_str(), col, font); yy += lh; line.clear(); } };
    size_t i = 0;
    while (i <= t.size()) {
        if (i == t.size() || t[i] == ' ') {
            if (!word.empty()) {
                std::string cand = line.empty() ? word : line + " " + word;
                if (uiTextWidthRaw(cand.c_str(), font) > w && !line.empty()) { flush(); line = word; }
                else line = cand;
                word.clear();
            }
        } else word += t[i];
        i++;
    }
    flush();
    return yy - y;
}

// Onglet Themes : explication de chaque ligne (ce qu'elle change en jeu, et le rendu Studio)
static void drawStudioThemeHelp(uint32_t* fb, int px, int py, int pw, int row) {
    static const char* what[TE_COUNT + 2] = {
        "Applies one theme to the whole game. You can then change each element below.",
        "The notes scrolling down the highway: strummed notes, HOPOs, Star Power notes and notes during active Star Power.",
        "The 5 fret buttons at the bottom of the highway: idle, pressed, and lit when a note is hit.",
        "The two rails along the highway edges, the strings, and the beat lines that scroll with the music.",
        "The rock meter on the left of the highway: it shows how well you are playing.",
        "The Star Power meter on the right of the highway: it fills up with Star Power notes.",
        "The score multiplier (x1 to x4, up to x8 with Star Power), at the top right of the highway.",
        "What appears on a fret button when you hit a note, and while you hold a long note.",
        "The trail that follows long notes you have to hold.",
        "The sounds of missed notes and of Star Power activation.",
        "The background behind the highway during a song.",
        "The score panel at the bottom right, the stars earned during the song and the note streak counter.",
        "Lights up the fret button for a moment when you hit a note.",
    };
    static const char* studio[TE_COUNT + 2] = {
        "Elements a theme does not provide keep the Studio look.",
        "Studio: smooth 3D notes drawn by the game.",
        "Studio: smooth 3D buttons drawn by the game.",
        "Studio: chrome rails and strings drawn by the game.",
        "Studio: a thin capsule along the rail. Themes: a dial with a needle.",
        "Studio: a thin capsule along the rail. Themes: 6 lamps that light up.",
        "Studio: a round badge with a streak ring. Themes: a glowing tube.",
        "Studio: a glow in the note's color. Themes: flames or a glow.",
        "Studio: a glowing ribbon drawn by the game.",
        "Studio: the built-in miss sound, no Star Power sound.",
        "Studio: your background videos. Themes: a random stage picture for each song.",
        "Studio: a dark box with the score, the stars and the combo.",
        "Works with Studio and with every theme.",
    };
    (void)studio;   // le gros plan anime montre le rendu (Studio ou theme) : la note n'est plus affichee
    if (row < 0 || row > TE_COUNT + 1) return;
    // py : haut de la zone de texte (sous la mini-partie) ; titre puis explication courte
    const char* title = row == 0 ? "Game theme" : row <= TE_COUNT ? g_themeElemLabels[row - 1] : "Lit fret button on hit";
    uiText(fb, px + 32, py, title, UI_TEXT, UIF_BODY_B, UI_ALIGN_LEFT, pw - 64);
    uiTextWrapped(fb, px + 32, py + 42, pw - 64, what[row], UI_TEXT2, UIF_SMALL, 4);
}

// Fond d'une ligne de reglage (seule la selection est surlignee)
static void uiSettingsRowBg(uint32_t* fb, int x, int y, int w, int h, bool sel, bool listening) {
    if (listening) {
        uiRoundRect(fb, x, y, w, h, 12, 0xFF4A2340u);
        uiRoundRect(fb, x, y + 12, 5, h - 24, 2, 0xFFF472B6u);
    } else if (sel) {
        uiRoundRect(fb, x, y, w, h, 12, UI_SURF_HI);
        uiRoundRect(fb, x, y + 12, 5, h - 24, 2, uiAccent());
    }
}

// Libelle de reglage : traduit, sans le numero "1. " en tete, centre verticalement sur la ligne
static void uiSettingsLabel(uint32_t* fb, int x, int textY, const char* s, bool sel) {
    s = hdTr(s);
    if (!s) return;
    const char* p = s;
    while (*p >= '0' && *p <= '9') p++;
    if (p != s && p[0] == '.' && p[1] == ' ') s = p + 2;
    uiText(fb, x, textY + 14 - uiLineHeight(UIF_BODY) / 2, s, sel ? UI_TEXT : UI_TEXT2, sel ? UIF_BODY_B : UIF_BODY,
           UI_ALIGN_LEFT, 680);
}

// Valeur de reglage, alignee a droite
static void uiSettingsValue(uint32_t* fb, int rightX, int textY, const char* s, bool sel) {
    uiDrawValue(fb, rightX, textY + 14, uiParseValue(s), sel, 560);
}

// Onglet Guide : cartes, barres d'accent et textes
static void uiGuideCard(uint32_t* fb, int x, int y, int w, int h) { uiRoundRect(fb, x, y, w, h, 20, UI_SURF); }
static void uiGuideBox(uint32_t* fb, int x, int y, int w, int h) {
    if (w <= 12) uiRoundRect(fb, x, y + 4, 5, h - 8, 2, uiAccent());   // barre d'accent du titre
    else uiRoundRect(fb, x, y, w, h, 10, UI_BG1);                       // encadre de commande
}
static void uiGuideText(uint32_t* fb, int x, int y, const char* s, bool title) {
    uiText(fb, x, y, s, title ? UI_TEXT : UI_TEXT2, title ? UIF_BODY_B : UIF_SMALL, UI_ALIGN_LEFT, 1700);
}

// Message temporaire en bas de page
static void uiToast(uint32_t* fb, const char* text, int y = 900) {
    int tw = uiTextWidth(text, UIF_BODY) + 60;
    uiRoundRect(fb, W / 2 - tw / 2, y, tw, 56, 14, UI_SURF_HI);
    uiText(fb, W / 2, y + 14, text, UI_TEXT, UIF_BODY, UI_ALIGN_CENTER);
}

// ---------------------------------------------------------------- Ecran de jeu (habillage uniquement)
// La piste, les notes et les rails (jauge de rock, Star Power, serie / multiplicateur) ne changent
// pas : seuls le cadre du score et les messages poses a cote de la piste passent en style Studio.
// Texte de la bulle du multiplicateur ("x2") en police lissee, centre dans la bulle dessinee par le HUD
static void drawStudioMultiplierText(uint32_t* fb) {
    if (g_multOrbCx <= 0) return;
    char num[8];
    snprintf(num, sizeof(num), "%d", g_multOrbValue);
    int wx = uiTextWidth("x", UIF_BODY_B), wn = uiTextWidth(num, UIF_TITLE);
    int x = g_multOrbCx - (wx + 2 + wn) / 2;
    // DejaVu Bold : hampe ~0,93 x taille, hauteur des chiffres ~0,73 x taille. Le chiffre (46 px) est centre
    // verticalement dans la bulle, le "x" (27 px) pose sur la meme ligne de base.
    int numY = g_multOrbCy - (int)(0.93f * 46.0f - 0.73f * 46.0f / 2.0f);
    int xY = numY + (int)(0.93f * 46.0f) - (int)(0.93f * 27.0f);
    uiTextRaw(fb, x, xY, "x", g_multOrbGlow, UIF_BODY_B);
    uiTextRaw(fb, x + wx + 4, numY + 2, num, C(0, 0, 0), UIF_TITLE);
    uiTextRaw(fb, x + wx + 2, numY, num, C(255, 255, 255), UIF_TITLE);
}

// Cadre de score Studio (x, y : coin haut gauche ; 424 x 124)
static void drawStudioScoreBox(uint32_t* fb, int x, int y, int scoreVal, int stars, double prog, int combo, bool spActive) {
    const int w = 424, h = 124;
    uiRoundRect(fb, x, y, w, h, 18, UI_BG0, 215);
    char score[32];
    formatCommaScoreBuf(scoreVal, score, sizeof(score));
    uiText(fb, x + 24, y + 14, "Score", UI_TEXT3, UIF_SMALL);
    uiText(fb, x + 24, y + 42, score, UI_TEXT, UIF_HEADING, UI_ALIGN_LEFT, 220);
    // Etoiles : pleines + progression vers la suivante
    const char* star = "\xE2\x98\x85";
    int sw = uiTextWidth(star, UIF_BODY_B) + 4;
    int sx = x + w - 24 - 5 * sw;
    for (int i = 0; i < 5; i++)
        uiText(fb, sx + i * sw, y + 16, star, i < stars ? (spActive ? 0xFF6EC8FFu : uiAccent()) : UI_LINE, UIF_BODY_B);
    if (stars < 5) {
        uiRoundRect(fb, sx, y + 58, 5 * sw - 4, 5, 2, UI_LINE);
        uiRoundRect(fb, sx, y + 58, std::max(5, (int)((5 * sw - 4) * std::clamp(prog, 0.0, 1.0))), 5, 2, uiAccent());
    }
    char comboBuf[48];
    snprintf(comboBuf, sizeof(comboBuf), "%d", combo);
    uiText(fb, x + w - 24, y + 76, comboBuf, UI_TEXT2, UIF_BODY_B, UI_ALIGN_RIGHT);
    uiText(fb, x + w - 32 - uiTextWidth(comboBuf, UIF_BODY_B), y + 80, "Combo", UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
}

static void drawStudioGameScore(uint32_t* fb, const Game& g) {
    drawStudioMultiplierText(fb);
    double prog = 0.0;
    int stars = g.getStarRating(&prog);
    // Theme : panneau de score, etoiles et compteur de serie du theme, a gauche de la piste au-dessus de la jauge
    // de rock (place calculee par le HUD), reduit si la place manque
    float sw = 0, sh = 0;
    if (themeScoreHudSize(sw, sh) && g_themeScoreRight > 0.0f) {
        float sc = std::min(1.0f, std::min((g_themeScoreBottom - 40.0f) / sh, (g_themeScoreRight - 24.0f) / sw));
        if (themeDrawScoreHud(fb, g_themeScoreRight, g_themeScoreBottom, sc, g.score, g.activeMultiplier(), g.combo,
                              g.multiplierPips(), stars, prog))
            return;
    }
    drawStudioScoreBox(fb, 1468, 790, g.score, stars, prog, g.combo, g.spActive);
}

// Fin de morceau : bandeau centre
static void drawStudioSongOutro(uint32_t* fb, const Game& g) {
    const bool fc = (g.notesHit > 0 && g.misses == 0 && g.overstrums == 0);
    const int w = 820, h = 170, x = (W - w) / 2, y = 320;
    uiRoundRect(fb, x, y, w, h, 24, UI_SURF, 240);
    uiText(fb, W / 2, y + 30, fc ? "Full combo!" : "Song complete", fc ? uiAccent() : UI_TEXT, UIF_TITLE, UI_ALIGN_CENTER);
    uiText(fb, W / 2, y + 96, "Preparing your results...", UI_TEXT2, UIF_BODY, UI_ALIGN_CENTER);
    static const UiHint hint[] = { {'X', "Continue"} };
    uiHintBar(fb, W / 2 - 80, y + h - 44, hint, 1);
}

// Invite "passer l'intro" (R1, orange a la guitare)
static void drawStudioSkipIntro(uint32_t* fb) {
    const char* label = "Skip intro";
    int tw = uiTextWidth(label, UIF_BODY) + (g_hdGuitarHints ? 84 : 100);
    int x = W / 2 - tw / 2, y = 210;
    uiRoundRect(fb, x, y, tw, 56, 28, UI_BG0, 215);
    int kx = x + 22;
    if (g_hdGuitarHints) { uiDot(fb, kx + 14, y + 28, 12, g_hdGemCols[4]); kx += 36; }
    else { uiRoundRect(fb, kx, y + 13, 40, 30, 8, UI_LINE); uiText(fb, kx + 20, y + 28 - uiLineHeight(UIF_SMALL_B) / 2, "R1", UI_TEXT, UIF_SMALL_B, UI_ALIGN_CENTER); kx += 52; }
    uiText(fb, kx, y + 28 - uiLineHeight(UIF_BODY) / 2, label, UI_TEXT, UIF_BODY);
}

// ---------------------------------------------------------------- Boutiques (Enchor.us, Rhythmverse)
// Onglets en pastilles (L1 / R1, bleu / orange a la guitare)
static void uiTabs(uint32_t* fb, int x, int y, const char* const* tabs, int n, int active) {
    const int h = 40;
    x += uiDrawKey(fb, x, y + h / 2, 'L') + 16;
    for (int t = 0; t < n; t++) {
        int tw = uiTextWidth(hdTr(tabs[t]), UIF_BODY_B) + 44;
        bool act = (t == active);
        if (act) uiRoundRect(fb, x, y, tw, h, 20, UI_SURF_HI);
        uiText(fb, x + tw / 2, y + (h - uiLineHeight(UIF_BODY_B)) / 2, tabs[t], act ? UI_TEXT : UI_TEXT3, UIF_BODY_B,
               UI_ALIGN_CENTER);
        if (act) uiRoundRect(fb, x + 18, y + h - 4, tw - 36, 3, 1, uiAccent());
        x += tw + 8;
    }
}

struct UiStoreInfo {
    const char* storeName = "";
    int activeTab = 0;
    bool searching = false;        // recherche en cours sur le serveur
    bool downloading = false;
    int downloadPct = 0;
    const char* statusBanner = "";
    const char* searchQuery = "";
};

template <typename SongT>
static void drawStudioStore(uint32_t* fb, const std::vector<SongT>& songs, int cursor, const UiStoreInfo& info,
                            std::string (*folderOf)(const std::string&)) {
    uiPageBackground(fb);
    uiText(fb, UI_MARGIN, 40, info.storeName, UI_TEXT, UIF_HEADING);
    uiGuitarStatus(fb, W - UI_MARGIN, 52);
    static const char* const tabs[3] = { "Featured", "Search results", "Installed" };
    uiTabs(fb, UI_MARGIN, 100, tabs, 3, info.activeTab);
    if (info.searchQuery && info.searchQuery[0]) {
        char q[160];
        snprintf(q, sizeof(q), "\xE2\x80\x9C%s\xE2\x80\x9D", info.searchQuery);
        uiTextRaw(fb, 1196, 106, q, UI_TEXT2, UIF_BODY, UI_ALIGN_RIGHT, 380);
    }

    const int n = (int)songs.size();
    const int listX = UI_MARGIN - 24, listW = 1100, listY = 172, rowH = 58, visible = 13;
    if (n <= 0) {
        uiText(fb, listX + listW / 2, 440, info.searching ? "Searching..." : "No charts here", UI_TEXT, UIF_HEADING,
               UI_ALIGN_CENTER);
        uiText(fb, listX + listW / 2, 500, "Press Square to search, Circle to go back", UI_TEXT2, UIF_SMALL,
               UI_ALIGN_CENTER);
    } else {
        int start = std::clamp(cursor - visible / 2, 0, std::max(0, n - visible));
        for (int r = 0; r < visible && start + r < n; r++) {
            int idx = start + r;
            const SongT& s = songs[idx];
            int y = listY + r * rowH;
            bool sel = (idx == cursor);
            if (sel) {
                uiRoundRect(fb, listX, y, listW, rowH - 6, 12, UI_SURF_HI);
                uiRoundRect(fb, listX, y + 13, 5, rowH - 32, 2, uiAccent());
            }
            int ty = y + (rowH - 6 - uiLineHeight(UIF_BODY)) / 2;
            uiTextRaw(fb, listX + 28, ty, s.name.c_str(), sel ? UI_TEXT : UI_TEXT2, sel ? UIF_BODY_B : UIF_BODY, UI_ALIGN_LEFT, 520);
            uiTextRaw(fb, listX + 570, ty, s.artist.c_str(), UI_TEXT3, UIF_BODY, UI_ALIGN_LEFT, 300);
            std::string len = formatBridgeLengthMMSS(s.songLengthMs);
            uiText(fb, listX + listW - 24, ty, len.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
            if (s.installed) {
                int bx = listX + listW - 210;
                uiDot(fb, bx, y + (rowH - 6) / 2, 6, UI_OK);
                uiText(fb, bx + 14, y + (rowH - 6 - uiLineHeight(UIF_SMALL)) / 2, "Installed", UI_OK, UIF_SMALL);
            }
        }
        char pos[32];
        snprintf(pos, sizeof(pos), "%d / %d", cursor + 1, n);
        uiText(fb, listX + listW - 24, listY + visible * rowH + 6, pos, UI_TEXT3, UIF_SMALL, UI_ALIGN_RIGHT);
    }

    // Fiche du morceau selectionne
    const int cx = 1260, cy = 172, cw = W - UI_MARGIN - cx, ch = 760;
    uiRoundRect(fb, cx, cy, cw, ch, 20, UI_SURF);
    if (n > 0) {
        const SongT& s = songs[std::clamp(cursor, 0, n - 1)];
        int y = cy + 32;
        uiTextRaw(fb, cx + 32, y, s.name.c_str(), UI_TEXT, UIF_HEADING, UI_ALIGN_LEFT, cw - 64);
        y += uiLineHeight(UIF_HEADING) + 4;
        uiTextRaw(fb, cx + 32, y, s.artist.c_str(), UI_TEXT2, UIF_BODY, UI_ALIGN_LEFT, cw - 64);
        y += 70;
        std::string len = formatBridgeLengthMMSS(s.songLengthMs);
        const char* labels[5] = { "Album", "Genre", "Year", "Charter", "Length" };
        const std::string* vals[5] = { &s.album, &s.genre, &s.year, &s.charter, &len };
        for (int i = 0; i < 5; i++) {
            uiText(fb, cx + 32, y, labels[i], UI_TEXT3, UIF_SMALL);
            uiTextRaw(fb, cx + 190, y, vals[i]->empty() ? "-" : vals[i]->c_str(), UI_TEXT, UIF_SMALL_B, UI_ALIGN_LEFT, cw - 222);
            y += 44;
        }
        // Difficulte guitare : 6 pastilles
        uiText(fb, cx + 32, y, "Guitar", UI_TEXT3, UIF_SMALL);
        int tier = std::clamp(s.diffGuitar, 1, 6);
        for (int i = 0; i < 6; i++)
            uiDot(fb, cx + 202 + i * 30, y + uiLineHeight(UIF_SMALL) / 2, 9, i < tier ? uiAccent() : UI_LINE);
        y += 70;

        // Etat : telechargement en cours, installe ou pret
        uiRoundRect(fb, cx + 32, y, cw - 64, 1, 0, UI_LINE);
        y += 30;
        if (info.downloading) {
            char buf[64];
            snprintf(buf, sizeof(buf), "Downloading... %d %%", info.downloadPct);
            uiText(fb, cx + 32, y, buf, UI_TEXT, UIF_BODY_B);
            y += 50;
            uiRoundRect(fb, cx + 32, y, cw - 64, 10, 5, UI_LINE);
            uiRoundRect(fb, cx + 32, y, std::max(10, (cw - 64) * std::clamp(info.downloadPct, 0, 100) / 100), 10, 5, uiAccent());
            y += 34;
        } else if (s.installed) {
            uiDot(fb, cx + 40, y + uiLineHeight(UIF_BODY_B) / 2, 7, UI_OK);
            uiText(fb, cx + 58, y, "In your library", UI_OK, UIF_BODY_B);
            y += 50;
        } else {
            uiText(fb, cx + 32, y, "Ready to download", UI_TEXT, UIF_BODY_B);
            y += 50;
        }
        // Les messages d accueil des boutiques (aide en anglais) sont masques ; seuls les messages d action restent
        if (info.statusBanner && info.statusBanner[0] && !strstr(info.statusBanner, "Press [SQUARE]") &&
            !strstr(info.statusBanner, "press [SQUARE]"))
            uiText(fb, cx + 32, y, info.statusBanner, UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, cw - 64);
        std::string folder = "/data/GH/" + folderOf(s.artist + " - " + s.name);
        uiTextRaw(fb, cx + 32, cy + ch - 140, folder.c_str(), UI_TEXT3, UIF_SMALL, UI_ALIGN_LEFT, cw - 64);
        uiButton(fb, cx + 32, cy + ch - 96, cw - 64, 64, s.installed ? "Installed" : "Download",
                 !s.installed && !info.downloading);
    }

    static const UiHint hints[] = { {'X', "Download"}, {'U', "Song"}, {'L', "Tab"}, {'S', "Search"}, {'O', "Back"} };
    uiHintBar(fb, UI_MARGIN, H - 84, hints, 5);
}

// Clavier de recherche des boutiques
static void drawStudioSearchKeyboard(uint32_t* fb, const std::string& input, const char* placeholder,
                                     int selRow, int selCol) {
    int x, y;
    const int w = 1500, h = 640;
    uiModal(fb, w, h, &x, &y);
    uiRoundRect(fb, x + 36, y + 32, w - 72, 72, 16, UI_BG1);
    static int s_blink = 0;
    s_blink++;
    if (input.empty()) {
        uiText(fb, x + 64, y + 68 - uiLineHeight(UIF_BODY) / 2, placeholder, UI_TEXT3, UIF_BODY, UI_ALIGN_LEFT, w - 200);
    } else {
        std::string disp = input + ((s_blink % 40 < 20) ? "|" : " ");
        uiText(fb, x + 64, y + 68 - uiLineHeight(UIF_HEADING) / 2, disp.c_str(), UI_TEXT, UIF_HEADING, UI_ALIGN_LEFT, w - 200);
    }
    // 4 rangees de 10 touches
    const int kx0 = x + 36, ky0 = y + 128, kw = 132, kh = 68, gap = 12;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 10; c++) {
            int kx = kx0 + c * (kw + gap), ky = ky0 + r * (kh + gap);
            bool sel = (selRow == r && selCol == c);
            uiRoundRect(fb, kx, ky, kw, kh, 12, sel ? uiAccent() : UI_SURF_HI);
            uiText(fb, kx + kw / 2, ky + (kh - uiLineHeight(UIF_BODY_B)) / 2, g_vkKeyGrid[r][c], sel ? UI_BG0 : UI_TEXT,
                   UIF_BODY_B, UI_ALIGN_CENTER);
        }
    // Rangee d'actions (memes positions que la grille de saisie)
    static const char* const acts[4] = { "Space", "Delete", "Clear", "Search" };
    const int aw[4] = { 330, 330, 280, 452 };
    int ax = kx0, ay = ky0 + 4 * (kh + gap) + 4;
    for (int i = 0; i < 4; i++) {
        uiButton(fb, ax, ay, aw[i], kh, acts[i], selRow == 4 && selCol == i);
        ax += aw[i] + gap;
    }
    static const UiHint hints[] = { {'X', "Type"}, {'S', "Delete"}, {'T', "Space"}, {'O', "Close"}, {'P', "Search"} };
    uiHintBar(fb, x + 36, y + h - 64, hints, 5);
}

// ---------------------------------------------------------------- Onglet Guide des reglages
// 4 cartes ; chaque ligne commence par la touche concernee (frette a la guitare) ou par une puce
struct UiGuideLine { char key; const char* guitar; const char* pad; };

static void uiGuideCardStudio(uint32_t* fb, int x, int y, int w, int h, const char* title,
                              const UiGuideLine* lines, int n) {
    uiRoundRect(fb, x, y, w, h, 20, UI_SURF);
    uiRoundRect(fb, x + 28, y + 30, 5, 30, 2, uiAccent());
    uiText(fb, x + 46, y + 28, title, UI_TEXT, UIF_BODY_B, UI_ALIGN_LEFT, w - 80);
    int ly = y + 92;
    for (int i = 0; i < n; i++, ly += 52) {
        const bool guitarText = (g_hdGuitarHints || !lines[i].pad);
        const char* txt = guitarText ? lines[i].guitar : lines[i].pad;
        const char key = guitarText ? lines[i].key : 0;
        int tx = x + 32;
        if (key) tx += uiDrawKey(fb, tx, ly + uiLineHeight(UIF_SMALL) / 2, key) + 14;
        else { uiDot(fb, tx + 8, ly + uiLineHeight(UIF_SMALL) / 2, 4, UI_TEXT3); tx += 30; }
        uiText(fb, tx, ly, txt, UI_TEXT2, UIF_SMALL, UI_ALIGN_LEFT, x + w - 32 - tx);
    }
}

static void drawStudioGuide(uint32_t* fb) {
    const int x0 = 80, y0 = 140, gap = 24, w = (W - 160 - gap) / 2, h = 400;

    static const UiGuideLine play[] = {
        { 'X', "Choose and confirm in the menus", nullptr },
        { 'U', "Move through the lists (hold to scroll faster)", nullptr },
        { 'O', "Go back", nullptr },
        { 'L', "Change tab or page", nullptr },
        { 'P', "Pause the song", nullptr },
        { 'S', "Star Power: press Select or tilt the guitar up", "Star Power: press R2 or the touchpad" },
    };
    static const UiGuideLine songs[] = {
        { 0, "Download in one click from Enchor.us and Rhythmverse", nullptr },
        { 0, "Or copy song folders to /data/GH/ (FTP) or GH/ on a USB key", nullptr },
        { 0, "Each folder: notes.chart or notes.mid, song.ini and audio", nullptr },
        { 0, ".sng files in /data/GH/ are unpacked automatically", nullptr },
        { 0, "Song list: sort songs, delete them from the song menu", nullptr },
    };
    static const UiGuideLine calib[] = {
        { 0, "Audio tab: run the guided calibration once for your setup", nullptr },
        { 0, "Step 1 sets the audio delay, step 2 the video delay", nullptr },
        { 0, "The video delay can also be adjusted from the pause menu", nullptr },
        { 0, "Timing tolerance: Large feels like Guitar Hero", nullptr },
        { 0, "Tilt calibration (Audio tab): follow the on-screen steps", nullptr },
    };
    static const UiGuideLine videos[] = {
        { 0, "Animated backgrounds: download, then apply in one click", nullptr },
        { 0, "An .mp4 in a song's folder plays during that song", nullptr },
        { 0, "Videos tab: background source and video viewer", nullptr },
        { 0, "Recommended format: 1080p H.264 MP4 without sound", nullptr },
        { 0, "Custom highways: images in /data/GH/highways/", nullptr },
    };
    uiGuideCardStudio(fb, x0, y0, w, h, "Playing with the guitar", play, 6);
    uiGuideCardStudio(fb, x0 + w + gap, y0, w, h, "Adding songs", songs, 5);
    uiGuideCardStudio(fb, x0, y0 + h + gap, w, h, "Calibration", calib, 5);
    uiGuideCardStudio(fb, x0 + w + gap, y0 + h + gap, w, h, "Backgrounds and videos", videos, 5);
}

#endif // UI_STUDIO_H
