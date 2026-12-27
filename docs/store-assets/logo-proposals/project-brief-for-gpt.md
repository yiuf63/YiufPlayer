# Project brief sent to GPT (logo evaluation)

> Date: 2026-12-27. This is the factual brief supplied to the GPT vision model
> (`gpt-6.3-astra` via ai2api Responses API) together with the current logo
> assets. The review prompt asked the model to be strict and not polite.

## Yiuf Player — project facts

- **What it is**: a GPL-3.0 open-source **local audio/video player** built for
  **Steam Deck, SteamOS/Linux handhelds** (ROG Ally / Legion Go class devices),
  and living-room / large-screen PCs. It is **not a game**, not a streaming
  service, not an emulator. Steam store category: **Audio/Video Production**
  (non-game software). Current Steam depot/platform: **Linux / SteamOS only**.
- **Tech / UX**: C++17 + **Borealis** UI framework + **libmpv** decoding.
  Console-like 60fps UI, fast startup, gamepad-first navigation (D-pad,
  sticks, ABXY, bumpers, triggers), built-in gamepad virtual keyboard, touch
  gestures, and PC keyboard/mouse parity.
- **Features**: local media library with folders / recent / resume history;
  video + music playback; embedded/external subtitles with styling & delay;
  multi-audio-track switching; episode detection + auto-next + playlist drawer;
  A-B loop, sleep timer, speed, aspect-ratio controls; optional QuickJS
  sandboxed plugins/scrapers/video sources; WebDAV/NAS streaming; LAN WebPortal;
  three themes (dark cinema, OLED true-black, light).
- **UI visual language ("v4 Screening Room")**: dark cinema palette
  `#090C11` background, `#141B24` / `#1A2430` surfaces, ice-blue accent
  `#62C7F5`, white `#F2F5F7` text; restrained geometric atmosphere, top center
  tab bar, content-first library, right-side drawers, 10-foot readable UI.
  Brand should feel: cinematic, controlled, gamepad-native, trustworthy
  open-source utility, modern handheld — not generic desktop player, not gaming
  RGB, not piracy/streaming app, not corporate enterprise.
- **Target users**: Steam Deck / SteamOS handheld owners, offline / SD-card
  local-media users, gamepad-first couch / living-room users, open-source / GPL
  advocates; Steam shoppers looking for a local media player utility.
- **Public repository**: https://github.com/yiuf63/YiufPlayer

## Current production logo assets (reviewed, unchanged)

1. **Logomark**: simplified white handheld/console silhouette (rounded body +
   two lower grips) with a dark screen cutout and a blue play triangle inside
   (`#66C0F4` play triangle in source SVG; `#62C7F5` in newer assets).
   Source SVG uses `#1B2838` blue tile background, white `#F2F5F8` body;
   6 primitives only, deliberately no D-pad / sticks / buttons. Intended to
   read as a handheld + play button.
2. **Library Logo**: `docs/store-assets/capsules/library-logo.png`,
   1280×720 transparent RGBA PNG, full white wordmark **Yiuf Player**
   (repository bundled bold sans font) + small logomark to the left,
   horizontally centered lockup.
3. **App Icon**: `docs/store-assets/icons/app-icon.jpg`, 184×184 opaque JPG,
   dark navy gradient + faint diagonal lines / circle rings + centered white
   logomark, no text. Source icon also in `resources/icon/icon.png`
   (256×256 RGBA) and `docs/store-assets/icons/shortcut-icon.png`.
4. **Header Capsule**: `docs/store-assets/capsules/header-capsule.png`,
   920×430, dark navy atmosphere, centered logomark above white
   **Yiuf Player** title.
5. **Small Capsule**: `docs/store-assets/capsules/small-capsule.png`,
   462×174, centered logomark above **Yiuf Player**, warm-dark gradient.
6. **Vertical Capsule**: `docs/store-assets/capsules/vertical-capsule.png`,
   748×896 (and library capsule 600×900), centered logomark above stacked
   "Yiuf" / "Player".
7. **Library Hero**: `docs/store-assets/capsules/library-hero.png`,
   3840×1240, text-free dark atmosphere + centered white logomark (Steam
   requires no text, center 860×380 safe area).

## Steam constraints / context

- Store graphical assets: Header 920×430, Small 462×174 (auto-generated
  120×45 / 184×69 must stay legible), Main 1232×706, Vertical 748×896,
  Library Capsule 600×900, Library Header 920×430, Library Hero 3840×1240
  **no text**, Library Logo 1280×720 transparent PNG only logotype (+ optional
  logomark), App Icon 184×184 JPG, Shortcut Icon 256/512 PNG or ICO.
- Base capsules may contain only artwork + product name (no marketing copy /
  awards / quotes); Valve prohibits third-party trademarks, Steam/Valve logos,
  copyrighted characters and personal information.
- Wordmark is **Yiuf Player** (repo name sometimes `YiufPlayer`); "Yiuf" is
  unusual/non-native English, so the identity must make the name clear and
  memorable without relying on pronunciation.
