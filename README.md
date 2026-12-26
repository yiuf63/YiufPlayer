# Yiuf Player (YiufPlayer) 🎬🎮

> 界面截图见 [`docs/store-assets/screenshots/`](docs/store-assets/screenshots/)（由 `scripts/gen_store_screenshots.py` 从真实帧缓冲抓帧生成，可用 `MUVIK_FRAMEGRAB` 自行复现）。

**A 10-foot, controller-first media player crafted for Steam Deck, handhelds, and large screens.**

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)
[![Platform: SteamOS | Linux | macOS | Android | Windows](https://img.shields.io/badge/Platform-SteamOS%20%7C%20Linux%20%7C%20macOS%20%7C%20Android%20%7C%20Windows-green.svg)](docs/WINDOWS.md)
[![C++17](https://img.shields.io/badge/Language-C%2B%2B17-orange.svg)](CMakeLists.txt)
[![Binary Size](https://img.shields.io/badge/Binary-7.6MB-brightgreen.svg)](build-linux/yiufplayer)

[English](README.md) | [简体中文](README_zh.md)

---

## 🌟 Why Yiuf Player?

On gaming handhelds like **Steam Deck**, **ROG Ally**, **Legion Go**, or on living-room PCs and Android TV, enjoying local movies, anime, or background music with a gamepad has long been an awkward experience:

* **Traditional Desktop Players (VLC / MPC / IINA)**: Designed strictly for mouse and keyboard. Navigating tiny seekbars or dropdown menus with a controller joystick or trackpad is clunky and frustrating.
* **Heavy HTPC Stacks (Kodi)**: Originating as an all-in-one home theater operating system, Kodi carries hundreds of megabytes of legacy code, boots slowly (several seconds), and feels heavy when all you want is to play an offline episode in handheld mode. Its touch controls and virtual keyboard also feel disconnected from modern handheld OSs.
* **Cloud Streaming (Plex / Emby client)**: In offline environments like airplanes or bullet trains, playing media directly from an SD card requires cumbersome setups and often enforces account login.

**Yiuf Player** bridges this gap by marrying the console-grade 60FPS UI of [Borealis](https://github.com/dragonflylee/borealis) with the industry-leading decoding powerhouse of [libmpv](https://mpv.io):

* **Instant Startup**: Native C++17 binary (~7.6 MB), first frame in **well under a second** (measured 350–420 ms end-to-end on Apple Silicon including window creation and GL init).
* **Handheld & Controller First**: Built entirely for D-Pad, thumbsticks, triggers, and full touch gestures.
* **SteamOS Native**: Integrates seamlessly with Steam Deck — auto-detects MicroSD cards, ships a built-in gamepad virtual keyboard, and provides Steam grid art assets.
* **Pure & Free**: 100% open source under GNU GPL-3.0, zero tracking, zero mandatory cloud accounts.
* **v4 Screening-Room UI**: Content-first home (Continue watching → My library → Recently added), two-pane Settings (categories left / content right), right-side episode & More drawers, adaptive dialogs, and empty states with primary actions.
* **QuickJS Sandboxed Extensibility**: Write lightweight JavaScript plugins for custom online video sources and metadata scrapers without compiling C++.

---

## ✨ Features

### 🎮 Gamepad & Handheld First
* **Full Controller Navigation**: Automatic focus traversal for D-Pad, dual analog sticks, ABXY buttons, shoulder bumpers, and analog triggers (LT / RT).
* **Adaptive Button Glyphs**: Automatically switches on-screen button prompts between **Xbox / Steam Deck**, **PlayStation**, and **Nintendo Switch** icon styles.
* **Built-in Gamepad Virtual Keyboard**: pressing A on any text field opens our on-screen keyboard (borealis `EditTextDialog`) — a three-layer floating UI: the page stays visible under a themed scrim, a compact floating edit bar sits near the top, and a **floating bottom keyboard shell** with safe side/bottom margins and a 12-column key grid; the two never overlap and controller hints live inside the keyboard shell. B cancel, X backspace, Y space, LB/RB move cursor, START submit, three layouts (letters / capitals / symbols). Works identically on every platform; **does not depend on Steam's `steam://open/keyboard`**.

  > Earlier versions of this README claimed we invoked SteamOS's native keyboard via `steam://open/keyboard?Mode=0`. That call lives in borealis's `GLFWImeManager`, which we deliberately do **not** route through (desktop IME blocks on `std::getline(std::cin)` in Game Mode). Claim corrected.

### ⌨️ PC Keyboard & Mouse
* **Full desktop input**: Hover to focus, left-click to activate, right-click to go back, middle-click for the controller-X action (movie info / audio tracks), and wheel-scroll through library, files, history, settings, and episode lists.
* **Player mouse controls**: Move the pointer to reveal OSD; it hides after ~2.5 s of idle playback. Single click toggles OSD, double click toggles play/pause, OSD buttons and the progress bar are clickable/draggable, and the cursor stays visible in menus.
* **Keyboard shortcuts**: Tab / Shift+Tab or Q / E switch tabs, arrow keys or WASD navigate, Enter / Space confirm, Esc / Backspace go back, F11 / Alt+Enter / Cmd+F toggles fullscreen, Ctrl+Q / Cmd+Q quits. In the player: Space, ←/→, Q/E, ↑/↓, F, M, S, A, [ / ], C, Z, L, -/=.
* **Physical keyboard text input**: Type directly in search / path / account dialogs (including Unicode), with Enter submit, Esc cancel, Backspace, ←/→, Home/End and Ctrl/Cmd+V; on-screen keys are also mouse-clickable.
* **Hints follow the last input device**: gamepad glyphs, keyboard keycaps (`Enter`/`Esc`/...), or mouse labels (`LMB`/`RMB`/`MMB`) switch automatically.

| Keyboard | Menus / Library | Player |
| :--- | :--- | :--- |
| **Tab / Shift+Tab, E / Q** | Next / previous tab | — |
| **Arrows, W / A / S / D** | Move focus | ↑ episode drawer; ↓ OSD controls; ←/→ seek ∓10 s |
| **Enter / Space** | Confirm / open | Space play/pause; Enter confirm OSD |
| **Esc / Backspace** | Back / close dialog | Exit playback / close control bar |
| **X / Y** | Scrape movie info / rescan | (A audio / S subtitles in player) |
| **F11 / Alt+Enter / Cmd+F** | Toggle fullscreen | Same (or F) |
| **Ctrl+Q / Cmd+Q** | Quit | Same |
| **Q / E** | Switch tab | Seek ∓15 s |
| **M / S / A** | — | Mute / subtitles / audio tracks |
| **[ / ] / C** | — | Speed down / up one step / cycle speed (`1.0x → 1.25x → 1.5x → 2.0x → 0.75x`) |
| **Z / L / - / =** | — | Aspect ratio / touch lock / volume −5% / +5% |

| Mouse action | Effect |
| :--- | :--- |
| **Move** | Hover-focus with highlight; in player reveals OSD; pointer hides after ~2.5 s idle |
| **Left click** | Activate cards / buttons / top tabs / on-screen keys; in player toggles OSD, double-click play/pause |
| **Right click** | Back / close dialog |
| **Middle click** | Controller-X action (movie info in lists / audio tracks in player) |
| **Wheel** | Scroll library, files, history, settings, and episode lists |
| **Drag** | Seek the player progress bar; vertical drag on left/right half adjusts brightness/volume |

### 👆 Touch & Gesture Controls
* **Double Tap Screen**: Play / Pause toggle.
* **Single Tap Screen**: Show / Hide OSD control bar and status badges.
* **Vertical Swipe (Left Half)**: Smooth hardware backlight / brightness adjustment.
* **Vertical Swipe (Right Half)**: Smooth audio volume adjustment (0% – 100%).
* **Horizontal Swipe**: Millisecond-accurate timeline scrubbing with real-time time preview bubble.
* **Long Press**: Temporary 2.0x speed boost (ideal for skipping opening themes), returns to normal upon release.
* **Touch Lock**: press START or open the OSD "More" drawer to lock against palm touches while lying down; once locked, **double-press A** to unlock.

### 📦 Universal Codec Support (Powered by libmpv)
* **Video Formats**: MP4, MKV, WebM, MOV, M4V, TS, M2TS, AVI, FLV, WMV, VOB, RMVB, 3GP, OGV, ISO, and more with full hardware decoding (VAAPI / VideoToolbox / MediaCodec).
* **Audio Formats**: FLAC, WAV, APE, ALAC, AIFF, DSD (DSF/DFF), MP3, M4A, AAC, OGG, OPUS, WMA, etc.
* **Subtitles**: SRT, ASS, SSA, WebVTT, PGS graphics subtitles, SUB/IDX, SMI, LRC with pixel-perfect libass styling and real-time subtitle sync adjustment.

### 🎧 Decoupled Background Audio Engine
* Music and podcasts run through a dedicated global `AudioPlayer` engine that stays alive even when leaving the player screen.
* Uses `vid=no` with 0% GPU / GL overhead, automatically suppresses macOS App Nap and supports standby playback.
* Persistent "Now Playing" mini-bar on the main interface.

### 🌐 Native NAS & WebDAV Streaming (Zero Setup Required)
* **Out-of-the-box Network Storage**: Connect directly to Synology DSM, QNAP QTS, Nextcloud, or AList right from the UI without compiling external plugins.
* **AList Cloud Aggregator**: Stream movies directly from 115, Quark, Baidu Netdisk, Aliyun Drive, Google Drive, or OneDrive via AList's WebDAV endpoint (`:5244/dav`).
* **Hardware-Accelerated Streaming**: Streams directly via `libmpv` with instant seeking, subtitle loading, and resume history.

### 🧩 QuickJS Sandboxed Plugins (Scrapers & Video Sources)
* Supports custom plugins written in plain JavaScript running inside an isolated 16MB QuickJS sandbox.
* **Scraper Plugins**: Search and fetch metadata, plot summaries, ratings, and posters (e.g., TMDB, Bangumi, Douban).
* **Video Source Plugins**: Connect to remote WebDAV, NAS, or streaming endpoints.
* Built-in host APIs: `host.http` (HTTP requests with headers/timeout), `host.getConfig`, `host.storage` (isolated persistence), `host.crypto` (MD5/SHA256/Base64). See [`docs/PLUGIN-DEV.md`](docs/PLUGIN-DEV.md).

---

## 🕹️ Controller Keymap (Default Xbox / Steam Deck)

| Button | In Player View | In Library / File View |
| :--- | :--- | :--- |
| **A** | Play / Pause (Confirm OSD control) | Enter directory / Play item |
| **B** | Exit playback (returns immediately; only closes a control bar **you** opened) | Back to upper directory / Cancel |
| **D-Pad Left / Right** | Quick seek (-10s / +10s) | Navigate grid |
| **LT / RT (Triggers)** | Volume down / up (-5% / +5%) | — |
| **LB / RB (Bumpers)** | Seek (-15s / +15s) | — |
| **D-Pad Up** | Open right-side episode drawer (A plays, B closes) | — |
| **D-Pad Down** | Reveal / focus OSD controls (More drawer holds A-B / sleep timer / subtitle style / audio / aspect / lock) | Scroll down |
| **Left Stick** | Navigate OSD controls | Navigate grid |
| **X** | Open Audio Track menu | Scrape movie metadata |
| **Y** | Open Subtitle menu | Rescan media library |
| **SELECT (Back)** | — | View & sort menu |
| **R3 (Right Stick Press)** | Cycle playback speed (`1.0x → 1.25x → 1.5x → 2.0x → 0.75x`) | — |
| **L3 (Left Stick Press)** | Cycle aspect ratio (Original → 16:10 Fill → 16:9 → 4:3 → Crop) | — |
| **START** | Toggle touch lock | Jump to Settings tab |

> The "—" cells are intentionally empty: those buttons are not bound on that screen.
> They were previously documented as "Page down / up", "Previous / Next Tab" and
> "Jump to search button", but no such handlers ever existed in the library or file
> views — pressing them did nothing. The table now lists only bindings that are
> actually registered (`grep registerAction src/activity/`).

---

## 📥 Installation

> **Status: no pre-built release yet.** The build scripts work and produce a
> runnable package, but it has **not been verified on real Steam Deck hardware**
> (see "Verification status" below). Build it yourself with the steps below.

### Steam Deck (SteamOS)

```bash
# On your PC (needs Docker):
./scripts/package-steamos.sh
# -> dist/yiufplayer-steamos-x86_64-<date>.tar.gz

# Copy to the Deck and run:
scp dist/yiufplayer-steamos-*.tar.gz deck@steamdeck:~
ssh deck@steamdeck 'tar xzf yiufplayer-steamos-*.tar.gz'
```

Then either run it directly (`./run.sh /path/to/video.mp4`), or register it in
Steam: switch to **Desktop Mode**, `cd` into the extracted folder and run
`python3 add_to_steam.py`. It will appear under **Non-Steam Games** in Gaming Mode.

The package deliberately **ships without video thumbnails**: linking FFmpeg
would bake Debian's `libavcodec.so.59` into the binary, and SteamOS (Arch) has a
different soname — the app would fail to start with
`error while loading shared libraries`. Cards fall back to generated
placeholder art instead. Run `MODE=full ./scripts/package-steamos.sh` if you only
target distros matching your build host.

### Linux Desktop / Handhelds (Arch / Ubuntu / Fedora)
Extract the package and run `./run.sh` (or `./yiufplayer`). Ensure `libmpv`
and `libcurl` are installed — **FFmpeg is not required** for the default build:
```bash
# Ubuntu / Debian
sudo apt install libmpv2 libcurl4

# Arch / Manjaro
sudo pacman -S mpv curl
```

### macOS (Apple Silicon arm64)
No pre-built package yet. Build locally:
```bash
brew install mpv ffmpeg fmt tinyxml2
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
./build/yiufplayer
```

### Windows (x64, MSYS2 UCRT64)
Build with the MSYS2 UCRT64 toolchain (GCC / MinGW-w64, CMake, Ninja, pkgconf,
libmpv, FFmpeg, libcurl). Run `./scripts/build-windows.sh` (or follow the manual
commands in [`docs/WINDOWS.md`](docs/WINDOWS.md)) for the package list, runtime
DLL layout, and current limitations. The LAN Web Portal is supported on Windows
via WinSock2 (`ws2_32`).

### Android (arm64-v8a)
No pre-built APK yet; the Android build is not verified on device. See
`android/README.md` for the toolchain requirements.

---

## 🛠️ Building from Source

### Prerequisites
* C++17 compatible compiler (GCC 9+, Clang 10+, or AppleClang)
* CMake 3.18+
* `libmpv` development headers & library
* OpenGL or OpenGL ES 3.0+
* `libcurl`

### Build Steps

```bash
# Clone repository
git clone https://github.com/yiuf63/YiufPlayer.git
cd YiufPlayer

# Configure & build
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc 2>/dev/null || sysctl -n hw.ncpu)

# Run
./build/yiufplayer
```

### Linux Container Build (for Steam Deck target)
```bash
docker build --platform linux/amd64 -f Dockerfile.linux -t yiufplayer-linux .
docker run --rm -v "$PWD:/src" -w /src yiufplayer-linux bash scripts/build-linux.sh
```

---

## 🧪 Testing & Verification

Yiuf Player features an extensive test suite verifying logic, memory safety, and visual rendering:

```bash
# Run all unit test suites (the count is printed on the last line)
./tests/run_tests.sh

# Run end-to-end UI and framebuffer smoke test
python3 tests/tools/verify_ui.py --only functional

# Check documentation and code consistency
python3 tests/tools/check_docs.py
```

---

## 📄 License & Acknowledgments

Yiuf Player is released under the **[GNU General Public License v3.0](LICENSE)**.

### Third-Party Components & Notices
* **[Borealis](https://github.com/dragonflylee/borealis)**: Apache-2.0 UI engine for controller navigation.
* **[libmpv](https://mpv.io)**: LGPL-2.1+ / GPL-3.0 media playback core.
* **[QuickJS](https://bellard.org/quickjs/)**: MIT-licensed ultra-compact JavaScript engine by Fabrice Bellard.
* **[FFmpeg](https://ffmpeg.org)**: LGPL-2.1+ / GPL-3.0 multimedia framework.
* Complete notices: see [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md).

### Special Acknowledgments
Special thanks to **[wiliwili](https://github.com/xfangfang/wiliwili)**, **[Kodi](https://kodi.tv)**, and **[mpv](https://mpv.io)** for inspiring gamepad interaction paradigms and media playback architectures.
