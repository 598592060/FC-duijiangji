<p align="right">
  <strong>简体中文</strong> · <a href="README.md">English</a>
</p>

# FC-duijiangji — 随行对讲

面向 FoloToy AI Passport 可穿戴硬件的非官方固件分支，用随行对讲应用替换上游的硬件自检 demo。

- 目标平台：ESP32-C3，8 MB Flash，无 PSRAM，ESP-IDF 5.5.3。
- Wi-Fi 对讲：局域网广播与广域网中继，线格式兼容原始 ESP32-S3 对讲草图。
- 原生 240×320 LVGL 界面、开放热点配网、带 OTA 的管理网页。
- 8 MB 双 OTA 分区，含启动健康检查与回滚。

## 本项目不是 FoloToy 官方项目

FoloToy、AI Passport 及相关标识是 FoloToy 的名称与商标。本仓库是由其自身维护者创建的**独立分支**，并非由 FoloToy 制作、审核、认可或提供支持。请勿把在此发现的问题反馈给 FoloToy，也不要假定任何上游质保适用。

本分支中的对讲应用是为本仓库编写的衍生作品，按下列条款复用上游板级支持包。

## 许可证

本仓库以 MIT 许可证分发，见 [LICENSE](LICENSE)。

- 原始作品：Copyright (c) 2026 FoloToy，按 MIT 授权。
- 本分支的修改：Copyright (c) 2026 FC-duijiangji 维护者，按同一 MIT 条款分发。

上游版权声明已按 MIT 要求原样保留。本分支的许可不授予 FoloToy 名称、标识或产品图片在商标法允许范围之外的任何权利。

## 第三方组件

所有第三方资产均标注许可，许可全文随资产一同提交。

| 组件 | 位置 | 许可 | 版权 |
| --- | --- | --- | --- |
| FoloToy AI Passport 固件与 BSP | `components/`、`docs/`、`skills/`、`tools/` | MIT | FoloToy |
| Noto Sans SC 及其派生的位图子集字库 | `assets/fonts/` | SIL OFL 1.1，见 `assets/fonts/OFL-NotoSansSC.txt` | Adobe，保留字体名 "Source" |
| Adafruit GFX 字模数据 | `assets/display/esp32s3_ascii.h` | BSD 2-Clause，见 `assets/display/Adafruit-GFX-LICENSE.txt` | Adafruit Industries |
| ESP-IDF | 声明于 `dependencies.lock` | Apache-2.0 | Espressif Systems |
| LVGL | 声明于 `dependencies.lock` | MIT | LVGL Kft |

### 关于 ESP32-S3 对讲草图

本应用移植自同级的 `esp32s3_intercom/esp32s3_intercom.ino` 草图，该文件**未收录进本仓库**，仅沿用了派生的字模资产与线协议行为。移植时所用源文件的 SHA-256 记录在 `assets/display/provenance.json`，便于审计派生关系。

若您持有该草图的著作权并认为本仓库的使用未获授权，请提交 issue，相关派生资产会被及时移除或重新授权。

## 构建与刷写

按上游环境与构建指南准备工具链，然后运行仓库门禁：

```bash
./tools/validate.sh
```

刷写方式、分区布局，以及双 OTA 布局带来的数据丢失风险，见应用指南：
[docs/applications/passport-intercom.zh_CN.md](docs/applications/passport-intercom.zh_CN.md)。

环境与工具链说明：
[docs/development/engineering/environment-setup.zh_CN.md](docs/development/engineering/environment-setup.zh_CN.md)。

## 文档

从上游文档索引开始：[docs/README.zh_CN.md](docs/README.zh_CN.md)。
贡献、安全与支持政策位于 [.github/](.github/)。

## 状态

编译、主机测试与实机测试分别报告。未在硬件上验收的功能，会在应用指南中标注为未验证。编译成功不代表硬件验证通过。
