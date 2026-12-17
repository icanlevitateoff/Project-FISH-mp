The build copies the two game server DLLs here before compiling the loader:

* `server.dll`: Project Reboot 3.0 built normally (Fortnite before 20.00)
* `server-s20.dll`: Project Reboot 3.0 built with `/p:AboveS20=TRUE` (Fortnite 20.00 and later)

See `.github/workflows/msbuild.yml`. These files are not committed.
