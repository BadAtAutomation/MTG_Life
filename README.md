# MTG Life Tracker

A Magic: The Gathering life counter for ESP32 touchscreen boards.

- Commander, Standard, Brawl, Oathbreaker, Two-Headed Giant and a solo tracker
- Life, poison, commander damage, commander tax and partner commanders
- Turns, rounds, an audit log, finished games with winners and statistics
- Decks pasted from Moxfield, Archidekt, Mythic Tools and others, or imported from an Archidekt link
- A web page for phones and tablets, served by the board (its own hotspot, or your home Wi-Fi)
- Every token, emblem and game aid (about 930) on the board, browsed by kind, then colour, then name (printing to a label printer is planned)
- Up to 6 boards linked over Wi-Fi or Bluetooth, as one table or one player per board ([how](docs/WIFI.md))
- Saves your game if the power is lost; low power mode, dimming and power off

## Install (no tools needed)

Open the install page in **Chrome or Edge** on a computer, plug the board in with a USB data cable and press **Install**:

**https://badatautomation.github.io/MTG_Life/**

This replaces the board's software and erases its saved data.

Step-by-step instructions and fixes for common problems: [docs/INSTALL.md](docs/INSTALL.md).

### Keep the original software first (optional)

```
pip install esptool
esptool.py -p <PORT> -b 460800 read_flash 0x0 ALL original.bin
```

To go back later: `esptool.py -p <PORT> write_flash 0x0 original.bin`

## Supported hardware

| Board | Chip and screen | Build name |
| --- | --- | --- |
| ES3C28P | ESP32-S3, 16 MB flash, 2.8" 320x240, capacitive touch | `es3c28p` |
| Elecrow CrowPanel 3.5" (DIS05035H) V2.2 | ESP32-WROVER-B, 8 MB flash, 3.5" 480x320, resistive touch, **no battery percentage** | `crowpanel35` |

Both run the same code; each has a settings file in [src/boards/](src/boards/). On the CrowPanel:

- The interface is enlarged to 427x320, with a narrow black bar at each side.
- The first start asks you to tap four arrows to set up the touch screen. Hold the screen while it starts to do that again.
- **No battery percentage.** The board has no battery sensing: nothing connects the battery to the processor. A battery still powers the board and charges over USB, but there is no gauge or low battery warning, so you won't know it is about to run out.
- V2.0 and older wire the touch chip differently and need the pins in `src/boards/crowpanel35.h` changed.

### Boards that should work

These are the same board under other names, or use the same chips:

| Board | Notes |
| --- | --- |
| [LCDWIKI ES3C28P](https://www.lcdwiki.com/2.8inch_ESP32-S3_Display) | The board this was built on. [Specification](https://www.lcdwiki.com/res/ES3C28P/ES3C28P_ES2N28P_Specification_V1.0.pdf) and [pinout](https://lcdwizard.com/boards/lcdwiki-es3c28p). |
| [Hosyond ESP32-S3 2.8" touch module](https://www.amazon.com/Hosyond-ESP32-S3-Touchscreen-Bluetooth-Capacitive/dp/B0FKG7WRWV) | Sold on Amazon. Listed with the same 240x320 ILI9341V screen, 16 MB flash and 8 MB PSRAM, so it appears to be the same hardware. Check the listing says touch (capacitive). |

Not the touch version: the **ES3N28P** has no touchscreen, so it cannot be used.

Boards that look similar but will **not** work without code changes:

- [Waveshare ESP32-S3-Touch-LCD-2.8](https://docs.waveshare.com/ESP32-S3-Touch-LCD-2.8): same size, but an ST7789 screen with a CST328 or CST3530 touch chip and different pins.
- [Waveshare ESP32-S3-Touch-LCD-2.8C](https://www.waveshare.com/product/iot-communication/esp32-s3-touch-lcd-2.8c.htm): 480x480 screen with a GT911 touch chip.

To add a board you need an ESP32 or ESP32-S3 with PSRAM and a touchscreen: copy a file in `src/boards/`, add it to `src/board.h`, `platformio.ini`, `tools/make_image.py` and the release workflow. Screen layouts are written for 320x240 and enlarged to fit bigger screens.

## Using it

- Tap the left or right half of a player's area to change life by 1; hold to change faster.
- Swipe up from a player's black bar for poison, commander damage, tax, partner, turn and deck.
- The round button in the middle opens the menu. Power off from there, and turn the board back on with three quick taps. **TURN ON WITH** in Settings changes this: **BOOT BUTTON** ignores the screen while off, and **EITHER** accepts three taps or the BOOT button.
- Open **LINK**, then **PHONES** (from the menu, or the start screen). Scan the QR code to join the board's Wi-Fi, then open `192.168.4.1`. **Home Wi-Fi** there lets the board join your network too; it remembers up to 5.

Anyone on a Wi-Fi network the board has joined can open its page and change the game, so use it on networks you trust. The board's hotspot password is made up per board.

## Build from source

Needs [PlatformIO](https://platformio.org/).

```
pio run                                   # build every board
pio run -e es3c28p -t upload              # build and write the 2.8" board
pio run -e crowpanel35 -t upload          # build and write the 3.5" board
pio run -e crowpanel35 -t upload --upload-port COM13   # when several are plugged in
python tools/make_image.py                # one file to write at address 0 (PIO_ENV picks the board)
```

`python tools/make_tokens.py` rebuilds the token list (`data/tokens.tsv`) from Scryfall.

`pio run -e uidebug` (or `uidebug-crowpanel35`) adds serial commands for simulated taps and screenshots, and `pio run -e gametest -t upload` runs the rule checks on a board and prints the result over serial.

## Publishing the install page (maintainers)

Turn on GitHub Pages with source "GitHub Actions", then push a tag like `v1.0.0`. The workflow in `.github/workflows` builds the firmware, publishes the page and attaches the file to the release.

## Licence

[MIT](LICENSE)
