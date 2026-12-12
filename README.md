# MTG Life Tracker

A Magic: The Gathering life counter for ESP32-S3 touchscreen boards.

- Commander, Standard, Brawl, Oathbreaker, Two-Headed Giant and a solo tracker
- Life, poison, commander damage, commander tax and partner commanders
- Turns, rounds, an audit log, finished games with winners and statistics
- Decks pasted from Moxfield, Archidekt, Mythic Tools and others, or imported from an Archidekt link
- A web page for phones and tablets, served by the board (its own hotspot, or your home Wi-Fi)
- Every token, emblem and game aid (about 930) on the board, browsed by kind, then colour, then name (printing to a label printer is planned)
- Up to 6 boards linked over Bluetooth, as one table or one player per board
- Saves your game if the power is lost; low power mode, dimming and power off

## Install (no tools needed)

Open the install page in **Chrome or Edge** on a computer, plug the board in with a USB data cable and press **Install**:

**https://badatautomation.github.io/MTG_Life/**

This replaces the board's software and erases its saved data.

Step-by-step instructions and fixes for common problems: [docs/INSTALL.md](docs/INSTALL.md).

### Keep the original software first (optional)

```
pip install esptool
esptool.py --chip esp32s3 -p <PORT> -b 460800 read_flash 0x0 0x1000000 original.bin
```

To go back later: `esptool.py --chip esp32s3 -p <PORT> write_flash 0x0 original.bin`

## Supported hardware

Tested on the ES3C28P board (ESP32-S3, 16 MB flash, 8 MB PSRAM, 2.8" ILI9341 320x240 screen, FT6336 touch). The pins are in `src/display.h`. Other boards need those changed, and the project built from source.

### Boards that should work

Only the ES3C28P has been tested. These are the same board under other names, or use the same chips:

| Board | Notes |
| --- | --- |
| [LCDWIKI ES3C28P](https://www.lcdwiki.com/2.8inch_ESP32-S3_Display) | The board this was built on. [Specification](https://www.lcdwiki.com/res/ES3C28P/ES3C28P_ES2N28P_Specification_V1.0.pdf) and [pinout](https://lcdwizard.com/boards/lcdwiki-es3c28p). |
| [Hosyond ESP32-S3 2.8" touch module](https://www.amazon.com/Hosyond-ESP32-S3-Touchscreen-Bluetooth-Capacitive/dp/B0FKG7WRWV) | Sold on Amazon. Listed with the same 240x320 ILI9341V screen, 16 MB flash and 8 MB PSRAM, so it appears to be the same hardware. Check the listing says touch (capacitive). |

Not the touch version: the **ES3N28P** has no touchscreen, so it cannot be used.

Boards that look similar but will **not** work without code changes:

- [Waveshare ESP32-S3-Touch-LCD-2.8](https://docs.waveshare.com/ESP32-S3-Touch-LCD-2.8): same size, but an ST7789 screen with a CST328 or CST3530 touch chip and different pins.
- [Waveshare ESP32-S3-Touch-LCD-2.8C](https://www.waveshare.com/product/iot-communication/esp32-s3-touch-lcd-2.8c.htm): 480x480 screen with a GT911 touch chip.

To use another board you need an ESP32-S3 with 16 MB flash and PSRAM, a touchscreen, and the screen, touch and backlight pins set in `src/display.h`. Screen layouts are written for 320x240.

## Using it

- Tap the left or right half of a player's area to change life by 1; hold to change faster.
- Swipe up from a player's black bar for poison, commander damage, tax, partner, turn and deck.
- The round button in the middle opens the menu. Power off from there, and turn the board back on with three quick taps.
- Open **LINK**, then **PHONES** (from the menu, or the start screen). Scan the QR code to join the board's Wi-Fi, then open `192.168.4.1`. **Home Wi-Fi** there lets the board join your network too; it remembers up to 5.

Anyone on a Wi-Fi network the board has joined can open its page and change the game, so use it on networks you trust. The board's hotspot password is made up per board.

## Build from source

Needs [PlatformIO](https://platformio.org/).

```
pio run                      # build
pio run -t upload            # build and write to the connected board
pio run -t upload --upload-port COM5   # when several boards are plugged in
python tools/make_image.py   # one file to write at address 0 (what the install page uses)
```

`python tools/make_tokens.py` rebuilds the token list (`data/tokens.tsv`) from Scryfall.

`pio run -e uidebug` adds serial commands for simulated taps and screenshots, and `pio run -e gametest -t upload` runs the rule checks on a board and prints the result over serial.

## Publishing the install page (maintainers)

Turn on GitHub Pages with source "GitHub Actions", then push a tag like `v1.0.0`. The workflow in `.github/workflows` builds the firmware, publishes the page and attaches the file to the release.

## Licence

[MIT](LICENSE)
