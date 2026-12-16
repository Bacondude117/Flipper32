# TV-B-Gone

Switches off nearby televisions by transmitting every TV **Power** code in the
firmware's universal infrared database, one after another.

It reuses the firmware's own infrared brute-force library (the same code path as
the stock Universal Remote) against `/ext/infrared/assets/tv.ir`, so no IR
protocol encoding is reimplemented here — it just sweeps the Power category and
shows progress. Point the IR emitter at the TV and run it.

- **Blast TV Power codes** — sends each Power signal in turn (short gap between
  them so sets can register). Press Back to stop or to exit when done.

Requires `tv.ir` on the SD card (shipped with the firmware). License: MIT
(Flipper32 contributors).
