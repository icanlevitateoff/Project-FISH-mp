# Testing a build without playing it

Start the server with `-fishtest` (the launcher's `--test` does this). It plays one match with bots only, writes what worked to
`%TEMP%\FishMP\test-<version>.json` and closes itself.

```json
{"format":1,"version":"13.40","commit":"c5a054b","finished":true,"seconds":812,
 "checks":[{"name":"floor_loot","state":"pass","detail":"3464 pickups, 0 of them far below the map"}]}
```

- `state` is `pass`, `fail`, `skip` (can't be seen on this version) or `wait` (not reached yet).
- `finished` stays `false` if the server crashes. `%TEMP%\FishMP\faults.txt` then says where.
- The exit code is 0 if every check passed and 10 if one failed.
- The clock runs twice as fast once the bus flies. `-fishtestspeed=1` turns that off.
- Players can't join a test match through Play.

It sees numbers, not pictures: animations, sounds and whether bots look natural still need a person.

The checks are in `Project Reboot 3.0/botmatch.h`.
