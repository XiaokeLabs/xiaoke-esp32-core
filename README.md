# XiaoKe Base · xiaoke-esp32-core

English | [简体中文](README.zh-CN.md)

Native C++ App terminal on ESP-IDF `release/v6.1`; current version **1.3.3**.
Installed Apps are immediately available offline. Online catalogue and voice require registration to a user and always intersect that user's accessible community Apps with the exact board.
Xiaozhi, NES and Arcade are independent native firmware, not libraries inside Core.

The ten-page mode contains **XiaoKe, Mine, Latest, Official picks, Downloads, Rising, Most saved, Most liked, Most discussed, System information**.
Mine unions favorites and authorized private Apps. Rising compares the latest seven days with the preceding seven; other rankings are cumulative.
Cards show real summaries and position/total. Core loads bounded batches automatically; no manual paging or refresh menus. Voice results are temporary and never redefine a permanent column.

Hold the primary key or microphone to start continuous conversation. Release does not end it; answers return to listening. Hold again or remain silent for 30 seconds to finish.
Small displays and non-touch single-key boards use a single XiaoKe home listing installed apps, system information, available actions and Back. One BOOT press selects the next item and wraps at the end. A double press executes. On boards with additional business keys, a BOOT single press executes and a double press returns.

The ten-page mode offers Views from a home or catalogue page. Tap Views on a touchscreen. With physical controls, hold the selection key, a direction key, or the dedicated Back key according to the board. BOOT and any BOOT alias use the same conversation gesture. See the [device UI specification](docs/device-ui/requirements.zh-CN.md).
Favorites use voice or touch, update only after server commit, and reuse an active conversation connection.
[Exact-board guides](docs/device-ui/index.en.md) · [Complete business tree](docs/business-tree.zh-CN.md).

For Wi-Fi setup, join the open hotspot shown by the device, visit `192.168.4.1`, select the home network and enter its password.
Enter the server registration code at Community → My devices → Add device. A registered device cannot register again until explicitly removed. Authorization is checked on actual operations, without periodic registration polling. Local Apps remain usable offline or after removal.

## Build and publish

Use the upstream `release/v6.1` SDK branch or the CI image `espressif/idf:release-v6.1`. After switching SDK revisions, update its submodules, reload `export.sh` and run `idf.py fullclean` in the project. The [SDK baseline](contracts/sdk-lock.json) identifies the previously verified board contract. Build metadata records the SDK commit actually used.

The Core catalog contains 193 exact board variants.
App support must be a subset: Xiaozhi currently has 191 variants, NES and Arcade four each. Hub discovers compatible published artifacts without a manual board whitelist.

```sh
source /path/to/esp-idf/export.sh
python3 scripts/build_board.py --list
python3 scripts/build_board.py --list-combinations
python3 scripts/build_board.py bread-compact-wifi --release-version 1.3.3
python3 scripts/build_board.py bread-compact-wifi-lcd-st7735-80x160-3key --language zh-CN --release-version 1.3.3
```

Each package contains one firmware language and one theme. The catalog defines ten languages, light and dark for color displays, and mono for monochrome displays. Run the Build Base workflow with `full_ui_matrix` to build all combinations. Explicit SemVer releases use isolated deployment directories.

`python3 scripts/build_ui_matrix.py --output /path/to/release-volume/xiaoke-firmware` builds the matrix locally and retains verified release ZIPs and evidence per board, language and theme. Rerunning validates and reuses completed packages.
Upload `base.bin` + `base.json` for an update, or `factory/full.bin` + `factory/recovery.json` for first installation/full recovery. Full recovery writes from address zero and clears Apps and configuration.
`/tools/web-flasher/` displays the selected package's ten-language operating tree. Web language does not translate firmware.
Before fully reflashing a registered device, its owner removes the registration in Community, then reflashes, reconnects and registers the new code. MAC alone cannot recover another user's authority. Normal updates preserve registration.
Only the current compact registry and prepared Core-update record are accepted; retired registry migration and ordinary-App adoption are not supported.

Factory and system partitions are protected. New 8/16/32 MiB layouts reserve measured Core +128 KiB in the smallest 1.5/1.75/2.0 MiB tier; 4 MiB boards retain reviewed compact budgets.
The dynamic pool holds up to 16 native Apps plus their resources. Core never silently removes another App. Idle updates boot verified staging, promote to factory and reclaim staging; native Apps return to the current resident Core.
OTA does not relocate installed system boundaries. Dynamic table writes are not power-loss atomic; use the exact full-recovery image for a damaged table.

```sh
./host_test/run.sh
python3 -m unittest discover -s scripts/tests -v
python3 scripts/validate_base_board_matrix.py
```

Software, SDK and hardware evidence for this repository is in `docs/`. Support declarations do not mean every physical board was tested.
Cloud keys/prompts/tools remain on Hub. Runtime Wi-Fi credentials and device proof/tokens are sensitive; native Apps share hardware permissions and NVS namespaces are not a security sandbox.

[App contract](docs/app-compatibility.zh-CN.md) · [Board porting](docs/board-porting.zh-CN.md) · [NOTICE](NOTICE) · [MIT](LICENSE)

## Install an App over the local network

1. Choose the board and release on the Hub App detail page. Download its App BIN and install manifest.
2. Keep XiaoKe connected to Wi-Fi and join the same local network from a phone or computer.
3. Find the device IP and current six-digit PIN in System information. Open the device address, for example `http://192.168.1.37/`, and sign in with that PIN.
4. Select both files and choose Upload and install. You can retry a failed installation in the current sign-in session.

The PIN stays the same while the device waits for a login. It changes after every login submission, whether it succeeds or fails. Use the device's HTTP page on a trusted local network.

Core serves the page and verifies the board, complete BIN digest, and installed contents. Leave the browser page open if Core restarts to reload the partition table. Upload continues when the device reconnects. If its address changes, open the new address and select the same files to continue. The installation preserves Core and other installed Apps.

## Publish on xiaoke.click

First installation and full recovery use the web flasher: https://xiaoke.click/tools/web-flasher/

Choose the exact board you just built. Use that board's `factory/full.bin` together with `factory/recovery.json` from the same directory. This write starts at address 0 and clears installed apps and settings.

To update a base that is already on the device, use `base.bin` and `base.json` for the same board. Do not run `idf.py flash` on a device that should keep its apps.

App packages are not uploaded from this repository. Each app README has the steps under "Upload to xiaoke.click".
