# Compare autowalk collision settings

Use this suite with the [route harness](../README.md) and the [Arkngthand and bank checks](../mw19/README.md).
It compares the same walk with stock meshes and the mesh-only variant of Jammings Off. Each direction
starts separately. A failure on the way in cannot prevent testing the way out.

## Run the comparison

Run from the checkout root with an engine built with the autowalk harness. Use a graphical session.
Start with a working OpenMW profile in which Jammings Off and other base animation replacements
are disabled. The runner inherits the installed content. It adds the replacement meshes only to the
profiles labelled `on`. Keep the same content and load order for the full comparison.

For a short stock check, run the two directions of the main quest walk.

```powershell
python scripts/autowalk/collision/run.py --cases andrano-skull andrano-exit --configs off1
```

### Vivec descent

These three optional Morrowind cases target Adondasi Sadalvel in a neighboring exterior cell.
Rebuild the engine with the cross-cell test harness before running them. Each trial starts
independently and must open dialogue. All three are expected to succeed, so the runner reports
an unresolved stall as a failure. The original report used stock Rotating Box.

```powershell
$cases = 'vivec-sadalvel-plaza', 'vivec-sadalvel-retry', 'vivec-sadalvel-east'
python scripts/autowalk/collision/run.py --cases $cases --configs off1 --fps-limit 300
```

- `vivec-sadalvel-plaza` begins outside the Foreign Quarter Plaza after leaving the building.
- `vivec-sadalvel-retry` starts near the upper ramp where restarting auto-walk failed again.
- `vivec-sadalvel-east` begins after the player's manual move. This checks whether the rest
  of the descent works from the successful approach.

The positions come from the original route log, which does not record initial facing.
Each trial starts facing north. The 300 fps cap reproduced the reported stall near the upper ramp.
Compare the first turn toward the descent in `trace.csv` and look for repeated step charges in
`openmw.log`. A path with zero horizontal shortfall can still lead to a stall on the wrong level.
For another descent, run `--cases pelagiad-down --configs off1 --repeat 5`
with and without `--walk`. The last arch after the spiral staircase can catch
an upper corner of the player's collision box. A successful trip must also
reach the waypoint beyond the arch. These checks leave the historical
35-route comparison unchanged.

### Waterfront, swimming and stacked destinations

These are optional, independent cases. Start with `--configs off0 off1 off2` for the
three stock collision shapes. Repeat with `--walk` and with `--configs on1 --mod $mod`
for the narrower body. A talk case must open dialogue. A door or object must be
within activation reach. Disconnected destinations require an explicit
`unreachable` result before movement. A blocked deck requires `safe-stop`. The runner
checks `refusal_reason` for the interface localization key that explains an obstruction.
For disconnected levels and the start in water below the Plaza it also checks the
last search in the log. A search that ran out of nodes must report the limit.
A timeout, generic stop or abnormal game exit fails these checks.

| Cases | What to check |
|---|---|
| `sadrith-arethi`, `hermitage-exit`, `hermitage-retry` | Talk to Gals Arethi across exterior cells and climb to the Hermitage exit from both recorded starts. |
| `vivec-boat`, `vivec-waterfront` | Reach the Foreign Quarter Plaza from two approaches without swimming. |
| `vivec-upper-turn` | Follow the turn under the overhang on the upper walkway without jumping or stalling. |
| `vivec-alvela`, `vivec-below` | Refuse an on-foot trip to the floating Ministry of Truth from the original approach and directly below. |
| `bank-upstairs`, `bank-below`, `bank-activate-above` | Take stairs to Phedre Briricca, including from underneath. Direct activation through the floor must fail. |
| `ebonheart-guild`, `ebonheart-direct`, `ebonheart-house` | Reach the Guild of Mages from the lower Harbor Offices and on the short final approach. Also try the route to Cyrtus Clagno's house. |
| `ebonheart-barrel`, `ebonheart-wall`, `ebonheart-harbor` | Stop safely when there is no connected route to the higher level. |

The disconnected approaches must stop within 15 seconds and remain at the start.
On the Sadalvel, upper turn and basement routes the runner flags more than
eight seconds inside a 160-unit radius. These routes and the Pelagiad and
Arkngthand descents also fail on two reversals within five seconds. The
runner compares three-dimensional movement over at least 40 units each way,
so turning in place doesn't count. The upper turn and basement cases must
also finish without jumping. Look for `reversals` (times in seconds),
`longest_pause`, `max_displacement` and `progress_error` in the summary.

The bank, Old Ebonheart and basement cases require Tamriel Rebuilt. For
`vivec-retreat` and `vivec-retreat-swim`, enable OAAB Data and OAAB Brother Junipers Twin Lamps. If they
are absent from your usual profile, pass each plugin's path to `--addon` in load
order. This adds the containing data directories and plugins to the test profile.

```powershell
python scripts/autowalk/collision/run.py --cases sadrith-arethi hermitage-exit hermitage-retry balmora-east --configs off0 off1 off2
python scripts/autowalk/collision/run.py --cases vivec-boat vivec-waterfront --configs off1 --walk
python scripts/autowalk/collision/run.py --cases vivec-upper-turn --configs off1 --walk --repeat 6
python scripts/autowalk/collision/run.py --cases vivec-retreat vivec-retreat-swim --configs off1 --addon $oaab --addon $twinLamps
python scripts/autowalk/collision/run.py --cases vivec-alvela vivec-below bank-upstairs bank-below --configs off1
python scripts/autowalk/collision/run.py --cases ebonheart-barrel ebonheart-wall ebonheart-guild ebonheart-direct ebonheart-house --configs off2
```

Use `--obstruct` to place a crate after the route is planned. A single crate
faces the approaching player to prevent a glancing contact at high speed.
The test must record a recovery after the obstruction appears. An ordinary detour with
no recovery fails the check. If a jump occurs, the trace must also show the
player landing on solid ground. The runner probes both sides for deep water
before the crate appears. Vivec is exposed on both sides. At Sadrith Mora
the nearer edge is on the right going out and on the left coming back.
The Ebonheart quay and Balmora bridge provide supported crossings. The
Pelagiad road supplies an inland control.
`vivec-blocked` closes the full width of the dock and requires a safe stop
within 15 seconds without jumping. Set `--speed 300` to raise the Speed
attribute from 100 for a fast movement test. The runner verifies the
character's running speed, about 678 game units per second at Speed 300
and 339 at Speed 100. It does not equip any items.

```powershell
$cases = 'vivec-dock', 'sadrith-quay', 'sadrith-reverse', 'ebonheart-quay', 'balmora-east', 'pelagiad-path', 'vivec-blocked'
python scripts/autowalk/collision/run.py --cases $cases --obstruct --configs off1 on1 --mod $mod --speed 300
python scripts/autowalk/collision/run.py --cases sadrith-shore sadrith-entry vivec-shore vivec-swim vivec-dive --configs off1 --fatigue 10
```

Both shore routes must leave the water and finish the trip. In `sadrith-entry`
the fixture moves the player from land to the submerged `sadrith-shore` start
during an active walk. It must resume the original trip with no new command.
In these tests, a second swim offer on the way out counts as failure.
On a slope the player can start wading while the centre of the body is
still above deeper water. Look for `autowalk wading onto bank` when the
player continues up the same ramp before checking the rest of the walk.
`vivec-retreat-swim` starts submerged and must reach Stendarr's Retreat after
climbing out. `vivec-swim` starts below the Plaza
with no nearby exit. This control limits navigation mesh queries to 16 nodes.
It must report `unreachable` and `AutoWalkExitSearchLimit` within 15 seconds,
without moving or jumping. With a larger search and the ramps loaded,
the [crossing checks](../crossings/README.md) require the same trip to
reach the door after confirmation and to stay put on cancellation.
`vivec-dive` must stay in the water and reach the
underwater point. The runner requires positive breath and fatigue during the
swim and positive fatigue on reaching land. Check `min_swim_fatigue`,
`shore_seconds` and `shore_fatigue` alongside the whole trip's `min_fatigue`.
Always Run can drain fatigue after the player is back on land.
The summary also records starting and minimum health, jump inputs and landings.
The safety monitor logs each transition into swimming depth as
`Collision swimming`. The engine also records a trace sample whenever swimming or
submersion changes. A brief swim at a shallow bank can begin and end between the
usual ground samples, even while the player’s feet touch the bottom. The
[crossing and exploration checks](../EXPLORATION.md#checking-permission-to-swim)
compare these entries with the player's decisions. Some collision tests
put the player in water deliberately to check recovery.

When health drops, the monitor logs temporary spells and casters under `Collision spell during loss`.
A spell can coincide with a fall or an attack even if it causes no damage itself.
`recovered` indicates that the walker attempted recovery. See `recovery_actions`
for the ordered decisions, including step-charge and shore events. Check `passed`
for the actual outcome. Health loss is checked during simulation and again
against the movement trace.
For obstructed runs,
`water_left` and `water_right` give the first exposed distance in game units.
Zero means the probes found no deep water within 500 units. Check the timed samples in
`trace.csv` alongside `openmw.log` for individual steering decisions.

### Step jumps and damaging water

Run the following cases with and without `--walk`. They create their own test conditions in fresh
profiles. Leave `--obstruct` off.

```powershell
$steps = 'vivec-charge', 'vivec-charge-turn', 'vivec-charge-edge'
python scripts/autowalk/collision/run.py --cases $steps --configs off1
python scripts/autowalk/collision/run.py --cases $steps --configs off1 --walk
python scripts/autowalk/collision/run.py --cases sadrith-hazard vivec-hazard sadrith-entry vivec-shore vivec-dive --configs off1
```

The two Vivec decks use crates over deep water. After planning, the fixture adds a raised lip.
It rises 37 units in the centre and 40 at the sides to keep a sidestep along a crate seam
from bypassing the jump check.
A downward cast checks the surface ahead. All three routes must engage step-charge recovery at the lip.
On the longer deck the trace must show a single jump, a running takeoff and a landing on the
raised surface. The `vivec-charge-turn` variant rotates the player during the reverse. It must
show realignment before takeoff. The runner compares yaw, turn input, stance and lateral drift
with the checked heading and duration. See `jumps` in `summary.json` for the input, takeoff, landing and hold time.
On the shorter deck the checked run would carry the player over water. The player must stay grounded
and stop within six seconds. Look for `AutoWalkStepJump` in the refusal.
Swimming and damage fail all three cases.

Both hazard routes start on land and enter water during a walk. The fixture takes 4 health points
three times. In Sadrith Mora all three ticks occur while swimming. In Vivec the first hit occurs
while swimming and the last after reaching shore. Only these cases require 12 points of controlled health loss,
one hazard arrest, the hazard announcement key and a return to the original dry ground. Check
`distance_to_pre_swim_ground` after physics settles. Any extra damage or combat hit fails the check.

### Waypoints and road checkpoints

Test Mark and Back with matching horizontal coordinates on different floors. The lighthouse climb
and the inaccessible mark above Vivec use Morrowind. The bank routes require Tamriel Rebuilt.

```powershell
$saved = 'bank-mark', 'bank-back', 'lighthouse-mark', 'vivec-mark-below'
python scripts/autowalk/collision/run.py --cases $saved --configs off1
python scripts/autowalk/collision/run.py --cases $saved --configs off1 --walk
```

The bank routes must use the stairs in both directions. The player can stop beside the saved
position, within the fixture's horizontal tolerance. At the bank and the lighthouse, the walk
must end on the ground within 48 units of the saved height. In Vivec, expect a refusal
before moving. Check for `AutoWalkAscentSearchLimit` if the search ran out of nodes
or `AutoWalkNoConnection` if it ran out of alternatives.

For the tight lower doorway, compare the walk to Phedre with a walk to the saved spot upstairs.
With stock Cylinder, the player starts facing away from the door and needs time to turn.
Check for dialogue or arrival on the upper floor on every attempt.

```powershell
python scripts/autowalk/collision/run.py --cases bank-below bank-mark --configs off2 --walk --repeat 3
```

Run the following controls to check the other waypoint types.

```powershell
$points = 'pelagiad-map-up', 'pelagiad-map-down', 'pelagiad-exact-level', 'pelagiad-road-centre'
python scripts/autowalk/collision/run.py --cases $points --configs off1
python scripts/autowalk/collision/run.py --cases $points --configs off1 --walk
```

Both map walks must change elevation by over 300 units and finish on the ground near the pin.
The exact coordinate at the downhill pin with the uphill elevation must be refused before moving.
The road fixture covers a painted tile centre before planning, confirms the obstruction with a ray
and requires a walk to a clear approach within the 384-unit checkpoint. Run the bank, Alvela and
Ebon Tower cases alongside these to check interaction reach and disconnected levels.

### Open door panels and followers

Run each basement approach with the side door initially shut and with
`--open-door panel`. Compare with `andrano-pit-return --open-pit` and
`andrano-chapel-return --open-door chapel`. Repeat at both paces.
To test with Arvesa, supply the plugin paths below or enable the plugins in
the inherited profile. The runner checks that the specified actor is actually
following the player at the start of the walk.

```powershell
$cases = 'basement-maniel', 'basement-retry'
python scripts/autowalk/collision/run.py --cases $cases --configs off0 off1 off2
python scripts/autowalk/collision/run.py --cases $cases --configs on1 --mod $mod --open-door panel --walk
python scripts/autowalk/collision/run.py --cases $cases --configs on1 --mod $mod --open-door panel --addon $oaab --addon $arvesa --addon $arvesaTR --follower OR_Vess
```

### Bank regressions

These optional cases require Tamriel Rebuilt. The stair door starts shut. Run
both directions with the counter closed, then raise the bar during setup.
Add `--walk` to check the same approaches at walking speed.

```powershell
python scripts/autowalk/collision/run.py --cases bank-entrance-renee bank-renee-exit --configs off0 off1
python scripts/autowalk/collision/run.py --cases bank-entrance-renee bank-renee-exit --configs off0 off1 --open-door bar
python scripts/autowalk/collision/run.py --cases bank-entrance-accius bank-entrance-marlena bank-locked-cell bank-activate-above --configs off0
```

On the way back from Renee, the open stair door can swing across the path
to a planned jump. Check the sequence with
`--cases bank-renee-exit --configs off1 --open-door bar --repeat 3`.
Inspect `autowalk open panel bypass` and `autowalk planned passage jump`
in the engine log.

The last command in the example checks dialogue, a locked cell and an activation through a
solid floor. The expected results for the last two are `unreachable` and `blocked`.

### Full comparison

For all six configurations, pass the path to the unpacked JammingsOff folder or directly to the
`Jammings off(v1.1)\ver1.0(only_Xnif_files)\Data Files` directory. Exclude the optional animation,
background and menu packages.

```powershell
$mod = 'D:\Mods\JammingsOff'
python scripts/autowalk/collision/run.py --mod $mod --cases andrano-pit andrano-pit-return --repeat 3
python scripts/autowalk/collision/run.py --mod $mod --repeat 3
python scripts/autowalk/collision/run.py --mod $mod --repeat 3 --walk
```

For routine testing, start with both approaches to the Arkngthand climb, the Andrano skull
and pit doors, a pillar gap and a turn that can lack navigation data. Check the stock baseline
at a walk, then the stock Rotating Box at a run. Include the higher cap when checking the climb.

```powershell
$climbs = 'arkngthand-climb', 'arkngthand-return'
$cases = $climbs + @('andrano-skull', 'andrano-pit-return', 'alas-gap', 'samarys-exit')
python scripts/autowalk/collision/run.py --cases $cases --configs off0 --walk
python scripts/autowalk/collision/run.py --cases $cases --configs off1
python scripts/autowalk/collision/run.py --cases $climbs --configs off0 off1 --fps-limit 300
```

For matched results, repeat the same cases with every configuration at both paces.

```powershell
python scripts/autowalk/collision/run.py --mod $mod --cases $cases --repeat 3
python scripts/autowalk/collision/run.py --mod $mod --cases $cases --repeat 3 --walk
```

The default comparison covers the 29 routes below. To check the earlier Arkngthand results
alongside the two Andrano quest routes, name the extra cases explicitly. The runner reuses
the original `mw19` placements and leaves Cristus Lync, Frink Ruuz and Surus Velvus dead in the hall.

```powershell
python scripts/autowalk/collision/run.py --mod $mod --cases arkngthand-descent arkngthand-climb andrano-skull andrano-exit
```

The other controls use the same fixture. `arkngthand-return` starts the climb facing north at
the doorway arrival coordinates instead of the logged position. To check for
sliding along the lip of a step, run
`--cases arkngthand-return --configs off2 --walk --fps-limit 300 --repeat 3`.
The walker must finish the climb even if it needs a standing hop.

`andrano-archer` and
`andrano-shrine` use the pit routes' starts and target the defeated archer and the shrine
by their scanner references. They also support `--open-pit`. `mzahnch-up` and `mzahnch-down`
go between the two load doors in Mzahnch. The descent checks for a drop even if the player
gets within reach of the lower door. Use `lighthouse-stand` to test the scanner directly
while facing the lower lighthouse door from the landing, without descending the stairs.
`pelagiad-last` begins on the spiral stairs where an intermittent path change cut the
climb short. Compare it with `pelagiad-up`, which starts in the basement.

To cover the other approach to each of Andrano's seven interior doors, add the following
three returns to the main comparison. Each starts on the room side of a closed door and
targets the starting point of the corresponding trip in. The ash room and lower chamber
doors are directly above one another. Keep the starting heights distinct.
The separate `andrano-chapel-skull` case uses the chapel return start near the lectern and
continues to the skull. Check the first doorway before attributing a failure to the last turn.
From the lower chamber, compare the return waypoint with two scanner targets. Reaching the
west chest takes the player past the junction door. The route to the skull goes through it.

```powershell
$returns = 'andrano-ashes-return', 'andrano-lower-return', 'andrano-chapel-return'
$targets = 'andrano-chapel-skull', 'andrano-lower-west', 'andrano-lower-skull'
$extra = $returns + $targets
python scripts/autowalk/collision/run.py --mod $mod --cases $extra --repeat 3
python scripts/autowalk/collision/run.py --mod $mod --cases $extra --repeat 3 --walk
```

Together these six additional routes and the eleven in the main group cover 17 trips in Andrano.
To run all 35 routes together, use `--expanded` in place of `--cases`. Each command below starts
210 separate games. The first 29 routes match the primary comparison. The last six are the same
ones listed in `$extra` above. Count them only once when comparing totals.

```powershell
python scripts/autowalk/collision/run.py --mod $mod --expanded --fps-limit 300 --walk
python scripts/autowalk/collision/run.py --mod $mod --expanded --fps-limit 300
```

The full run starts a new engine process for every route, setting and repetition. Allow time for the
content and navigation data to load. Use `--cases` with one or more names below to run a subset,
`--engine PATH` to select a build, `--output PATH` to choose a results directory and `--visible` to
watch on Windows. The default is one attempt per combination. Game sound and speech are disabled.

| Meshes | Axis-Aligned Bounding Box (0) | Rotating Box (1) | Cylinder (2) |
| --- | --- | --- | --- |
| Stock | off0 | off1 | off2 |
| Jammings Off | on0 | on1 | on2 |

The numbers are requested settings. On the tested build, the off-centre modded collision mesh
produced a Rotating Box for all three settings. Its half-extents were 22, 22, 65. The stock half-extents
were 29.28, 28.48, 66.5. Exterior routing used the configured shape and default pathfinding dimensions
even with Jammings Off. Keep all six configurations in exterior comparisons.

## Routes

| Case | What it tests |
| --- | --- |
| `andrano-skull` | From the entrance landing to the Skull of Llevule Andrano, including the long stairs, west room and final turn into the burial chamber. |
| `andrano-exit` | From the skull room up to the exterior door. |
| `andrano-pit`, `andrano-pit-return` | Two opposing swinging doors and the upper east walkway around the pit, between the shrine room and the far corner. |
| `andrano-west` | Down the west stairs past the altars to the south chest. |
| `andrano-lower` | From the central junction to the chest in the lower of two stacked rooms. |
| `andrano-altar`, `andrano-altar-return` | Along the west wall of that lower room. Compare the gap behind the altar with the detour around its front. |
| `andrano-ashes` | From the upper corridor to the fire salts in the room above. |
| `andrano-chapel` | Through the east passage and past prayer stools to Homilies of Blessed Almalexia. |
| `andrano-corner` | From the last ramp to the chest behind the altar beside the skull. |
| `samarys-chest`, `samarys-exit` | Through both doors to the far chest in Samarys Ancestral Tomb, then from the final room to the exterior door. The test only requires reaching the locked chest. |
| `thalas-shield`, `thalas-return` | Between the junction and the Dreugh shield in Thalas Ancestral Tomb. This straight aisle between two rows of altars controls for the turns in Samarys. |
| `alas-gap`, `alas-gap-return` | Go north and south between a pillar and an altar in Alas Ancestral Tomb. Check whether the player crosses y 256 near x −702 or goes around them. |
| `dralas-gap`, `dralas-gap-return` | Go east and west in Dralas Ancestral Tomb. Check whether the player crosses x −2208 near y −1502 or takes a detour around the pillar. |
| `addamasartus-key`, `addamasartus-exit` | From the cave entrance down to the slave key and from the storeroom back to the exit. |
| `pelagiad-up`, `pelagiad-down` | From the basement of Pelagiad Guard Tower up the spiral stairs to the roof hatch and from the top landing to the basement waypoint. |
| `lighthouse-up`, `lighthouse-down` | Between the lower and upper doors of the Seyda Neen lighthouse. |
| `balmora-east`, `balmora-west` | Bank to bank over the Balmora bridge at y −12960. |
| `pelagiad-road`, `andrano-road` | Between the exterior of Andrano tomb and the approach to Adanja's house in Pelagiad, across uneven ground and exterior cell boundaries. |

## Keep the comparison fair

The Lua fixture sets the fresh male Dark Elf's Speed to 100, Strength to 66, Agility to 54, Endurance
to 50, Willpower to 30, Athletics to 43 and Acrobatics to 52. It uses inert ballast to reach 244.3
of 330 carried weight, 200 fatigue and 51.273 health. The measured run speed was 339.168. The initial
heading is fixed per route in [run.py](run.py). The standard comparison caps rendering at
60 frames per second. Use `--fps-limit 30` or `--fps-limit 300` for separate checks at
lower or higher limits. The cap appears in both result files. Actual rendering rates can be lower.

The fixture leaves defeated creatures in the five tombs and Mzahnch, along with three defeated smugglers
and a rat in Addamasartus. It leaves the captives alone. Mzahnch, the cave and all tombs except Andrano
use a fixed seed for leveled creatures. Both routes to Stendarr's Retreat use the same
seed (19). The land route can involve wading, with live slaughterfish in the shallows.
The [exploration runner](../EXPLORATION.md) also uses these fixtures.
Its `--keep-actors` option skips the creature clearing script entirely, including
in dungeons. The collision runner keeps its own route settings.

Swimming and mid-trip water entry fixtures leave standard and small slaughterfish
defeated. To isolate movement after an attack on a wading route, repeat the same command
with `--clear-fish`. Keep both results. The summary records the fixture setting in
`clear_fish` and the number of incoming hits in `combat_hits`. The safety script logs
the attacker. Health loss fails all runs except the two controlled
[damaging water cases](#step-jumps-and-damaging-water).
Clearing a cell by disabling actors can change which navigation meshes the engine generates.
The normal runs start with doors in their original states. For separate checks of door timing, run

```powershell
python scripts/autowalk/collision/run.py --cases andrano-pit andrano-pit-return --configs off1 --open-pit
python scripts/autowalk/collision/run.py --cases andrano-pit andrano-pit-return --configs off1 --walk
```

`--open-pit` opens both gallery doors before timing and checks their positions. Use `--open-door`
with one name for other door controls. The options are `chapel` at the lectern, `lower` in the
chamber beneath the ash room, `junction` at the west junction and `skull` at the burial chamber.
The runner checks that the chosen door actually finished opening. For example, compare

```powershell
python scripts/autowalk/collision/run.py --cases andrano-chapel-return --configs off0 off1
python scripts/autowalk/collision/run.py --cases andrano-chapel-return --configs off0 off1 --open-door chapel
python scripts/autowalk/collision/run.py --cases andrano-skull --configs off0 --open-door skull
```

`--walk` disables always-run and doubles the time limit. Keep the two paces and the door
conditions separate when comparing results. The `open_doors` field defaults to `none`.

### Check the initial camera and navigation mesh

The standard comparison leaves the camera alone. To log camera changes without changing them, use
`--view observe`. To test the effect of switching perspective, run the following pair.

```powershell
$cases = 'samarys-exit', 'mzahnch-up', 'mzahnch-down', 'alas-gap'
python scripts/autowalk/collision/run.py --cases $cases --mod $mod --configs off1 on1 --view first
python scripts/autowalk/collision/run.py --cases $cases --mod $mod --configs off1 on1 --view cycle
```

Both settings disable the idle camera in the test profile. The first requires the character to
stay in first person. The second briefly selects third person, then returns to first person
before applying the start heading. Compare `nav_missing` in the summaries as well as the results.
On the tested build, changing perspective in an interior made the smaller pathfinding agent
available in cells where it had been missing. Movement with a matching mesh can still fail.

## Interpret results

Each run directory contains `summary.json`, `comparison.csv`, generated fixture files and a profile
per attempt with the [usual outputs](../README.md#read-the-results). The CSV groups trials by route
and configuration. Times are medians for passed attempts. The gap and detour columns count successful
trips by their first crossing of a pillar's centre line. The summary flags a missing navigation mesh at
the start and counts interventions by fall arrest and hazard arrest separately. A setup error stops the batch.

The frame limit is a cap. `update_hz` measures player script updates per simulated second after
the placement delay. The script logs cumulative counts after half a second and every two seconds
thereafter. Very short trips have no reading. `median_update_hz` includes all attempts with a
reading, including failures.

Check the log for the selected meshes, movement stats, defeated actors and the navigation lookup at the start.
The safety script also logs initial health, height and facing. A mismatched start can affect fall
protection or the first turn and stops the comparison.
The runner checks the sizes of both base animation files against the tested stock files or the supplied
mod. File size is a quick check. A diagnostic build can additionally identify the winning archive.
The profile must retain the default pathfinding dimensions for the exterior checks.

A door or object pass means the scanner can reach the target. The stationary activation test
requires the scanner to dispatch the action. A point pass requires arrival within
64 world units in three dimensions. On the Alas and Dralas routes, a detour can still reach the
target. The `pillar_crossing` field records the first crossing of the pillar's centre line. A
`gap` crossing passes between the column and altar near the floor. An `above` crossing uses that
opening over 35 units above floor level. A `detour` passes outside the opening. The log gives
the position. Confirm jumps separately if they matter to the comparison. In Balmora the player
also has to cross the middle of the bridge near (−19296, −12960) at a height above 180.

After placement the safety script watches for an airborne drop over 200 units, health loss over 0.001
and swimming. These events and either type of safety arrest fail the ordinary land routes even when
the engine reports arrival. The water cases check for swimming and the two hazard cases require their
specific damage and arrest. Check `passed` alongside `status` in the summary. The CSV counts affected trials.
Hazard arrest can activate after the character takes damage on landing. A walk that reaches a landing
can still fail the door interaction. A missing navigation mesh can make the actor aim straight through
a wall. Neither failure proves the player is physically too wide.

The extended MW-19 measurements used an extra test probe to log the winning archives and physical
dimensions, trace every frame, activate exit doors and verify the quest skull in inventory. The ordinary
runner stops at the reach check. Its exit code is 0 for all expected outcomes, 1 for a failed route,
safety check or invalid setup and 2 for invalid arguments. Failures are useful comparison results on this revision.

## Findings on e356917c67

For routine autowalk tests, start with stock AABB at a walk. At the 60 fps limit,
counting all 35 routes and both return climbs equally gave both stock boxes 102/111
clean walks. AABB stopped on nine walks without a fall. Rotating Box stopped on
four walks and lost health in five falls. Cylinder finished 101/111 and fell six times.
These counts exclude the separate bank checks, the descent and the other frame limits.

MW-19 ran the 29 primary routes three times in each setup at each pace at 60 fps.
The figures below are clean arrivals. Each overall column has 87 attempts per setup, including 33 in Andrano. Each Arkngthand
column is separate and includes three climbs from each lower start with the defeated NPCs present.

| Setup | Run, all | Walk, all | Run, Andrano | Walk, Andrano | Run, Arkngthand climbs | Walk, Arkngthand climbs |
| --- | --- | --- | --- | --- | --- | --- |
| off0 | 77/87 | 84/87 | 27/33 | 33/33 | 6/6 | 6/6 |
| off1 | 79/87 | 83/87 | 29/33 | 33/33 | 6/6 | 1/6 |
| off2 | 84/87 | 83/87 | 33/33 | 33/33 | 0/6 | 0/6 |
| on0 | 78/87 | 78/87 | 33/33 | 33/33 | 0/6 | 0/6 |
| on1 | 79/87 | 79/87 | 32/33 | 33/33 | 0/6 | 0/6 |
| on2 | 76/87 | 80/87 | 32/33 | 33/33 | 0/6 | 0/6 |

At a walk from the main entrance all six setups collected the skull every time. Every return
from the skull room also reached the exterior door. At a run the stock Axis-Aligned Bounding
Box missed the turn into the burial chamber. Stock Rotating Box
reached the skull and exited 3/3 each, but only completed 2/6 runs through the pit doors.
Pre-opening both doors gave 6/6. With seven more runs in each direction and the doors
initially closed, both Rotating Boxes passed 7/10 going in. Stock passed 2/10 coming back
and Jammings Off passed 10/10. The cave exit reversed the result, with 7/10 on stock and
2/10 with the mod.

### Six additional routes from inside Andrano

The 35-route columns include the original 29 plus three room exits and three scanner
targets. The 17-route subset covers all the repeated trips inside Andrano.
These counts keep the doors in their original state at the start of each trip.

| Setup | Run, 35 routes | Walk, 35 routes | Run, 17 in Andrano | Walk, 17 in Andrano |
| --- | --- | --- | --- | --- |
| off0 | 86/105 | 96/105 | 36/51 | 45/51 |
| off1 | 91/105 | 101/105 | 41/51 | 51/51 |
| off2 | 102/105 | 101/105 | 51/51 | 51/51 |
| on0 | 95/105 | 96/105 | 50/51 | 51/51 |
| on1 | 95/105 | 97/105 | 48/51 | 51/51 |
| on2 | 92/105 | 98/105 | 48/51 | 51/51 |

Across the 11 primary Andrano routes and three room exits, the character crossed all 270
required thresholds at a walk and 249 of 270 at a run. This covered all seven hinged doors
in both directions. The three returns brought the stock 0, 1 and 2 walking scores to 90/96,
92/96 and 92/96. The extra misses with stock 0 came at the west junction after leaving the
lower chamber.

From the lower chamber, all six setups reached the west chest at both paces, 36/36.
Stock 0 missed the skull at both paces, 0/6. The other five setups reached it 30/30.
The six failed walks with stock 0 in Andrano all happened at the west junction,
three targeting the junction itself and three trying to get to the skull. Direct
movement worked with both stock boxes and Jammings Off at setting 1. Leave the side
door shut on the way to the west chest. On the way to the skull, allow room for
the door to open before turning south.

Starting in the chapel, both stock boxes failed all three runs to the junction and all three
to the skull. The player was still inside the chapel after the door fully opened. Walking gave
all 36 clean trips across the six setups and two targets. With only the chapel door open
before the start, every configuration ran to both targets and walked to both as well.
After seven more runs to the junction from the closed start, stock 0 and 1 still
had no successes in ten attempts each. Stock Cylinder passed 10/10 and Jammings Off
at setting 1 passed 7/10.

### Where collision width and falls matter

Direct movement showed the smaller body fit between the pillar and altar in Alas and Dralas,
where neither stock box could go straight through. Autowalk still reached every destination on
these four routes. Check the crossing column to distinguish passing through from going around.

Use the Arkngthand climbs as a separate safety check. The five failed walks with the stock
Rotating Box cost the player about 17 to 18 health apiece. A hazard arrest followed the damage.
Stock Cylinder and all three Jammings Off settings failed every climb in both pace tests.

The other frame limits changed which climbs worked. Across 30, 60, 120, 144 and 300 fps,
stock 0 passed 30/30 at each pace. Stock 1 passed 15/30 running and 7/30 walking.
All 15 failed runs triggered fall arrest. All 23 failed walks cost health before hazard
arrest. Stock 1 ran up 6/6 at each of 30 and 60, 0/6 at 120, 3/6 at 144 and 0/6 at the
default limit of 300. These are frame caps. Measured frame rates varied even within a
single cap. The extra trials with passive camera logging at 60 are separate.

For routine checks, use stock 0 walking and stock 1 running. Include Cylinder and Jammings
Off at setting 1 when testing narrow passages, moving doors, navigation mesh generation and
falls. Check all six exterior configurations and use both paces when comparing player setups.

The Jammings Off exits from Samarys and both directions in Mzahnch lacked a matching navigation
mesh at the start. In Andrano, disabling the eight defeated creatures left the mesh available.
Disabling just the pre-existing dead Dark Elf removed it. All three mod settings then missed
the skull and the pit return at both paces. Keep that NPC in the comparison. Record the initial
navigation lookup before attributing a stopped walk to collision width.

Eleven of the 29 routes are in Andrano. All use one character and one load order. The counts
describe this comparison. Door timing, movement speed and loading can change individual results.
Keep the isolated test profiles separate from normal play.
