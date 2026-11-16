# 参与贡献

[English](CONTRIBUTING.md) | [简体中文](CONTRIBUTING.zh-CN.md)

感谢参与 **xiaoke-esp32-core**。

## 开发环境

1. 安装 [ESP-IDF](https://docs.espressif.com/projects/esp-idf/zh_CN/latest/esp32s3/get-started/)（ESP32-S3）。
2. 编译：

```bash
idf.py set-target esp32s3
idf.py build
```

3. Host 单测（无需 IDF）：

```bash
./host_test/run.sh
```

4. 设备 UI 文案：改 `i18n/locales/*.json` 的 `device` 段，再执行 `./i18n/sync.sh`。

本仓只做基座固件，不要把游戏 / App demo 放进本仓。

## Pull Request

- 一个 PR 一个主题；勿提交 `sdkconfig` / `build/` / 密钥。
- 新板型：在 `main/boards/` 增加目录，并接好 Kconfig + CMake。
- 引脚或烧录流程变更时更新 `docs/`。

## 许可证

贡献内容以 MIT（`LICENSE`）授权。
