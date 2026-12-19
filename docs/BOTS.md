# FishBots

Open bot support for the game server, for Chapter 2 Season 1 (11.00) through Chapter 4 Season OG (27.11).
No paid DLL, no private branch: everything is in `Project Reboot 3.0/fishbots.h`.

## Which builds

The last build of each season is the primary target. Every other build from 11.00 to 27.11 runs as
experimental (turn that off with "Allow experimental builds" in the GUI). Builds below 11.00 keep the old
`spawnbot` behaviour.

| Chapter | Primary builds |
| --- | --- |
| Chapter 2 | 11.50, 12.61, 13.40, 14.60, 15.50, 16.50, 17.50, 18.40 |
| Chapter 3 | 19.40, 20.40, 21.51, 22.40 |
| Chapter 4 | 23.50, 24.40, 25.30, 26.30, 27.11 (Season OG) |

Builds from 20.00 up need the server compiled with `#define ABOVE_S20` (the `aboveS20` branch does this).

## How bots work

* Each bot is a normal Battle Royale pawn possessed by `FortAthenaAIBotController`. An AI controller is needed
  because on a dedicated server only a locally controlled pawn runs its own movement; a player controller with no
  client never moves.
* Each bot has a state machine run from the server tick: warmup, bus, skydive, loot, roam, fight, dead.
* Every engine call goes through reflection (`FishBots::FnCall` looks parameters up by name), so the same code
  works with the float vectors of Chapter 2 and the double vectors of Chapter 3 and 4, with no per-build offsets.
* Bots are added to `GameMode.AliveBots` so the match doesn't end while they're alive, and they count towards
  players left. When a bot dies, whoever hit it last gets the kill and its inventory drops as pickups.
* Bots ride the bus hidden, jump at a random time over a random chest, loot chests and floor loot near them,
  roam towards the next storm circle, and fight anyone on another team they can see, in bursts, with aim error.

## Lobby fill

When the first player is in warmup, bots wait a random 50 to 60 seconds, then join one by one over 30 seconds.
The warmup timer is moved to match, and the bus starts about 3 seconds after the last bot joins. All four numbers
are in the GUI ("Fill delay min/max", "Fill duration", "Start bus when fill is done"). `cheat bots fill` skips the
delay and starts the 30 second fill right away.

## Settings

GUI, under "Bots (FishBots)": enable, fill lobby, players to fill to, max bots, fill timing, accuracy, reaction time,
experimental builds, state logging.

In-game (operators): `cheat bots <info|on|off|fill|accuracy 0-1|reaction seconds|target count|debug>` and
`cheat spawnbot <amount>` to spawn bots next to you.

## Test checklist (per build)

1. Server boots and a match reaches warmup with one player.
2. 50 to 60 seconds after you join, bots trickle in over 30 seconds with names and skins, then the bus starts.
3. Bus: bots disappear, then drop from the sky over chests (log line "no skydive function" means the drop path
   needs work on that build).
4. Bots land without dying, open chests, pick up weapons, equip them.
5. Bots walk around, get unstuck, move into the circle.
6. Bots shoot at you and at each other, and take damage.
7. Killing a bot gives you the kill and drops its loot; the match only ends when one team is left.

## One DLL for every build (fishmp.dll)

The build also produces `fishmp.dll` (artifact "FishMP"). It contains both server builds and, when injected,
reads the Fortnite version from the game and loads the right one (before 20.00 or 20.00 and later). It unpacks the
server to `%TEMP%\FishMP\` and writes `%TEMP%\FishMP\loader.log`. Use it in place of `reboot.dll` / `rebootS20.dll`.
