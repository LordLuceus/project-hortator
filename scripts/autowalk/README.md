# Test autowalk in OpenMW

Run these commands from the repository root with Python 3.9 or later. Build the engine once with
`build_dev.bat` after installing the harness. Adding or editing JSON files requires no rebuild.

```powershell
python scripts/test_autowalk.py scripts/autowalk/balmora-guild.json
python scripts/test_autowalk.py --visible --repeat 2 scripts/autowalk/bank-exit.json
```

The Balmora and Buckmoth examples use Morrowind content. The bank, shack, Salvani Manor and Ebon Tower
routes require Tamriel Rebuilt. The `salvani-manor.json` test must reach Bol Salvani and open dialogue
from the manor entrance. The `shack-chest-*` routes check activation and immediate arrival through open
shelving. The `buckmoth-chest-*` routes check a different bookcase from near and far.
The [MW-19 collision comparison](mw19/README.md) includes the Arkngthand descent, two return starts and
the bank return from Renee. Those routes need additional setup and are outside the example list below.
The [extended collision suite](collision/README.md) compares all six setups in five ancestral tombs
including Andrano, Addamasartus cave, two staircases, a bridge and a cross-country walk. Its runner supplies
the character, cleared dungeons and collision settings in disposable profiles.
The [crossing tests](crossings/README.md) cover consent, changes to spells, and both
land and underwater destinations. The [exploration runner](EXPLORATION.md)
uses a local game log or plugin list to sample outdoor and indoor journeys. It tests
nearby starting points, restarts along the way, uphill returns and approaches to
plants and containers. It compares outcomes across builds.

Pass multiple files to run them in order. To run every example in PowerShell, use

```powershell
$routes = (Get-ChildItem scripts/autowalk/*.json).FullName
python scripts/test_autowalk.py @routes
```

The runner uses `MSVC2022_64/RelWithDebInfo/openmw.exe` by default. Use `--engine PATH` for another
build that includes this harness. Each attempt starts a new game with your configured content and
a separate directory for settings, saves, logs, Lua storage and navigation data. It requires a working
graphical session. On Windows the runner requests a hidden window unless you pass `--visible`.
Game audio and Hortator speech are off during tests. Leave movement controls alone during visible runs.

## Keyed doors

Run `python scripts/autowalk/doors/run.py --cases bank keyless` with Tamriel Rebuilt.
The bank tests use the same locked cell with and without a key assigned in the disposable profile.
For the full suite, run `python scripts/autowalk/doors/run.py --guild "path/to/plugin/folder"`
with the directory containing `Barristers Guild OE Questline.esp`. Omit `--guild` if already enabled.
The fixture enables Varadrin and checks dialogue through his locked cell, wrong and missing keys,
loss of the key on approach, a trap, a script veto and an unlocked passage past matching doors.
The runner compares the exact blocking reference and English announcements in the log.
Profiles are under `build-autowalk/keys-*`.

## Add a route

Copy an example. For `cell` use a name accepted by OpenMW's `--start`, or an exterior
grid pair such as `"-2,1"` without spaces. Use world coordinates in engine units for
`start` and `target`. The `start` values in an existing `[a11y] autowalk repath` log entry give a player
position. For a door or object use the reference's placement coordinates from the editor or plugin.
The log's `rawEnd` can be a point on the mesh, far from that placement.

```json
{
  "cell": "Old Ebonheart, Briricca Private Bank",
  "start": [3448.55, 2993.57, 15361],
  "kind": "door",
  "record": "in_c_door_wood_square",
  "target": [2640.69, 3068.87, 15104.2],
  "timeout": 60,
  "tolerance": 2
}
```

- **door** selects a door. **object** also accepts NPCs and other enabled references.
  Exactly one reference in the player's interior or the currently loaded exterior cells must match
  the authored position within `tolerance` (default 2 units). The optional `record` narrows the search by base record ID.
  Arrival must put the player within the scanner's activation range. The runner does not activate the target.
  For `object`, set `expect` to `in-place` to require arrival on the starting frame, before any movement.
  For an authored door exit, set `"doorExit": true`. The character must settle on the ground within
  32 horizontal units, up to 256 units below or 16 units above the exit. A different start is an
  `invalid-exit` setup failure. Other routes keep the normal 64-unit limit in three dimensions.
- **point** walks to exact waypoint coordinates. Omit `record`. Arrival must also fall within
  `tolerance` (default 64 units) in three dimensions. Tolerance checks the outcome without changing steering.
- **nearby** uses a saved position like Mark or Back. Omit `record`. The harness checks that
  the final height is within 48 units of the stored Z. The horizontal check uses `tolerance`
  (default 64 units), so a route can allow an offset approach without accepting another floor.
  See the [stacked-floor tests](collision/README.md#waypoints-and-road-checkpoints).
- **map** uses the settled player's elevation as a placeholder, like a map note or a discovered location.
  Arrival checks horizontal distance against `tolerance` (default 64 units). Omit `record`.
- **road** takes an exterior road tile centre, with X and Y each 256 units past a multiple of 512.
  The harness gets the terrain height there and checks arrival against the scanner's road checkpoint
  radius (384 units). Omit `record`. The collision tests include a [blocked centre](collision/README.md#waypoints-and-road-checkpoints).
- **talk** walks to an NPC and attempts scanner activation from the actual arrival position.
  For a target in a neighboring exterior cell, see the [Vivec descent cases](collision/README.md#vivec-descent).
  Dialogue must open before the overall timeout. The Accius and Marlena routes start at the bank
  entrance and test conversation across the counter. The Renee route tests crossing the counter,
  walking downstairs and opening dialogue. A running jump can clear the closed Bar Door. A smaller
  collision mesh can allow a direct walk when the Bar Door is open.
- **toggle** checks a scripted Bar Door from a stationary position. The scanner must read it as closed,
  activate it, observe it open, activate it again and observe it closed before the timeout.
- **activate** attempts scanner activation from the settled start without walking. It selects a reference
  like `object`. For NPCs the dialogue window must open within `timeout`. For other targets the scanner
  must dispatch activation, even if a lock prevents opening. Set `expect` to `blocked` to require a
  solid obstruction within activation range or `out-of-reach` to require a distance refusal.
  The `bank-activate-*.json` examples cover a jail door from
  two floors and conversation across a counter.
- **crossings** is an optional list of responses, for example `["confirm", "cancel"]`. The harness
  waits a second before each response. With no remaining response it stops at the prompt with
  `confirmation-required`. Use `cancelled` to expect Escape. The crossing suite also uses `repeat`
  (held Shift + Enter and then Home for full details), `move` (displace the player before confirming) and `reselect`
  (press Shift + Enter with a different scanner selection). For stale-plan tests only, `advance`
  releases the crossing pause so a timed fixture can change the world before confirmation.
  Start the list with `direct` to request a single local crossing with Alt + Shift + Enter.
  When the warning offers a walk around the crossing, `walk-around` presses Escape followed
  by Shift + Enter to try that route.
  The test actions `delay` and `long-delay` confirm and hold the dry approach for ten and
  25 seconds respectively while spell time runs. Use them to test the check before takeoff.
  Use `interrupt` after `confirm` to send the bound forward key during a submerged dive
  or while falling. After an interruption in the air, the test follows the fall through
  impact to check that releasing control does not prevent damage.
  Use `hud` after `confirm` to open the accessible HUD during a swim, wait three seconds,
  move down one row and close it. A low-health pause on a long detour uses the same
  list of responses. A queued `confirm` can therefore continue into combat.
  For a pause before movement while map data loads, use `map-cancel` to press Escape or
  `map-hud` to open the HUD, wait two seconds, move down a row and close it. The test
  checks that closing the HUD leaves the map pause in place. Ordinary map waits
  need no response.
- **measureReturn** is optional for a submerged object or door in open water.
  When true, the test first requires arrival in activation range, underwater, with
  auto-walk off and movement released. It then simulates looking up and swimming
  forward. The arrival trace ends at the target. The log records the time back
  to air, minimum breath and final health. Include the ascent in the timeout.
- **expect** defaults to `pass`. For walking routes, `unreachable` requires a route refusal before moving.
  Use `safe-stop` when a replan fails after movement or when recovery finds no safe move or exit from water.
  Use `death` for lethal damage and `stopped` for a single crossing that ends short of the target.
  A missing reference, generic stall or timeout fails both checks. The collision suite checks the trace
  for damage and other hazards independently. The locked room and locked cell examples test refusal
  to cross a locked door. The jail door itself must remain approachable.
- **timeout** limits walking or waiting for dialogue in seconds (default 60, maximum 3600). A separate wall-clock
  limit of 90 seconds plus twice the timeout covers startup, menus, hangs and shutdown.

The runner sets `OPENMW_AUTOWALK_TEST=1` only for the child process. A normal test uses a fresh
skip-menu start. After two gameplay seconds it places the player and waits three more seconds
for physics to settle. It fails with `start-drift` if the player moved over 64 units.
The harness starts the scanner's autowalker or activates the object. Crossing decisions use
the scanner's key handler.

To keep a saved character's position, stats and quest state, use
`python scripts/test_autowalk.py --replay PATH_TO_SAVE.omwsave scripts/autowalk/crossings/broken-broadsword.json`.
The runner copies the save into each disposable profile. The engine accepts only that profile's
`replay.omwsave` in test mode and still rejects startup scripts. It skips placement, lets the world
run for three seconds and checks the start against the JSON. Timed effects and combat can progress.
The original save is untouched. The profile contains a copy of it, so review the files before sharing.

## Read the results

The runner prints the run directory under `build-autowalk/` (override with `--output PATH`).
It leaves each profile there for inspection. Old run directories can be removed when no longer needed.

- `summary.json` contains each route's expected and actual status, elapsed seconds after settling and engine exit code.
- Each profile contains the submitted `route.json`, `result.txt`, `openmw.log`, `process.log` and
  `trace.csv` with samples every 0.1 seconds on the ground, every 0.025 seconds in the air (subject to
  the frame rate) and at completion. The trace also records each change in ground contact, swimming or
  submersion. A jump input starts two seconds of sampling every frame so the trace shows the actual
  takeoff, landing and runout. It records position,
  walk activity, arrival, ground contact, swimming, submersion, health, fatigue, breath remaining,
  jump input, forward and sideways movement, yaw, requested run (`run`), actual stance (`running`)
  and requested yaw change (`turn`). The `loading` column marks a wait for more map data
  while paused. The `prompt` column starts when a crossing or combat decision is
  announced. Check the game log to distinguish them. After a safety arrest the harness waits a quarter second and
  samples again to check where the player settled.
- `missing-target` or `ambiguous-target` means the selector needs adjustment. `stopped` means the walk
  ended without arrival. `out-of-reach` or `outside-tolerance` means the independent arrival check failed.
  `wrong-level` means the walker reported arrival at a saved position outside the allowed height range.
  `no-dialogue` means NPC activation was dispatched but dialogue did not open.
  `timeout` is a walk deadline. `process-timeout` means the game did not exit within the wall-clock limit.
  An unexpected dialogue or menu that stays open for a second during a walk ends the test with
  `dialogue-opened` or `menu-opened`. The harness leaves the choice untouched.

Exit code 0 requires every route to match its expected result and every engine process to exit cleanly. A failed run returns 1.
Invalid arguments or route files return 2 before any game starts.
