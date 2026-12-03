# Better Twisters

A Phantom Dust (PC) mod that replaces **Twister, Whirlwind and Tornado** with versions that:
- **break debris** in their path instead of being held back by it;
- **keep moving under a roof or ceiling** instead of stopping at its edge.

No skills are added: the three skills keep their places (and your arsenals keep them). In game their description reads
"[Move] Breaks debris, moves under roofs."

The mod has two parts, and needs both:
- `skills/better-twisters.sp4`, a skill pack (SkillEditor's format) that replaces the three skills;
- `plugins/wind_breaks_debris.dll`, a PDPL plugin that gives them their new behaviour. A skill's data only says which
  of the game's bullet behaviours it uses; what that behaviour does is the game's code, so the plugin changes it, for
  the pack's three skills only.

## Install
In Phantom Dust Rebirth, open the Mods list (multiplayer menu), turn on **Better Twisters** and restart the game:
the mod loader downloads it, loads the plugin at the next start, and puts the skill pack in once the game has loaded
its skill data. Everyone in a lobby needs it: it changes matches. It has a plugin, so a game
started without it needs a restart before it can join such a lobby.

## How it works
These three skills are the only ones using the game's bullet behaviour 10 (skill records 111, 112 and 311). Each frame
that behaviour moves the shot, finds the ground under it, and casts straight up from the ground to the shot's height. If
the cast hits anything, the shot goes back where it was. Debris it runs into and a roof lower than the shot both stop it
that way.

- **Debris:** that cast uses a stage query without a collision tag, so debris never knows it was hit. The plugin makes
  it use the query ordinary shots use, tagged as a player bullet, which is what makes debris react (only on the PC that
  decides hits, the same rule the game uses for ordinary shots).
- **Roofs:** casting up from inside something solid leaves through its top, a surface facing up; a roof above the shot
  faces down at it. The plugin counts a hit on a downward-facing surface as no hit, so the shot moves on under the roof.
  Walls and debris still stop it.
- **Low debris (trash):** before that cast the twister looks for ground from 7.5 units above it to 7.5 below and
  takes the highest floor it finds, so a piece lower than that is simply stepped onto and never hit. The plugin adds a
  few casts along the twister's move each frame, at heights up to 6 units above the ground and tagged as a player bullet, so those
  pieces are hit as an ordinary shot would hit them. The twister still glides over them as before.

The plugin does this only for a shot whose skill's description has "Breaks debris" in it, which only the pack's
versions do. With the pack out (the mod turned off in the Mods list), the three skills are the game's own again and
behave as before.

Details and addresses are in `src/wind_breaks_debris.c`; the pack is made by `pack/make_pack.py`.

Game version: PDUWP.exe 1.3.25854.2. On another version the plugin checks the code it patches first and, if it doesn't
match, changes nothing and says so in its log, `LocalState\pdnet\better-twisters.log` (PDPL keeps no plugin output).

## Build
- `py pack\make_pack.py <game>\Assets\Data\gstorage\gsdata_en.dat` remakes `skills/better-twisters.sp4` from the game's
  own skill data (the three records, with the new description). Only needed to change the pack.
- `powershell -File build.ps1` (needs Visual Studio's C++ tools) builds the plugin and prints the zip and the `sha256`
  line for a release.
