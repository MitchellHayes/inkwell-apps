# Broadside for Inkwell

Sink the other fleet, on two Kindles. For [Inkwell](https://github.com/pragyaangaur/inkwell), the Linux system for jailbroken Kindle Paperwhites. You can also play against the Kindle.

| | | |
|---|---|---|
| ![Placing ships](docs/placing.png) | ![A battle](docs/battle.png) | ![The end](docs/over.png) |

## Playing over Wi-Fi

Both Kindles need this app and the same Wi-Fi network.

1. On one, tap **Host a game**.
2. On the other, tap **Join a game** and pick the first one's name. If it isn't listed, tap **Type an address**. Some routers block the broadcast it uses to be found.
3. Tap a ship to pick it up, then tap where its top or left end goes. **Turn** turns it. Tap **Ready**.
4. Tap a square to aim. Tap it again, or **Fire**, to shoot. You take one shot each.

Every move is saved. If a Kindle sleeps, restarts or loses Wi-Fi, open the app and tap **Continue**, and the link comes back by itself.

## Installing

It needs a Paperwhite 4 with Inkwell 1.9.0. In Inkwell's Terminal, or over SSH:

```sh
inkwell-apps catalogs add https://raw.githubusercontent.com/MitchellHayes/inkwell-apps/main/catalog
inkwell-apps install broadside --yes --unreviewed
```

## The network

- The host listens on TCP port 2135 and announces its name over UDP broadcast on the same port while it waits.
- Amazon's firewall blocks that, so the app lets port 2135 in from your own Wi-Fi network during a Wi-Fi game. The rules sit in a chain of their own, `INKWELL_BROADSIDE`, and go when you return to the menu, leave the app, lose Wi-Fi or sleep. After a crash they stay until the next Wi-Fi game or a reboot.
- It listens on Wi-Fi only, not on USB or any other connection.
- The link isn't encrypted, so play on a network you trust. It carries names and moves, nothing else. It never contacts the internet.
- Your fleet never leaves your Kindle until the round is over.

## Building

From the top of the repository, `./build.sh broadside` and `./test.sh broadside`. The tests need Python 3 too. They play two copies of the app against each other over real sockets, while cutting the link and restarting them at random.

- `src/battle.h` has the rules and the Kindle's own player.
- `shared/link.h`, at the top of the repository, is the link between two Kindles.
- `src/broadside.c` is the app, on Inkwell's `ui.h`.

## Tested on

Version 1.0.0, on two Paperwhite 4s over Wi-Fi: finding the host, a whole match, sleeping either Kindle mid-game, firing at a sleeping one, quitting then continuing, and the firewall closing afterwards. 1.0.1 changes only how the network opens and closes. It was tested on the same two.

MIT licensed. `LICENSES.txt` has the notices for the code built into the program. This app was written with Claude.
