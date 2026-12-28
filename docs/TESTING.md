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
- The clock runs twice as fast once the bus flies. `-fishtestspeed=1` turns that off.
- Players can't join a test match through Play.

It sees numbers, not pictures: animations, sounds and whether bots look natural still need a person.

The checks are in `Project Reboot 3.0/botmatch.h`.

## With a scripted player

Start a normal server (without `-fishtest`), then a player's game with `-fishplaytest`. It joins the server on the same PC from the
main menu, plays the first minutes of a match and closes itself. The results go to `%TEMP%\FishMP\play-<version>.json`, in the same
form and with the same exit codes. The server keeps running.

It walks, jumps, swings the pickaxe, dances, jumps from the bus, lands and opens a container if one is near. `skip` is common for the
last two, because it lands where it falls and only walks in a straight line. The checks are in `Project Reboot 3.0/playtest.h`.
