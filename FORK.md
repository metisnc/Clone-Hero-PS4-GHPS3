# Clone Hero PS4 — fork guitare PS3 + français

Fork de [rieuxmin/Clone-Hero-PS4](https://github.com/rieuxmin/Clone-Hero-PS4) (GPL-3.0),
basé sur le code source de la release **1.63** (`ps4_hero_build_v1.63.zip`).
Le premier commit de ce dépôt est l'import de ce code sans modification.

## Objectifs

1. **Guitare Guitar Hero PS3 (Warriors of Rock) sur PS4** via son dongle USB.
2. **Interface multilingue** : anglais (conservé) + français, **langue choisie dans les réglages du jeu**
   et sauvegardée dans `settings.ini`. Les textes passent par une table de traduction (pas de texte en dur),
   pour pouvoir ajouter d'autres langues plus tard. Accents à prévoir : la police HD actuelle ne couvre que l'ASCII 32–126.

## Constat de départ (PS4 Pro, FW 13.52, GoldHEN)

- Le dongle est vu par le noyau comme HID : `VID=0x12ba PID=0x0100`
  (« GuitarHero for Playstation (R) 3 »), attaché à `usb_hid0`.
- Le service manettes de la PS4 le rejette (« unknown device ») : il n'est **pas** exposé via `scePad`.
  La v1.63 ne lit que `scePadOpen(user, 0, 0)` → aucune entrée guitare.
- Il faut donc lire le dongle directement (`sceUsbd`) et décoder le rapport HID.

## Lecture du dongle : validée (GH Dongle Tester, `tools/dongle_tester/`)

- `libSceUsbd` n'est pas chargée d'office pour une appli : appeler ses fonctions directement plante
  (`PRX_NOT_RESOLVED_FUNCTION`). Il faut `sceSysmoduleLoadModule(0x00B7)`, puis
  `sceKernelLoadStartModule("libSceUsbd.sprx")` et `sceKernelDlsym` pour chaque fonction.
- Interface 0 (HID), endpoint IN `0x81` en interrupt, rapports de 27 octets, environ 125 Hz.
- Le pilote système est actif sur l'interface : `DetachKernelDriver` puis `ClaimInterface` réussissent.

### Rapport HID de la guitare Warriors of Rock PS3 (relevé sur la vraie guitare)

| Octet | Valeur | Commande |
|---|---|---|
| 0 | `0x02` | Frette **verte** |
| 0 | `0x04` | Frette **rouge** |
| 0 | `0x01` | Frette **jaune** |
| 0 | `0x08` | Frette **bleue** |
| 0 | `0x10` | Frette **orange** |
| 1 | `0x01` | Select / Star Power |
| 1 | `0x02` | Start |
| 1 | `0x10` | Bouton PS |
| 2 | `0x00` / `0x04` | Strum haut / strum bas (hat, `0x0f` = repos ; `0x02` / `0x06` = droite / gauche) |
| 5 | `0x80` → `0xff` | Whammy (repos → enfoncé à fond) |
| 19–20 | 10 bits LE, environ 400–540 | Accéléromètre = tilt (calibrage à faire dans le jeu) |

## Note d'installation

Installé via un store homebrew, le jeu fait planter l'interface système (CE-36329-3 :
`SceShellUI` reçoit un utilisateur anonyme `-1`). Installé en `.pkg` depuis le PC
(GoldHEN Package Installer), aucun problème.

## Compilation

Linux ou WSL2 + [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain), puis `./build_pkg.sh`
(voir README.md de l'auteur original).
