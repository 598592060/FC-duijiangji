<p align="right">
  <strong>简体中文</strong> · <a href="README.md">English</a>
</p>

# 资源目录（Assets）

本目录集中存放可复用的资源（字库、图片、音乐等），按资源类型分子目录管理。每个资源放在其类型对应的子目录，并记录放置路径、命名方式、集成方式与来源/许可。二进制资源（字体、图片、音频）不属于纯 markdown 文档，请勿与文档混放。涉及版权/授权的资源需注明来源与许可。

## 字库（fonts）

可复用的字库文件与生成的字库源码放在 `fonts/`。

设备原生显示使用 `fonts/intercom_native_{20,30,32}.c`，由 Noto Sans SC 生成。原 S3 点阵仅保留用于来源追溯和字形覆盖检查，不参与固件编译。中文点阵来自用户提供的 S3 工程，未附独立许可；此迁移不推定额外公开分发授权。固定文本字形由 `tests/test_intercom_font.py` 检查，实际缩放及布局由 LVGL 主机渲染检查。

- 命名要能反映字族、字重、字级与格式。
- 记录来源、许可、字符范围、转换命令与目标放置路径。
- 添加字库前评估 Flash 与内部 RAM 影响；ESP32-C3 无 PSRAM。
- 不提交许可不允许分发的字库。

## 图片（images）

可复用的源图与生成的显示资产放在 `images/`。

| 文件 | 尺寸与格式 | 用途与来源 |
| --- | --- | --- |
| [`images/home.jpg`](images/home.jpg) | 3840 × 2160，JPEG | 嵌入中英文项目 README 的产品主图，突出 AI Passport 产品形象与开放、人人可创作的理念。 |
| [`images/readme-hardware-specs.png`](images/readme-hardware-specs.png) | 2172 × 724，PNG RGBA | 保留为可选技术参考图，不再用于首页主视觉。于 2026-09-17 使用内置图像生成工具为本仓库生成；已根据文档中的硬件能力契约核对图中的六项标签与参数。 |
| [`images/logo-wordmark.png`](images/logo-wordmark.png) | 1648 × 336，PNG RGBA | 从仓库原始 `images/logo.png` 中精确裁切并去除背景的黑色字标；用于中英文项目 README 的浅色主题。 |
| [`images/logo-wordmark-dark.png`](images/logo-wordmark-dark.png) | 1648 × 336，PNG RGBA | 提取字标的白色版本；README 使用 `<picture>` 在 GitHub 深色主题下显示。 |

- 使用描述性命名，并记录尺寸、像素格式、转换步骤与目标路径。
- 优先采用适合 240 × 320 RGB565 显示的格式，并纳入 Flash 与内部 RAM 考量。
- 许可允许时保留可编辑源文件，并记录来源与许可。
- 图片中不得包含设备二维码秘密、凭证或个人数据。

## 音乐与音效（music）

可复用的音乐与音效源码放在 `music/`。

- 记录来源、许可、采样率、位深、声道、转换命令与目标路径。
- 与当前 BSP 音频路径匹配时优先采用 16 kHz、16 位单声道 PCM。
- 嵌入音频前评估 Flash 与内部 RAM 成本；长录音应流式或分块。
- 无再分发许可不提交媒体文件。

## 原 S3 管理网页

`web/esp32s3-original-ui.json` 提取自用户提供的 `esp32s3_intercom.ino`，保存原 CSS、页面片段与昵称点阵脚本，来源哈希随资源记录。原 CSS 保持逐字节一致。通过 `python tools/build_original_web.py` 与 `main/intercom_web.js` 的 ESP-IDF 接口适配代码生成内嵌 HTML，门禁用 `--check` 验证生成文件同步。硬件相关文字按官方板实际行为适配，来源工程不修改。

原生显示字体：`fonts/intercom_native_{20,30,32}.c/.json`，来自同一 SIL OFL 1.1 许可的 Noto Sans SC 字体。30px 覆盖应用固定中文与 ASCII，20/32px 为 ASCII 子集。500 字重、4bpp 抗锯齿，来源和输出 SHA-256 记录于对应 JSON。字体生成器：`tools/generate_native_font.py`。原 S3 点阵仅用于来源追溯与覆盖检查，不参与固件编译。
