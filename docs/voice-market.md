# Continuous voice app assistant

Hold the primary key or on-screen microphone to toggle a continuous conversation. Releasing does not end a turn. Listening silence ends it after 30 seconds. Boards without AEC alternate capture and playback.

## Audio implementation and historical validation

The remaining 157 exact audio profiles and dependencies are now wired, bringing the source inventory to 189. **All 189 IDF 6.1 builds and update/recovery packages have passed validation.** Audio and cloud behavior depend on the specific board. See the [board audit](voice-port-audit-2026-11-05.json), [final builds](voice-matrix-builds-2026-11-05.json), and [detailed topology and controls](voice-market.zh-CN.md).

Supported paths include ES8311/ES8389/ES8388/ES8374; ES7210 paired with ES8311, ES8389, ES8388 or AW88298; ES7243E paired with ES8156, ES8311 or the K10 raw speaker; direct I²S; PDM; and ADC with differential PDM output. Profiles preserve physical buses, codec addresses, input slots, polarity and board power controls. Cardputer switches its shared clock pin between recording and playback; Cardputer Adv retains codec-before-I²S startup. Echo Pyramid includes Si5351, STM32 and AW87559 sequencing. Dynamic OTTO, VoCat, Mosaico and Taiji variants retain their exact hardware selection.

Voice reuses a Base-owned I²C bus by physical pins instead of assuming controller 0. Unknown buses are not adopted. Masked expander updates are serialized. Sparkbot's shared display/PA pin is preserved; ATK Box3 uses AW9523 direction registers. The relevant Lilygo PDM microphones capture at 32 kHz and use a bounded FIR decimator to meet the 16 kHz wire format.

Audio uses bounded PCM buffers, a 12 KiB worker task and a 30-second recording limit. There are no wake-word, VAD, voiceprint, AEC or local model dependencies. Authentication stays in the HTTPS/WSS Authorization header. Native networking uses the ESP-IDF certificate bundle; AT boards supply their existing locally verified TLS transport. Before metadata refresh, installation or app switching, the client waits at most 12 seconds for voice transport/audio cleanup, preserving the modem's exclusive connection lease. ML307 setup acknowledges and negotiates 921600 baud, then verifies communication, so PCM with hexadecimal AT framing is not streamed over an insufficient 115200-baud link.

Install actions retain turn/revision/ID/version/SHA checks and the existing installer contract. Hardware audio quality, gain, stack margins, real cloud latency and complete physical install/open flows remain unverified. No flashing, deployment or live credentials were used. Upstream source hashes and licensing are in `main/voice/UPSTREAM.json` and `main/voice/LICENSE`.

The [final validation report](voice-validation-2026-11-05.json) records 451 passing host assertions, 39 passing Python tests, 189 builds and [full package digests](voice-packages-2026-11-05.json).

Run `bash host_test/run.sh`, `python3 -m unittest discover -s scripts/tests -v`, and `python3 scripts/validate_base_board_matrix.py`. With the pinned IDF activated, `python3 scripts/build_voice_matrix.py --resume` builds at most two exact variants concurrently and validates update/recovery packages. The older [34-package report](voice-builds-2026-11-05.json) is a historical snapshot, not evidence for the current full matrix.
