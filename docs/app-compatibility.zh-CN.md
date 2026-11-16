# Core 与独立 App 的板型合同

App 的支持集合必须是 Core 支持集合的子集，精确到上游 `build.name`。
同芯片、同一板目录或可选 SDK 都不表示二进制兼容。Core 能运行也不会自动让 NES、
Arcade 或小智具备该板的完整显示、输入、音频和网络实现。

## 声明与证据

- `catalog/base-boards.json` 是 Core 实际端口的导出，不是上游所有候选的白名单。
- App 的 `xiaoke/base-boards.json` 与 `xiaoke/core-contract.json` 绑定目录 SHA、协议与
  SDK 提交。存在 Core 工作副本时，构建还必须与当前 Core 原件一致。
- 小智 `--list` 显示的是构建候选。NES/Arcade 只接受有真实 `board.json` 和生产板级代码的端口。
- App `xiaoke/compatibility.json` 的 `software_validated_variants` 才是已通过本轮包验证的
  软件集合；没有包的候选单列，`hardware_verified_variants` 独立列出。
- 每个 `app.json` 只对应一个精确板型。`hardware_verified=false` 与
  `status=implemented` 只表示软件包已实现，不表示该板已经过硬件测试。

当前 Core 的 189 个精确变体已经完成 IDF 6.1 编译和更新/恢复包校验，音频配置
189/189。音频原始基线见`voice-validation-2026-11-05.json`；当前全部189板已以
最终Core 1.1.0源码重新构建，见[最终验证](core-factory-ota-validation-2026-11-06.json)。
这不会自动扩大App实际支持集。

2026-11-06最新核验：Core190个精确板型全部有有效恢复/更新产物；小智190个、
NES4个、Arcade4个实际包通过生产安装合同，共198包及4种多App共存布局。
小智全部180个非4 MiB、10个4 MiB候选均有通过门禁的软件包。
本轮新增用户硬件本地变体`bread-compact-wifi-lcd-st7735-80x160`并独立实际构建Core/App；
锁定上游仍是200变体，不把本地变体混入上游统计。原189 Core/197 App二进制保持不变，
见[本轮总证据](st7735-validation-2026-11-06.json)及[接线与烧录](first-device-acceptance.zh-CN.md)。
三个原容量缺口现已补齐：

| 精确板型 | App及资源对齐后 KiB | 实际动态池 KiB | 剩余 KiB |
|---|---:|---:|---:|
| guition-jc4827w543 | 2408 | 2496 | 88 |
| guition-jc4827w543-ext-amp | 2412 | 2496 | 84 |
| esp32-s3-epaper-1.54-v1 | 2544 | 2560 | 16 |

三板保留完整聊天、音频、显示、网络和退出链路；移除未选用的MultiNet自定义唤醒引用，
保留实际启用的AFE/VAD/WakeNet，并精简诊断字符串。Guition保留全部16像素字形、
字符映射、几何和字距，将内建与完整字库的覆盖从4bpp改为1bpp，文字边缘平滑度降低；
彩色表情和其它资源逐字节不变。电子纸全部资源、模型及唤醒配置逐字节不变。
这不是字形像素等价的无损压缩，不能沿用上一轮“App资源全部不变”的表述。

前一优化阶段[197包门禁](app-compatibility-size-optimization-2026-11-06.json)逐包核验Core 1.1.0、
自身更新实现版本1、实际factory预算与恢复产物；
[优化总证据](xiaozhi-size-optimization-validation-2026-11-06.json)绑定三板最终源码构建、
资源对照、156项上游测试及28项接入回归。
该优化阶段只重编这三个小智App；此前194个App原生/合并包及元数据保持一致。
小智935份其它运行时C/C++未改；两份AFE引擎文件在非4MiB或明确启用自定义唤醒的分支，
生产预处理后的代码token与原版一致，见`xiaozhi-size-optimization-source-2026-11-06.json`。
原189个Core仍是第二十六节同一最终源指纹的实际构建；新增本地板单独实际构建，不修改原板分区。
旧186/194包报告、三项容量不足结论及当时字库无损优化结果作为历史保留。

GitHub锁定配置有200个变体，Core排除缺少其必要显示/输入能力的11个；锁定提交与
所查远端的配置无变体差异，见`upstream-board-coverage-2026-11-05.json`。
这里对齐板型覆盖，未声称已合并远端后续源码。全部hardware/live_cloud验证仍false。

## 构建与硬件约束

所有仓库锁定同一个 SDK 提交。Core 导出还包含实际已构建的芯片修订选择及最小/最大
修订范围。App 构建核对有效 sdkconfig 中的芯片、修订范围、真实 Flash、
PSRAM 有无及 quad/oct/hex 模式，小智还核对唯一选中的板型 Kconfig。
不允许用 Flash 或退出 GPIO 参数改变现有精确板型的物理含义。不同 PCB 必须增加独立
Core 变体，再导出到 App；App 自己完成对应硬件实现。

旧4 MiB设备的2 MiB factory对应动态池`0x220000..0x400000`，共1966080字节。
旧安装器还要求源factory与目标相同，不能直接接收新紧凑App源包；先OTA到Core 1.1.0
可更新安装器，但池仍只有原有空间。采用较大的新动态池必须使用完整恢复包。
新4 MiB完整恢复包保留上一轮按完整Core实测大小向上64 KiB取整的factory：
六个ESP32板及S3电子纸为0x160000，ESP-HI为0x180000，Guition两个为0x170000。
Core全部21296个字形、语音与安装业务保留，字形无损压缩；新factory只有全量恢复时采用。
运行时始终保护设备当前factory与系统区，App安装不能改小旧设备恢复区。
新8/16/32 MiB恢复包按实测Core+128 KiB选择1.5/1.75/2 MiB最小档，
实际169板为1.75 MiB、10板为2 MiB；最小初始余量131552字节。
4 MiB不承诺128 KiB增长空间，3.5寸板当前factory仅余864字节；未来超限更新会拒绝。

App起始地址始终64 KiB对齐；新4 MiB非Secure Boot V1配置的App长度按4 KiB，
其它配置按64 KiB，资源按4 KiB。3.5寸板完整App和资源正好占2621440字节的动态池，
仍须由实际包和生产分配器验证。源表只是下载Range几何，不原样刷入设备；新安装器
检查源表CRC、类型、标记、范围和重叠，允许未下载的源factory占位与目标不同。
门禁对旧Core仍要求其原有匹配约束；源包更小不等于设备空间更大。

三个 App 的实际固件均包含启动路径引用的身份串：App、board、target、Flash、PSRAM、
exit_gpio。打包读取该串，与 Core 导出和包标签逐项比较；不接受缺失、重复或改名。
同时检查 ESP app descriptor、SDK 版本、ESP 镜像头的芯片修订范围、分区表、镜像校验和与追加 SHA256。
例如 SDK 6.1 默认 P4X 最低 v3.1，但 Core 的 P4X 配置支持 v3.0–v3.99；App 必须继承
Core 的实际 v3.0 选择，并由 SDK 按此配置编译，不能只改镜像头或静默提高启动门槛。

屏幕方向、触控坐标、供电、音频引脚与 PA 极性以锁定原厂配置为准，保持物理语义；
各业务可采用自己的采样率或画布。NES 四板的生产 C++ 参数已逐项与 Core 执行比较，
Freenove 的 PA 是反相。Arcade 不提供音频业务，因此没有麦克风或扬声器支持声明。

## 安装、打开和返回

Core 下载并验证合并包与各 Range，按实际 App 镜像和声明资源容量分配动态池，保留
factory 和共享配置，完成安装登记后才可打开或报告 installed。App 自己不改分区表、
不运行固件/资源自更新，也不管理其它 App。空间不足必须由 Core 明确返回错误。

小智保留完整原生聊天业务与模型；只读导入共享凭据并重建自己的网络连接。
无有效交接、配网操作或连接失败返回 Core 管理，不能擦除共享 NVS。NES/Arcade 是
离线游戏固件，不引入无关配网或市场功能。

三秒返回输入必须来自真实板型。独立 GPIO 使用相应按键；ADC/触摸/复用引脚由原生
所有者提供退出事件，不能再附加数字采样。Korvo Wi-Fi/RNDIS 复用 ADC SET 长按，
Application 主任务执行返回；太极派、AI Passport、RGB 触控板等使用各自原生路径。
Core 1.1.0自身更新经暂存启动、复制并校验factory、切回及回收后，现有App返回入口
到达新版Core；详见[Core自身更新](core-update.zh-CN.md)。

禁止直接刷写 App 的 SDK 工程布局覆盖 Core。游戏工程的 `flash`/`app-flash` 目标会
拒绝执行；请通过 Core 安装正确板型的 `dist` 包。首次安装与恢复使用 Core 对应板型
的全量恢复包。

## 同步与发布门禁

在 Core 工作目录同步可信导出。第一参数必须是 Git HEAD 等于锁定上游提交的原始
小智检出目录，不能传已产生独立提交的 App 派生仓库：

```sh
python scripts/sync_xiaozhi_catalog.py /path/to/pinned-xiaozhi-upstream \
  --app-root /path/to/xiaoke-xiaozhi-app --app-root /path/to/xiaoke-nes-app \
  --app-root /path/to/xiaoke-arcade-app
```

激活锁定 SDK，以各 App 官方入口完成需要发布的精确板型构建后，在 Core 执行：

```sh
python scripts/verify_app_compatibility.py \
  --app-root /path/to/xiaoke-xiaozhi-app --app-root /path/to/xiaoke-nes-app \
  --app-root /path/to/xiaoke-arcade-app \
  --output docs/app-compatibility-size-optimization-2026-11-06.json \
  --require-core-update --write-support
```

门禁要求保留对应 Core 的 `build/idf-6.1/<board>/<flash>mb/` 构建证据与 sdkconfig。
使用共享worker时，这里保存每板导出的bin/ELF/map、SDK配置与构建记录；
`worker-evidence.json`记录实际编译目录。旧构建遗留的对象文件、`libmain.a`或`build.ninja`
不属于最新导出证据，不能用其时间戳推断最终编译状态。最终来源以矩阵源指纹、每板构建
日志摘要和导出的实际镜像为准。

逐包验证来源、精确身份、SDK、合并/原生/资源摘要、ESP 校验、源分区和小智资源头，
并核验当前对应 Core 包及实际 Core 的芯片修订/Flash/PSRAM/SDK 配置。随后使用 **Core 生产 manifest 解析器**检查正确接收及错板、
错芯片拒绝，使用**生产源表校验器**检查实际恢复边界及下载源表，
使用**生产动态池分配器**按各Core真实factory/长度策略检查单包和共有板型上多App空间。
任意已有包失败都会阻断整次执行；全部通过后才写入软件支持声明，不静默丢弃失败板型。

这些是软件与包合同验证。安装/打开/退出、真实屏幕/触控/音频、网络断连、长期运行和
掉电恢复仍须对应实物与真实服务验证。没有实物证据时硬件列表必须保持为空。
