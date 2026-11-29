# Clone Hero PS4 Native Homebrew — Release Notes v1.49 (BREW00100)

## Highlights & Major Features in v1.49

### 1. DualShock 4 Left Thumbstick & D-Pad Universal Navigation
- Left Thumbstick (`axes[0]`, `axes[1]`) with analog deadzone filtering (`|axis| > 0.45`) and repeat debouncing (260ms initial hold delay, 115ms continuous scroll).
- D-Pad (Up, Down, Left, Right) unified with thumbstick across all menus:
  - Title Menu (5 primary destinations)
  - Quickplay Song Browser (Wheel & A-Z Sidebar)
  - Bridge Song Store (`api.enchor.us`)
  - Rhythmverse Song Store (`rhythmverse.co`)
  - Pause Menu & Main Settings

### 2. Touchpad Sort Cycling & "Recently Downloaded" Sort Mode
- DualShock 4 / DualSense Touchpad click (`buttons[17]`) and keyboard `T` now cycle setlist sort orders:
  - `A-Z Alphabetical`
  - `Recently Downloaded`
  - `Last Played`
  - `Most Played`
- Automatic timestamping (`downloadedAt`) for all newly installed charts from both Bridge and Rhythmverse.

### 3. Removal of Mid-Gameplay Latency & Input Mode Swaps
- Eliminated accidental mid-song keybindings for Tap/Strum switching and D-Pad audio sync offsets during live performances.
- Dedicated interactive toggles for **Fret Input Mode** (Tap vs. Strum Required) and **Audio Sync Offset** ($\pm 250\text{ ms}$) in both the **Pause Menu** and **Main Settings**.

### 4. Custom Stage Background & Video Manager (Zero External Dependencies)
- Completely removed external Pexels store and remote video scraping.
- Native support for user-installed background video loops (`.mp4`, `.webm`) and concert artwork (`.png`, `.jpg`, `.webp`) stored in `/data/GH_backgrounds/` or custom uploaded.
- Seamless fallback to 20 procedural 60FPS space and cosmic galaxy backdrops.

### 5. Unified Console UI & Rhythmverse Layout Polish
- Stripped away external HTML backbars above canvas; entire experience runs in pristine 1080p60 framebuffer presentation.
- Fixed layout alignment and text overlap between Bridge Store and Rhythmverse Store inspector panels and status bars (`y = 880..930`).

---
*Built with OpenOrbis PS4 Toolchain (Clang 10+ / C++17 / FreeBSD 12 ELF) · Content ID: IV0000-BREW00100_00-GUITARHERO000000*
