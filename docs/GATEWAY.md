# The gateway

A small headless board (a Seeed XIAO ESP32-C6) that knows your home Wi-Fi login and gives it to your trackers over Bluetooth, so nobody types the password on a touch screen.

## Setting it up

1. Power the gateway. The first time, it makes a Wi-Fi hotspot called `MTG-Life-Gateway-XXXX`.
2. Join that hotspot from a phone. A page opens: pick your home Wi-Fi, type its password, save.
3. The same page shows the gateway's **key**, such as `ABCDE-FGHJK`. Write it down.
4. On each tracker open **Link**, **Phones**, **Home Wi-Fi**, tap **KEY** and type the key. Do this once per tracker; it is remembered.

Within a minute of being typed, a tracker with the right key reads the Wi-Fi login from the gateway and joins your network.

## Why a key

Without one, any device in Bluetooth range could ask the gateway for your Wi-Fi password. The gateway now sends the login sealed (AES-256-GCM) with a secret made from the key, so a device without the key sees only noise. A fake gateway can't hand a tracker a login either, because it can't seal one that opens with the tracker's key.

- A tracker with no key typed in never asks a gateway for anything.
- A tracker with the wrong key shows "The gateway refused the key" on its Wi-Fi screen.
- To change the key (for example if someone saw it), hold the BOOT button on the gateway for 3 seconds to bring the hotspot back, open the page and tap **Make a new key**. Every tracker then needs the new key.
- The key is shown only while the setup hotspot is on. The hotspot has no password, so set the gateway up when you are not in a crowd.

## Changing the network

Hold the BOOT button for 3 seconds. The hotspot comes back and the page lets you pick another network. The key stays the same.

## Sharing Wi-Fi from a table (no gateway needed)

A board with no Wi-Fi can get it from the table it joins. When it connects over Bluetooth, it asks the host for the Wi-Fi login. If the host is on Wi-Fi, a box appears on the host's screen: "Board XXXX wants to join *your network*" with **SHARE** and **NO**. Tap SHARE and the joining board gets the login and connects by itself.

- The login travels sealed with a key the two boards agree on just for that exchange, so someone listening in sees nothing. A person at the host has to approve each board.
- Only boards that have no Wi-Fi saved ask, and only once per connection. Unanswered questions disappear after a minute.
- A host on its gateway's network also tells joined boards the gateway's name (never the key), so a board on that same network shows the gateway and its router mark too.
- This works for strangers' trackers in a public place: nothing is typed anywhere and no key is needed, but the host's owner decides who gets their Wi-Fi. Use a guest network if you share it with people you don't know.
