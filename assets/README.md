<p align="right">
  <a href="README.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Assets

This directory stores reusable fonts, images, music, and sound effects, organized by asset type.

Keep each asset in the matching subdirectory and document its destination, naming, integration method, and source/license. Do not mix binary assets with Markdown documentation.

## Fonts

Store reusable font files and generated font sources in `fonts/`.

The Noto Sans SC source in `fonts/` generates the native display fonts compiled into this application. Source/license notes are documented below.

- Use descriptive names that include the family, weight, size, and format when relevant.
- Document the source, license, character range, conversion command, and expected destination.
- Check Flash and internal-RAM impact before adding a font; the ESP32-C3 has no PSRAM.
- Do not commit fonts whose license does not permit redistribution.

## Images

Store reusable source images and generated display assets in `images/`.

| File | Dimensions and format | Use and source |
| --- | --- | --- |
| [`images/home.jpg`](images/home.jpg) | 3840 × 2160, JPEG | Product hero image embedded in both project README files to foreground AI Passport and its open, maker-oriented identity. |
| [`images/readme-hardware-specs.png`](images/readme-hardware-specs.png) | 2172 × 724, PNG RGBA | Optional technical infographic retained as a reference asset; it is no longer used as the homepage hero. Generated for this repository with the built-in image generation tool on 2026-09-17; the six labels and values were checked against the documented hardware contract. |
| [`images/logo-wordmark.png`](images/logo-wordmark.png) | 1648 × 336, PNG RGBA | Transparent black wordmark extracted from the repository's original `images/logo.png`; embedded in both project README files for light backgrounds. |
| [`images/logo-wordmark-dark.png`](images/logo-wordmark-dark.png) | 1648 × 336, PNG RGBA | White version of the extracted wordmark, used by the README `<picture>` element when GitHub is in dark mode. |

- Use descriptive names and document dimensions, pixel format, conversion steps, and destination.
- Prefer formats suitable for the 240 × 320 RGB565 display and account for Flash and internal RAM.
- Preserve editable sources where licensing permits, and record the source and license.
- Never commit device QR secrets, credentials, or personal data in images.

## Music and sound effects

Store reusable music and sound-effect sources in `music/`.

- Document the source, license, sample rate, bit depth, channels, conversion command, and destination.
- Prefer 16 kHz, 16-bit mono PCM when it matches the current BSP audio path.
- Check Flash and internal-RAM cost before embedding audio; stream or chunk long recordings.
- Do not commit media without redistribution permission.

## Original S3 management web UI

`web/esp32s3-original-ui.json` extracts original CSS, page fragments and nickname rasterization from the user-provided `esp32s3_intercom.ino`, recording its source hash. CSS remains byte-identical. Run `python tools/build_original_web.py` to combine it with the ESP-IDF API adapter in `main/intercom_web.js`; the gate checks generated HTML synchronization. Hardware-specific text reflects the official board. The source project is unchanged.


Original S3 bitmap assets remain for provenance and glyph-coverage checks only; they are not compiled into firmware. Chinese bitmaps came from the user-provided S3 project without a separate license; this migration assumes no additional public redistribution grant. `tests/test_intercom_font.py` checks glyph coverage, and real LVGL host rendering checks scaling/layout.

Native display fonts: `fonts/intercom_native_{20,30,32}.c/.json`, from the same SIL OFL 1.1 licensed Noto Sans SC source. The 30px subset covers fixed Chinese UI text and ASCII; 20/32px subsets cover ASCII. Weight 500, 4bpp anti-aliasing, source/output SHA-256 in matching JSON. Generator: `tools/generate_native_font.py`. Original S3 bitmaps remain only for provenance and glyph-coverage checks.
