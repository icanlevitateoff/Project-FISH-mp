The build copies three DLLs here before compiling fishmp.dll:

* `server.dll`: Project Reboot 3.0 built normally (game server, Fortnite before 20.00)
* `server-s20.dll`: Project Reboot 3.0 built with `/p:AboveS20=TRUE` (game server, Fortnite 20.00 and later)
* `console.dll`: Project Reboot 3.0 built with `/p:ClientOnly=TRUE` (console unlocker for players' clients)

See `.github/workflows/msbuild.yml`. These files are not committed.
