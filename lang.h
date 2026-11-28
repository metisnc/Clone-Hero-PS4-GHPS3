// ==============================================================================
// lang.h - Traduction de l'interface (anglais par defaut, francais en option)
//
// Les textes ne sont pas modifies dans le code : la traduction se fait a l'affichage
// (font_hd.h appelle g_hdTranslate). Trois cas :
//  1. texte fixe            -> recherche exacte dans le dictionnaire (table de hachage) ;
//  2. texte avec valeurs    -> le texte affiche ("SONG 12 / 680") est reconnu grace au
//                              modele anglais ("SONG %d / %d"), les valeurs sont reprises
//                              dans le modele francais, dans le meme ordre ;
//  3. "< VALEUR >"          -> l'interieur est traduit et les chevrons conserves.
// Les symboles de touches ([X], [O], [L1/R1]...) restent tels quels dans les traductions
// pour que les pastilles guitare continuent de fonctionner.
// ==============================================================================
#ifndef LANG_H
#define LANG_H

#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>

enum { LANG_EN = 0, LANG_FR = 1, LANG_COUNT = 2 };
static int g_language = LANG_EN;
static const char* g_languageNames[LANG_COUNT] = { "ENGLISH", "FRANCAIS" };

struct TrEntry { const char* en; const char* fr; };
#include "lang_fr.h" // g_trFr[]

static const int TR_HASH_SIZE = 8192; // puissance de 2, > 2 x nombre d'entrees
static int16_t g_trIndex[TR_HASH_SIZE];
static bool g_trReady = false;

struct TrPattern { const TrEntry* e; int prefixLen; };
static std::vector<TrPattern> g_trPatterns;

static inline uint32_t trHash(const char* s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

// Specificateur printf a la position p ("%d", "%+d", "%.1f", "%zu", "%s"...) ; renvoie sa longueur ou 0
static inline int trSpecLen(const char* p) {
    if (p[0] != '%' || p[1] == '%' || p[1] == 0) return 0;
    int i = 1;
    while (p[i] && strchr("-+ 0#", p[i])) i++;
    while (p[i] >= '0' && p[i] <= '9') i++;
    if (p[i] == '.') { i++; while (p[i] >= '0' && p[i] <= '9') i++; }
    while (p[i] && strchr("hlzjt", p[i])) i++;
    if (p[i] && strchr("diufFeEgGxXcsp", p[i])) return i + 1;
    return 0;
}

static void trInit() {
    for (int i = 0; i < TR_HASH_SIZE; i++) g_trIndex[i] = -1;
    const int n = (int)(sizeof(g_trFr) / sizeof(g_trFr[0]));
    for (int i = 0; i < n; i++) {
        const char* en = g_trFr[i].en;
        bool hasSpec = false;
        int prefix = 0;
        for (const char* q = en; *q; q++) {
            if (trSpecLen(q)) { hasSpec = true; prefix = (int)(q - en); break; }
        }
        if (hasSpec) { g_trPatterns.push_back({ &g_trFr[i], prefix }); continue; }
        uint32_t h = trHash(en) & (TR_HASH_SIZE - 1);
        while (g_trIndex[h] >= 0) h = (h + 1) & (TR_HASH_SIZE - 1);
        g_trIndex[h] = (int16_t)i;
    }
    // Les modeles les plus precis (le plus de texte fixe) sont essayes en premier : sinon un modele
    // generique comme "%s   •   %s" capterait des textes qui ont leur propre traduction.
    auto literalLen = [](const char* fmt) {
        int len = 0;
        for (const char* q = fmt; *q; ) { int sl = trSpecLen(q); if (sl) q += sl; else { len++; q++; } }
        return len;
    };
    std::stable_sort(g_trPatterns.begin(), g_trPatterns.end(), [&](const TrPattern& a, const TrPattern& b) {
        return literalLen(a.e->en) > literalLen(b.e->en);
    });
    g_trReady = true;
}

static inline const char* trExact(const char* s) {
    uint32_t h = trHash(s) & (TR_HASH_SIZE - 1);
    while (g_trIndex[h] >= 0) {
        const TrEntry& e = g_trFr[g_trIndex[h]];
        if (strcmp(e.en, s) == 0) return e.fr;
        h = (h + 1) & (TR_HASH_SIZE - 1);
    }
    return nullptr;
}

// Tampons tournants pour les textes reconstruits (valides le temps de l'affichage)
static inline std::string& trScratch() {
    static std::string ring[64];
    static int next = 0;
    std::string& s = ring[next];
    next = (next + 1) & 63;
    return s;
}

// Fait correspondre "in" au modele "fmt" ; remplit caps avec les valeurs. Avec retour arriere :
// si le texte qui suit une valeur apparait plusieurs fois ("0-9 (NUMERICAL) (14 SONGS)"), chaque
// position est essayee jusqu'a ce que la suite du modele corresponde.
// Une valeur numerique (%d, %+d, %.1f, %zu...) doit ressembler a un nombre
static inline bool trIsNumber(const char* s, size_t n) {
    if (n == 0) return false;
    size_t i = 0;
    if (s[0] == '+' || s[0] == '-') i++;
    if (i >= n) return false;
    for (; i < n; i++) if (!((s[i] >= '0' && s[i] <= '9') || s[i] == '.')) return false;
    return true;
}

static bool trMatchRec(const char* f, const char* s, std::vector<std::string>& caps, int depth) {
    if (depth > 12) return false;
    while (*f) {
        int sl = trSpecLen(f);
        if (sl) {
            const bool numeric = strchr("diufFeEgGxX", f[sl - 1]) != nullptr;
            f += sl;
            // texte litteral qui suit le specificateur (jusqu'au prochain specificateur)
            const char* litEnd = f;
            while (*litEnd && !trSpecLen(litEnd)) { if (litEnd[0] == '%' && litEnd[1] == '%') litEnd += 2; else litEnd++; }
            size_t litLen = (size_t)(litEnd - f);
            if (litLen == 0) {
                if (*f == 0) { // valeur finale : tout le reste
                    if (numeric && !trIsNumber(s, strlen(s))) return false;
                    caps.emplace_back(s);
                    return true;
                }
                const char* e = s;                                     // deux valeurs collees : un mot
                while (*e && *e != ' ') e++;
                if (numeric && !trIsNumber(s, (size_t)(e - s))) return false;
                caps.emplace_back(s, e - s);
                s = e;
                continue;
            }
            std::string lit(f, litLen);
            for (size_t k = lit.find("%%"); k != std::string::npos; k = lit.find("%%", k + 1)) lit.erase(k, 1);
            for (const char* hit = strstr(s, lit.c_str()); hit; hit = strstr(hit + 1, lit.c_str())) {
                if (numeric && !trIsNumber(s, (size_t)(hit - s))) continue;
                size_t mark = caps.size();
                caps.emplace_back(s, hit - s);
                if (trMatchRec(litEnd, hit + lit.size(), caps, depth + 1)) return true;
                caps.resize(mark);
            }
            return false;
        } else if (f[0] == '%' && f[1] == '%') {
            if (*s != '%') return false;
            s++; f += 2;
        } else {
            if (*s != *f) return false;
            s++; f++;
        }
    }
    return *s == 0;
}

static bool trMatch(const char* fmt, const char* in, std::vector<std::string>& caps) {
    caps.clear();
    return trMatchRec(fmt, in, caps, 0);
}

static const char* trApply(const char* frFmt, const std::vector<std::string>& caps) {
    std::string& out = trScratch();
    out.clear();
    size_t ci = 0;
    for (const char* f = frFmt; *f; ) {
        int sl = trSpecLen(f);
        if (sl) {
            if (ci < caps.size()) { // valeur inseree : traduite si c'est un texte connu (ex. nom du tri)
                const char* t = trExact(caps[ci].c_str());
                out += t ? t : caps[ci].c_str();
                ci++;
            }
            f += sl;
        }
        else if (f[0] == '%' && f[1] == '%') { out += '%'; f += 2; }
        else out += *f++;
    }
    return out.c_str();
}

static const char* trLookup(const char* s) {
    if (const char* e = trExact(s)) return e;
    static std::vector<std::string> caps;
    for (const TrPattern& p : g_trPatterns) {
        if (p.prefixLen > 0 && strncmp(s, p.e->en, p.prefixLen) != 0) continue;
        if (p.prefixLen == 0 && s[0] == 0) continue;
        if (trMatch(p.e->en, s, caps)) return trApply(p.e->fr, caps);
    }
    return nullptr;
}

// Traduit LEFT / RIGHT / UP / DOWN a l'interieur des crochets ("[LEFT/RIGHT] ADJUST" ->
// "[GAUCHE/DROITE] ..."). Les touches (X, O, L1...) ne bougent pas ; "HAUT/BAS" reste reconnu
// comme STRUM par les pastilles guitare (font_hd.h).
static const char* trBracketWords(const char* s) {
    if (!strchr(s, '[')) return s;
    static const char* words[][2] = { {"LEFT", "GAUCHE"}, {"RIGHT", "DROITE"}, {"UP", "HAUT"}, {"DOWN", "BAS"} };
    std::string out;
    bool changed = false, inBr = false;
    for (const char* p = s; *p; ) {
        if (*p == '[') inBr = true;
        else if (*p == ']') inBr = false;
        bool done = false;
        if (inBr && (p == s || !((p[-1] >= 'A' && p[-1] <= 'Z')))) {
            for (auto& w : words) {
                size_t l = strlen(w[0]);
                char after = p[l];
                if (strncmp(p, w[0], l) == 0 && !(after >= 'A' && after <= 'Z')) {
                    out += w[1]; p += l; changed = done = true; break;
                }
            }
        }
        if (!done) out += *p++;
    }
    if (!changed) return s;
    std::string& r = trScratch();
    r = out;
    return r.c_str();
}

// Point d'entree utilise par le moteur de texte (font_hd.h)
static const char* trDraw(const char* s) {
    if (g_language == LANG_EN || !s || !s[0]) return s;
    if (!g_trReady) trInit();
    if (const char* t = trLookup(s)) return trBracketWords(t);
    // "< VALEUR >" : on traduit l'interieur
    size_t len = strlen(s);
    if (len > 4 && s[0] == '<' && s[1] == ' ' && s[len - 2] == ' ' && s[len - 1] == '>') {
        std::string inner(s + 2, len - 4);
        if (const char* t = trLookup(inner.c_str())) {
            std::string& out = trScratch();
            out = std::string("< ") + t + " >";
            return out.c_str();
        }
    }
    return trBracketWords(s);
}

#endif // LANG_H
