# FishBots

Open bot support for the game server, for Chapter 2 Season 1 (11.00) through Chapter 4 Season OG (27.11).
No paid DLL, no private branch: everything is in `Project Reboot 3.0/fishbots.h`.

## Which builds

The last build of each season is the primary target. Every other build from 11.00 to 27.11, 28.00 and 30.00, runs as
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

## Fortnite's own bot AI (26.x and up)

On 26.x the game ships Epic's complete bot AI (the "Phoebe" bots: behaviour tree, skill sets for aiming, looting,
building, movement and more). Epic's spawner for it does not work on our server, so `fishbots_native.h` builds each
bot by hand from the Phoebe spawner data:

1. `FortAthenaAISpawnerData.CreateComponentListFromClass(BP_AISpawnerData_Phoebe)` gives the component list.
2. The SpawnParams component names the controller and pawn classes; the bot is spawned with those through the
   normal `SpawnBot`, so names, teams, the kill feed, the player count and the bus work as before.
3. The skill sets go onto the controller, the abilities and items are given, and `RunBehaviorTree(BT_Phoebe)` starts
   the AI. It restarts whenever the bot gets a new pawn (after the bus).

First it asks the game's own AI spawner (`AthenaAISpawner.RequestSpawn`) for each bot, which sets the bot up exactly
like Epic does, then takes the new bot over once it exists. The hand-built steps above are used only when the spawner
can't be reached: on 26.30 a hand-built controller never gets its digested skill sets, so those bots end up ours. If
the spawner makes no bot within 10 seconds, the session uses our bots.

Our own brain stays as the fallback. A step that fails is logged (`FishBots: Fortnite's own bot AI: ...`) and that
bot is one of ours; after 3 failures the session uses only ours. If every native bot stands still for 25 seconds
after landing, they are all handed back to our brain. Turn it off with the GUI checkbox "Use Fortnite's own bot AI"
or `cheat bots native off`. The intelligence setting below only applies to our own bots for now.

Fortnite's AI can't arm itself on a client build (nothing fills its weapon slots), so on the ground our brain steps in
to find a weapon, to fight and to leave the storm (`NativeAI::Drive`); the behaviour tree does everything else.

`ai26.h` supplies two things these bots need and a client build leaves out: a navmesh, built at runtime
around the bots only (26.x, 27.11 and 28.00), and on 26.x the game's player bot service, added to the GameMode's AI services. Look for `AI26:` lines
in the server log. `-nobotnav` and `-nobotservice` on the server's command line turn each one off. Untested in game.

## Bot intelligence

The goal is bots that play like Epic's own matchmaking bots, with an option for stronger ones. Every bot gets one
skill value from 0 to 1 when it spawns, and everything it does is worked out from that value
(`Project Reboot 3.0/fishbots_skill.h`). The decision making is in `Project Reboot 3.0/fishbots_brain.h`.

| Setting | Who you get |
| --- | --- |
| Official (default) | Weak and average bots, see below. "Share of smart bots" mixes in some strong ones. |
| Smart | Every bot plays like a strong player (skill 0.7 to 1.0), with the strong group's aim and loot. |
| Custom | The old Accuracy and Reaction time sliders. |

| Group | Share | Hits | Aimed at the head | Rarest loot it takes | Skill |
| --- | --- | --- | --- | --- | --- |
| Weak | 10% | 6 to 8% | 0.5% | Rare (blue) | 0.05 to 0.15 |
| Average | 90% | 9 to 12% | 7.5% | Epic (purple) | 0.2 to 0.45 |
| Strong | Smart only | 13 to 16% | 10% | Anything | 0.7 to 1.0 |

The hit numbers are what a group should really achieve at about 20 m. Up close it's up to one and a half times that, at
50 m a bit less than half, at 80 m a fifth; snipers lose aim more slowly. Its aim is corrected with its own hits every 150 shots (kept in `%TEMP%/FishMP/aim-<version>.txt` for the next start), and the log
shows both, with the headshots ("average bots so far"). All of it is in `Tiers` in fishbots_skill.h.

Like Epic's bots, they don't fish, drive, ride animals, use vending machines, characters or reboot vans, or pick up downed
players, and they build with wood only. They pick up guns, heals, ammo and materials, and leave everything else: one of
each kind of gun, one stack of a heal.

What skill changes:

* **Seeing**: a view cone (110° for weak bots, 210° for strong ones) and sight range, hearing for enemies close by,
  and memory of where an enemy was last seen. A bot that is shot turns to whoever shot it.
* **Aim**: the view turns at a limited speed (200 to 1000 degrees a second). The first shots at a new target miss
  more and tighten as the bot settles. Each aim point is on the body or just next to it, so
  the share of hits follows the group (see above). Long bursts miss upwards, like recoil. Moving targets are harder to hit. Strong bots aim at the head more and lead
  slow projectiles (snipers, rockets).
* **Weapons**: bots from skill 0.25 up pick the weapon for the range (shotgun close, SMG or AR mid, sniper far).
  Shotguns, pistols and snipers are tapped, automatics fired in bursts that get shorter at range.
* **Aiming down sights** (26.x): bots scope in before sniper and DMR shots, and aim rifles from about 12 m and SMGs and pistols from
  15 m. Shotguns are fired from the hip. The log says whether the gun agreed ("aims down the sights of").
* **Fight movement**: holds the ideal range for the weapon in hand, strafes, jumps, and aggressive bots push the
  last place they saw an enemy.
* **Healing**: uses bandages, medkits, shields, slurps, chug jugs and fish when hurt and not shot for a few seconds.
  The item is held while it's used, and taking damage cancels it.
* **Building**: from skill 0.2 up bots may put up a wood wall towards whoever shot them; from 0.6 a ramp behind it;
  from 0.7 they ramp rush targets above them. Bots gain wood over time while they move, standing in for harvesting.
* **Storm**: better bots move into the next circle earlier and closer to its middle.
* **Drops**: bots from skill 0.5 up compare a few chests and drop where fewer other bots are heading.

Commands (operators): `cheat bots intelligence official|smart|custom`, `cheat bots smartshare 0-1`.
`cheat bots buildtest` builds a wall and a ramp in front of you the way bots do, to check they line up with the
build grid; `cheat bots grid <cell> <floor height> <wall offset>` tunes it (defaults 512 384 256).

## Skins

On 26.x bots wear skins from the game's own list for bots, if the build has it. Else battle pass skins from season 2 up to the
running season: half from the season before, 15% from the running one, the rest older. The first lobby on a version looks
through all skins to find them, a few milliseconds a frame, and remembers them in `%TEMP%/FishMP`. See `botskins26.h`;
`-nobotskins` turns it off.

## How bots move

Some builds ignore `AddMovementInput` on bot pawns (on 26.30 bots jumped in place and never walked). Bots try these in
order and keep the first one that actually moves a bot: `AddMovementInput`, `AIController.MoveToLocation` on the
navmesh, `MoveToLocation` straight at the goal, and last a swept slide with no walk animation. The log says which one
won ("FishBots: bots move with ..."), and a one-time "FishBots movement check" line records why input failed.
`cheat bots move input|path|direct|sweep` forces one.

Bots in a plain player pawn (22.40 to 25.30) start without a walking speed, because the game only fills it in for real players.
`GiveSpeeds` copies it from a player ("had no walking speed" in the log) and keeps the values in
`%TEMP%/FishMP/speeds-<version>.txt` for test matches without players, so they walk with `AddMovementInput` and their animations play.

With a navmesh a bot driven by our brain follows a path on it, opens doors in its way, and gives up on chests it can't
reach. Its view turns smoothly to where it's going, with small glances to the sides. See `fishbots_nav.h`; "FishBots paths:"
in the log counts paths found and doors opened. When there's no way to a point on a long trip, it tries nearer points and
points to the sides. When it can't walk anywhere (a roof, a cliff), it looks for an edge with a drop of at most 9 m, or
less than 20 m with full health, and hops off. Without any route it takes the free direction closest to its goal instead of walking into the wall.

Without a route bots don't walk off edges with a deeper fall than that either.

In the lobby bots walk around near where they spawned, with short stops. Fortnite's own AI does it where it can, else our brain
(`TickLobby`).

Now and then a bot on a longer trip goes to a bounce plant or launch pad that's roughly on its way (`fishbots_mobility.h`, log
lines "throws ... up" and "nothing happens").

A bot that stays within 3 m for 30 seconds without shooting (in a tree, between rocks) is walked away by our brain, and
after 60 seconds it's put at another chest (120 seconds when a player is close by). One that keeps moving but stays within 10 m is sent elsewhere
on foot after 25 seconds and put at another chest after 60 ("hasn't got further than" in the log). See `fishbots_stuck.h`. The same
file logs "walked through ..." when a bot passed something solid, and a "FishBots collision:" summary every 30 seconds.

In a fight only shots the gun really fired count as shooting. A bot without one for 25 seconds in the same area leaves the fight and
walks for 15 seconds before it looks for enemies again, unless it's hit ("leaves its fight" in the log).

Places where a bot with a route still got stuck are kept in `%TEMP%/FishMP/badspots-<version>.txt` (`badspots.h`). Once a place
came up in two matches, 26.x marks it on the navmesh as very expensive, so our brain and Fortnite's own AI walk around it when
there is another way. Our brain's roaming bots also drop routes that still cross one. Deleting the file forgets everything,
`-nobadspots` turns the avoiding off.

Bots turn before they walk off in another direction, look over their shoulder at most when shot from behind, and in a fight
sidestep instead of backing away. "FishBots walking backwards:" in the log counts what's left of it.

New goals lie roughly ahead of a bot, and it keeps to one side when it goes around something. A bot that still comes back to
the same spot three times in a short while ("paces back and forth" in the log) is sent well away by our brain.

On 26.x any bot that is held up at a closed door opens it, also while Fortnite's own AI drives it.

On 26.x every bot also makes the server load the map around it, so walls exist where no player is near
(`-nobotstreaming` turns that off).

On 26.x bots' health never reaches other players' games, so the server tells players who are out of the match the bots'
health and shield itself (`fishbots_health.h`) and our client DLL fills it in. That is what the spectator's health bar shows.

The game leaves the watched player's name on that screen empty, so our client DLL writes it there (`spectatename26.h`,
"[SpectateName]" lines in console.log).

## Where bots land

On 26.x the server only has the map loaded around players and bots. While players wait in the lobby, "scouts" hop over the
island and write down every chest and named place. Bots then land at the place with the fewest bots, and one in five at a
random chest elsewhere. If the map doesn't give its named places, the spots with the most chests are used. If the scouts
find too little, bots land around the players like before. `-nobotscout` turns this off. See `fishbots_drop.h`; the log
lists the places ("FishBots: scouts found ...").

Each bot picks its place when it boards and jumps out of the bus, in plain sight, where the bus comes closest to it. Bots
in the air are sent to every player however far away, until they land. Three bots per player stay on the bus until that
player jumps, then land at chests 40 to 120 m from them. Every 30 seconds the log lists where all bots are and how far the
nearest one is from each player.

About one in three bots thanks the bus driver. Four in five fall freely towards their place and open the glider 80 to 120 m above
it, the rest open it earlier. Fortnite's own AI opens the glider the moment it runs, so it's paused from the jump until the bot
has landed. Server log: "'s glider opened after".

## Getting past obstacles

A bot that has walked against something for 2 seconds breaks it with its pickaxe (`fishbots_smash.h`): walls, trees, rocks and
props, but not doors (it opens those), chests or things that can't be damaged. If the swings do nothing the damage is applied
directly, and after 5 seconds without any it's left alone. Log: "FishBots obstacles:" and "stops breaking".

## Kill feed

When a bot dies, `fishbots_deaths.h` fills in its player state's DeathInfo: who did it, the cause, and the tags of the gun of
the last hit. To compare what was sent with what arrived: "FishBots: kill feed:" in the server log and "[KillFeed]" in the
client's console.log.

The feed names players by account ID only, and two empty IDs count as the same player. So on 26.30 every bot gets an ID of its
own (`fishbots_id.h`), or it shows up as "Anonymous[number]". Server log: "FishBots: account ID".
The game's own bot code also turns on anonymous mode for its bots, which hides their names from every client; `Ids::ShowName`
turns it off before anything is sent ("turned off anonymous mode").

Rockets and grenades name no victim, so `fishbots_blasts.h` remembers where explosives went off and credits the closest one when
a bot loses health without a bullet hit. Server log: "was hit by an explosive of".

## Lobby fill

When the first player is in warmup, bots wait a random 50 to 60 seconds, then join one by one over 30 seconds.
The match is filled up to 100 players with at most 95 bots, so 5 places stay free for real players. With more than 5 players
in the lobby, fewer bots join. Change it with "Players to fill to" and "Max bots", for example if the server gets slow.

More bots work too, up to 500: `cheat bots cap 250`, "Max bots" in the GUI, or `-botcap=250` on the server's command line. The
match is then filled up to 5 more than that, and filling it takes longer. The game keeps team numbers in one byte, so from about 245
bots on, further ones share a team with another bot. Nobody has tested how the game or the server's speed copes with more than
95. On 11.50 to 13.40 use `-botcap`, because the game reads the number before the map loads.

The warmup timer is moved to match, and the bus starts about 3 seconds after the last bot joins. All four numbers
are in the GUI ("Fill delay min/max", "Fill duration", "Start bus when fill is done"). `cheat bots fill` skips the
delay and starts the 30 second fill right away.

## Bot names

Bots take random names from `botnames.h`: 94 real Fortnite bot names plus 1,000 made up in the same style. A name that a
player or bot in the match already has is skipped (upper and lower case count as the same).

## Settings

GUI, under "Bots (FishBots)": enable, fill lobby, players to fill to, max bots, fill timing, bot intelligence (accuracy and reaction time under Custom),
experimental builds, state logging.

In-game (operators): `cheat bots <info|on|off|fill|intelligence official/smart/custom|smartshare 0-1|accuracy 0-1|reaction seconds|target count|cap count|debug|buildtest>` and
`cheat spawnbot <amount>` to spawn bots next to you.

## Test checklist (per build)

1. Server boots and a match reaches warmup with one player.
2. 50 to 60 seconds after you join, bots trickle in over 30 seconds with names and skins, then the bus starts.
3. Bus: bots disappear, then drop from the sky over chests (log line "no skydive function" means the drop path
   needs work on that build).
4. Bots land without dying, open chests, pick up weapons, equip them.
5. Bots walk around, get unstuck, move into the circle.
6. Bots shoot at you and at each other, and take damage.
7. Killing a bot gives you the kill, shows it in the kill feed (server log: "FishBots: kill feed:") and drops its loot; the match only ends when one team is left.

## One DLL for everything (fishmp.dll)

The build produces a single DLL, `fishmp.dll` (artifact "FishMP"). It contains both game server builds and the
client console, and when injected it loads the right one:

* Server or client: `-fishmp=server` or `-fishmp=client` on the game's command line (the launcher passes it), else
  the `FISHMP_MODE` environment variable, else a guess (`-nullrhi`, or `-nosplash` with `-nosound`, means server).
  `off` in either place makes it do nothing.
* Server build: it reads the Fortnite version from the game and picks the one for before 20.00 or 20.00 and later.

It unpacks the part it needs to `%TEMP%\FishMP\` and writes `%TEMP%\FishMP\loader.log`. Inject it in place of
`reboot.dll` / `rebootS20.dll` on the server and in place of `console.dll` on clients. The separate parts stay on
each CI run for 7 days as `part-server`, `part-server-s20` and `part-console`.

The game's crash reports stay on your PC: fishmp.dll keeps the crash reporter from sending them (and the game log) to Epic, on every
version. The "Crash reports:" lines in `loader.log` say how it went.

Where the launcher gets it: every merge to master updates the `dev` prerelease (used in developer mode), and
publishing a GitHub release attaches that release's `fishmp.dll` (used otherwise).
