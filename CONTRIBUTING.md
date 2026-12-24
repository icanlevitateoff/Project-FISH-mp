# Contributing to Project FISH

Thanks for wanting to help. Project FISH is an experimental Fortnite private server, forked from Project Reboot 3.0, that targets Chapter 2 Season 1 (v11.x) through Chapter 4 Season OG (v27.x) and adds open bot support and Linux support. This guide covers what we expect from contributions so your pull request can be reviewed and merged quickly.

## The one rule for gameplay: accuracy

**Anything that touches gameplay has to be accurate to the real game on the version it runs on.**

"Gameplay" means anything a player can see or feel in a match: movement, weapons and damage, loot pools and spawn rates, building and harvesting, storm timings and circles, the bus and drop, items and consumables, vehicles, NPCs, and bot behaviour. For all of it, the bar is "this is what Fortnite actually did on this version", not "this feels about right" or "this is more fun".

In practice that means:

- **Match the version.** v12.41, v19.10 and v26.30 are different games. A value or behaviour that is correct for one season is a bug on another. Gate version-specific code on the version (Fortnite version / engine version checks, or `ABOVE_S20` where the split applies) instead of applying it everywhere.
- **Use the game's own data first.** Values pulled from that version's game files (data tables, curve tables, playlists, blueprints and class defaults read at runtime) beat values typed in by hand. Where the server can read a value from the game, read it rather than hard-coding it.
- **Show your evidence.** In the pull request, say where the behaviour or numbers come from: the asset or table path, a dump from that build, footage or a wiki/patch-notes reference for that season. If you had to guess, say so plainly and mark the guess in the code with a `// TODO(accuracy):` comment so it can be checked later.
- **No silent "improvements".** Balance changes, quality-of-life tweaks, custom modes and other deliberate departures from the real game are welcome only as opt-in settings that are **off by default**. The default experience is the accurate one.
- **Bots follow the same rule.** The default bot mode aims to behave like Epic's official bots on that version: how they drop, loot, fight, build, heal and react to the storm. Smarter or harder bots are a planned option, but they live behind a setting and never replace the accurate default.
- **Fixing an inaccuracy is always a valid PR**, even if the inaccurate behaviour came from upstream Reboot.

Changes that don't touch gameplay (crash fixes, hooks and offsets, networking, logging, tooling, build scripts, docs) don't need gameplay evidence, but they still have to work on the versions they claim to support.

## Before you start

- **Check open issues and pull requests** to avoid duplicating work. For anything large (a new system, a refactor, a new version range), open an issue first so we can agree on the approach.
- **This project is not upstreamed.** Project FISH is its own open-source project. Contributions go to this repository's `master` branch only; please don't open pull requests from here against Project Reboot.
- **Related repositories.** Launcher issues belong in [project-fish-launcher](https://github.com/icanlevitateoff/project-fish-launcher), and backend/account issues in our [LawinServer fork](https://github.com/icanlevitateoff/LawinServer).

## Licensing and where code may come from

Project FISH is licensed under **BSD-3-Clause**. By contributing you agree your contribution is released under that licence.

- **Do not copy GPL or other copyleft code into this repository.** Projects such as PongooDev/CoreV2 (GPL-3) are fine to study for ideas, but write your own implementation; no copied or lightly edited code.
- **Do not submit leaked or proprietary Epic Games source code**, or code derived from it.
- Code from permissively licensed projects (MIT, BSD, zlib and similar) is fine if you keep its licence and credit, and note where it came from in the pull request.
- Don't commit game files, paks, or other copyrighted game assets.

## Building

The server is a Windows DLL built with **Visual Studio 2022** (MSVC, x64, Release):

1. Clone the repository: `git clone https://github.com/icanlevitateoff/Project-FISH-mp.git`
2. Open `Project Reboot 3.0.sln` and build the `Release | x64` configuration.
3. For Season 20 and later, the build needs `#define ABOVE_S20` at the top of `Project Reboot 3.0/inc.h` (CI does this automatically for the above-S20 artifact).

On Linux you can build with [msvc-wine](https://github.com/mstorsjo/msvc-wine) using `build-linux.sh`. GitHub Actions builds every pull request against `master`; please make sure it passes.

## Testing

- Test on **at least one real game build** of each version range your change affects, and list the exact build(s) you tested in the pull request (for example `26.30-CL-28688692`).
- If your change is version-specific, also check it doesn't break a version on the other side of the `ABOVE_S20` split, or say that you couldn't.
- For gameplay changes, describe what you compared against (footage, data, the real game) and what matched.
- Linux testing through the FISH launcher and GE-Proton is supported and welcome.

## Pull requests

- Keep each pull request to one focused change. Smaller PRs get reviewed faster.
- Write a clear description: what changed, why, which versions it affects, how you tested it, and (for gameplay) your accuracy evidence.
- Follow the style of the surrounding code. Avoid unrelated reformatting, renames or file moves in the same PR.
- Don't commit build output, local configs, logs or personal paths.
- Be prepared to adjust your change after review. Accuracy questions are not personal; they're the core standard of the project.

## Reporting bugs

Open an issue with:

- the game version and build (CL number),
- whether you host on Windows or Linux (and the launcher version),
- what you expected, especially what the real game does on that version, and what happened instead,
- steps to reproduce, and any server/client logs or crash dumps.

## Code of conduct

Be respectful and constructive. Harassment, personal attacks and spam aren't tolerated, and maintainers may remove comments or contributors that ignore this.
