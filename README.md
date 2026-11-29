# Clone Hero PS4 — Guitar Edition

**English** · [Français](README.fr.md)

A version of **Clone Hero PS4** built to be played with a **Guitar Hero PS3 guitar** (USB dongle) on a jailbroken PS4, with an interface in **English or French**. Fork of [rieuxmin/Clone-Hero-PS4](https://github.com/rieuxmin/Clone-Hero-PS4) (GPL-3.0).

Tested on a **PS4 Pro, firmware 13.52, GoldHEN**, with a **Guitar Hero: Warriors of Rock PS3** guitar (dongle `12ba:0100`).

---

## Versions

| Tag | Contents |
|---|---|
| **`v2.5`** | **Game themes** (Guitar Hero I, II, III, Rock Band 2, per element, with each game's original layout), HD notes and highway, steady 60 fps, new logo and icon, redesigned settings. Notes (French): [docs/BILAN-2.5.md](docs/BILAN-2.5.md). |
| `v2.0` | **Studio** interface: full visual redesign (home, song list, settings, gameplay screen, pause, results, stores, animated backgrounds, Guide). |
| `v1.0` | PS3 guitar, calibration, French translation and guitar-driven menus, with the original interface. |

Each version is frozen by their tag; `main` follows the latest one. The `.pkg` is attached to each [release](../../releases).

---

## What this fork adds

### Guitar Hero PS3 guitar over USB
- The PS4 does not accept the dongle as a controller: the game reads it directly over USB (`sceUsbd`) and decodes its HID reports.
- **Frets, strum bar, whammy, Select, Start and PS button** all work, as well as **tilt** (Star Power by raising the neck).
- The guitar can be plugged in or unplugged at any time; the DualShock 4 keeps working alongside it.
- Menus can be driven entirely with the guitar, with **auto-repeat** when holding the strum bar; on-screen hints show the frets instead of PlayStation symbols.

| Guitar | In menus | In game |
|---|---|---|
| Green fret | Confirm | Green note |
| Red fret | Back | Red note |
| Yellow fret | Secondary action | Yellow note |
| Blue / orange frets | Previous / next tab or page | Blue / orange notes |
| Strum up / down | Move (hold to scroll) | Strum |
| Select | Square button action | Star Power |
| Start | Menu / options | Pause |
| Whammy | — | Whammy on sustained notes |
| Tilt | — | Star Power |

### Simple, reliable calibration
- **Guided 2-step calibration** (Audio tab): first strum along with audible clicks (audio offset), then as a marker passes on screen (video offset).
- The **video offset** can also be adjusted **live from the pause menu**.
- Adjustable **timing tolerance**: Normal, Large (close to Guitar Hero's feel) or Extra large.
- Guitar **tilt calibration**.
- HOPO fixes (MIDI threshold) and lenient strumming after an automatically played HOPO.

### English and French
- Language chosen in **Settings → Game → Interface language**, saved in `settings.ini`.
- Accented fonts generated at build time; dictionary-based translation tested in CI (`tools/lang_test.cpp`).

### Game themes (v2.5)
- **Settings → Themes** tab: 4 inspired themes (**Guitar Hero I**, **II**, **III** and **Rock Band 2**) on top of the built-in **Studio** look, applied as a whole or element by element (notes, frets, highway, meters, multiplier, hit effect, sustain tails, sounds, stage background, score and stars).
- Each theme follows the **layout of its original game** (score, rock meter, Star Power lamps).
- Images upscaled with AI and prepared at load time; background loading; a screen-shaped mini-game preview.
- Themes ship separately in the release (`clone-hero-ps4-themes-v2.5.zip`), to copy into `/data/GH/themes/`.

### Studio interface (v2.0)
- Sober graphite palette, a single accent color (taken from the chosen theme), borderless rows.
- Song list in **list mode by default**, regardless of whether the guitar is connected.
- Contextual panel in settings: theme colors, real highway preview, fret tester.
- In game, only the score box, current section and messages are restyled: the highway, notes, flames and meters are left as they are.

---

## Installation

1. Download the `.pkg` from the [releases](../../releases) (or build it, see [Building](#building)).
2. Install it with GoldHEN's *Package Installer*.
3. To update: uninstall the previous version, then install the new one. Songs, backgrounds and settings in `/data/GH/` are kept.
4. On first launch, run the **guided calibration** in Settings → Audio.
5. **Themes (optional)**: unzip `clone-hero-ps4-themes-v2.5.zip` and copy its `GH/themes/` folder to `/data/GH/themes/` (GoldHEN FTP, port `2121`).

---

## Adding songs

- **In game**: **Enchor.us** and **Rhythmverse** stores, one-click download.
- **Over FTP** (GoldHEN FTP server, port `2121`): copy song folders to `/data/GH/<Artist - Title>/`.
- **From a USB drive**: a `GH/` folder at the root (`/mnt/usb0/GH/`).
- A folder holds `notes.chart` or `notes.mid`, `song.ini` and the audio (`.opus`, `.ogg`, `.mp3`, `.flac`, `.wav`).
- `.sng` files dropped into `/data/GH/` are unpacked automatically.

### Backgrounds and highways
- **Animated backgrounds**: built-in store (MyLiveWallpapers), or 1080p H.264 `.mp4` videos in `/data/GH_backgrounds/`.
- **Song video**: an `.mp4` placed in a song's folder plays during that song.
- **Custom highways**: `.png` / `.jpg` images in `/data/GH/highways/` or `/mnt/usb0/GH/highways/`.

---

## Files on the PS4

| File | Purpose |
|---|---|
| `/data/GH/settings.ini` | Settings (language, calibration, tolerance, theme, layout…) |
| `/data/GH/guitar.ini` | Optional: overrides the guitar decoding (other dongle models) |
| `/data/GH/themes/<theme>/` | Game themes: images, sounds, stages, and `hud/` (score, stars, layout) |
| `/data/GH/input_log.txt` | Input log of the last song played (timing diagnostics) |

---

## Building

### With GitHub Actions (recommended)
Every push runs `.github/workflows/build.yml`: font generation, translation tests, build with **OpenOrbis Toolchain v0.5.4**, then the `.pkg` is published as the `clone-hero-ps4-<commit>` artifact (and the dongle test tool as `gh-dongle-tester-<commit>`).

```bash
gh run download <run-id> -n clone-hero-ps4-<commit-sha> -D dist/
```

### Locally (Linux or WSL2)
1. Install the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain), `clang`, `lld`, `python3-pil` and `fonts-dejavu-core`.
2. Generate the interface fonts: `python3 tools/gen_fonts.py > font_ui.h`
3. Build: `./build_pkg.sh` → `hero_v1.63.pkg`

---

## Going further

- [FORK.md](FORK.md) (French): technical notes on the dongle (HID report captured from the guitar, loading `libSceUsbd`).
- `tools/dongle_tester/`: a small PS4 app showing the dongle's raw reports, useful for another guitar model.
- `gh_guitar.h` (USB guitar input), `lang.h` / `lang_fr.h` (translation), `ui_studio.h` (Studio interface).

---

## Credits and license

- Original engine and PS4 port: **[rieuxmin/Clone-Hero-PS4](https://github.com/rieuxmin/Clone-Hero-PS4)** (based on release 1.63).
- Song formats and stores: the Clone Hero community, [Chorus Encore](https://enchor.us), [Rhythmverse](https://rhythmverse.co).

- Themes: unofficial inspired themes, adapted from Clone Hero community packs. Guitar Hero and Rock Band are trademarks of their respective owners (Activision, Harmonix); this project is not affiliated with them.

Licensed under the **GNU GPL v3.0** — see [LICENSE](LICENSE).
