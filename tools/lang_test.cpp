// Test du traducteur (lang.h) sur des textes reels du jeu. Compile et lance par la CI :
//   g++ -std=c++17 -I. tools/lang_test.cpp -o lang_test && ./lang_test
#include <cstdio>
#include <cstring>
#include "../lang.h"

static int g_fail = 0;
static void expect(const char* in, const char* want) {
    const char* got = trDraw(in);
    bool ok = strcmp(got, want) == 0;
    if (!ok) g_fail++;
    printf("%s  \"%s\"\n      -> \"%s\"%s%s%s\n", ok ? "OK  " : "FAIL", in, got,
           ok ? "" : "   (attendu \"", ok ? "" : want, ok ? "" : "\")");
}

int main() {
    g_language = LANG_EN;
    expect("QUICKPLAY", "QUICKPLAY");                       // anglais : inchange
    g_language = LANG_FR;
    expect("QUICKPLAY", "PARTIE RAPIDE");
    expect("SETTINGS & CALIBRATION", "RÉGLAGES & CALIBRAGE");
    expect("< ON >", "< ACTIVÉ >");
    expect("< STRUM REQUIRED >", "< GRATTAGE OBLIGATOIRE >");
    expect("SONG 12 / 680   •   SORT: A-Z ALPHABETICAL", "MORCEAU 12 / 680   •   TRI : ORDRE ALPHABÉTIQUE A-Z");
    expect("STRUMS DETECTED: 7", "COUPS DÉTECTÉS : 7");
    expect("AUDIO  +121 ms        VIDEO  -13 ms", "AUDIO  +121 ms        VIDÉO  -13 ms");
    expect("STREAK: 54  |  ACC: 96%", "SÉRIE : 54  |  PRÉC. : 96 %");
    expect("12 OF 16 BEATS USED", "12 TEMPS SUR 16 RETENUS");
    expect("HIGHWAY: [22/22] GH3_PC-Morello", "PISTE : [22/22] GH3_PC-Morello");
    expect("PRESS [X] TO CONTINUE", "APPUIE SUR [X] POUR CONTINUER");
    expect("Nirvana - Heart-Shaped Box", "Nirvana - Heart-Shaped Box"); // titre : inchange
    expect("[L1/R1] TAB   [UP/DOWN] ROW   [LEFT/RIGHT] ADJUST   [X] OPEN DROPDOWN / SELECT   [SQUARE] VIDEO VIEWER & DELETE   [O] BACK",
           "[L1/R1] ONGLET   [HAUT/BAS] LIGNE   [GAUCHE/DROITE] RÉGLER   [X] OUVRIR / CHOISIR   [SQUARE] VISIONNEUSE VIDÉO   [O] RETOUR");
    expect("CLASSIC WHEEL   •   BUILD v1.63-gh abc1234", "LISTE CLASSIQUE   •   BUILD v1.63-gh abc1234");
    expect("312 NOTE STREAK", "SÉRIE DE 312 NOTES");
    expect("3 OVER  •  12 MISS", "3 DANS LE VIDE  •  12 RATÉES");
    expect("JUMPED TO: 0-9 (NUMERICAL) (14 SONGS)", "SAUT VERS : 0-9 (NUMÉRIQUE) (14 MORCEAUX)");
    expect("[A]   •   LETTER A   ([OPTIONS] SONG MENU / DELETE)", "[A]   •   LETTRE A   ([OPTIONS] MENU DU MORCEAU / SUPPRIMER)");
    expect("[#]   •   0-9 (NUMERICAL)   ([OPTIONS] SONG MENU / DELETE)", "[#]   •   0-9 (NUMÉRIQUE)   ([OPTIONS] MENU DU MORCEAU / SUPPRIMER)");
    expect("", "");
    printf("\n%s : %d echec(s)\n", g_fail ? "ECHEC" : "SUCCES", g_fail);
    return g_fail ? 1 : 0;
}
