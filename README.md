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
