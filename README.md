## IMPORTANT: WE DO NOT CURRENTLY HAVE A DISCORD SERVER, WE WILL MAKE ONE ONLY WHEN THIS PROJECT IS CLOSER TO READY

Project FISH is an experimental Fortnite private server that intends to cover versions Chapter 2 Season 1 (v11.x) to Chapter 4 Season OG (v27.x) with the original code from reboot for pre-C2 theoretically left functional.

The main addition in Project FISH over Reboot is experimental bot support. Work is currently in progress for v26.30 (C4 S4), and other versions will follow later. The bots aim to mimic the intelligence of the official Fortnite bots, with maybe higher intelligence options later.


Below are the key points about this project:

## Features

1. Everything from the original Project Reboot.
2. Experimental bot support. Work is currently in progress for v26.30 (C4 S4), and other versions will follow later. The bots aim to mimic the intelligence of the official Fortnite bots, with maybe higher intelligence options later.
3. A new fish-broker, which is made entirely to improve compatibility with Linux host/play environments.
4. Linux support via GE-Proton and [our own launcher](https://github.com/icanlevitateoff/project-fish-launcher).
5. Automatic port forwarding via UPnP, NAT-PMP and PCP, if your router and ISP support it.

## Installation

1. Clone this repository: git clone https://github.com/icanlevitateoff/Project-FISH-mp.git
2. Build the project using your preferred build tools. (Use Visual Studio 2022)
3. Run the server using the [Project FISH Launcher](https://github.com/icanlevitateoff/project-fish-launcher).
## Contributing

Contributions are welcome! Please read [CONTRIBUTING.md](CONTRIBUTING.md) before opening a pull request or issue. The short version: anything that touches gameplay must be accurate to the real game on that version.

## FAQ:
> Why Project FISH?
1) Because fishing.
2) Stupid inside joke with my friend group
> Will you support Chapter 5 and later?

Chapter 5 up to v30.00: maybe, once Chapter 4 and earlier are finished. Our focus right now is improving Chapters 2 to 4, but contributions for versions up to v30.00 are welcome.

Anything above v30.00, including Chapter 6 and later: no. Epic Games added extra checks that stop those versions from starting the way our launcher starts them. People get around this with patched executables, which we can't ship and will never officially support. We would only consider support that works with completely stock game files and doesn't bypass any of the game's protections.


> How about Chapter 1 and pre-season 1?

These versions are covered to the same extent Reboot supports them, and fixes for them will be accepted, but they are not currently a priority and as it currently stands, we don't plan to add bots for authenticity reasons. If there is significant demand from the community, we may change our stance on this.

> Will you ever support Byfron packed versions of Fortnite?

No. Unless someone commits the support, and can prove they did so in a way that is legal. This leaves support for 21.20 to 22.20 off the table for now. If you think you have a way to do this while leaving the protection intact, please open an issue before making any PRs. If we ever add support, it will likely be via a separate branch and DLL, which will not be included by default and probably will never load on Linux due to a hard block of Wine by Byfron (it won't even get to the point of injecting the DLL on Linux).

## License

This project is licensed under the BSD-3-Clause license.

---

**Note**: Project FISH is a work in progress which is evolving rapidly and further updates and enhancements are planned. Explore, experiment, and contribute to make it even better! 🚀
