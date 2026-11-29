# Clone Hero PS4 — Guitar Edition v2.5

Version testée sur **PS4 Pro, firmware 13.52, GoldHEN**, avec une guitare **Guitar Hero: Warriors of Rock PS3**.

Fichiers de la release :
- `clone-hero-ps4-gh-v2.5.pkg` : le jeu ;
- `clone-hero-ps4-themes-v2.5.zip` : les 4 thèmes de jeu (facultatif, à copier sur la PS4).

---

## Nouveautés

### Thèmes de jeu
- **Nouvel onglet Réglages → Thèmes**, avec 4 thèmes d'inspiration : **Guitar Hero I**, **Guitar Hero II**, **Guitar Hero III** et **Rock Band 2**, en plus du rendu **Studio** du jeu.
- **Un thème complet ou élément par élément** : notes, boutons de frettes, rails / cordes / mesures, jauge de rock, Star Power, multiplicateur, hit effect, traînées des notes tenues, sons, décor de scène, score et étoiles. On peut mélanger les thèmes ; la ligne « Thème de jeu » affiche « Personnalisé » dès qu'un élément diffère.
- **Disposition d'origine de chaque jeu** :
  - GH I et II : panneau de score en bas à gauche, avec le multiplicateur dans sa fenêtre et l'arc de points de progression ; jauge de rock en bas à droite.
  - GH III : score et multiplicateur dans le boîtier « ampli » en bas à gauche ; jauge de rock en bas à droite, avec les 6 lampes de Star Power posées dessus.
  - Rock Band 2 : score en haut à droite, étoiles en dessous.
- **Score et étoiles du thème** : chiffres tirés des polices de chaque thème, 5 étoiles qui se remplissent pendant le morceau (dorées à partir de 6), compteur de série.
- **Décors de scène** : une image de scène du thème, tirée au hasard à chaque morceau, à la place de la vidéo de fond.
- **Sons** : son de note ratée et d'activation de la Star Power, volumes adoucis.
- **Hit effect** : flammes ou lueur du thème. En Studio, une lueur de la couleur de la note, qui reste dans le bouton, et un effet sur les notes tenues.
- **Images agrandies par IA** (Real-ESRGAN, x2) et préparées à leur taille exacte au chargement, pour un rendu net en 1080p.
- **Chargement en arrière-plan** : changer de thème dans les réglages ne fige plus l'écran ; les 2 derniers thèmes quittés restent en mémoire.
- **Aperçu animé** : une mini-partie au format de l'écran montre tous les choix aux mêmes places qu'en jeu ; en dessous, une explication et un gros plan animé de la ligne sélectionnée.

### Rendu en jeu
- **Notes** : dessinées en 3 fois la résolution puis réduites, placées à leur position exacte.
- **HOPO** : centre de la couleur de la frette dans un épais anneau blanc, bien distinct d'une note à gratter.
- **Notes Star Power** : ailes en étoile calculées exactement.
- **Boutons de frettes** : dessinés en 4 fois la résolution ; le bouton appuyé est redessiné sans escaliers.
- **Piste** : rails, cordes, séparations et traînées lissés ; texture de piste interpolée ; barres de mesure qui glissent au lieu de sauter d'un pixel.
- **Jauges latérales** en capsules lisses ; la série s'affiche en anneau autour du multiplicateur.
- **Bouton allumé après une note réussie** (option, onglet Thèmes).

### Fluidité
- **60 images/s stables** : triple tampon d'affichage, sprites et images de thème préparés pendant l'écran de chargement, paroles mises en cache (environ 6,5 ms par image avec un thème complet).
- **Paroles masquées par défaut** (option dans l'onglet Pistes).
- **Réglages** : la liste des vidéos de fond n'est plus relue sur le disque à chaque image.
- **Liste des morceaux** : la pochette n'est décodée qu'une fois la sélection posée ; le défilement rapide ne saccade plus.
- **Boutiques** : les listes ne sont plus recopiées à chaque image.
- **En jeu** : le journal des frappes n'écrit plus sur le disque à chaque coup de médiator.

### Interface
- **Nouveau logo** dans le jeu et nouvelle **icône** sur l'écran d'accueil de la PS4, avec « PS4 GUITAR EDITION » centré dessous.
- **Accueil simplifié** : 4 entrées et un sous-menu **Boutiques** (Enchor.us, Rhythmverse, fonds animés).
- **Réglages** : de vraies commandes à la place des « < > » (interrupteurs, sélecteurs), valeurs traduites et sans majuscules partout.
- **Direction artistique figée** sur le préréglage « Guitar Hero III Inferno » ; l'ancien onglet des couleurs d'interface est retiré.
- **Onglets** : Vidéos, Pistes, Thèmes, Audio, Jeu, Guide. La langue est maintenant dans l'onglet **Jeu**.
- **Visionneuse vidéo** et **liste déroulante des fonds** en style Studio.
- Les **titres, artistes, albums, dossiers et sections** ne passent plus par la traduction ; **environ 60 messages traduits** en plus.

### Jeu
- **Décompte 3-2-1** à la reprise après la pause (OPTIONS relance tout de suite).
- **HOPO dans les `.chart`** : les morceaux `.chart` (une grande partie des morceaux Enchor) n'avaient aucune HOPO. Ils suivent maintenant la même règle que les `.mid`, avec les marqueurs forcés et tap.
- **Menu pause à la guitare** : les frettes bleue et orange règlent les valeurs.
- **« Passer l'intro »** à la frette orange, et ni invite ni saut tant qu'une note longue est tenue.
- **Écran de chargement** au lancement d'un morceau.

### Bugs corrigés
- **Suppression groupée** : après un tri ou une actualisation, « Supprimer les morceaux cochés » pouvait effacer d'autres dossiers. Chaque case cochée est maintenant liée au morceau lui-même.
- **« Rejouer »** pouvait lancer un autre morceau après un téléchargement.
- **Pause avec une frette tenue** : le morceau reprenait aussitôt.
- **Calibrage** : la frette verte comptait comme un coup de médiator ; les coups rapides pouvaient être perdus.
- **Transparence de la piste** : revenir en opaque remplaçait la piste choisie par la piste n°1.
- **`guitar.ini`** : valeurs bornées, et lu avant `settings.ini` pour ne plus écraser le calibrage de l'inclinaison.
- **Boutiques** : un téléchargement coupé n'est plus installé comme complet ; plus de double téléchargement ; Rhythmverse n'installe plus un autre morceau quand celui demandé est introuvable.
- **Fonds animés** : application du fond sans écriture concurrente ; mémoire des aperçus limitée.

### Dépôt
- Scripts dangereux ou inutiles supprimés (`fix_ps4.py`, `patch_ps4.py`, `restore.py`, anciens scripts de publication, `package.gp4`).
- Scripts utiles rangés dans `tools/scripts/`, notes de l'auteur original dans `docs/upstream/`.
- CI : téléchargement d'OpenSSL 1.1 depuis plusieurs miroirs, avec nouvelles tentatives.

---

## Installation

1. Installer `clone-hero-ps4-gh-v2.5.pkg` avec le *Package Installer* de GoldHEN. Les morceaux et réglages de `/data/GH/` sont conservés.
2. **Thèmes (facultatif)** : décompresser `clone-hero-ps4-themes-v2.5.zip` et copier son dossier `GH/themes/` dans `/data/GH/themes/` sur la PS4 (FTP de GoldHEN, port `2121`). Les thèmes apparaissent dans Réglages → Thèmes.

---

## Pistes pour la suite

| Sujet | Remarque |
|---|---|
| **Priorité du thread audio** (`SCHED_FIFO` 90), probablement refusée par la PS4 | Effet à mesurer sur la latence des frappes. |
| **Horodatage des coups de médiator** au moment du rapport USB | Changerait légèrement le calibrage. |
| **Saut dans un `.opus`** (passer l'intro, section) : petite coupure possible | Plus lourd à faire proprement. |
| **Mode grille** de la liste des morceaux, encore dans l'ancien style | À refaire ou à retirer. |
| **Lignes de réglage factices** (« Vitesse des notes », « Applaudissements ») | À retirer ou à rendre fonctionnelles. |
| **Assistant de calibrage** encore avec des consignes en majuscules | Passage en aides Studio à faire. |
| **Portage PS5** (13.60, via kstuff) | Test du pkg PS4 prévu. |

---

## Thèmes : mentions

Les 4 thèmes sont des thèmes non officiels d'inspiration, adaptés de packs de la communauté Clone Hero puis retravaillés (agrandissement IA, score et étoiles, disposition d'origine). Guitar Hero et Rock Band sont des marques de leurs propriétaires respectifs (Activision, Harmonix) ; ce projet n'a aucun lien avec eux.
