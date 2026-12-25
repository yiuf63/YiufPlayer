# Steam Store Page Copy（English）

Copy these fields into the matching fields in Steamworks. **Do not put
external links in the description** (Valve prohibits links to other sites).

> 中文版见 [`store-description.md`](store-description.md)。
> 两份必须保持一致 —— 改一份时另一份要同步改。

---

## Short Description

> A local video & audio player built for Steam Deck and handhelds.
> Full gamepad control, 4K hardware decoding, embedded and external
> subtitles, multiple audio tracks, auto-play next episode, A-B loop and
> sleep timer. No bundled content — play your own files.

Characters: 256 (well under Valve's "a few hundred characters" guidance).

---

## About This Software

### Made for handhelds

Yiuf Player was designed around the Steam Deck from the first line of
code: 1280×800, gamepad-first, touch-enabled, 10-foot readable type.
Not a desktop player squeezed onto a handheld.

- **Full gamepad flow**: browse, play, switch audio/subtitle tracks, seek —
  no keyboard needed
- **Touch gestures**: tap to show controls, double-tap to play/pause, swipe
  up/down for volume and brightness, swipe horizontally to seek, hold to
  fast-forward
- **Resolution-independent**: from 640×360 up to 1920×1080, the layout
  scales proportionally

### Playback

- Built on libmpv; plays MP4 / MKV / AVI / MOV / WebM / FLAC / MP3 and
  other common formats
- Hardware decoding (`hwdec=auto-safe`), supports 4K
- Detects HDR / 10-bit content (shown as a badge in the UI). **Note**:
  tone mapping is not configured, so HDR sources may look dim on an SDR
  display — we do not claim "HDR passthrough"
- **Audio tracks**: pick any embedded track, including "mute"
- **Subtitles**: embedded and external (SRT / ASS / VTT), with adjustable
  delay, size, colour, outline and shadow
- **Auto-play**: episodes in the same folder are recognised and played in
  order; per-episode progress is remembered
- **Resume**: progress is always recorded; titles watched past 15 seconds
  jump back to where you left off

### Features that actually matter when watching

- **A-B loop**: mark start and end points to replay a section
- **Sleep timer**: pause automatically after 15–90 minutes
- **Playback speed**: 0.75x to 2.0x in five steps
- **Aspect ratio**: Auto / Fill / 16:9 / 4:3 / Zoom-crop, five modes in a loop

### Library

- Add any folder as a library; it is scanned and categorised automatically
- Recursive scanning, episode and season detection
- Playback history and "Recently added"
- Optional metadata scraping: reads local `.nfo` files and poster images
  first (no network). For online scraping you install a scraper plugin —
  a TMDB plugin example is included in the repository, and it needs your
  own API key (non-commercial use)

### Plugins (optional)

Extend video sources and scraping with JavaScript plugins. Plugins run in
an isolated QuickJS sandbox with execution timeouts and a protocol
allowlist.

Plugins subscribed from the Steam Workshop are also supported (they load
automatically once placed in the corresponding folder).

### Privacy

**No user data is collected or transmitted.** No telemetry, no analytics,
no account system. All configuration and playback history stays on your
machine. The only outbound requests are to plugin network sources and
online scrapers that you install and configure yourself (local `.nfo`
scraping does not touch the network).

---

## System Requirements (Minimum)

- OS: SteamOS 3.6+ / Ubuntu 24.04+ (or any 64-bit Linux with glibc >= 2.36); Windows 10/11 x64 (source build, see `docs/WINDOWS.md`)
- Processor: x86-64, dual-core
- Memory: 2 GB
- Graphics: OpenGL 3.2 capable
- Storage: 400 MB (dependencies included; 238 MB unpacked measured)

> Kept in sync with [`system-requirements.md`](system-requirements.md);
> the Steam store page's system requirements are taken from that file.

See [`system-requirements.md`](system-requirements.md) for details.

---

## Wording to avoid

Valve checks that the description matches actual functionality. Do not use:

| Don't write | Why |
| :--- | :--- |
| "supports all formats" | Untrue and unverifiable |
| "bundled media library" | Reads as facilitating infringement |
| "crack / decrypt / DRM removal" | Directly violates the content policy |
| Any external website link | Explicitly prohibited by Valve |
| Awards or press scores | Require supporting documentation |
