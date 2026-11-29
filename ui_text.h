// ==============================================================================
// ui_text.h - Moteur de texte de l'interface "Studio"
//
// Utilise les polices generees par tools/gen_fonts.py (font_ui.h) : DejaVu Sans normal
// et gras, plusieurs tailles, vrais caracteres accentues. Texte traduit (lang.h via hdTr),
// alignement gauche / centre / droite et coupure propre avec "…".
// A inclure apres font_hd.h (blendPxHD, hdDecodeChar, hdTr).
// ==============================================================================
#ifndef UI_TEXT_H
#define UI_TEXT_H

#include "font_ui.h"

enum { UI_ALIGN_LEFT = 0, UI_ALIGN_CENTER = 1, UI_ALIGN_RIGHT = 2 };

static inline const UIGlyph* uiFindGlyph(const UIFont& f, uint32_t cp) {
    int lo = 0, hi = f.count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint32_t c = f.glyphs[mid].cp;
        if (c == cp) return &f.glyphs[mid];
        if (c < cp) lo = mid + 1; else hi = mid - 1;
    }
    return nullptr;
}

// Glyphe a utiliser pour un caractere (substitutions puis '?')
static inline const UIGlyph* uiGlyphFor(const UIFont& f, uint32_t cp) {
    if (const UIGlyph* g = uiFindGlyph(f, cp)) return g;
    if (cp == 0x00B7) return uiFindGlyph(f, 0x2022);
    return uiFindGlyph(f, '?');
}

static inline int uiLineHeight(int font) { return g_uiFonts[font].lineH; }

// Largeur en pixels (texte deja traduit)
static inline int uiTextWidthRaw(const char* s, int font) {
    if (!s) return 0;
    const UIFont& f = g_uiFonts[font];
    int w = 0;
    for (const uint8_t* p = (const uint8_t*)s; *p; ) {
        int step = 1;
        uint32_t cp = hdDecodeChar(p, &step);
        p += step;
        if (const UIGlyph* g = uiGlyphFor(f, cp)) w += g->adv;
    }
    return w;
}

static inline int uiTextWidth(const char* s, int font) { return uiTextWidthRaw(hdTr(s), font); }

static inline void uiDrawGlyph(uint32_t* fb, int penX, int y, const UIFont& f, const UIGlyph& g,
                               uint32_t col, int alpha) {
    const uint8_t* src = f.px + g.off;
    for (int r = 0; r < g.bh; r++) {
        int py = y + g.by + r;
        if ((unsigned)py >= 1080u) continue;
        const uint8_t* row = src + r * g.bw;
        for (int c = 0; c < g.bw; c++) {
            uint8_t a = row[c];
            if (a < 8) continue;
            blendPxHD(fb, penX + g.bx + c, py, col, (uint8_t)((a * alpha) >> 8));
        }
    }
}

// Dessine un texte. maxW > 0 : coupe avec "…" si trop long. alpha : 0..256.
// Renvoie la largeur dessinee.
static int uiTextImpl(uint32_t* fb, int x, int y, const char* s, uint32_t col, int font, int align, int maxW, int alpha);

static int uiText(uint32_t* fb, int x, int y, const char* s, uint32_t col, int font,
                  int align = UI_ALIGN_LEFT, int maxW = 0, int alpha = 256) {
    return uiTextImpl(fb, x, y, hdTr(s), col, font, align, maxW, alpha);
}

// Texte tel quel, sans traduction : contenu des morceaux (titres, artistes, dossiers...)
static int uiTextRaw(uint32_t* fb, int x, int y, const char* s, uint32_t col, int font,
                     int align = UI_ALIGN_LEFT, int maxW = 0, int alpha = 256) {
    return uiTextImpl(fb, x, y, s, col, font, align, maxW, alpha);
}

static int uiTextImpl(uint32_t* fb, int x, int y, const char* s, uint32_t col, int font, int align, int maxW, int alpha) {
    if (!s || !*s) return 0;
    const UIFont& f = g_uiFonts[font];
    const UIGlyph* ell = uiFindGlyph(f, 0x2026);
    int full = uiTextWidthRaw(s, font);
    int limit = (maxW > 0 && full > maxW) ? maxW - (ell ? ell->adv : 0) : 1 << 30;
    int drawW = (maxW > 0 && full > maxW) ? maxW : full;
    int pen = align == UI_ALIGN_CENTER ? x - drawW / 2 : align == UI_ALIGN_RIGHT ? x - drawW : x;
    int start = pen;
    for (const uint8_t* p = (const uint8_t*)s; *p; ) {
        int step = 1;
        uint32_t cp = hdDecodeChar(p, &step);
        p += step;
        const UIGlyph* g = uiGlyphFor(f, cp);
        if (!g) continue;
        if (pen - start + g->adv > limit) {
            if (ell) uiDrawGlyph(fb, pen, y, f, *ell, col, alpha);
            pen += ell ? ell->adv : 0;
            break;
        }
        uiDrawGlyph(fb, pen, y, f, *g, col, alpha);
        pen += g->adv;
    }
    return pen - start;
}

#endif // UI_TEXT_H
