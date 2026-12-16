# Ported FAPs (from the previous firmware)

Apps in `applications_user/`: `flipirfreq`, `i2c_tools_cli`, `pc_monitor_usb`, `mouse_click_recorder`, `fmtx`,
`subghz_raw_edit`, `wifi_marauder_companion` (appid `esp32_wifi_marauder`). Prebuilt only, no source in this tree:
`sdcard/apps/SubGhz/pocsag_pager.fap` and `spectrum_analyzer.fap` (stock Flipper apps, they use the Sub-GHz device API;
the firmware's built-in RF Spectrum is a different, separate feature and is untouched).

Supported boards: **LilyGo T-Embed CC1101, Paradoxt, ThorChimera, Thormini** (all ESP32-S3). The new FAPs refuse to start
elsewhere (`furi_hal_board_supports_ported_apps()`, opt-in per board header with `BOARD_PORTED_APPS_SUPPORTED`).
A FAP never contains a GPIO number or a `BOARD_*` macro: `buildFap.sh` bakes the T-Embed header into every FAP, so pins,
bus, UART and policy are asked from the firmware at run time.

## Where each app goes on the SD card
| FAP | SD path | needs |
|---|---|---|
| flipirfreq | `apps/Infrared/` | board with IR |
| i2c_tools_cli | `apps/GPIO/` | external I2C bus (all four boards) |
| pc_monitor_usb, mouse_click_recorder | `apps/USB/` | USB-OTG PHY |
| fmtx, subghz_raw_edit | `apps/SubGhz/` | fmtx: board CC1101; MP3 files in `apps_assets/fmtx/` (kept in `applications_user/fmtx/assets/`) |
| esp32_wifi_marauder | `apps/GPIO/esp32/` | UART header: T-Embed (external-UART profile) or Paradoxt |

## Firmware APIs the apps use (all exported in `firmware_api.c`)
- **Infrared**: `furi_hal_infrared_claim_tx / release_claim / async_tx_start / _start_plain / _stop / _abort /
  _set_error_callback / _reset_callbacks / get_last_tx_error / is_available`. The claim is atomic and belongs to one task.
  The output pin always follows Infrared > Settings.
- **USB**: `furi_hal_usb_lease_acquire / release`, `set_config_for_owner`, `composite_install_for_owner`,
  `furi_hal_usb_hid_release_for_owner` (HID alone leaves the TinyUSB stack and the PHY mux on OTG; this puts the PHY back
  on USB-Serial-JTAG), `cli_vcp_disable / enable`.
- **UART**: `furi_hal_usb_uart_bridge_get_pins` (UART number + pads, only where the pads may be taken),
  `furi_hal_uart_shared_acquire / release`, `furi_hal_shared_pins_*`.
- **I2C**: `furi_hal_i2c_*` (stock 8-bit API), `furi_hal_i2c_get_access / get_owner / external_get_pins / get_sniffer_pins`.
- **Board**: `furi_hal_board_supports_ported_apps`, `furi_hal_board_get_name`.

## UART header per board
| Board | UART / pads | rule |
|---|---|---|
| T-Embed | UART1, TX GPIO43, RX GPIO44 | the pads are the NRF24 CE/CSN lines: usable only in the external-UART profile (`CONFIG_T_EMBED_EXTERNAL_UART`), which declares the NRF24 absent; the pad state is saved and restored |
| Paradoxt | UART1, TX GPIO43, RX GPIO44 | dedicated pads, UART0 console is detached from them; parked as pulled-up inputs on release |
| ThorChimera, Thormini | none | the UART apps say "No UART header on this board" |

Every UART user takes: `furi_hal_uart_shared_acquire` -> `furi_hal_shared_pins_acquire` -> driver check
(UART1/UART2/own) -> `furi_hal_shared_pins_save` -> light-sleep veto -> driver, and gives back in this order: driver,
pad snapshot, UART lease, pin lease, veto. A release that fails keeps what is still owned and is retried.

## I2C addresses on the external bus
| Address | Device | Boards | Apps may |
|---|---|---|---|
| 0x24 | PN532 NFC | all four (shares the Qwiic/NFC bus) | nothing (exclusive) |
| 0x3C | SSD1306 OLED | Thormini | nothing (exclusive) |
| 0x42 | BW16 I2C bridge | T-Embed with `CONFIG_T_EMBED_BW16_I2C` | nothing (exclusive) |
| 0x55 | BQ27220 fuel gauge | where present | read only |
| 0x6B | BQ25896 charger | where present | read only (a write can enter ship mode) |
The table is in `components/furi_hal/furi_hal_i2c.c`, with `_Static_assert`s that no two drivers share an address.
Bus pins: T-Embed SDA8/SCL18, Paradoxt SDA47/SCL48, ThorChimera and Thormini SDA8/SCL9. The sniffer needs two free pads:
only Paradoxt has them (GPIO5, GPIO11); they are leased with `furi_hal_gpio_reserve`.
The legacy I2C driver (`driver/i2c.h`) is the only one the firmware uses: never mix it with `driver/i2c_master.h` (ESP-IDF
aborts at start-up when both are linked).

## Light sleep
Held by three layers: the loader's insomnia for the whole app, the driver's own PM lock while it transmits (RMT) / is installed
(USB), and an explicit `furi_hal_power_light_sleep_inhibit_enter/exit` pair around hardware sessions (UART: light sleep gates
the UART clock; USB: it gates the PHY clock and the host may not re-enumerate, see the ESP-IDF USB-Serial-JTAG guide).

## Known limits / not verified on hardware
- Nothing here was run on a device. Everything was compiled; the FAPs were linked against the firmware API table
  (`tools/check_fap_symbols.py`, all symbols resolve).
- IR: carrier and pulse trains are sent in packets of about one second; the output has a tiny gap between two packets.
- Marauder: the ESP32 module needs its own 3V3 (the OTG switch of this firmware is only a flag).
- Building FAPs on Windows needs Pillow for the icons (`pip install pillow`) and a toolchain on PATH; `buildFap.sh` now
  normalises the backslash paths its Python helper prints.

## New in 2.3.0: game and tool ports

Twelve stock Flipper apps, built unchanged except where the STM32 HAL had no ESP32 equivalent. They need only the
cross-platform Furi/GUI APIs plus, for a few, the hardware unlocked in 2.2.0. No board gate: they run wherever the
firmware does.

| FAP | SD path | source | author | license |
|---|---|---|---|---|
| chess | `apps/Games/` | xtruan flipper-chess (via xMasterX) | Struan Clark (xtruan) | MIT |
| solitaire | `apps/Games/` | xMasterX base_pack | doofy-dev | MIT |
| game_2048 | `apps/Games/` | xMasterX base_pack | Eugene Kirzhanov (@eugene-kirzhanov) | MIT |
| minesweeper_redux | `apps/Games/` | xMasterX base_pack | Alexander Rodriguez | MIT |
| flappy_bird | `apps/Games/` | xMasterX base_pack | @DroomOne & @xMasterX | GPLv3 |
| qrcode | `apps/Misc/` | xMasterX non_catalog_apps | Bob Matcuk | MIT |
| barcode_app | `apps/Misc/` | xMasterX base_pack | @Kingal1337, AzureSky | MIT |
| hex_viewer | `apps/Misc/` | xMasterX base_pack | @QtRoS | MIT |
| metronome | `apps/Misc/` | xMasterX base_pack | @panki27 & @xMasterX | GPLv3 |
| music_player | `apps/Misc/` | good-faps | Flipper Devices | GPLv3 |
| ir_intervalometer | `apps/Infrared/` | xMasterX apps_source_code | @Nitepone | GPLv3 |
| mfkey | `apps/NFC/` | good-faps | @noproto | GPLv3 |

Each app keeps its upstream `LICENSE` in `applications_user/<app>/`.

### Port changes
- **chess** — the SAM speech synth drove an STM32 PWM timer (TIM16) one 8-bit sample at a time. The T-Embed speaker is an
  I2S codec, so `sam/stm32_sam.cpp` now renders each phrase into a 16-bit PCM buffer (each amplitude held for its sample
  duration, resampled to the 44.1 kHz I2S rate) and plays it with `furi_hal_speaker_write_pcm`.
- **solitaire** — `DWT->CYCCNT` (Cortex-M cycle counter, used to seed and pace the win animation) became
  `esp_cpu_get_cycle_count()`.
- **barcode_app**, **music_player** — ship `fap_file_assets` to `/ext/apps_assets/<appid>/` (see `sdcard/README.md`).

### APIs unlocked for these (added to `firmware_api.c` in 2.3.0)
Notification sequences and note messages, `icon_animation_*`, `canvas_draw_glyph`/`canvas_commit`/`canvas_reset`/
`canvas_set_custom_u8g2_font`, `elements_progress_bar`, `keys_dict_*`, `nfc_util_even_parity8`,
`memmgr_heap_get_max_free_block`, `value_index_uint32`, `flipper_format_key_exist`, `storage_error_get_desc`,
`furi_hal_speaker_start`/`_set_volume`, `furi_hal_random_init`, `furi_timer_is_running`, and libm/libc helpers
(`powf`, `sqrt`, `ceil`, `round`, `roundf`, `sqrtf`, `fmin`, `tanh`, `tanhf`, `strcasestr`, `strlcat`, `strncat`).

### Deferred
- **uart_terminal** — its RX/TX backend uses the modern `furi_hal_serial_*` API, which this firmware does not have. On the
  T-Embed CC1101 the UART pads (GPIO43/44) are the NRF24 CE/CSN lines, so a serial shim would have to take the whole
  external-UART lease chain and could collide with Sub-GHz/NRF24. Left out until it can be tested on hardware.

## New in 2.4.0: Sub-GHz tools

| FAP | SD path | source | author | license |
|---|---|---|---|---|
| subghz_bruteforcer | `apps/SubGhz/` | DarkFlippers flipperzero-subbrute | xMasterX, Derek Jamison et al. | MIT |
| subghz_playlist_creator | `apps/SubGhz/` | xMasterX non_catalog_apps | coolerUA | MIT |

Both use the already-exported Sub-GHz device, registry, receiver and `custom_btn` APIs plus GUI/notification helpers
added to `firmware_api.c` in 2.4.0 (`subghz_protocol_registry_get_by_name`,
`subghz_receiver_search_decoder_base_by_name`, `subghz_custom_btns_reset`, `file_browser_*`, `validator_is_file_*`,
`name_generator_make_auto`, `elements_button_up`/`_down`/`_frame`, `path_concat`/`_extract_dirname`,
`stream_write_string`/`_format`, `storage_sd_status`, `furi_hal_power_get_usb_voltage`/`_check_otg_fault`, and
assorted notification sequences). No board gate.

## New in 2.5.0: PMKID / Deauth Detector (original)

| FAP | SD path | source | author | license |
|---|---|---|---|---|
| pmkid_detector | `apps/Misc/` | written for Flipper32 | Flipper32 contributors | MIT |

Not a port: a native app built on the same survey-lease radio layer as Boot Sniffer. Its frame parser
(`pmkid_engine.c`) is pure C and host-tested under ASan/UBSan with crafted beacons, deauth frames and EAPOL-Key M1
frames, truncation of every prefix, a 200k random-frame fuzz, and a table-full case (`tests/pmkid/run.py`, in the
native-tools CHECKS). It reuses the Wi-Fi promiscuous / survey symbols already exported for Boot Sniffer, so it adds
no new `firmware_api.c` entries. On-device capture of a live PMKID still needs hardware acceptance.

## New in 2.6.0: HTTP Client (native)

| FAP | SD path | source | author | license |
|---|---|---|---|---|
| http_client | `apps/Misc/` | written for Flipper32 | Flipper32 contributors | MIT |

Not a port of jblanked's FlipperHTTP apps (those drive a separate Wi-Fi companion board over UART); here the ESP32 is
the radio, so the HTTP path is native. The transport (`native_http.c`) connects with the firmware's managed station
API and streams over `esp_http_client` (HTTPS via the built-in cert bundle) on a worker thread, so the GUI never
blocks. The parsing/serialization (`http_util.c`: URL validation, `Name: Value` header parsing, the saved-network
file format) is pure C and host-tested under ASan/UBSan with a 300k random-input fuzz (`tests/http_client/run.py`, in
the native-tools CHECKS). Added to `firmware_api.c` in 2.6.0: the managed-STA surface `wlan_hal_start`,
`wlan_hal_connect`, `wlan_hal_disconnect`, `wlan_hal_scan_cancellable`, `wlan_hal_get_connected_ap`,
`wlan_hal_get_own_ip`, `wlan_hal_get_gw_ip`, `wlan_hal_get_own_mac`, `wlan_hal_last_fail_is_auth` (the HTTP client
stack was already exported). Live connect/request behaviour still needs on-device acceptance.

## New in 2.7.0: TV-B-Gone

| FAP | SD path | source | author | license |
|---|---|---|---|---|
| tv_b_gone | `apps/Infrared/` | written for Flipper32 | Flipper32 contributors | MIT |

Thin, deliberate glue over the firmware's existing infrared brute-force library (the same one the stock Universal
Remote uses): it points `infrared_brute_force` at the shipped `tv.ir`, selects the `Power` category, and sweeps every
code with a short gap and a progress bar. No IR protocol encoding is reimplemented. Added to `firmware_api.c` in
2.7.0: the brute-force API (`infrared_brute_force_alloc`, `_free`, `_set_db_filename`, `_calculate_messages`,
`_start`, `_is_started`, `_stop`, `_send`, `_add_record`, `_reset`). A host test (`tests/tv_b_gone/run.py`, in the
native-tools CHECKS) parses the shipped `tv.ir` the same way the library groups signals (by `name:`) and asserts it
holds the Power codes the app depends on (317 at time of writing), with crafted cases and a 200k fuzz under
ASan/UBSan. Actual IR emission needs on-device acceptance (an IR emitter and a TV).
