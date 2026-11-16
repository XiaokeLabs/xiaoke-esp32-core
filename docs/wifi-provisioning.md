# Wi-Fi provisioning and firmware languages

[简体中文](wifi-provisioning.zh-CN.md)

The portal uses the actual HTML/CSS/JavaScript from [78/esp-wifi-connect 3.3.1](https://github.com/78/esp-wifi-connect/tree/cc103899ea8199b0fbf18c9b6e65152d9a92091e), the component used by the pinned XiaoZhi application. `main/network/wifi_portal/SOURCE.json` records the source and hashes. The only visual-neutral patch renders saved SSIDs as text instead of HTML. No redesign, external scripts, fonts, or CDNs are added. The upstream language selector, network list, saved-network controls, advanced tab, loading overlay and success page are retained.

The device hotspot is open: there is no hotspot password. The password field on the page is for the household/router network. Captive detection and directly opening `http://192.168.4.1/` select the firmware language. Users can change the portal language with the original selector.

On successful association, Core saves the ordered network list and publishes the existing `xiaoke_net` handoff for independent applications. The success page calls `/exit`; Core keeps the portal alive until this request, so the browser can actually render success. A failed association or NVS save stays on the original form. The device Back input still permits offline use. The device shows hotspot provisioning automatically and keeps the board’s original setup gesture. Returning from the prompt leaves the hotspot available to the phone. The device checks registration automatically after provisioning.

Core stores up to ten networks in `wifi/profiles`. Priority changes and deletion persist. An empty list stays empty after reboot. Startup tries saved networks within a bounded budget before opening the portal. Advanced settings apply TX power, remembered BSSID and power saving. Core uses the trusted OTA endpoint selected at build time.

## Build and artifacts

The screen languages currently implemented and tested are `en`, `zh-CN`, and `ja`. The portal independently retains all 38 upstream language choices. This does not advertise other screen languages as implemented.

```sh
python scripts/build_board.py bread-compact-wifi-lcd-st7735-80x160-3key --language zh-CN
```

English uses the existing `dist/<board>/<flash>mb/` directory. Other languages use `dist/<board>/<flash>mb/<language>/`. Upload/use each `factory/full.bin` together with its own `factory/recovery.json`; an OTA source is `base.bin` with `base.json`. These metadata files carry `language`. Board identity, chip and partition geometry do not change with language. Core includes the selected language in update lookup and signed-URL refresh, so an update cannot select an English channel by accident.

The full upstream pages are gzip-compressed in flash and served with `Content-Encoding: gzip`; their combined stored size is 19,159 bytes. Regenerate with `python3 scripts/compress_wifi_portal.py`; canonical builds check that compressed bytes and source records agree. The Japanese kana/punctuation supplement uses the same reviewed OFL font source and adds 3,888 bitmap bytes. Eight-MiB-and-larger builds retain the required 128 KiB factory growth allowance.

## Verification

`host_test/wifi_portal/build.py` compiles the actual production scan/submit/saved/advanced/exit handlers and settings code with explicit SDK radio/NVS substitutes. Install the development dependency in that directory, then run `npm test`. This is a desktop browser/handler integration test, not real RF or real flash persistence. It checks all 38 languages through failed connection, retry, advanced save, success rendering and exit, plus storage failure, saved-list reorder/delete, reload, bounds and untrusted SSID escaping.

The S3 test device separately booted each screen language and reconnected to its saved network. Browser language coverage is not a claim that 38 languages were individually provisioned with a physical phone, nor that marketplace, microphone, playback or cloud speech acceptance is complete.
