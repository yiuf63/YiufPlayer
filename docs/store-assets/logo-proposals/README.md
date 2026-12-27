# Logo proposals (GPT-generated concepts, owner decision pending)

This directory contains exploratory logo proposals produced after GPT reviewed
the current production identity. **None of these files are production assets
and none are shipped in the app or used by `docs/store-assets/{capsules,icons}`.**
The existing production logo/icon/capsules are intentionally left untouched.

- Full review + recommendation: [`../../LOGO-REVIEW.md`](../../LOGO-REVIEW.md)
- Raw GPT evaluation of the existing identity:
  [`gpt-review-existing-logo.md`](gpt-review-existing-logo.md)
- Project brief supplied to GPT: [`project-brief-for-gpt.md`](project-brief-for-gpt.md)
- Comparison preview: [`comparison-sheet.png`](comparison-sheet.png)

| Direction | Folder | One-line concept |
| :--- | :--- | :--- |
| A | [`A-screening-frame/`](A-screening-frame/) | Chamfered cinema/screen frame with blue play aperture + small dock hints |
| B | [`B-library-stack/`](B-library-stack/) | Stacked library cards with a blue play cutout on the front card |
| C | [`C-open-orbit/`](C-open-orbit/) | Open orbit ring + play triangle + progress dot |
| D | [`D-yiuf-y-play/`](D-yiuf-y-play/) | Custom geometric "Y" monogram with an integrated blue play wedge |

Each folder contains:

- `mark-1024.png` — normalized transparent mark from the GPT image output
  (AI-generated, cropped/recolored to the project palette; see `prompt.txt`)
- `library-logo.png` — 1280×720 transparent RGBA lockup (mark + scripted
  "Yiuf Player" wordmark)
- `app-icon-1024.png` — 1024×1024 scalable app icon source
- `app-icon-184.jpg` — 184×184 JPG app icon
- `shortcut-icon-256.png` — optional 256×256 transparent shortcut icon
- `header-capsule.png` — 920×430 Header Capsule preview
- `preview-sheet.png` — contact sheet with small-size checks and dark/light
  mark previews
- `prompt.txt` — the exact GPT image generation prompt

## AI disclosure note

The **marks** in these proposals were generated with GPT image generation
(`gpt-image-2.5-flare`, ai2api, 2026-12-27). The wordmark, lockups, capsule
composition and background compositing are scripted (PIL + repository Noto
Sans fonts). These are exploratory, **not shipped**. If the owner adopts any
AI-generated mark for production, update the Steam Generative AI disclosure in
[`../../STEAM-CONTENT-SURVEY-DRAFT.md`](../../STEAM-CONTENT-SURVEY-DRAFT.md)
(Pre-Generated AI Content would become **Yes**) and do a final vector redraw /
brand-clearance check before uploading.
