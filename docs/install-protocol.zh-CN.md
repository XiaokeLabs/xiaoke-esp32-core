# 安装协议 v2

Base 与 App 是分别构建的原生完整固件。板卡身份使用上游精确 `build.name`。

## 发布包

- `base.bin` + `base.json`：供 Base 安装器使用的合并源包，包含源表与 App Range。
- 小智 `xiaozhi.bin` + `app.json`：一个合并源包，同时含 App 与打包资源；不另发资源下载任务。
- `factory/full.bin` + `factory/recovery.json`：从地址 0 覆盖整个 Flash，供网页首次安装和恢复。

协议元数据使用 `schema_version: 2`，固件版本使用字符串 `version`，不能在同一 JSON 中重复
写两个不同类型的 `version`。设备索引顶层仍使用 `version: 2` 表示索引协议。

单个 App 在市场中只显示一个聚合条目。多板卡发布时，镜像相关字段放在 `variants`，
设备端按自己的精确 `board_type` 选择一个 variant；不能把多个板卡的下载物并列当成多个 App：

```json
{
  "version": 2,
  "apps": [{
    "id": "xiaozhi", "name": "Xiaozhi",
    "supported_boards": ["bread-compact-wifi", "bread-compact-wifi-lcd"],
    "variants": [
      {"supported_boards": ["bread-compact-wifi"], "version": "2.5.3",
       "target": "esp32s3", "layout_id": "<sha256>", "bin_url": "https://.../oled.bin",
       "size": 10000000, "sha256": "<sha256>", "install": {"app": {}, "partitions": []}},
      {"supported_boards": ["bread-compact-wifi-lcd"], "version": "2.5.1",
       "target": "esp32s3", "layout_id": "<sha256>", "bin_url": "https://.../lcd.bin",
       "size": 12000000, "sha256": "<sha256>", "install": {"app": {}, "partitions": []}}
    ]
  }]
}
```

单板卡发布仍可使用兼容的扁平对象：

```json
{
  "schema_version": 2,
  "id": "xiaozhi",
  "name": "Xiaozhi",
  "version": "2.5.3",
  "supported_boards": ["bread-compact-wifi"],
  "target": "esp32s3",
  "layout_id": "<source-csv-sha256>",
  "bin_url": "https://xiaoke.click/artifacts/xiaozhi.bin",
  "size": 10000000,
  "sha256": "<merged-image-sha256>",
  "category": "assistant",
  "featured": true,
  "install": {
    "app": {"source_offset": 2228224, "image_size": 3000000,
            "partition_size": 6291456, "sha256": "<raw-app-sha256>"},
    "partitions": [{"type": "data", "subtype": "spiffs", "label": "assets",
                    "source_offset": 8519680, "copy_size": 1000000,
                    "size": 1003520, "sha256": "<packed-assets-sha256>"}]
  }
}
```

源布局仅用于定位下载 Range，不原样烧入设备。Base 保留系统区，按 App 实际长度选择
64 KiB 对齐的起始地址，再分别为数据选择 4 KiB 对齐的空隙。新4 MiB恢复布局中，
未启用Secure Boot V1的App长度按4 KiB向上取整；其它布局仍按64 KiB取整，
资源长度始终按4 KiB取整。它校验源表、整体摘要及每个 Range，
不接受 bootloader、分区表、NVS、otadata、phy_init、factory 作为下载写入目标。
下载必须为 HTTPS，Range 响应必须是 206；镜像最后仍由 IDF `esp_ota_end` 校验。

4 MiB新恢复包的factory取完整Core镜像向上64 KiB对齐的最小容量，实际值与
分配策略写入recovery.json，并由CSV摘要绑定。只有全量恢复才采用较小factory；
安装器始终保护设备当前加载的factory与系统区，不通过App安装改写恢复边界。
新源包的64 KiB factory只是未下载的占位，安装器仍校验源表几何、CRC、重叠和每段Range。
旧安装器要求源factory与其自身大小一致。Core 1.1.0更新源保留2MiB占位以兼容旧安装器，
可在空间允许时先OTA升级安装器；新4MiB App能否装入仍取决于设备实际动态池。
只有全量恢复才能采用更小factory、获得新增空间，恢复会清除设备应用与设置。
这里尚未进行任何烧录。

## 安装和升级

1. Base 获取 `index.json?board_type=<variant>&sort=<featured|popular|likes|favorites|name|newest>`。
2. 校验 variant、芯片 target、容量、资源类型/label/范围与摘要。
3. 为同一 app_id 释放旧布局后规划新布局；其它 App 不自动删除或搬迁。
4. 写入安装交接及动态表，重启到 factory，让 IDF 重新加载分区缓存。
5. 通过真实 `esp_partition_t` 调用 `esp_ota_begin/write/end`，再写资源并登记安装。
6. 设置目标启动分区，清除交接，重启进入 App。App 不具备自更新业务。

空间不足或资源重名则显示失败原因，用户在“Remove an app”选择并确认删除，再安装。
分区表删除时将 OTA subtype 从 ota_0 开始连续重排；注册表使用 label 关联当前编号。
IDF 6.0.x 要求 OTA 编号连续，不能在删除中间槽后直接使用有空洞的编号。

## Hub 发布

Core 1.1.0自身更新在原下载/OTA校验后增加“启动暂存Core、复制非运行factory、
校验并切回、回收暂存分区”的流程，不再长期登记为普通App。App返回factory入口不变。
在线更新只比较新镜像与设备实际factory容量，不改变恢复边界，也不自动删除其他App。
复制中断保留暂存启动选择和请求供重试；分配/回收阶段的分区表改写仍非掉电原子操作。
详见[Core更新与容量预算](core-update.zh-CN.md)。

上传 App 合并源包的 kind 为 `app`，meta 使用 `app.json`。Base 更新 kind 为 `ota`，meta 使用
`base.json`，由管理员配置该 variant 的 `stable` 频道。完整恢复包 kind 为 `factory` 或
`merged`，meta 使用 `recovery.json`，由管理员配置该 variant 的 `recovery` 频道。
恢复包不使用 App 的 install 描述，不能与普通合并源包混用。

`GET /index.json` 只暴露公开、已发布且无邮件 ACL 的版本，并按 `app_id` 聚合 variants。
设备绑定后，Base 使用 HTTPS `Authorization: Bearer <device-token>` 请求
`/api/v1/device/index.json`，Hub 返回公开条目与该账号拥有/获授权的私有或未发布条目并集；
MAC、board_type 或下载 URL 都不能代替授权。设备令牌不放进 bin URL。App 下载使用 30 分钟、绑定具体包及身份的下载票据，入口复核权限后 307 跳转 HTTPS 对象存储。积分/扣费/解锁业务已移除。
首次连接账户：在 Base 设置选择“Connect account”，设备经 HTTPS `/api/v1/device/pair`
提交本机随机密钥，屏幕显示十分钟有效的六位码。用户在 Hub 设备页输入该码，再在 Base
选择“I have entered the code”；Base 领取独立只读设备令牌，之后商店合并公开与账号获授权应用。
Hub 只保存随机密钥摘要；MAC 不是凭据，不能读取其他设备的绑定码、修改归属或取得私有目录。
绑定码以 Redis NX 创建并通过 GETDEL 一次领取，数据库禁止并发绑定抢占已有设备；
绑定尝试按账户限流，配对请求按连接来源限流。解绑使已签发的设备令牌失效。
令牌一年到期后可在同一设置入口凭设备密钥重新领取；恢复出厂擦除密钥时，用户先在 Hub
解绑旧记录再配对新 Base。用户也可手工从自己的设备卡片生成令牌粘贴到配网门户。

Hub 接受分类/精选和六种排序；板卡私有优化在 Base board 目录中调用统一业务，不上传 GPIO 逻辑。

彩色中大屏可在设备清单、搜索和语音连接中请求 `card_icons=1`。应用结果可带 `card_icon`，内容为 Base64 编码的 160 字节缩略图。前 32 字节是 16 个小端 RGB565 调色值，余下为 16×16 逐行像素索引，每字节低半字节在左。Hub 优先读取同一应用所属的 `icon_media_id`，其次使用社区图库首张已上传封面。明确无图返回空字符串，字段缺失时保留已安装应用缓存。缩略图和固件签名下载使用各自的数据字段。

## 游戏分类

游戏元数据使用 `"category":"games"`。可选的 `subcategory` 使用以下稳定标识。

| 标识 | 显示名称 |
| --- | --- |
| `collections` | 合集 |
| `arcade` | 街机 |
| `puzzle` | 解谜 |
| `text` | 文字游戏 |
| `board-card` | 棋盘和纸牌 |

设备在「切换页面 → 游戏」中选择分组，使用 `category=games` 和可选的 `subcategory` 查询目录。Hub 按设备授权和板型确定可见版本，再筛选和分页。只传一级分类时会显示全部游戏。

发布者可在 Hub 的「编辑详情」中调整自己的 App 归组，变更同步到该 App 的发布版本元数据。固件由其原有版本与 SHA-256 标识。新增或调整分组结构时，在 Hub 和 Core 的版本中维护固定选项与显示文案。

## Web Serial 恢复

首页进入 `/static/flash.html`，选择精确板卡；页面从 `/recovery-boards.json` 获取实际发布板卡，再调用 `/recovery.json?board_type=<variant>`。
该接口只返回管理员已配置的恢复频道，不需要注册、登录或绑定。浏览器使用本地固定版本
esptool-js，校验文件大小、SHA-256、芯片型号和 JEDEC Flash 容量后从 0 写入；成功后复位，失败后释放串口可重试。
恢复会清除全部 App 和网络配置。Flash eFuse 安全启动/加密设备需要其自身授权恢复流程，
普通未签名 full.bin 不能绕过这些硬件保护。
