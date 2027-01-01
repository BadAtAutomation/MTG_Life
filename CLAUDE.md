# MTG Life Tracker

One codebase, several boards. A change to the app must reach every board.

- App code in `src/` is shared. Anything board specific (pins, drivers, battery, USB)
  goes in `src/boards/<board>.h`; don't add board checks elsewhere.
- A new feature or setting in one board header needs its counterpart in all of them.
- Before calling work done, run `pio run` (builds every board).
- Releases publish a separate file per board. The ES3C28P update file stays named
  `mtg-life-app.bin`, because boards already in use ask for that name.

| Environment | Board |
| --- | --- |
| `es3c28p` | ES3C28P, 2.8", ESP32-S3 |
| `crowpanel35` | Elecrow CrowPanel 3.5" V2.2, ESP32-WROVER-B |
