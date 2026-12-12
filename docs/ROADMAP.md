# Possible future features

Ideas that are not built yet, in no particular order. Nothing here is promised.

## Playing the game

Built: energy and experience counters, monarch and initiative markers, day/night, a turn timer (Settings), dice, coin and random player (in the game menu), and undo of the last change (game menu and log).

- **Number pad control.** A Bluetooth LE number pad steers an on-screen pointer; +/- change life. A first version was built but never paired with the test pad (a Havit Smart26), so it is on hold. It needs the pad's exact pairing steps and the name it shows in a phone Bluetooth scanner.
- **A sound when a turn runs out of time.** The board has a speaker amplifier (it is switched off at power-down), but no audio code exists yet, so the timer only flashes and turns red.

## Tokens and printing

- Print tokens to the Phomemo M110 (waiting for the printer to arrive).
- The token list on the phone page.
- Custom tokens saved on the board.

## Tables and phones

- A spectator view on the phone page, with a read-only link.
- Tables with more than two boards, tested properly.
- More than one gateway on a network.

## Records

- Stats per deck and per player (win rate, average game length).
- Export past games to a file or the phone page.
- Backup and restore of settings and decks.

## Updating and security

Built: updates must carry the project's signature, a board that fails to start after an update goes back to the previous version by itself, and a gateway only gives the Wi-Fi login to trackers that have its key, and a host can share its Wi-Fi with a board that joins its table once the host taps SHARE (see GATEWAY.md).

- Rewrite the public history so the old commit email no longer shows (new commits already use the GitHub "noreply" address). It changes every commit ID and the release tags, so it needs a deliberate decision.
- Update the gateway itself over Wi-Fi, signed the same way.

## The board itself

- Battery estimate in hours remaining.
- Quiet hours (a sleep schedule).
- Languages other than English.
- Light and dark themes, and a larger text option.
