# Installing the MTG Life Tracker

This puts the tracker software ("firmware") on your board. You don't need to install anything or know how to program. It takes about five minutes.

## What you need

- A supported board: the **ES3C28P** (ESP32-S3 with a 2.8" touchscreen) or the **Elecrow CrowPanel 3.5" V2.2**. The CrowPanel has no battery sensing: a battery powers it and charges over USB, but the screen shows no percentage and gives no low battery warning. See the [README](../README.md#boards-that-should-work) for links to compatible boards.
- A **USB cable that carries data**. Some cables only charge; if the computer doesn't see the board, try another cable.
- A computer with **Google Chrome or Microsoft Edge**. Firefox and Safari can't do this.

## Install

1. Open the install page: **https://badatautomation.github.io/MTG_Life/**
2. Plug the board into the computer.
3. Click **Install on my board**.
4. A list of ports appears. Choose the one that mentions **USB JTAG/serial** (or "ESP32-S3"). If you're not sure which, unplug the board, open the list again, and see which entry disappears.
5. Click **Install**, tick **Erase device** if it asks, and confirm.
6. Wait about a minute. Don't unplug the board while the bar is moving.
7. When it says **Installation complete**, the board restarts by itself and shows the mode screen.

> **This replaces everything on the board**, including the software it came with, and erases saved data. If you might want the original back, save it first (see "Going back" below).

## First start

1. Choose a mode (Commander, Standard, and so on), the number of players and the starting life. The usual life for the mode is marked.
2. To use a phone or tablet, tap **LINK**, then **PHONES**. Scan the QR code to join the board's Wi-Fi, then open the address shown (`192.168.4.1`). Each board makes its own Wi-Fi password.
3. To use your home Wi-Fi as well, tap **HOME WI-FI** on that screen, choose your network and type the password. The board remembers up to 5 networks and shows the address to open from a phone on that Wi-Fi.
4. Turn the board off from the menu (the round button in the middle, then **POWER OFF**). Turn it back on with **three quick taps** on the screen. If the screen gets bumped in a bag, change **TURN ON WITH** in **SETTINGS** to **BOOT BUTTON**; then only that button turns it on, or to **EITHER** to use the button or three taps.

## If something goes wrong

**The port list is empty, or the board isn't in it**
- Try a different USB cable and a different USB port.
- Put the board in download mode: hold the **BOOT** button (if your board has one), tap **RESET**, then let go of BOOT. Click Install again.
- On Windows, if the board still doesn't appear, install the [CP210x or CH340 driver](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/establish-serial-connection.html) your board uses and plug it in again. Boards with the chip's own USB port usually need no driver.
- The port can only be used by one program at a time. Close any serial monitor or other flashing tool.

**"Failed to connect" or the install stops partway**
- Unplug the board, plug it in again, and retry. If it keeps failing, use the download-mode steps above.

**The install finished but the screen stays blank or garbled**
- Press **RESET**, or unplug and replug the board.
- Check that your board is the supported model. A different screen or touch chip needs its pins changed and the project built from source.

**The page says it can't install**
- Open it in Chrome or Edge on a computer, not a phone, and over `https`.

## Updating

### Over Wi-Fi (no cable)

Your board keeps its decks, game history and settings. It needs to be on your home Wi-Fi first (on the board: **Settings, Phones, Home Wi-Fi**).

- **From the board:** open the **SETTINGS** tab, press **UPDATE**, then **CHECK**. If there is a newer version, press **INSTALL**. The board downloads it, installs it and restarts by itself. Leave it on and plugged in until it comes back.
- **From a phone or computer:** download `mtg-life-app.bin` (`mtg-life-app-crowpanel35.bin` for the CrowPanel) from the [releases page](https://github.com/BadAtAutomation/MTG_Life/releases), open the board's web page, tap **Menu**, then **Update firmware**, choose the file and send it. Boards only install updates signed by the project, so a file that was edited or built by someone else is refused. If a new version fails to start, the board goes back to the previous one by itself.

Boards installed before this feature existed need one cable or web-installer update first (below). After that, updates work over Wi-Fi.

### With the install page

Open the install page again and install the newer version the same way. Tick **Erase device** if you want a clean start; leave it off to keep saved decks and game history where possible. If something behaves oddly after an update, erase and install again.

## Going back to the original software

Do this **before** installing, while the board still has its original software. You need Python and a one-time `pip install esptool`.

Save it (replace `COM5` with your board's port, such as `/dev/ttyACM0` on Linux):

```
esptool.py --chip esp32s3 -p COM5 -b 460800 read_flash 0x0 0x1000000 original.bin
```

Keep `original.bin` somewhere safe. To go back:

```
esptool.py --chip esp32s3 -p COM5 -b 460800 write_flash 0x0 original.bin
```

This writes the whole 16 MB of flash and takes about 40 seconds. It only works for a board with 16 MB of flash, such as the ES3C28P. The CrowPanel 3.5" has 8 MB: save it with `esptool.py -p COM5 -b 460800 read_flash 0x0 ALL original.bin` and restore it with `esptool.py -p COM5 write_flash 0x0 original.bin`.

## Building it yourself

If you'd rather build from the source code, or use a different board, see "Build from source" in the README.
