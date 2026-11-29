# Clone Hero PS4 — Guitar Edition

[English](README.md) · **Français**

Version de **Clone Hero PS4** pensée pour jouer avec une **guitare Guitar Hero PS3** (dongle USB) sur une PS4 jailbreakée, avec une interface en **français ou en anglais**. Fork de [rieuxmin/Clone-Hero-PS4](https://github.com/rieuxmin/Clone-Hero-PS4) (GPL-3.0).

Testé sur **PS4 Pro, firmware 13.52, GoldHEN**, avec une guitare **Guitar Hero: Warriors of Rock PS3** (dongle `12ba:0100`).

---

## Versions

| Tag | Contenu |
|---|---|
| **`v2.5`** | **Thèmes de jeu** (Guitar Hero I, II, III, Rock Band 2, élément par élément, disposition d'origine de chaque jeu), rendu HD des notes et de la piste, 60 images/s stables, nouveau logo et nouvelle icône, réglages repensés. Notes : [docs/BILAN-2.5.md](docs/BILAN-2.5.md). |
| `v2.0` | Interface **Studio** : refonte graphique complète (accueil, liste des morceaux, réglages, écran de jeu, pause, résultats, boutiques, fonds animés, Guide). |
| `v1.0` | Guitare PS3, calibrage, traduction française et menus pilotables à la guitare, avec l'interface d'origine. |

Chaque version est figée par leur tag ; `main` suit la dernière. Le `.pkg` est joint à chaque [release](../../releases).

---

## Ce qu'apporte ce fork

### Guitare Guitar Hero PS3 en USB
- Le dongle n'est pas reconnu comme manette par la PS4 : le jeu le lit directement en USB (`sceUsbd`) et décode ses rapports HID.
- **Frettes, médiator, whammy, Select, Start et bouton PS** fonctionnent, ainsi que l'**inclinaison** (Star Power en levant le manche).
- La guitare peut être branchée ou débranchée à tout moment, la manette reste utilisable en parallèle.
- Les menus se pilotent entièrement à la guitare, avec **auto-répétition** quand on maintient le médiator ; les aides à l'écran montrent les frettes à la place des symboles PlayStation.

| Guitare | Dans les menus | En jeu |
|---|---|---|
| Frette verte | Valider | Note verte |
| Frette rouge | Retour | Note rouge |
| Frette jaune | Action secondaire | Note jaune |
| Frettes bleue / orange | Onglet ou page précédent / suivant | Notes bleue / orange |
| Médiator haut / bas | Se déplacer (maintenir pour défiler) | Gratter |
| Select | Action de la touche carré | Star Power |
| Start | Menu / options | Pause |
| Whammy | — | Whammy sur les notes tenues |
| Inclinaison | — | Star Power |

### Calibrage simple et fiable
- **Calibrage guidé en 2 étapes** (onglet Audio) : on gratte d'abord sur des clics sonores (décalage audio), puis au passage d'un repère à l'écran (décalage vidéo).
- Le **décalage vidéo** se règle aussi **en direct dans le menu pause**.
- **Tolérance de timing** réglable : Normale, Large (sensations proches de Guitar Hero) ou Très large.
- **Calibrage de l'inclinaison** de la guitare.
- Correction des HOPO (seuil MIDI) et du gratté après une HOPO jouée automatiquement.

### Français et anglais
- Langue choisie dans **Réglages → Jeu → Langue de l'interface**, sauvegardée dans `settings.ini`.
- Polices avec accents générées à la compilation ; traduction par dictionnaire testée en CI (`tools/lang_test.cpp`).

### Thèmes de jeu (v2.5)
- Onglet **Réglages → Thèmes** : 4 thèmes d'inspiration (**Guitar Hero I**, **II**, **III** et **Rock Band 2**) en plus du rendu **Studio**, appliqués en entier ou élément par élément (notes, boutons, piste, jauges, multiplicateur, hit effect, traînées, sons, décor de scène, score et étoiles).
- Chaque thème reprend la **disposition de son jeu d'origine** (score, jauge de rock, lampes Star Power).
- Images agrandies par IA et préparées au chargement ; chargement en arrière-plan ; mini-partie d'aperçu au format de l'écran.
- Les thèmes sont fournis à part dans la release (`clone-hero-ps4-themes-v2.5.zip`), à copier dans `/data/GH/themes/`.

### Interface Studio (v2.0)
- Palette graphite sobre, une seule couleur d'accent (celle du thème choisi), lignes sans bordure.
- Liste des morceaux en **mode liste par défaut**, indépendamment de la présence de la guitare.
- Panneau contextuel dans les réglages : couleurs du thème, aperçu réel de la piste, test des frettes.
- En jeu, seuls le cadre du score, la section en cours et les messages sont restylés : la piste, les notes, les flammes et les jauges restent ceux du jeu.

---

## Installation

1. Télécharger le `.pkg` dans les [releases](../../releases) (ou le compiler, voir [Compilation](#compilation)).
2. L'installer avec le *Package Installer* de GoldHEN.
3. Pour mettre à jour : désinstaller l'ancienne version puis installer la nouvelle. Les morceaux, fonds et réglages de `/data/GH/` sont conservés.
4. Au premier lancement, faire le **calibrage guidé** dans Réglages → Audio.
5. **Thèmes (facultatif)** : décompresser `clone-hero-ps4-themes-v2.5.zip` et copier son dossier `GH/themes/` dans `/data/GH/themes/` (FTP de GoldHEN, port `2121`).

---

## Ajouter des morceaux

- **Dans le jeu** : boutiques **Enchor.us** et **Rhythmverse**, téléchargement en un clic.
- **Par FTP** (serveur FTP de GoldHEN, port `2121`) : copier les dossiers de morceaux dans `/data/GH/<Artiste - Titre>/`.
- **Par clé USB** : dossier `GH/` à la racine (`/mnt/usb0/GH/`).
- Un dossier contient `notes.chart` ou `notes.mid`, `song.ini` et l'audio (`.opus`, `.ogg`, `.mp3`, `.flac`, `.wav`).
- Les fichiers `.sng` déposés dans `/data/GH/` sont décompressés automatiquement.

### Fonds et pistes
- **Fonds animés** : boutique intégrée (MyLiveWallpapers), ou vidéos `.mp4` H.264 1080p dans `/data/GH_backgrounds/`.
- **Vidéo d'un morceau** : un `.mp4` placé dans le dossier du morceau est joué pendant ce morceau.
- **Pistes personnalisées** : images `.png` / `.jpg` dans `/data/GH/highways/` ou `/mnt/usb0/GH/highways/`.

---

## Fichiers sur la PS4

| Fichier | Rôle |
|---|---|
| `/data/GH/settings.ini` | Réglages (langue, calibrage, tolérance, thème, affichage…) |
| `/data/GH/guitar.ini` | Facultatif : surcharge du décodage de la guitare (autre modèle de dongle) |
| `/data/GH/themes/<thème>/` | Thèmes de jeu : images, sons, décors, et `hud/` (score, étoiles, disposition) |
| `/data/GH/input_log.txt` | Journal des frappes de la dernière partie (diagnostic du timing) |

---

## Compilation

### Avec GitHub Actions (recommandé)
Chaque push lance `.github/workflows/build.yml` : génération des polices, tests de la traduction, compilation avec **OpenOrbis Toolchain v0.5.4**, puis publication du `.pkg` en artefact `clone-hero-ps4-<commit>` (et de l'outil de test du dongle en `gh-dongle-tester-<commit>`).

```bash
gh run download <id-du-run> -n clone-hero-ps4-<sha-du-commit> -D dist/
```

### En local (Linux ou WSL2)
1. Installer l'[OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain), `clang`, `lld`, `python3-pil` et `fonts-dejavu-core`.
2. Générer les polices de l'interface : `python3 tools/gen_fonts.py > font_ui.h`
3. Compiler : `./build_pkg.sh` → `hero_v1.63.pkg`

---

## Pour aller plus loin

- [FORK.md](FORK.md) : notes techniques sur le dongle (rapport HID relevé sur la guitare, chargement de `libSceUsbd`).
- `tools/dongle_tester/` : petite appli PS4 qui affiche les rapports bruts du dongle, utile pour un autre modèle de guitare.
- `gh_guitar.h` (lecture USB de la guitare), `lang.h` / `lang_fr.h` (traduction), `ui_studio.h` (interface Studio).

---

## Crédits et licence

- Moteur et portage PS4 d'origine : **[rieuxmin/Clone-Hero-PS4](https://github.com/rieuxmin/Clone-Hero-PS4)** (base : release 1.63).
- Formats de morceaux et boutiques : communauté Clone Hero, [Chorus Encore](https://enchor.us), [Rhythmverse](https://rhythmverse.co).

- Thèmes : thèmes non officiels d'inspiration, adaptés de packs de la communauté Clone Hero. Guitar Hero et Rock Band sont des marques de leurs propriétaires respectifs (Activision, Harmonix) ; ce projet n'a aucun lien avec eux.

Projet sous licence **GNU GPL v3.0** — voir [LICENSE](LICENSE).
