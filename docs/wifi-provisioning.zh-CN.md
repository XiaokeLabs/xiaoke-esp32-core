# Wi-Fi配网与固件语言

[English](wifi-provisioning.md)

配网页使用锁定小智应用实际依赖的[78/esp-wifi-connect 3.3.1](https://github.com/78/esp-wifi-connect/tree/cc103899ea8199b0fbf18c9b6e65152d9a92091e)原始HTML/CSS/JavaScript。来源和摘要见`main/network/wifi_portal/SOURCE.json`。仅补丁为把已保存SSID按纯文本渲染，防止无线网络名称注入HTML，不改变外观或交互。没有另行设计、外部脚本、字体或CDN；保留原语言选择、网络列表、已保存网络管理、高级页、连接等待遮罩和成功页。

设备热点开放，不再需要热点密码。网页密码框仍用于填写家庭路由器密码。系统自动弹出配网页或直接访问`http://192.168.4.1/`时，默认采用固件语言；用户仍可使用原版选择器切换网页语言。

连接成功后，Core保存有序网络清单，并通过既有`xiaoke_net`交接给独立应用。成功页调用`/exit`后才关闭热点，避免页面来不及显示成功。连接失败或NVS保存失败仍留在原表单。设备自动显示热点配网，可用小智原板的配网手势启动。设备侧返回只收起说明，手机可继续在同一热点提交。配网成功后自动检查登记。

Core 在 `wifi/profiles` 中保存最多十个网络。优先级和删除操作重启后仍生效，清空后保持空列表。启动时在限定时间内尝试已保存网络，连接失败后进入配网。高级设置应用发射功率、BSSID 记忆和省电选项。OTA 使用构建时确定的可信端点。

## 构建与产物

目前完成并测试的屏幕语言为`en`、`zh-CN`、`ja`；配网页独立保留上游全部38种语言。不把其它屏幕语言标记为已实现。

```sh
python scripts/build_board.py bread-compact-wifi-lcd-st7735-80x160-3key --language zh-CN
```

英文沿用`dist/<board>/<flash>mb/`，其它语言位于`dist/<board>/<flash>mb/<language>/`。全量包`factory/full.bin`必须配套同目录`factory/recovery.json`；OTA源包为`base.bin`与`base.json`。元数据携带`language`。语言不改变板型身份、芯片或分区。查询基座更新和刷新过期签名时均携带所选语言，避免误选英文频道。

原版网页以gzip嵌入Flash，通过`Content-Encoding: gzip`发送，合计19,159字节。运行`python3 scripts/compress_wifi_portal.py`重新生成；规范构建会检查压缩文件和来源记录一致。日语假名及标点补充采用同一已审核OFL字体，增加3,888字节位图。8MiB及以上构建仍保留要求的128KiB factory增长空间。

## 验证

`host_test/wifi_portal/build.py`编译真实生产扫描、提交、已保存网络、高级设置、退出处理器和设置存储代码；只替换明确标识的SDK无线电和NVS。进入该目录安装开发依赖后执行`npm test`。它是桌面浏览器到真实处理器的集成测试，不代表真实射频和Flash验证。覆盖全部38种语言的错误连接、重试、高级设置保存、成功页和退出，以及存储失败、网络排序/删除、重新加载、输入边界与SSID转义。

S3测试板另行逐一启动三种屏幕语言并重连已保存网络。网页语言覆盖不表示用真实手机逐个完成38种语言的配网，也不表示市场安装、麦克风、播放及云端语音已完成验收。
