# HTTP Client

A native, on-device HTTP client for the Flipper32 firmware. Unlike jblanked's
FlipperHTTP (which drives a separate Wi-Fi companion board over UART), this app
uses the ESP32's own Wi-Fi stack directly — the device *is* the radio.

## Features

- **Wi-Fi setup** — scan for networks, connect, and remember credentials
  (saved to `/ext/apps_data/http_client/networks.dat`).
- **Compose a request** — pick GET / POST / PUT / DELETE, enter a URL, optional
  headers (one `Name: Value` per line) and a body.
- **Send & view** — the request runs on a background worker thread (the UI never
  blocks on the network or TLS handshake); the status code and response body are
  shown when it completes. HTTPS works via the firmware's built-in cert bundle.

## Notes

- The response is held in RAM and capped at 16 KB; longer bodies are truncated
  (marked `[truncated]`).
- Wi-Fi shares the radio with Bluetooth; connecting turns BT off, as with the
  firmware's other Wi-Fi tools.

## Implementation

- `http_util.c` — pure parsing/serialization (URL validation, header parsing,
  saved-network file format). Covered by a host test under ASan/UBSan.
- `native_http.c` — the Wi-Fi + `esp_http_client` transport.
- `http_client.c` — the GUI.

License: MIT (Flipper32 contributors).
