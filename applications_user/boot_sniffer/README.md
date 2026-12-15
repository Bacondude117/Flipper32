# Boot Sniffer

Shows which nearby 2.4 GHz Wi-Fi networks resist deauth attacks, and flags weak settings. Detection only: it never attacks or joins a network. Audit your own networks.

A network is deauth-immune when its beacon sets **PMF Required** (MFPR). Results are grouped into **Exploitable** (open, WEP, old WPA, usable WPS, deauth-vulnerable) and **Protect better** (WPA2-only, transition mode, OWE, WPS advertised). Select a network for details and a suggested fix.

## How it works

The original needed a separate ESP32-S2 devboard on the Flipper's UART. On the T-Embed the ESP32-S3 is the Wi-Fi chip, so this port runs the devboard's beacon parser on-device:

- `pmf_radio.c` takes the firmware's exclusive Wi-Fi lease, listens in promiscuous mode and hops the channels allowed by the radio's country setting (1-11 by default) for 15 seconds.
- `pmf_engine.c` parses each beacon's RSN, WPS and capability fields.
- `pmf_logic.c` (unchanged from the original) turns those facts into findings.

The firmware's exclusive-radio mode keeps a hidden, near-silent access point up (about one beacon a minute), the same as other Wi-Fi survey apps.

## Credits

Port of [Boot Sniffer 2.4](https://github.com/Leeak82/flipper-stuff) by Anthony Lee, MIT License (see `LICENSE`).

Tests: `tests/boot_sniffer/` feeds real beacon frames through the parser under ASan/UBSan.
