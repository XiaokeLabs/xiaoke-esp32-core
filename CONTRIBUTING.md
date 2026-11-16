# Contributing

[English](CONTRIBUTING.md) | [简体中文](CONTRIBUTING.zh-CN.md)

Thanks for contributing to **xiaoke-esp32-core**.

## Development setup

1. Install [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/) (ESP32-S3).
2. Build:

```bash
idf.py set-target esp32s3
idf.py build
```

3. Host tests (no IDF):

```bash
./host_test/run.sh
```

4. Device UI strings: edit `i18n/locales/*.json` (`device` section), then `./i18n/sync.sh`.

This repo is factory firmware only — do not add game/app demos here.

## Pull requests

- One concern per PR; no `sdkconfig` / `build/` / secrets.
- New boards: add under `main/boards/`, wire Kconfig + CMake.
- Update `docs/` when pinouts or flash flow change.

## License

Contributions are licensed under MIT (`LICENSE`).
