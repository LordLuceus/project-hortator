# Test autowalk in OpenMW

Run these commands from the repository root with Python 3.9 or later. Build the engine once with
`build_dev.bat` after installing the harness. Adding or editing JSON files requires no rebuild.

```powershell
python scripts/test_autowalk.py scripts/autowalk/balmora-guild.json
python scripts/test_autowalk.py --visible --repeat 2 scripts/autowalk/bank-exit.json
```

The Balmora example uses Morrowind content. The bank routes require Tamriel Rebuilt.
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

## Add a route

Copy an example. Use the cell name as accepted by OpenMW's `--start`, and world coordinates in
engine units. The `start` values in an existing `[a11y] autowalk repath` log entry give a player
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
  Exactly one reference in the player's cell must match the authored position within
  `tolerance` (default 2 units). The optional `record` narrows the search by base record ID.
  Arrival must put the player within the scanner's activation range. The runner does not activate the target.
- **point** walks to exact waypoint coordinates. Omit `record`. Arrival must also fall within
  `tolerance` (default 64 units) in three dimensions. Tolerance checks the outcome without changing steering.
- **expect** defaults to `pass`. Set it to `unreachable` for routes the walker should reject before moving.
  A missing reference, failed path build, later stall or timeout will still fail that test.
  The `bank-entrance-*.json` routes check both reachable and blocked NPCs from the same starting position.
- **timeout** limits walking time in gameplay seconds (default 60, maximum 3600). A separate wall-clock
  limit of 90 seconds plus twice the timeout covers startup, menus, hangs and shutdown.

The runner sets `OPENMW_AUTOWALK_TEST=1` only for the child process. The engine allows this mode only on
a fresh skip-menu start without a save or startup script. After two gameplay seconds it places the
player, waits three more seconds for physics to settle, and fails with `start-drift` if the player
moved over 64 units. It then invokes the scanner's autowalker directly. This checks movement, pathfinding
and arrival. Scanner key handling, prior quest state, dialogue and travel through the exit are outside the test.

## Read the results

The runner prints the run directory under `build-autowalk/` (override with `--output PATH`).
It leaves each profile there for inspection. Old run directories can be removed when no longer needed.

- `summary.json` contains each route's expected and actual status, elapsed walking seconds and engine exit code.
- Each profile contains the submitted `route.json`, `result.txt`, `openmw.log`, `process.log` and
  `trace.csv` with position, activity and arrival samples roughly every half second and at completion.
- `missing-target` or `ambiguous-target` means the selector needs adjustment. `stopped` means the walk
  ended without arrival. `out-of-reach` or `outside-tolerance` means the independent arrival check failed.
  `timeout` is a walk deadline. `process-timeout` means the game did not exit within the wall-clock limit.

Exit code 0 requires every route to match its expected result and every engine process to exit cleanly. A failed run returns 1.
Invalid arguments or route files return 2 before any game starts.
