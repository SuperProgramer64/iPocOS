# POCO X6 Pro (MT6897) Wi-Fi status, November 11, 2026, 04:40

## Verified on the phone in wifi4–wifi15

- Wi-Fi firmware starts in the background at boot, with the same RF calibration used by Android.
- Settings scans both 2.4 and 5 GHz and reports real signal strength. The bars change with the underlying readings.
- WPA2-PSK authentication and association use WMM, two-stream HT and two-stream VHT at 80 MHz. The four-way handshake runs through `lx_wpa.c` and installs the keys.
- DHCP, DNS and HTTPS worked. Manually choosing the network in Settings displayed a blue checkmark.
- Throughput increased from 2 Mbit/s with legacy rates to about 31 Mbit/s with HT/VHT. The observed transfer was 50 MB in 13 seconds.
- The device uses its own MAC from NVRAM, as Android does.

## Issues open at this checkpoint

1. **Gray Wi-Fi icon in the status bar.** SpringBoard uses the LINK QUALITY event from wifid. wifi15 sends `APPLE80211_M_LINK_QUALITY` (17) every two seconds with `{rssi, tx_rate}`. Its expected wire format is unverified. wifid may also query LQM, `TXRATE` or `RATE`.
2. **Auto-join fails at boot.** wifid sees the saved network at −56 to −62 dBm, rejects it as below the minimum RSSI threshold, and reports no viable network. Settings stays disconnected until the user taps a network. Adding −92 dBm noise and SNR to scan results in wifi14 was insufficient. Candidates for follow-up include channel flags `0x92`, age, rates and saved-network properties. Searching for the literal error in the dyld cache did not locate the CoreWiFi check.
3. **Cold firmware startup takes two to three seconds.** wifi14 starts firmware at boot and waits for readiness before scanning. The effect on visible scan latency still needs a test.
4. **Transmit throughput.** All traffic uses command ring 15, including data. Possible improvements include ring 0 with TXD/TXP tokens, QoS data, RX A-MPDU reordering, bigger receive rings and interrupt-driven handling. wifi15 already sends asynchronously and needs a throughput measurement.
5. Bluetooth work was still pending at this Wi-Fi checkpoint. See the [later audio record](poco-audio-haptics-2026-11-11.md).

## Hardware bring-up details

1. Use `0x88000000` (TOP_HVR) for the first `ACCESS_REG`, with `PQ_ID` set to zero. MT6897 firmware is loaded by LK, so the driver uses `FW_IMAGE_START` (0x42).
2. Before starting, send `PHY_ACTION` (init 0x08, event 0x05) with no FEM pins and FORCE calibration using the phone's 280-byte Wi-Fi NVRAM data (tags 7–9 and 21). After starting, set `BASIC_CONFIG`, RX filter `0xf`, NVRAM in 1,500-byte chunks (0x48) and the regulatory domain (0x0f).
3. Keep GPIO119 out of TCXO mode. The board uses a 52 MHz co-clock, and switching that pin stopped reception.
4. Management frames arrive as RX type 7 with subtype `0x3801`.
5. Send management and EAPOL at fixed minimum rates of 6M OFDM at 5 GHz or 1M CCK at 2.4 GHz. Send data as 802.11 ToDS + LLC/SNAP through ring 15 in command format. The ring stalls DMA on data-form TXD.
6. Use the device MAC from NVRAM offset 4. The router blocked the synthetic MAC used during a failed handshake.
7. `configd` lacked the network set and services in `/var`. `/redwood/bin/wifisvc make` creates persistent settings.
8. Real signal strength comes from group 3 of the RXD (word 1), taking the stronger antenna and converting with `RCPI/2 − 110`.

## Reference files and tests

- Kernel paths in the original HakiOS tree were `drivers/power/hakios.mtk_conn.c`, `wifi/lx/src/lx_wpa.{c,h}` and `drivers/wifi/hakios.apple80211.c`. For that build, the sources were assembled under `bsd/dev/` and built with `./xnu-build.sh -j8 build`. The iOS layer handled scan noise/SNR and the NOISE 17, RATE 8 and LINK_QUALITY requests.
- The known-working combination used `hakios-kernel.wifi15` with `root187.apfs` and its `wifisvc` job. `hakios-kernel.wifi13` also passed earlier trials. The Wi-Fi calibration stays local to the original hardware.
- The development logs were `wifiN-live.log` and `wifiN-syslog.log`. The bounded USB checks used `net_test show|dhcp|fetch URL|store PATTERN`, `wifisvc`, `shot`, `connctl N` and `endrun`.
