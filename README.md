<p align="right">
  <a href="README.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# FC-duijiangji — Passport Intercom

An unofficial firmware fork for the FoloToy AI Passport wearable, replacing the
upstream hardware demo with a push-to-talk intercom application.

- Target: ESP32-C3, 8 MB Flash, no PSRAM, ESP-IDF 5.5.3.
- Push-to-talk over Wi-Fi: LAN broadcast and WAN relay, v4 wire compatible with
  the original ESP32-S3 intercom sketch.
- Native 240x320 LVGL UI, open-hotspot provisioning, management web UI with OTA.
- 8 MB dual-OTA partition layout with a startup health check and rollback.

## Not an official FoloToy project

FoloToy, AI Passport, and the associated logo are names and marks of FoloToy.
This repository is an **independent fork** created by its own maintainers. It is
not produced, reviewed, endorsed, or supported by FoloToy. Do not report problems
found here to FoloToy, and do not assume any upstream warranty applies.

The intercom application in this fork is a derivative work written for this
repository. It reuses the upstream board support package under the terms below.

## License

This repository is distributed under the MIT License; see [LICENSE](LICENSE).

- Original work: Copyright (c) 2026 FoloToy, licensed under MIT.
- Modifications in this fork: Copyright (c) 2026 the FC-duijiangji maintainers,
  distributed under the same MIT terms.

The upstream copyright notice is retained verbatim as MIT requires. Nothing in
this fork's license grants rights to the FoloToy name, logo, or product imagery
beyond what trademark law allows.

## Third-party components

Every third-party asset is listed with its license. The license texts ship in the
repository next to the assets they cover.

| Component | Where | License | Copyright |
| --- | --- | --- | --- |
| FoloToy AI Passport firmware and BSP | `components/`, `docs/`, `skills/`, `tools/` | MIT | FoloToy |
| Noto Sans SC, subset bitmap fonts generated from it | `assets/fonts/` | SIL OFL 1.1, see `assets/fonts/OFL-NotoSansSC.txt` | Adobe, Reserved Font Name "Source" |
| Adafruit GFX glyph data | `assets/display/esp32s3_ascii.h` | BSD 2-Clause, see `assets/display/Adafruit-GFX-LICENSE.txt` | Adafruit Industries |
| ESP-IDF | declared in `dependencies.lock` | Apache-2.0 | Espressif Systems |
| LVGL | declared in `dependencies.lock` | MIT | LVGL Kft |

### About the ESP32-S3 intercom sketch

This application was ported from a sibling `esp32s3_intercom/esp32s3_intercom.ino`
sketch that is **not vendored in this repository**. Only derived bitmap assets and
the wire-protocol behaviour are carried over. The SHA-256 checksums of the source
files used during the port are recorded in
`assets/display/provenance.json` so the derivation can be audited.

If you hold rights to that sketch and believe this repository uses it without
permission, open an issue and the derived assets will be removed or relicensed
promptly.

## Build and flash

Follow the upstream environment and build guides, then run the repository gate:

```bash
./tools/validate.sh
```

Flashing details, partition layout, and the data-loss caveats of the dual-OTA
layout are documented in the application guide:
[docs/applications/passport-intercom.md](docs/applications/passport-intercom.md).

Requirements and toolchain setup:
[docs/development/engineering/environment-setup.md](docs/development/engineering/environment-setup.md).

## Documentation

Start at the upstream documentation index: [docs/README.md](docs/README.md).
Contributing, security, and support policies live under [.github/](.github/).

## Status

Build, host tests, and on-device tests are reported separately. Features that
have not been validated on hardware are described as unverified in the
application guide. Do not treat a successful compile as hardware validation.
