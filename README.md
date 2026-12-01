# Wind Breaks Debris

A Phantom Dust (PC) mod: **Twister, Whirlwind and Tornado break debris in their path** instead of being held back by it.
It is a PDPL plugin (`plugins/wind_breaks_debris.dll`), loaded by the game's mod loader at start.

## Install
Put `wind-breaks-debris-<version>.zip` in `LocalState\pdnet\mods` (copy it there), turn it on in the Mods list and
restart the game (plugins load at start). Everyone in a lobby needs it: it changes matches (`"online": "match"`).

## How it works
These three skills are the only ones using the game's bullet behaviour 10 (skill records 111, 112 and 311). Each frame
that behaviour moves the shot along the ground and casts from its last position to the new one; on a hit it puts the
shot back, so the shot waits behind whatever it hit. That cast uses a stage query without a collision tag, so debris
never knows it was hit.

Ordinary shots cast with the game's other stage query, the one tagged as a player bullet, which is what makes debris
react. The plugin points behaviour 10's movement cast at that one (only for these three skills, and only on the PC that
decides hits, the same rule the game uses for ordinary shots). Walls still stop the shot. Details and addresses are in
`src/wind_breaks_debris.c`.

Game version: PDUWP.exe 1.3.25854.2. On another version the plugin checks the code it patches first and, if it doesn't
match, changes nothing and says so in `pdpl.log`.

## Build
`powershell -File build.ps1` (needs Visual Studio's C++ tools). It prints the zip and the `sha256` line for a release.
