# flipper32

Flipper Zero firmware for ESP32 boards, mainly the LilyGo T-Embed CC1101.

flipper32 continues [Flipper-Zero-ESP32-Port](https://github.com/Sor3nt/Flipper-Zero-ESP32-Port) by Sor3nt, which was archived in late 2026. The port is their work and the work of its contributors. This repo keeps it building, publishes releases and takes fixes from here on.

![Supported boards](pic1.jpg)

> [!CAUTION]
> Only flash builds from this repo's [Releases](https://github.com/Bacondude117/flipper32/releases) or ones you built yourself. A build passed around as "L15Dev" / "Bitwire" has been reported to contain malware.

## Status

- **v2.1.0** is built from the last upstream commit. It includes the 287 commits merged after v2.0.0 that never got a release, among them fixes for freezes on the shared SPI bus.
- From 2.1.6, *Settings → Update Firmware* updates from this fork: it syncs the SD card, then flashes. When started from Launcher it only downloads the firmware to `update/furi_esp32.bin` on the SD card; install that from Launcher. Older versions can't self-update (2.1.3–2.1.5 could overwrite another firmware under Launcher), so install 2.1.6 by hand once. The original web flasher still points upstream.

## Boards

| Board | Chip | Notes |
|---|---|---|
| LilyGo T-Embed CC1101 | ESP32-S3 | Main target |
| Paradoxt | ESP32-S3 | |
| Fatal Core | ESP32-S3 | ST25R3916 NFC over SPI |
| ThorChimera, ThorMini | ESP32-S3 | |
| DIY ESP32-S3 | ESP32-S3 | Set your pins in `Pinout.txt` |
| M5Stick S3, Cardputer ADV | ESP32-S3 | Early support; Sub-GHz, NFC and nRF24 untested |
| Waveshare ESP32-C6 LCD 1.9 / 1.47 | ESP32-C6 | No PSRAM, so heavier apps (Wi-Fi capture) don't work |

Release zips are built for the T-Embed CC1101, generic ESP32-S3, Fatal Core and Waveshare C6 1.9. The other boards build from source.

## Installing

1. Download your board's zip and `sdcard.zip` from [Releases](https://github.com/Bacondude117/flipper32/releases).
2. Unzip and run `flash_linux.sh` or `flash_windows.bat` with the board plugged in. If it isn't detected, hold BOOT while plugging it in. You can also use esptool with the offsets in `flash_args.txt`.
3. Extract `sdcard.zip` to the root of a FAT32 SD card.

If you're already on 2.x, you can update only the app with qT-Embed's *Install from file* and the `furi_esp32.bin` from the zip.

**Using bmorcelli's Launcher to dual-boot?** The flash scripts write a full image and will remove Launcher. Install `furi_esp32.bin` through Launcher instead.

See the [FAQ](FAQ.md) for SD card problems, logs and update methods.

## Features

- **Sub-GHz (CC1101):** receive and decode, raw capture, frequency and spectrum analyzer, transmit, brute force, playlist creator, TPMS decoding, multi-button remotes
- **Wi-Fi:** scanning, deauth, handshake and PCAP capture, evil portal, beacon spam, network and port scan, SMB browser, a web file manager for the SD card, Boot Sniffer (which networks resist deauth), a PMKID / deauth detector, and a native HTTP client
- **Bluetooth:** BLE spam, scanners, tracker detection, FindMy beacon emulation, BLE HID
- **nRF24:** 2.4 GHz spectrum view, jammer, MouseJack
- **Infrared:** learn, send, universal remotes, camera intervalometer, TV-B-Gone (blasts every TV power code)
- **NFC (PN532 or ST25R3916):** read, save, emulate and write; MIFARE dictionary attacks; MFKey nonce recovery; card parsers
- **USB:** Bad USB, U2F, USB mass storage, qFlipper bridge
- **Buddy boards:** cheap ESP32s paired over ESP-NOW that capture handshakes for the main device ([`buddy_firmware/`](buddy_firmware/))
- **Games:** Chess, Solitaire, 2048, Minesweeper, Flappy Bird, Doom, Wolfenstein 3D and more
- **Tools:** QR and barcode generators, hex viewer, metronome, music player, media player with AirPlay, Chromecast and DLNA output; JavaScript apps

T-Embed extras such as the BW16 module, GPS and Wardriver are covered in [T-EMBED-FEATURES.md](T-EMBED-FEATURES.md), [WIFITE.md](WIFITE.md) and the BW16 guides. SD card contents are listed in [sdcard/README.md](sdcard/README.md).

Only use these tools on hardware and networks you own or have permission to test. Flashing is at your own risk.

## Building

Requires [ESP-IDF v5.4.1](https://docs.espressif.com/projects/esp-idf/en/v5.4.1/esp32s3/get-started/) exactly.

```bash
source ~/esp/esp-idf/export.sh
./build.sh --board t_embed --build-only
```

- `build.sh` boards: `t_embed`, `esp32s3`, `fatalcore`, `paradoxt`, `waveshare_c6` (1.9), `waveshare_c6_1.47`
- ThorChimera, ThorMini, M5Stick S3 and Cardputer ADV: `python winbuild.py build --board <name>` (also the way to build on Windows)
- DIY board: edit `Pinout.txt`, then run `./build_diy.sh`
- FAPs: `./buildFap.sh applications/main/my_app` (build the firmware first). `tools/build_sd_apps.sh` rebuilds every app in `applications_user/` into `sdcard/`; CI does this for each release.

To make a release, bump `FURI_ESP32_VERSION` in `components/toolbox/fw_version.h` and `sdcard/version.txt`, regenerate `sdcard/files.txt` with `python3 buildSD.py`, and add `.github/release-notes/vX.Y.Z.md`. When that lands on `main`, CI builds the boards and publishes the release. Pushing a `vX.Y.Z` tag also works.

## How the port works

The Flipper firmware's Furi core runs on FreeRTOS with the same thread, record and service APIs, so most apps compile with small changes. SD card apps can also call ESP-IDF directly for Wi-Fi, ESP-NOW and the GPIO, timer, PWM, ADC, SPI, I2C and RMT drivers; the functions they may use are listed in `components/flipper_application/flipper_application/firmware_api.c`. The HAL maps the STM32 peripherals to ESP-IDF drivers. The original 128×64 mono framebuffer is scaled 2× onto the color LCD. Encrypted Sub-GHz keystores can't be decrypted because there's no Flipper secure-enclave key; the plain-text `keeloq_mfcodes_user` file still works.

## Credits and license

The port was created by Sor3nt, with large contributions from MF, salik khan, Idextfury/Dextelektro and many others (see the commit history). It is built on the [Flipper Zero firmware](https://github.com/flipperdevices/flipperzero-firmware) by Flipper Devices.

Licensed under GPLv3. See [LICENSE](LICENSE).
