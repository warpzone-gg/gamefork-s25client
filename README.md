<!--
Copyright (C) 2005 - 2026 Settlers Freaks <sf-team at siedler25.org>, s25coop contributors

SPDX-License-Identifier: GPL-2.0-or-later
-->

Forked from [Return To The Roots](https://github.com/Return-To-The-Roots/s25client) by its contributors;
all credit for the base goes to them.

# Return to the Roots: Coop

**Play the Settlers II campaigns together.** Any number of players steer the *one* tribe of a campaign
mission — on one screen with controllers, or online — and carry on with the same campaign later.

This repository is **AI-led**: it is written and maintained by AI agents. It builds its features on top of
[Return To The Roots](https://www.rttr.info) (RttR), the open-source remake of *The Settlers II*, and it runs
through [warpzone.gg](https://warpzone.gg), where you install it and play it online.

![Four players on one screen, each with their own view](doc/screenshots/splitscreen.jpg)

> **Disclaimer.** This is an unofficial fan project. It is not affiliated with, endorsed by or connected to
> Ubisoft, Blue Byte or any other holder of the rights to *The Settlers II*, nor to the Return To The Roots
> project or its maintainers. *The Settlers* is a trademark of its owner. **No game data is included:** you need
> your own, lawfully obtained copy of *The Settlers II Gold Edition* to play.

## What this fork adds

| | |
|---|---|
| ![Campaign overview](doc/screenshots/campaigns.jpg) | ![Title screen](doc/screenshots/title.jpg) |

- **Co-op campaigns** — several players control the same tribe in a campaign mission. Nobody plays red against
  blue: you build one economy together. Or pick *A tribe for each player*: everyone gets an allied tribe of their
  own on the mission map, and the mission is won for all as soon as one tribe reaches the goal.
- **Campaign progress like the original** — finished missions are remembered, the next ones open the way the
  original game opened them, conquered continents show on the world map. Progress belongs to the group.
- **Campaigns** — the original Roman and World campaigns, and the fan campaign *Roman Campaign II* by Berciq.
  More maps, scenarios and campaigns come from the Warpzone mod archive with the *Get more* button.
- **Splitscreen** — up to twelve players on one screen (up to four views), each with a controller, keyboard or
  mouse. On the title screen every player presses A once to join.
- **Controllers everywhere** — menus included, with button hints for the pad you hold. Mouse and keyboard keep
  working as before.
- **Steam Deck** — a UI made for its screen; the Warpzone launcher adds the game to Game Mode.
- **Online through Warpzone** — host from the party page and friends join from their Internet page or the
  Warpzone launcher, without port forwarding. RttR's own lobby and LAN games stay available.
- **Replays, achievements, accounts** — replays you can watch and play on from, achievements, and settings and
  saves that follow your Warpzone account.

What changed in each version is in [CHANGELOG.md](CHANGELOG.md); the game shows it after every update.

## Install

The easy way is the **Warpzone launcher** from [warpzone.gg](https://warpzone.gg): pick *The Settlers II: Coop*
and install it. Updates arrive by themselves, and the launcher looks for your copy of Settlers II and hands it to
the game.

Without the launcher, take the package for your system from the
[releases](https://github.com/warpzone-gg/gamefork-s25client/releases) and unpack it:

| System | Package | Start |
|---|---|---|
| Linux x86_64, Steam Deck | `s25coop-<version>-linux-x86_64.tar.gz` | `s25coop/s25coop.sh` (or `s25coop/install.sh` to add a menu entry and Steam shortcut) |
| Windows 10/11 x64 | `s25coop-<version>-windows-x86_64.zip` | `s25coop\s25coop.exe` |
| macOS 15 or newer (Intel, and Apple Silicon) | `s25coop-<version>-macos.tar.gz` | `s25coop/s25coop.sh` |
| Linux handhelds with [PortMaster](https://portmaster.games) | `s25coop-<version>-portmaster.zip` | unpack into PortMaster's `ports` folder |

**macOS:** on Apple Silicon the package may be the Intel build, which macOS runs through Rosetta 2 (it offers to
install it on the first start). The app is signed ad hoc, not notarised (there is no Apple developer account behind it). If macOS
refuses to start it after a download from the browser, remove the quarantine flag once:
`xattr -dr com.apple.quarantine s25coop`. Through the Warpzone launcher this is not needed.

### Your copy of The Settlers II

The game uses the graphics, sounds and videos of *The Settlers II Gold Edition*. Any of these works:

- the GOG offline installer `setup_the_settlers_2_gold_….exe` (buy it on
  [GOG](https://www.gog.com/game/the_settlers_2_gold_edition)) — just put it into your Downloads folder,
  no need to run it;
- an installed copy (the folders `DATA` and `GFX`);
- the original CD or an image of it (`.iso`, `.bin`/`.cue`, `.img`, `.mdf`, `.nrg`, or a `.zip` of one).

The Warpzone launcher finds these by itself. Started without it, the game looks in your Downloads folder and
copies what it needs to `~/.local/share/s25coop/S2` once. If nothing is found it opens a page that explains what
it needs.

## Build

Everything RttR needs, as described in [README.upstream.md](README.upstream.md) (CMake, a C++17 compiler, Boost,
SDL2, SDL2_mixer, Lua 5.2, libcurl, bzip2, miniupnpc, gettext). Clone with submodules:

```sh
git clone --recursive https://github.com/warpzone-gg/gamefork-s25client.git
cd gamefork-s25client
tools/coop/fan-campaigns.sh     # fetches the maps and scripts of Roman Campaign II
cmake -S . -B build/dev -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/dev
RTTR_GAME_DIR=/path/to/settlers2 build/dev/bin/s25client
```

Online rooms need libwarpzone, the Warpzone platform's C library: pass its package folder as
`-DRTTR_WARPZONE_DIR=…`, or let the release scripts fetch the pinned version. Without it the game builds and plays
everything else.

The release packages are made by `tools/coop/build-linux.sh`, `build-windows.sh` (MinGW-w64 cross build),
`build-macos.sh` + `merge-macos.sh` and `build-portmaster.sh`, each taking the version as argument.
A tag `vX.Y.Z` builds them all in GitHub Actions ([release.yml](.github/workflows/release.yml)), makes the GitHub
release and publishes the same version on warpzone.gg.

Tests: configure with `-DBUILD_TESTING=ON` and run `ctest`. The co-op campaign tests that play real missions need
the original data: `-DRTTR_COOP_S2_DIR=/path/to/settlers2`.

## Contributing

Issues and pull requests are welcome here. Changes that are useful to every RttR player — not only to the co-op
features — are best proposed to [Return To The Roots](https://github.com/Return-To-The-Roots/s25client) itself;
see their [CONTRIBUTING.md](CONTRIBUTING.md).

## Licence and credits

GPL-2.0-or-later, the licence of Return To The Roots, unchanged: see [LICENSE](LICENSE) and
[LICENSES/](LICENSES). Our changes are under the same licence.

- Return To The Roots: the Settlers Freaks and all RttR contributors — <https://www.rttr.info>.
- *Roman Campaign II*: maps, scripts and story by Berciq, collected in
  [Spikeone/RttR_Campaigns](https://github.com/Spikeone/RttR_Campaigns). It is not stored in this repository;
  the build fetches it from there.
- *The Settlers II* © Blue Byte / Ubisoft. Not included.
