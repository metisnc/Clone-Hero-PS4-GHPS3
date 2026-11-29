# Clone Hero PS4 Release v1.22

**Clone Hero PS4** is a native C++17 homebrew port of Clone Hero / Guitar Hero for jailbroken PlayStation 4 consoles (firmwares 5.05 through 11.00 on GoldHEN).

---

## 🚀 What's New in v1.22

### 1. 100% In-Memory Zero-Stall Audio Playback
* Completely resolved stutter, lag, and audio skipping across all `.opus` and `.ogg` files.
* Song audio stems are now loaded into high-speed unified RAM (`fileBytes`) on song start, eliminating all 5,400 RPM HDD and USB 2.0 seek latency.
* Single-packet grain decoding caps CPU usage to under 1ms per grain on the Jaguar CPU while maintaining a 96,000-frame audio buffer safety cushion.
* Real-time SCHED_FIFO thread priority (priority 90) prevents any thread preemption.

### 2. Authentic Guitar Hero 3 Miss Flubs & Stem Muting
* **Overdriven Miss Flubs**: Re-synthesized physical modeling featuring a sharp 10ms pick-attack snap, discordant minor-second detuning, and Marshall JCM tube-amp cubic saturation.
* **Volume & Presence**: Flub peak amplitude boosted to **±28,500 PCM**.
* **Authentic Stem Muting**:
  * On multi-stem charts, the guitar stem volume drops to **0 (complete mute)** during a miss or overstrum, just like Guitar Hero 3!
  * On single-track songs, the backing audio ducks during the flub transient so the pick scrape rings loud and clear.

### 3. Custom PS4 App Dashboard Icon
* Official new **512×512 `icon0.png`** designed specifically for the PS4 XMB / GoldHEN dashboard with metallic forward-slanted "CLONE HERO PS4" typography and speed wings.

### 4. Dedicated USB Guitar Hero & Rock Band Controller Preset
* Added **Preset 3**: `"USB Guitar (GH / Rock Band PS3/PS4)"`:
  * **Green Fret**: R2 / L2
  * **Red Fret**: Circle
  * **Yellow Fret**: Triangle
  * **Blue Fret**: Cross
  * **Orange Fret**: Square / R1
  * **Strum Up / Down**: D-Pad Up / Down
  * **Star Power / Tilt**: Touchpad / Select / Tilt
  * **Whammy**: Right Analog Stick
* Compatible with standard PS3 wireless dongles, PS4 Stratocasters, Santroller, and Pi Pico / RetroCultMods adapters.

### 5. Interactive 2D Color Square & Sub-Menus
* Settings reorganized into 4 clean sub-menus: Theme & Colors, Audio & Calib, Gameplay, and Controls.
* Live 2D HSV color square and hue slider with instant visual feedback.

---

## 📦 Installation & Setup

1. Copy `hero_v1.22.pkg` to a FAT32 or exFAT formatted USB drive.
2. Insert the USB drive into your PS4.
3. Open **Settings > GoldHEN > Package Installer** and install `hero_v1.22.pkg`.
4. Copy songs to `/data/GH/` or `/mnt/usb0/GH/` via FTP or USB.
5. Launch Clone Hero from the PS4 home screen and rock out!
