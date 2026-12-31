# Testing a build without playing it

Start the server with `-fishtest` (the launcher's `--test` does this). It plays one match with bots only, writes what worked to
`%TEMP%\FishMP\test-<version>.json` and closes itself.

```json
{"format":1,"version":"13.40","commit":"c5a054b","finished":true,"seconds":812,
 "now":"12 bots alive, storm 800 m, 9:40 after the bus",
 "checks":[{"name":"floor_loot","state":"pass","detail":"3464 pickups, 0 of them far below the map"}]}
```

- `state` is `pass`, `fail`, `skip` (can't be seen on this version) or `wait` (not reached yet).
- `now` says what the match is doing at the moment. The file is written every 5 seconds, and the log gets the line every 30.
- `finished` stays `false` if the server crashes. `%TEMP%\FishMP\faults.txt` then says where.
- The exit code is 0 if every check passed and 10 if one failed.
- The clock runs twice as fast once the bus flies, with 60 updates a second instead of 30, so that everything moves in the same steps as in a real match. If the PC can't keep up, the clock slows down. `-fishtestspeed=1` turns that off.
- Players can't join a test match through Play.

A failed check never ends the test early: the match is played until one bot is left, or for 30 minutes of the game if it doesn't end.
If most bots never land, it goes on for 15 minutes to see the storm and the rest, and `match_ends` fails.

Two checks measure the bots against what a finished version needs (the wiki's "Version support" page). One match has too few bots
for that, so the last 7 matches of a version count together, also from older builds. Until there is enough to judge they say `skip`
with the numbers so far. They are kept in `%TEMP%\FishMP\botscore-<version>.txt`; delete it to start over.

- `bots_stuck`: 1 point for a bot that makes no real progress for a minute of the game (it stays within 10 m and neither shoots nor
  heals) or that our rescue had to move, and 1 more if it dies there. Under 0.5 points per 100 bots, over at least 600 bots.
  Once the storm circle's radius is under 30 m, nobody counts as stuck.
- `bots_accuracy`: this match's hits (earlier ones only count after a match with few shots) against how many there should be for each bot's skill and distance. At most 10% off, plus some room for luck
  that shrinks with more shots.

Then there is what belongs on the map: `vehicles`, `vending_machines`, `upgrade_benches`, `reboot_vans`, `supply_drops`,
`combat_caches`, `llamas`, `foraged_items`, `characters`, `animals`, `campfires`, `ziplines`, `gas_pumps`, `bounty_boards`,
`holo_chests`, `special_chests` (the better ones in vaults and bases), `rare_chests` (the blue ones) and `rare_ammo_boxes` (the big ones). They respect the version:

- Where the map says what belongs there, it decides. A place for a vehicle needs a vehicle, a machine needs something to sell.
- Otherwise the list in `Project Reboot 3.0/testseasons.h` decides, by version: `want` fails if the kind is missing, `none` fails if
  there is one, and `maybe` (we aren't sure) only reports what it found.
- From Chapter 4 on the map only loads around bots. If too few of them landed, what is missing is a `skip` too.

Cars, animals and other things that wait for a player to come near also come for three of the bots.

The list isn't right everywhere, because some of it comes from memory or a single wiki page. To correct a line without a new build, put
it into `%TEMP%\FishMP\test-seasons.txt` and run the test again. Lines there count before the built-in ones:

```
rare_ammo_boxes | 27.00 - 27.99 | none | 0 | Season OG (FISH)
```

Then report it, or change the line in `testseasons.h`, so that everybody gets it. Each detail names the classes that were counted.

Whether a thing works when somebody uses it isn't checked yet.

It sees numbers, not pictures: animations, sounds and whether bots look natural still need a person.

The checks are in `Project Reboot 3.0/botmatch.h`.

## With a scripted player

Start a normal server (without `-fishtest`), then a player's game with `-fishplaytest`. It joins the server on the same PC from the
main menu, plays the first minutes of a match and closes itself. The results go to `%TEMP%\FishMP\play-<version>.json`, in the same
form and with the same exit codes. The server keeps running.

It walks, jumps, swings the pickaxe, dances, jumps from the bus, lands and opens a container if one is near. `skip` is common for the
last two, because it lands where it falls and only walks in a straight line. The checks are in `Project Reboot 3.0/playtest.h`.
