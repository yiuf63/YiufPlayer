# Logo optimized proposals (V1 / V2 / V3, vector redraw, non-AI)

Owner decided to keep the original Yiuf Player logo concept (handheld/screen
outline + play triangle + single ice-blue accent + deep navy/white wordmark)
and optimize it, rather than adopt the exploratory A–D AI directions.

**These are candidate proposals only. Production assets in
`docs/store-assets/{capsules,icons}/` and `resources/icon/` are intentionally
untouched until the owner selects a variant.**

- Full rationale, variant comparison + recommendation:
  [`../../LOGO-OPTIMIZED.md`](../../LOGO-OPTIMIZED.md)
- Comparison sheet: [`comparison-sheet.png`](comparison-sheet.png)
- Generator (vector/programmatic, non-AI):
  [`../../../scripts/gen_logo_optimized.py`](../../../scripts/gen_logo_optimized.py)

## Variants

| Folder | Concept | Unique detail |
| :--- | :--- | :--- |
| `V1-play-corner/` | Play-Corner Deck | Body top-right corner and screen aperture share a 45° play-direction chamfer |
| `V2-media-card/` | Media Card Deck | Clip-corner media card tab inserted at top-left (local/offline library cue) |
| `V3-shelf-dock/` | Shelf Dock Deck | Handheld resting above a wide media shelf/dock base |

Each folder contains:

- `mark.svg`, `mark-dark-ink.svg`, `mark-1024.png`, `mark-dark-ink-1024.png`
- `library-logo.png` (1280×720 RGBA, white/ice for dark UI) and
  `library-logo.svg`
- `library-logo-dark-ink.png` + `.svg` (1280×720 RGBA, dark ink/deep blue for
  light UI) and `library-logo-on-light-preview.png` (preview only)
- `app-icon.svg`, `app-icon-1024.png`, `app-icon-184.jpg`
- `shortcut-icon-256.png`
- `header-capsule.png`, `library-header.png` (920×430)
- `small-capsule.png` (462×174) + `small-capsule-120x45-preview.png` /
  `small-capsule-184x69-preview.png` (review previews only; Steam auto-downscales
  the 462×174 upload)
- `main-capsule.png` (1232×706), `vertical-capsule.png` (748×896),
  `library-capsule.png` (600×900)
- `library-hero.png` (3840×1240, text-free), `page-background.png` (1438×810)
- `preview-sheet.png` (all sizes + dark/light library logo previews)

## AI disclosure

All marks, wordmarks, backgrounds and previews here are **vector/programmatic
redraws, NOT AI-generated**. No GPT image model or GPT review was used for
this round. The historical A–D files in `../logo-proposals/` were AI-generated
exploratory directions and were **not adopted**; they remain documentation
only and are not shipped. Adopting any V1–V3 asset does not change Steam's
Pre-Generated AI Content answer (remains **No**), as recorded in
`../../STEAM-CONTENT-SURVEY-DRAFT.md`.
