# Clone Hero PS4 (Native OpenOrbis Homebrew)

[![PS4 Pro](https://img.shields.io/badge/Tested%20On-PS4%20Pro%20%28FW%2013.52%29-003791?logo=playstation&logoColor=white)](https://github.com/rieuxmin/Clone-Hero-PS4)
[![Controller](https://img.shields.io/badge/Tested%20Controller-DualShock%204-blue)](https://github.com/rieuxmin/Clone-Hero-PS4)
[![Language](https://img.shields.io/badge/Language-C%2B%2B17%20%2F%20Orbis%20OS-00599C?logo=cplusplus&logoColor=white)](https://github.com/rieuxmin/Clone-Hero-PS4)
[![Performance](https://img.shields.io/badge/Performance-1080p60%20Locked-22c55e)](https://github.com/rieuxmin/Clone-Hero-PS4)
[![Audio](https://img.shields.io/badge/Audio-libopus%201.4%20%7C%20stb__vorbis%20%7C%20dr__libs-f59e0b)](https://github.com/rieuxmin/Clone-Hero-PS4)
[![Bridge](https://img.shields.io/badge/Song%20Store-Geomitron%20Bridge%20%2F%20enchor.us%20.sng-06b6d4)](https://github.com/Geomitron/Bridge)
[![License](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)

Native PlayStation 4 homebrew port of the **Clone Hero / Guitar Hero** rhythm engine built from the ground up for jailbroken PS4 consoles.

Created and maintained by **[rieuxmin](https://github.com/rieuxmin)**.

---

## Table of Contents
1. [Hardware and Testing Notice](#hardware-and-testing-notice)
2. [Project Overview (Build v1.30 / 1.3.0)](#project-overview-build-v130--130)
3. [In-Game Bridge Song Store (enchor.us .sng Downloader)](#in-game-bridge-song-store-enchorus-sng-downloader)
4. [Installing Songs via FTP](#installing-songs-via-ftp)
5. [Real 60 FPS Space & Galaxy Background MP4 Videos](#real-60-fps-space--galaxy-background-mp4-videos)
6. [Controller and USB Guitar Setup](#controller-and-usb-guitar-setup)
7. [Detailed File Breakdown](#detailed-file-breakdown)
8. [Bundled Highway Skins](#bundled-highway-skins)
9. [Architecture and Technical Highlights](#architecture-and-technical-highlights)
10. [Building from Source](#building-from-source)
11. [Publishing Releases to GitHub](#publishing-releases-to-github)
12. [License](#license)

---

## Hardware and Testing Notice

* **Tested Firmware and Console**: This engine has been **tested exclusively on a PS4 Pro running 13.52 Firmware**.
* **Tested Controller**: Author testing has been conducted **strictly with a standard DualShock 4 controller**.
* **USB Guitars and Adapters**: USB Guitar Hero / Rock Band controllers and custom adapters (Santroller, Ardwiino, Pi Pico) are implemented according to Orbis OS hardware input specifications, but have not yet been physical-hardware tested by the author. Community feedback, compatibility reports, and pull requests are warmly encouraged!

---

## Project Overview (Build v1.51 / 1.5.1)

Clone Hero PS4 is a standalone native C++17 game engine that renders directly to the PS4 display hardware without emulators or heavy runtime wrappers. It delivers:

* **True 1080p 60 FPS Locked Output** with double-buffered hardware scanout via `libSceVideoOut`.
* **Zero-Stall Audio Playback**: Entire audio files are buffered in unified GDDR5 RAM, eliminating 5,400 RPM mechanical HDD and USB 2.0 latency skips.
* **Native Multi-Stem Audio**: Supports `.opus`, `.ogg`, `.mp3`, `.flac`, and `.wav` (16/24/32-bit PCM & IEEE Float) with real-time guitar stem muting on misses, 650ms auto-bounce recovery, and 180ms early-release grace on extended sustain notes.
* **What's New in Build v1.51**:
  * **Netflix / Stremio / Hulu Style 4x3 App-Tile Song Browser + Settings Toggle**: Added a streaming-style 4x3 App-Tile Grid Song Browser with a 24-slot 136x136 Album Cover RAM LRU cache (plus color-keyed procedural album covers), top Spotlight Hero Banner, and compact high-contrast tiles displaying Album Cover, Song Title, Artist, File Type (`OPUS`, `OGG`, `MP3`, `FLAC`, `WAV`), Song Length (`MM:SS`), 5-Pointed 3D Gold Stars, and Difficulty Note Counts. Toggle anytime between **App Icon Tiles** and **Original Classic Wheel List** in **Settings -> 3. Gameplay -> 4. Song Browser Layout Style** or via `[OPTIONS]` in the Song Browser.
  * **Backbar-Free 360-Degree Outlined HD Lyrics**: Removed the lyrics background bar completely and upgraded `drawScaledLyricWordHD` with a 360-degree 8-neighborhood dark obsidian contour outline, drop shadow, and specular face gradient so lyrics remain crisp and 100% readable over any background video without clipping out of a container.
  * **High-Detail 3D Fret Receptors & Popped-Up Turrets**: Upgraded `drawCloneHeroReceptor` with machined string-entry bracket bevels, 12-flute radial turbine micro-grooves on unpressed domes, and true 3D elliptical cylinder projection (`frontArch`) on popped-up held pistons (featuring a lower colored base skirt, dark machined piston seams, bright white cylindrical middle band, sloped glossy colored upper cone with dual specular lobes, and raised 3D white plunger cap).
  * **High-Detail Green & Blue Side Highway Meters + 10-Facet 3D 5-Pointed Stars**: Upgraded the left Green Rock Meter (10 segmented LED chambers + brushed-chrome end-caps) and right Blue Star Power Tube (6 convex crystal bulbs + incandescent plasma core + chrome end-caps), and upgraded all 5-pointed star emblems (`drawGoldStarEmblem` & `drawSmallStarAA`) with 10-sector 3D split-facet pentagram ridge lighting and dark outer bevel outlines.

---

## In-Game Song Stores (Bridge & Rhythmverse)

Clone Hero PS4 v1.49 integrates native BearSSL HTTPS song stores directly on the console:

### 1. Direct In-Game PS4 Bridge Store (`STATE_BRIDGE_STORE` — No PC Script Required!)
1. On your PS4, select **BRIDGE SONG STORE** from the Title Screen (in Song Browser, press **Touchpad** or **R2** to cycle sorting modes including Recently Downloaded).
2. The game connects **directly to the Chorus Encore API** (`https://api.enchor.us/search` and `https://files.enchor.us/`) over your home internet connection — **no PC companion script or relay server is required**!
3. Press **Square** to open the **PlayStation On-Screen Virtual Keyboard** to search for any song, artist, album, or charter directly on the console.
4. Press **Triangle** to cycle quick search presets (`Metallica`, `DragonForce`, `Muse`, `System of a Down`, `Avenged Sevenfold`, `Slipknot`, etc.).
5. Use **D-Pad Up/Down** to navigate charts with 6-dot colored difficulty meters (`● ● ● ● ○ ○`), album art vinyl disc preview, and full charter metadata.
6. Press **Cross (X)** to download and unpack the `.sng` archive in the background directly into `/data/GH/<Artist - Song>/` with live progress percentage.

### 2. Rhythmverse Multi-Instrument Store (`STATE_RHYTHMVERSE_STORE`)
1. Select **RHYTHMVERSE STORE** from the Title Screen to browse and search full-band charts (`Guitar`, `Bass`, `Drums`, `Keys`, `Vocals`).
2. Press **Cross (X)** to resolve and unpack the full `.sng` multi-stem audio package (`.opus` / `.ogg` stems + `notes.chart` / `notes.mid`) directly into `/data/GH/`.

### 3. Custom & User-Installed Background MP4 Videos
1. User-installed backgrounds work seamlessly from `/data/GH/backgrounds/` and `/data/GH_backgrounds/`.
2. Transfer any 1080p/720p H.264 `.mp4` video files to your PS4 via FTP.
3. Open **SETTINGS & CALIBRATION -> 4. Background MP4 Selector & Viewer** (`[SQUARE]`) to preview, test, cycle, or manage videos on-console.
4. Auto-Randomize and Song-Specific MP4 priority modes ensure your custom video loops take immediate effect.

### 4. Direct SNGPKG v1 Auto-Unpacker (USB & Storage)
If you download `.sng` files using the desktop Bridge app (`https://github.com/Geomitron/Bridge`), you can copy raw `.sng` files directly into `/data/GH/` or `/mnt/usb0/GH/`. Clone Hero PS4's native C++17 `SNGPKG` v1 parser (`bridge_store.h`) automatically decrypts the XOR payload and extracts `notes.chart` / `notes.mid`, `song.ini`, and all `.opus` audio stems into `/data/GH/<Song>/` on startup or when pressing **Options**.

---

## Installing Songs via FTP

Songs can also be transferred wirelessly over your local home network using the PS4's built-in GoldHEN FTP server:

### 1. Enable FTP on your PS4
1. Turn on your PS4 and ensure GoldHEN is loaded.
2. Go to **Settings > GoldHEN > Server Settings**.
3. Enable **FTP Server** (default port is `2121`).
4. Note your PS4's Local IP address by checking **Settings > Network > View Connection Status** (e.g. `192.168.1.145`).

### 2. Transfer the Songs
From your Linux or WSL2 terminal, run:
```bash
./upload_songs_to_ps4.sh 192.168.1.145 /path/to/my_songs
```
Or use FileZilla / WinSCP (`Host`: PS4 IP, `Port`: `2121`, `Anonymous` login) and drag song folders or `.sng` files into `/data/GH/`.

---

## Real 60 FPS Space & Galaxy Background MP4 Videos

Clone Hero PS4 v1.42 sources **20 real public-domain astronomical videos** from NASA Goddard Space Flight Center (`images-assets.nasa.gov`) and ESA/Hubble (`cdn.esahubble.org`) and encodes them at **1080p 60 FPS** (`fps=60`) so there is zero 30fps-vs-60fps frame judder against the 60 FPS highway.

### 1. Downloading the 20 Real 60 FPS NASA/ESA Space MP4s
Run the included downloader & 60 FPS encoder script:
```bash
chmod +x download_space_backgrounds.sh
./download_space_backgrounds.sh
```
This downloads all 20 real NASA/ESA space videos (`space_01_black_hole_accretion_1080p.mp4` through `space_20_ring_nebula_messier57_1080p.mp4`), encodes them at **1920x1080 @ 60 FPS**, and stages them for `/app0/assets/space_backgrounds/` and `/data/GH/space_backgrounds/`.

### 2. Converting Your Own User MP4 Videos at 60 FPS
Use `convert_video_backgrounds.sh` to encode your own custom videos at 1920x1080 @ 60 FPS:
```bash
./convert_video_backgrounds.sh /path/to/input_videos /path/to/output_videos
```
Upload your custom converted `.mp4` files via FTP to `/data/GH_backgrounds/` on your PS4 (managed directly via Settings -> Background MP4 Selector & Viewer).

---

## Controller and USB Guitar Setup

### Standard DualShock 4 (Tested and Verified)
* **Green (Lane 1)**: `L2 Trigger`
* **Red (Lane 2)**: `L1 Bumper`
* **Yellow (Lane 3)**: `R1 Bumper`
* **Blue (Lane 4)**: `R2 Trigger`
* **Orange (Lane 5)**: `Cross (X)`
* **Whammy Wiggle (Extended Notes)**: `Right Analog Stick`
* **Star Power**: `Triangle` (or Guitar Tilt)
* **Open Bridge Song Store**: `Touchpad` (on Song Browser) or select `BRIDGE SONG STORE` on Title Screen

---

## Detailed File Breakdown

| File | Purpose and Description |
|:---|:---|
| **`ps4_main.cpp`** | Main Orbis OS 1080p60 game loop, Guitar Hero: Aerosmith Left/Right HUD (`drawCloneHeroScoreBoxHUD`), Apple Music single-line synced lyrics (`drawGameplayLyrics`), and Bridge and Rhythmverse store screens. |
| **`bridge_store.h`** | Native C++17 `SNGPKG` v1 (`.sng`) binary unpacker + BearSSL HTTPS client for downloading songs from Chorus Encore (`enchor.us`) directly into `/data/GH/`. |
| **`rhythmverse_store.h`** | Native C++17 Rhythmverse store client resolving real `.sng` multi-stem `.opus`/`.ogg` packages into `/data/GH/`. |
| **`pexels_store.h`** | Native C++17 Pexels (`https://www.pexels.com/`) 1080p & 720p MP4 live background video store downloader saving into `/data/GH_backgrounds/`. |
| **`game.h`** | Rhythm engine state machine, 65ms hit windows, 180ms sustain release grace, 650ms miss audio auto-recovery, and Whammy Star Power recharge boost. |
| **`midi.h`** | Dual chart parser supporting both `.chart` files and standard Guitar Hero / Rock Band `notes.mid` MIDI. |
| **`ps4_audio_decoder.h`** | In-memory zero-stall audio streamer supporting `.opus` (libopus 1.4), `.ogg`, `.mp3`, `.flac`, `.wav`. |
| **`mp4_player.h`** | 1080p 60 FPS MP4 background streamer supporting Song-Specific priority, 20 Real NASA/ESA 60 FPS Space & Galaxy MP4s (`/data/GH/space_backgrounds`), and Pexels/User MP4s (`/data/GH_backgrounds`). |
| **`download_space_backgrounds.sh`** | Automated downloader & 60 FPS ffmpeg encoder fetching 20 real NASA & ESA/Hubble 1080p space/galaxy videos. |
| **`convert_video_backgrounds.sh`** | 60 FPS 1080p ffmpeg encoder script for custom user background videos. |
| **`.build_version`** | Version tracking file (`1.42`). |
| **`build_pkg.sh`** | Automated 7-stage script: compiles C++17, signs `eboot.bin`, and outputs `hero_v1.42.pkg`. |

---

## Bundled Highway Skins

The `highways/` folder includes 21 high-resolution textures accessible in-game:
`Velocity`, `Metallic`, `Overdose`, `Electric`, `Cracked`, `Transparent`, `Cosmic-1`, `Cosmic-2`, `Cosmic-3`, `FlowerPower`, `Floral-1`, `Floral-2`, `FatTony`, `PinkLaser`, `Pink_Border`, `Rainbow_Border`, `RoyalCarpet`, `SmokeHero`, `VelocityColor`, `Christmas06`, and `mA.I.nia`.

---

## Architecture and Technical Highlights

```
+------------------------------------------------------------------------+
+                        PS4 Orbis OS Userland (v1.26)                   +
+----------------------------------+-------------------------------------+
|        Render Thread (60 Hz)     |       Audio Thread (Real-Time)      |
|  - 1080p Double-Buffered Scanout |  - Real-Time SCHED_FIFO (Pri 90)    |
|  - 20 Real 60FPS NASA/ESA MP4s   |  - In-Memory Zero-Stall Streaming   |
|  - Raised 3D Fret Receptor Gems  |  - 256-sample grain (10.66ms DMA)   |
|  - Whammy-Wiggling Sustain Tails |  - Native Multi-Stem Mixing (.opus) |
|  - 0-Star Default & High Scores  |  - 650ms Auto-Bounce Stem Recovery  |
|  - Bridge SNGPKG Store & Unpack  |  - Guitar Hero Fretboard Flub SFX   |
+----------------------------------+-------------------------------------+
```

---

## Building from Source

```bash
chmod +x *.sh *.py
./download_space_backgrounds.sh   # Optional: fetches & encodes the 20 real 60FPS NASA/ESA 1080p MP4s
./build_pkg.sh
```
Output package: **`hero_v1.26.pkg`** (installable directly via GoldHEN Package Installer).

---

## Publishing Releases to GitHub

1. Build the package: `./build_pkg.sh`
2. Open: `https://github.com/rieuxmin/Clone-Hero-PS4/releases/new`
3. Tag: `v1.26` | Title: `Clone Hero PS4 v1.26`
4. Drag and drop `hero_v1.26.pkg` into the attachments box.
5. Click **Publish release**.

---

## License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see the [LICENSE](LICENSE) file for full details.
