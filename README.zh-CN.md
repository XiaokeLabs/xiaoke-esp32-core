# 小壳基座 · xiaoke-esp32-core

[English](README.md) | 简体中文

小壳基座是使用 ESP-IDF `release/v6.1` 构建的原生 C++ 应用终端。当前版本 **1.3.3**。
默认显示本机已安装应用，离线也能打开；联网并登记到用户后，可浏览、语音查找适配本设备且有权访问的应用，确认安装并打开。
小智、NES 和街机是独立原生固件，不链接进基座。[完整业务树](docs/business-tree.zh-CN.md)。

十页模式的常驻页依次为：**小壳、我的、最新、官方精选、下载榜、飙升榜、收藏榜、点赞榜、讨论榜、系统信息**。
“我的”是收藏与授权私有应用的并集；下载、收藏、点赞和讨论累计统计，飙升榜比较近7天与前7天。
每个应用显示名称和真实摘要；右上角显示当前应用序号／总数。跨批次自动取数，不显示上一页、下一页或刷新菜单。
语音搜索是临时结果，离开后失效，不覆盖“最新”等固定栏目。

长按主键、屏幕 BOOT 或小触屏的话筒键开启连续对话。松手后继续聆听，再次长按或静默 30 秒结束。
BOOT/RST 使用实物原名，其它按键用通用功能名。单键、双键、三键、独立返回键和触屏的操作见[逐板说明](docs/device-ui/index.zh-CN.md)。
小屏及非触控单键板只显示一个常驻「小壳」，依次列出本机应用、系统信息、可用动作和返回。单 BOOT 单击选下一项、双击执行，最后一项之后回到第一项。其它实体键档位的 BOOT 单击执行、双击返回。240×240 面包板的 GPIO14 与 GPIO0 BOOT 使用同一套手势，GPIO3 和 GPIO46 分别向上和向下。

中大屏十页模式从常驻页进入「栏目」。触屏点按「栏目」，双键板长按选择键，有方向键且无独立返回键时长按方向键，有独立返回键时长按返回键。详情、登记和安装按当前画面操作。收藏通过语音或触屏，服务端提交成功后更新。详见[设备界面业务与验收规格](docs/device-ui/requirements.zh-CN.md)。
应用预览超长省略，完整简介缓慢上滚；电子纸静态按键阅读。超长操作提示向左连续滚动。

初次使用，用手机连接设备显示的开放热点，无需热点密码；打开 `192.168.4.1`，选择家庭 Wi-Fi 并填写该网络的密码。
设备从服务器取得登记码；登录社区 → 我的设备 → 添加设备 → 输入登记码。登记前不访问市场或云语音，没有匿名降级。
已登记不再签发新码，只有显式解登记后才能重新登记。每次真实请求鉴权，不定时轮询；服务端解登记或断网不影响本地应用。
小智读取共享 NVS 网络配置，由自身驱动重新联网，再沿用上游激活和聊天流程。

## 板型、构建和发布

Core 清单包含 193 个精确板型变体。
App 支持集必须是 Core 的子集；当前小智191板，NES和街机各4板。Hub 按发布元数据匹配，不维护手写板型白名单。

```sh
source /path/to/esp-idf/export.sh
python3 scripts/build_board.py --list
python3 scripts/build_board.py --list-combinations
python3 scripts/build_board.py bread-compact-wifi --release-version 1.3.3
python3 scripts/build_board.py bread-compact-wifi-lcd-st7735-80x160-3key --language zh-CN --release-version 1.3.3
```

每包只含一种固件语言和配色。十种语言分别编译，彩屏提供浅色、深色，单色屏提供单色。在 Build Base 工作流开启 `full_ui_matrix` 可构建全部组合。显式 SemVer 版本使用独立输出目录。

本地也可构建全部组合。输出目录按板型、语言和配色保存两个发布 ZIP 及校验记录。重新运行时会验证已有包并续跑。

```sh
python3 scripts/build_ui_matrix.py --output /path/to/release-volume/xiaoke-firmware
```

- 更新包：`base.bin` 与 `base.json`，保留网络、登记和已安装应用。
- 首装／完整恢复：`factory/full.bin` 与 `factory/recovery.json`，从地址0覆盖整个Flash，清除应用和配置。
- 刷机入口：`/tools/web-flasher/`。选择精确板型后显示该包的十语言 `usage` 步骤和交互树；网页语言与编译语言分别选择。

已登记设备完整重刷前，原用户先在社区解登记，再重刷、配网、输入新登记码；不能只凭MAC恢复原用户权限。
当前系统只读写正式紧凑应用记录和已准备的Core更新记录，不迁移旧登记格式，也不把普通App自动收编为Core。

初始表五项，factory及系统分区受保护，余下是动态池。8/16/32 MiB按实测Core＋128 KiB选择最小1.5／1.75／2.0 MiB档；4 MiB使用逐板紧凑预算。
App与资源按真实大小分配，最多16个原生槽位；不会静默删除其它App。空闲Core更新通过暂存启动、校验写回factory、回收暂存，使App返回新版常驻Core。
OTA不移动已安装设备的系统边界。改表不具备掉电原子性，表损坏使用精确板型完整包恢复。[更新与容量](docs/core-update.zh-CN.md) · [安装协议](docs/install-protocol.zh-CN.md)。

## 准备 ESP-IDF

按[乐鑫安装指南](https://docs.espressif.com/projects/esp-idf/zh_CN/release-v6.1/esp32/get-started/index.html)安装工具链，使用上游推荐的 [ESP-IDF `release/v6.1` 分支](https://github.com/espressif/esp-idf/tree/release/v6.1)。
切换 SDK 后，在 ESP-IDF 仓库执行 `git submodule update --init --recursive`，重新加载 `export.sh`，并在项目目录执行 `idf.py fullclean` 后再构建。
GitHub CI 使用 `espressif/idf:release-v6.1`。[contracts/sdk-lock.json](contracts/sdk-lock.json) 记录板型兼容性验证的历史基线。固件产物另记录本次实际使用的 SDK 提交。

## 通过局域网安装 App

1. 在 Hub 的 App 详情中选择板型和版本，下载配套的 App BIN 和安装清单。
2. 让小壳设备保持连接现有 Wi-Fi。手机或电脑接入同一个局域网。
3. 在设备的「系统信息」查看 IP 和 6 位动态 PIN。用浏览器打开设备地址，例如 `http://192.168.1.37/`，输入当前 PIN 登录。
4. 登录后选择两个文件，点击「上传并安装」。安装失败时可以在当前登录会话内重试。

等待登录期间，PIN 保持原值。每次向设备提交登录，成功或失败都会换码。设备网页使用局域网 HTTP，请在可信网络内使用。

网页由 Core 固件提供。Core 校验板型、整包摘要和写入内容，再登记 App。需要重启来加载新分区时，请保留浏览器页面。设备重新联网后会继续上传。若设备地址变化，请打开新地址并选择相同文件继续。安装保留基座和其他已装 App。

完整恢复 BIN 可在 ESP-IDF 环境中用 `python -m esptool --chip esp32s3 --port PORT write-flash 0x0 full.bin` 写入。示例使用 ESP32-S3，实际芯片、文件名和串口以刷机页生成的命令为准。完整恢复会清除设备应用和设置。

## 验证

```sh
./host_test/run.sh
python3 -m unittest discover -s scripts/tests -v
python3 scripts/validate_base_board_matrix.py
```

主机测试、逐板指南、代表 SDK 实编和已有实机结果记录在本仓库 `docs/`。
云提示词与工具定义在Hub；Wi-Fi凭据、设备proof和令牌是设备运行敏感数据。原生App共享芯片权限，NVS命名空间不是安全沙箱。

[板卡移植](docs/board-porting.zh-CN.md) · [App合同](docs/app-compatibility.zh-CN.md) · [第三方声明](NOTICE) · [MIT许可证](LICENSE)

## 发布到 xiaoke.click

首次安装和完整恢复使用网页刷机：https://xiaoke.click/tools/web-flasher/

选择与本次构建相同的精确板型，使用该板型的 `factory/full.bin` 和同目录的 `factory/recovery.json`。这一步从地址 0 写入，会清除已安装应用和配置。

已经在设备上的基座，更新时使用同一板型的 `base.bin` 和 `base.json`。不要对还要保留应用的设备运行 `idf.py flash`。

应用包不在本仓库的页面上传。每个应用仓库的 README 写有「上传到 xiaoke.click」的步骤。
