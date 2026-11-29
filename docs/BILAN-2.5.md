# Bilan de la 2.5 (branche `dev-2.5`)

Tour complet du code fait la nuit du 28 au 29 novembre 2026 : 3 audits (performances, bugs et robustesse, interface et dépôt), puis les corrections jugées sûres. Chaque lot a été compilé en CI (tests de traduction compris). **Rien n'a encore été testé sur la PS4.**

`main` et la release `v2.0` ne sont pas touchées. Le pkg de test s'appelle `hero_v2.50.pkg`.

---

## Ce qui change

### Fluidité
- **Réglages** : la liste des vidéos de fond était relue sur le disque à chaque image (jusqu'à 12 fois par image avec la liste déroulante ouverte, en ouvrant chaque MP4). Elle est maintenant gardée en mémoire et rafraîchie après une suppression, un téléchargement, un changement de source ou toutes les 2 s.
- **Toutes les pages Studio** : les rectangles arrondis ne calculent plus l'anticrénelage que dans les coins (rendu identique), et le fond de page se fait en une seule passe au lieu de deux.
- **Liste des morceaux** : la pochette n'est décodée qu'une fois la sélection posée quelques images. Le défilement rapide ne saccade plus à chaque morceau survolé.
- **Boutiques** : les listes de morceaux ne sont plus recopiées avec des centaines d'allocations à chaque image.
- **En jeu** : le journal des frappes n'écrit plus sur le disque à chaque coup de médiator. Il est écrit en pause et à la fin du morceau.

### Bugs corrigés
- **Suppression groupée** : les morceaux cochés étaient retenus par leur position dans la liste. Après un tri, une actualisation ou un téléchargement, « Supprimer les morceaux cochés » pouvait effacer **d'autres dossiers**. Chaque case cochée est maintenant liée au morceau lui-même.
- **Morceau sélectionné** : après un téléchargement, la liste était rechargée même en pause ou sur les résultats. « Rejouer » pouvait alors lancer un autre morceau. Ce n'est plus le cas, et la sélection est retrouvée après le rechargement.
- **Pause avec une frette tenue** : mettre en pause en tenant la frette verte ou rouge relançait aussitôt le morceau. Un bouton déjà tenu au changement d'écran est maintenant ignoré.
- **Calibrage** : un appui sur la frette verte comptait comme un coup de médiator, et les coups très rapides pouvaient être perdus. Le calibrage utilise maintenant les coups comptés par le dongle.
- **Passer l'intro** : l'aide affichait la frette orange, mais seule la touche R1 de la manette marchait. La frette orange fonctionne maintenant, seulement quand l'invite est affichée.
- **Section d'entraînement / passer l'intro** : l'image juste après un saut pouvait marquer des notes comme ratées.
- **Transparence de la piste** : revenir en opaque remplaçait la piste choisie (par exemple ta piste perso) par la piste n°1.
- **`guitar.ini`** : les valeurs sont bornées (un index négatif lisait hors du rapport USB), et le fichier est lu avant `settings.ini`, pour que le calibrage de l'inclinaison fait dans le jeu ne soit plus écrasé au démarrage.
- **Boutiques** :
  - un téléchargement coupé n'est plus installé comme complet ;
  - un double appui ne lance plus 2 téléchargements du même morceau ;
  - Rhythmverse n'installe plus un autre morceau de l'artiste, ni une partition générée au hasard, quand le morceau demandé est introuvable : un message d'erreur s'affiche à la place.
- **Fonds animés** : le fond téléchargé est appliqué par le thread principal (avant, écriture concurrente risquée), et le cache des aperçus est limité (avant, la mémoire grossissait sans fin en parcourant les pages).
- **Clavier Rhythmverse** : mauvaise colonne en passant de la dernière ligne à la première.

### Jeu
- **HOPO dans les `.chart`** : les morceaux au format `.chart` (une grande partie des morceaux Enchor) n'avaient **aucune** HOPO. Ils suivent maintenant la même règle que les `.mid` (65/192 de temps), avec les marqueurs forcés (`N 5`) et tap (`N 6`).
- **Menu pause à la guitare** : les frettes bleue et orange règlent les valeurs (décalages, section, difficulté…), puisque la guitare n'a pas de gauche / droite.
- **Écran de chargement** au lancement d'un morceau, au lieu d'un écran figé.

### Rendu en jeu (29 novembre, matin, vérifié sur la PS4)
- **Notes** : dessinées en 3 fois la résolution puis réduites, placées à leur position exacte (défilement plus fluide).
- **HOPO** : centre de la couleur de la frette dans un épais anneau blanc, bien distinct d'une note à gratter.
- **Notes Star Power** : ailes en étoile calculées exactement (avant : petite grille agrandie en escalier).
- **Boutons de frettes** : dessinés en 4 fois la résolution ; le bouton appuyé est redessiné en tranches d'ellipses (plus d'ondulations ni d'encoches).
- **Piste** : bords des rails, cordes, séparations, cordes tenues et traînées des notes tenues lissés ; texture de piste interpolée ; barres de mesure qui glissent au lieu de sauter d'un pixel ; barre de frappe en tube chromé.
- **Jauges latérales** (rock, Star Power) : capsules lisses le long des rails. La série s'affiche en anneau autour du multiplicateur (fin de l'échelle de cases grises en escalier).
- **Multiplicateur** : « x2 » en police lissée, centré.
- Tous les sprites sont préparés pendant l'écran de chargement : le premier morceau après le démarrage charge 1 à 2 s de plus, rien en jeu.

### Pause et confort
- **Décompte 3-2-1** à la reprise après la pause (OPTIONS relance tout de suite).
- **« Passer l'intro »** : ni invite ni saut tant qu'une note longue est tenue.

### Interface et traduction
- **Visionneuse vidéo** et **liste déroulante des fonds** en style Studio.
- Les **titres, artistes, albums, dossiers et sections** ne passent plus par la traduction. Avant, un morceau intitulé « Easy » ou « Replay » s'affichait en français.
- **Environ 60 messages traduits** : boutiques Enchor.us et Rhythmverse, erreurs de téléchargement, catégories et résolutions des fonds animés.
- **Messages qui décrivaient des commandes fausses** : « Hold [OPTIONS] », « [L2] Res », « [R2] Cat ».

### Dépôt
- **Supprimés** : `fix_ps4.py`, `patch_ps4.py` et `restore.py`, qui écrasaient le code du jeu avec d'anciennes versions si on les lançait ; les scripts de publication de l'auteur original (`push_to_github.sh`, `upload_to_github.py`, `update_and_build.sh`) ; `package.gp4`, inutilisé.
- **Rangés** : les scripts utiles dans `tools/scripts/`, les notes de version de l'auteur original dans `docs/upstream/`.
- **`.gitignore`** complété, et **version passée à 2.50** (pkg `hero_v2.50.pkg`, affichage « BUILD v2.50 »).

---

## À tester sur la PS4

1. **Réglages, onglet Vidéos** : la liste déroulante et la visionneuse (nouveau style), la suppression d'une vidéo, la fluidité générale des réglages.
2. **Liste des morceaux** : défilement rapide en maintenant le médiator (pochettes), cocher 2-3 morceaux, trier, puis vérifier que ce sont bien les mêmes morceaux qui restent cochés. Inutile de supprimer pour tester.
3. **Un morceau `.chart` (Enchor)** : présence de HOPO sur les enchaînements rapides, sans excès.
4. **Pause** :
   - mettre en pause en tenant une frette : le morceau ne doit pas reprendre tout seul ;
   - régler le décalage vidéo avec les frettes bleue et orange.
5. **Passer l'intro** à la frette orange.
6. **Calibrage guidé** : refaire les 2 étapes, le résultat doit être proche de tes réglages actuels.
7. **Boutiques** : un téléchargement Enchor et un Rhythmverse.
8. **Fonds animés** : télécharger un fond et l'appliquer.
9. **Piste** : passer en transparente puis revenir en opaque, ta piste perso doit revenir.

---

## Repéré mais pas fait (à décider ou à tester avant)

| Sujet | Pourquoi pas cette nuit |
|---|---|
| **Priorité du thread audio** : la demande actuelle (`SCHED_FIFO` 90) est probablement refusée par la PS4 | Effet à mesurer sur la console (latence des frappes). |
| **Horodatage précis des coups de médiator** (au moment du rapport USB plutôt qu'à la boucle audio suivante, jusqu'à ~10 ms d'écart) | Changerait légèrement le calibrage : à tester. |
| **Saut dans un `.opus`** (passer l'intro, section) : décode depuis le début dans le thread audio, petite coupure possible | Plus lourd à faire proprement. |
| **Mode grille** de la liste des morceaux, encore dans l'ancien style | Le refaire ou le retirer : à toi de choisir. |
| **Lignes de réglage factices** : « Vitesse des notes » (fixe), « Applaudissements » (toujours actifs) | Les retirer ou les rendre fonctionnelles. |
| **Assistant de calibrage** : consignes en majuscules avec des touches de manette (« [O] CANCEL ») | Passage en aides Studio à faire. |
| **Réglages à curseur** (teinte, décalages, remappage) : ne se règlent qu'avec gauche / droite | À la guitare, il faudrait les frettes jaune / verte en −/+. |
| **Code mort** : anciens dessins remplacés par Studio (roue de la liste, logo, cartes) et environ 168 entrées de dictionnaire inutilisées | Nettoyage sans effet visible, à faire en petits lots. |
| **CI** : mettre en cache les bibliothèques compilées (opus, openh264…) | Gagnerait plusieurs minutes par compilation. |
| **Identifiant du pkg** identique à celui de l'auteur original | Le fork s'installe par-dessus l'original : à changer seulement si tu veux les deux. |
