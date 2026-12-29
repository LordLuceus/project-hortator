# Explore autowalk routes in OpenMW

Use this runner to look for failure patterns beyond the fixed [crossing checks](crossings/README.md).
It starts actual walks, including jumps, descents and swimming when the game offers them. All
arrivals require a clean exit and a check from the character's final position. Doors and
objects require activation reach. They stay untouched. An uphill return checks the distance to the
original starting point.

## Create a local sample

Run from the checkout root with Python 3.9 or later and a working [test build](README.md).
To sample your current mods, launch a game and use its local `openmw.log`. The log needs
the normal information messages showing data directories and loaded files. The runner
reads the TES3 plugin names in load order. If more than one directory contains a plugin,
the last matching directory takes priority. Use a log from your own current installation.
Keep the manifest and profiles local. They contain data from your installation.

```powershell
$work = 'build-autowalk/exploration'
$log = 'PATH_TO_YOUR_OPENMW_LOG'
python scripts/autowalk/explore.py generate --log $log --seed 42 --count 300 "$work/doors.json"
```

Alternatively, replace `--log $log` with `--config PATH_TO_FLAT_OPENMW_CFG` for a flat
configuration with absolute data directories, or `--content plugins.txt` for a UTF-8 file
containing one absolute TES3 plugin path per line in load order. Include any expansions
and mods you want to sample.
The input selects sample locations. The test game still uses your installed content. Use the same
content, load order, mesh replacements and settings on both builds. The runner checks the order
of the sampled plugins in the game log. The comparison also checks the actual list of loaded
plugins and scripts. It cannot detect mesh or plugin changes under unchanged filenames.

By default each outdoor start is an interior door's exterior teleport destination. The sampler
uses a nearby cell with a unique name to start the engine. If none is available, it
uses the exterior grid coordinates of the exit. This includes unnamed wilderness
and areas where several cells share the same name. The harness moves the character
to the exit and checks where they settle before starting the walk. It selects a different exterior door 750 to 7,500 horizontal
units away by record and placement. A removed door, an ambiguous reference or an invalid start
is a setup failure. The sampler skips the engine's hidden markers even when they use door
records with teleport destinations. Reports treat targets of that kind in older manifests as
setup failures. A recorded death or engine fault remains visible.

The sampler rotates through source plugins and broad terrain groups, choosing distinct start
cells first. A group uses the change in height and samples of the terrain under a straight line.
A bridge can cross low terrain. Two nearby doors may be on disconnected roofs. These groups help
choose varied tests. They say nothing conclusive about which journeys are possible.

### Sampling new areas and interiors

To test new areas after fixing the first batch, use `--exclude-starts`. It excludes all starts in
the previous exterior grid cells, including different doors. Indoors it excludes the whole room
by name. Repeat the flag to exclude several earlier samples. Endpoints and parts of the path
can still overlap. Run both builds against the new manifest before comparing them.

```powershell
python scripts/autowalk/explore.py generate --log $log --seed 43 --count 100 --exclude-starts "$work/doors.json" "$work/new.json"
```

If the door sample has used up the available starting cells, use `--pathgrids PLUGIN`
with `--exclude-starts`. This samples one new start per cell from the named plugin’s
outdoor path grids. Use a plugin filename from the log, including its extension.

```powershell
python scripts/autowalk/explore.py generate --log $log --pathgrids Morrowind.esm --seed 421210 --count 64 --exclude-starts "$work/doors.json" "$work/trails.json"
```

The runner uses the last grid for each cell in load order. It skips deleted grids, cells
without terrain and grid coordinates 0,0, which interiors also use. It looks for connected
points within the cell above 70 units of elevation and places the character 10 units
above the selected point. The destination is a nearby door from the loaded game.
The path grid supplies only the starting position. Auto-walk receives no intermediate
points. Keep this sample separate from tests that start at a door exit. Some starts
may be invalid in the game and there may be fewer eligible cells than requested.
To test an unmodded game, use a matching installation and log. Choosing a plugin here
does not disable other content.

For interiors add `--interiors` and use a separate manifest. Each trip starts at
an entrance from another cell and ends at another door in the same interior. It uses
the same landing checks as an outdoor exit, including a supported floor.
The generator samples at most one pair per interior. It includes
the cell name in the key because interiors can share local coordinates.

```powershell
python scripts/autowalk/explore.py generate --log $log --interiors --count 48 "$work/rooms.json"
```

## Run and compare

Build the baseline and candidate with the same test harness, including support for `doorExit`.
Keep each executable with its libraries and resources. Each run prints a new directory.
Use the actual directory names it prints in place of the examples below.

```powershell
python scripts/autowalk/explore.py run "$work/doors.json" --engine PATH_TO_BASELINE --output "$work/before" --jobs 2
python scripts/autowalk/explore.py run "$work/doors.json" --output "$work/after" --jobs 2
$before = "$work/before/explore-BASELINE"
$after = "$work/after/explore-CANDIDATE"
python scripts/autowalk/explore.py report $after --before $before
```

### Combat, time limits and crossing choices

The default is one worker and the development engine. Try `--limit 5` first. Every case creates
an isolated silent game with the collision runner's rotating box, player setup, combat monitor
and fixed world seed. By default the fixture clears standard and small slaughterfish
and creatures in selected dungeons. Other combat remains possible.

Use `--keep-actors` to leave the health and aggression of all other actors alone.
The same player setup and monitor still apply. Use the same option on both builds.

```powershell
python scripts/autowalk/explore.py run "$work/doors.json" --keep-actors --output "$work/actors"
```

For a separate replay after an attack, add `--calm-creatures` to `run`. This sets the Fight
value of creatures to zero in that test profile. It leaves NPCs, scripts and collision in place.
For a second control use `--calm-actors` instead. It also sets NPC Fight to zero.
Both options use the default creature clearing and leave the player unchanged.
They do not prevent scripted attacks or guarantee that a fight already in progress
will end. Check the actual hit count, starting health and active spells.

Choose at most one actor option. The options load different scripts so the comparison
rejects mixed runs. The report identifies the setting from the game log.
Resume reuses the saved setting. For a new run from `replay.json`, include the
option shown in `report.md` to repeat the same conditions.

Generated walks have a 120-second limit. A long swim may still be making progress
when that expires. For a separate replay, pass `--keys` with the journey key and
`--timeout 300` to `run`. It records the new limit in a new run directory. Reports
check the routes that were actually played and require identical time limits for
a matched comparison. Keep the original result in the main sample.

The game can finish one more simulation update between asking to pause
and actually pausing. A combat hit on that update appears as
`autowalk hit before offer` in the log. The report lists these journeys in
`hits_before_offers`. A later hit on the approach can still stop the walk.

Check `prompt_changes` for changes while auto-walk awaits a decision.
The per-journey `prompt_change` names the first change in movement input,
position, health, fatigue or breath seen in the trace. The check starts
again at each new announcement, including a combat decision. It skips
deliberate `advance` actions. The report keeps any flagged route for replay.
A short pause can have too few samples to reveal a change. Missing or
stale pause tags and failures of the decision keys count as engine errors,
even when the test process exits normally.

Door tests press confirm for up to six warnings. This includes the choice to
keep walking when attacked on a long detour. In a separate replay, set the
route's `crossings` to `["repeat", "cancel"]` to hear the details and stop at
the first warning. Include any earlier confirmations needed to get there.
Keep the original outcome in the comparison. The ordinary crossing suite
checks cancellation, changes to conditions and refusals separately. No saves
or decisions from a prior case are loaded.

### Saving results and resuming a run

The run records the executable hash and the selected routes in `manifest.json`. Inspect
`summary.json` and each journey's `evidence.json`, `trace.csv` and `openmw.log`. Results are saved
as workers finish. Leave room for the profiles and for the engine. A run stops scheduling tests
when free space falls below 2 GiB. It records the results of running games before
printing the number saved and the arguments to resume. Ctrl+C also stops the runner
from scheduling new games. A setup failure, death or unclean exit makes `run` exit nonzero.
A refusal alone does not. You can still compare completed runs that included setup failures.
The report groups these failures separately and links to a game log for each kind.
If every start fails setup, the runner can still check plugin order from the setup logs.
With a consistent load order it writes the report and returns a nonzero exit code.
If the game did not get far enough to record the loaded content, inspect `summary.json`
and the individual game logs.

If a batch stops early, wait for its workers to exit. Leave the content, settings and test
files in place, then use the directory printed by `run` and the same engine build.

```powershell
python scripts/autowalk/explore.py resume $after --jobs 2
```

Use `--engine PATH_TO_ORIGINAL_BUILD` if needed. The runner verifies the executable hash and
routes, reuses the saved fixtures and recovers finished journeys from `evidence.json` even
if the summary is missing. It keeps deaths, errors and other failures. If a profile was
interrupted mid-walk, inspect it and move that profile outside the run directory before
resuming. Only missing journeys will run. Wait for the full batch before using `report`.

### Interpreting outcomes

Open `report.md` for a short overview and links to the logs for journeys selected for replay.
It separates initial refusals, later stops and other outcomes, with the most common failed checks
for searches that ended in refusal. For interior trips the log links include the room name.
The full `report.json` groups outcomes by plugin, terrain and reason. An initial refusal is separate
from a stop after an offer or a movement command. A failed confirmation counts as a stop
even if the player never moved. The report lists stalls, deaths, recorded enemy hits and
health loss. The health loss is the sum of decreases between samples. A hit can
coincide with a fall, so a change in health alone cannot identify its cause. Check
`spells_during_loss` for temporary spells and their casters. These can include beneficial effects.
The report keeps the full health loss, including damage with no recorded hit. Hits
before the health monitor starts appear in `pre_monitor_hits`. These can affect
`first_health` without accounting for any subsequent loss. The comparison flags
different starting health in `different_health` and keeps these journeys in the totals.

An unexpected dialogue or menu can interrupt a walk, for example when an NPC
starts a conversation. If it stays open for one second, the test records a stop
with reason `dialogue-opened` or `menu-opened` and exits. The harness leaves the
choice untouched. The log records the GUI mode under `autowalk test interrupted`.

A stall includes
five seconds spent within 16 units after movement begins, excluding confirmation pauses, or
a logged progress failure, including a recovery after getting stuck or repeatedly
reversing direction. The `recovered_stalls` list shows which of these journeys still reached
the target. An initial detour around missing navigation data or a measured hop onto a
step alone does not count as a stall. A detour after getting stuck while
wading does count. The `wading_approaches`, `tread_checks` and `step_hops`
lists identify journeys with a detour in the shallows, a confirmed lower
tread on a detour or an attempt to hop onto a measured step. The per-journey
details count each event. Look in the trace for actual takeoff and landing.

The report lists the slowest searches and the journeys that reached a search
limit. Each journey records the longest timed search in `max_search_ms` and
the sum in `total_search_ms`. These include crossing decisions, confirmation
checks and searches for other walking approaches. The latter also have
separate counts in `ground_searches` and totals in `ground_ms`. An older
engine without those log entries has no separate timing for that work.
The timers exclude waits between searches, loading screens and the walk itself.
Compare timings at the same worker count and machine load.

The timing tables show median and 95th percentile seconds per journey.
The 95th percentile uses the nearest rank. Each row gives the number of
journeys with a measurement. A missing value does not count as zero.
The matched table requires the same start and measurements on both builds.
The table for the whole run excludes setup failures and engine errors.
See `timings` and `comparison.timings` in `report.json`. The JSON uses
milliseconds for fields ending in `_ms` and seconds for the other intervals.
A map pause can include a blocking search, so the rows can overlap.

### Checking permission to swim

For a grounded start, `unconfirmed_swims` flags entering swimming depth
without recorded permission to cross water. The collision monitor checks
every game update, including between trace rows. A later confirmation cannot
explain an earlier swim. Approval for a dry jump or drop does not cover water.
For dry starts, check that a water confirmation is followed by
`autowalk crossing entered` before `Collision swimming`. A swim during
the approach is a failure even after confirmation. A confirmation with
`resume=1` resumes a swim without a new departure from land.
Completing, stopping or changing a crossing ends its permission.
Older builds omit the resume marker. Recheck a flagged swim after
a second confirmation on the current build.
A flagged trip stays in the arrival count if it finished. It also goes into
`replay.json` and makes both `run` and `report` exit nonzero.

The game records one more sample a quarter of a second after a safety stop.
A character who stopped while swimming can cross the depth threshold again
during that interval. The report lists these trips separately in `swims_after_stop`
and keeps them in the replay list. This requires swimming both at the last
active sample and at the stop, with movement controls released during both
inactive samples. An entry before the stop or after stopping on dry ground
still counts in the permission check.

This check identifies trips to review. It skips trips that start swimming,
in mid-air or without a ground reading. Older monitors record only the first
entry. If a confirmation lacks water measurements in an older log, the result
is inconclusive. With only the trace, it checks for permission anywhere in
the log. Check each trace against the proposed route and look for attacks
that could have knocked the player off the bank.

### Matching journeys across builds

With `--before`, the report requires the same route for each paired key. It excludes setup
failures, inconclusive engine failures on the baseline and starts more than 32 units apart.
Check gained and lost arrivals, new stalls, deaths and increased damage in `report.json`.
The summary shows which previously refused trips actually arrived and which
only got as far as a warning or a later stop. In `report.json`, `comparison.transitions`
groups the matched keys by earlier outcome and then current outcome. A stop,
timeout or missed arrival on a previously refused journey stays in `replay.json`
even if another case had the same reason.

The matched summary also breaks down arrivals, initial refusals and later
stops by terrain and horizontal distance. It uses the two positions in the
route, so both builds contribute to the same group. The bands cover trips
under 50 metres, 50 to under 100 metres and 100 metres or more. Check
`comparison.by_distance` for all outcomes on each build, including deaths
and timeouts. Neither straight-line distance nor the terrain label tells
you how far the player actually walked.

Lost arrivals, new deaths and new engine errors make the comparison exit nonzero.
A comparison with no matched starts also exits nonzero and explains the problem in the report.
A crash before the first sample is still flagged even when movement cannot be compared.
`retry_jumps` identifies generic stuck or reversal jumps. A measured step or a
confirmed crossing does not count. A generic retry jump makes both `run` and
`report` exit nonzero. `damage_without_hit` lists health loss with no recorded
combat hit. `over_estimate` narrows this to losses beyond the summed
confirmed damage estimates, including losses on trips with no confirmation.
In `evidence.json`, `accepted_risks` lists the risk codes from the
confirmations in order. `confirmed_risk` is the summed damage estimate.
It includes the last confirmed outbound drowning estimate once a dive
begins. A later dive still needs a decision. The manual swim back to air
takes place after arrival. A missing estimate, unknown damage rate or
ongoing damage on the landing leaves the total null and excludes the
journey from this comparison. Check the warning and trace before
attributing a cause.

### Replaying failures

The report also writes `replay.json` in the run directory. It puts lost arrivals, new
engine errors and safety incidents first. It includes stalls, failed continuations, engine
errors and one example per remaining combination of outcome, reason and failed check.
For a refused search it also keeps examples with different common obstacles.
The `blocked_steps` counts refer to the last refused search. `frequent_blocks` groups journeys
by the most frequent of these checks. A side branch can account for many failed samples.
Use these groups to vary the replays. They cannot establish why the whole route failed.
Each entry's `review` field explains why it was chosen. The route and choices are unchanged.
Use this smaller manifest when the report selects journeys, or rerun individual keys.
Check for variation in combat, physics and navigation timing before drawing conclusions.

```powershell
python scripts/autowalk/explore.py run "$after/replay.json" --limit 5 --output "$work/review"
$key = (Get-Content "$after/manifest.json" -Raw | ConvertFrom-Json).cases[0].key
python scripts/autowalk/explore.py run "$work/doors.json" --keys $key --output "$work/replay"
```

## Test fresh starts along successful journeys

```powershell
python scripts/autowalk/explore.py restarts $after "$work/restarts.json"
python scripts/autowalk/explore.py run "$work/restarts.json" --output "$work/restarts"
```

This samples the middle of continuous stretches of walking and swimming, away from endpoints,
prompts, airborne frames and dives. Each case refers back to the original journey by `parent`.
A changed starting surface or a drift of more than 32 units invalidates the restart. Count these
separately from independent door pairs. A successful original walk gives evidence that the
continuation was possible, though the new character may meet different enemies or conditions.

## Check nearby starting positions

If a small change in footing seems to change a refusal, use `nearby`.
This takes the character's position after settling, including on a refused
trip. It moves the test start a short distance north, south, east and west.
It keeps the target and the choices from the original journey.
To try a single group, set `$key` to an original journey key in the report.

```powershell
python scripts/autowalk/explore.py nearby $after "$work/nearby.json" --keys $key --step 8
python scripts/autowalk/explore.py run "$work/nearby.json" --output "$work/nearby"
```

Omit `--keys` for all suitable starts. The default step is eight game units.
The same placement checks as for restarts apply. A submerged start or a
horizontal drift of half the offset or more invalidates the test.
In `report.json`, `offsets` groups the outcomes by the original journey.
The report counts how often nearby starts produced both an arrival and
a failed trip. The replay file keeps a successful control for such groups.
These variants repeat the same destination. Report them separately from
the number of different routes explored.

## Check plants, containers and ingredients

```powershell
python scripts/autowalk/explore.py objects $before "$work/objects.json" --seed 46 --count 80
python scripts/autowalk/explore.py run "$work/objects.json" --calm-creatures --output "$work/objects"
```

The `objects` command reuses settled, grounded outdoor exits from the supplied door
run, including starts where the original walk was refused. It reads a game log from
that run to find the active TES3 plugins. Keep the plugins in place. It matches placed
objects to named container and ingredient records with models. Many plants are
containers. It ignores scenery and drops deleted records from the list of definitions.

The new sample mixes level walks, climbs, descents and likely dives. A target below
minus 120 game units is a candidate for a dive. The game checks the actual water level,
clearance, breath and activation reach. The test stops within reach without picking up
anything or opening a container. A missing or ambiguous object is a setup failure.
The report lists observed submersion under `submerged`, even if it lasted just one
sample. It also lists arrivals after a swim under `arrived_after_swim`. These
observations are independent of the terrain group.

Use the same generated manifest, time limits and creature settings to compare two builds.
Report these results separately from door trips because they reuse earlier starting areas.

## Check the way back uphill

```powershell
python scripts/autowalk/explore.py returns $before "$work/returns.json" --min-rise 256
python scripts/autowalk/explore.py run "$work/returns.json" --calm-creatures --output "$work/returns"
```

This selects successful door journeys that descended by at least 256 game units between
the first and last samples. The character must have stayed grounded throughout, without
jumping, swimming, going under, receiving an offer, losing health or recording a combat hit.
The new walk starts at the actual end of the earlier walk and targets its original
settled position. It uses the same restart checks and must finish within 64 game units
in three dimensions. The planner gets no intermediate waypoints. If it asks to cross a
hazard, the test stops at the prompt.

Use the same return manifest on both builds. Count these separately from door pairs.
An uphill refusal deserves investigation because a grounded trip connected the endpoints
in the other direction. A slope or step can still be impassable going up.

## How the planner uses a partial path

An ordinary supported walk has priority. For a partial walk, a mesh search
from the destination can supply up to three intermediate points. If that path
also falls short, the planner can add two more points where the guides come
close. It requests a complete path through the area in the forward direction. The usual
checks for deep water, hazards and interaction range still apply.
`autowalk mesh from goal` records the number of proposed checkpoints and
whether a forward walk connected. The report lists these connections under
`goal_detours`. They can still end in a stop during movement.

For an outdoor target that stays in place, the planner can also look for
other approaches on connected ground. The start of a climb can be behind
the player or downhill. Each candidate needs a complete forward route, even
if the planner found it by working back from the target. Where two parts of
the navigation mesh stop short of each other, the planner checks the ground
between them for footing, slope, headroom and deep water. A link suitable
for walking down may fail in the other direction.

Once the area between the player and the target has loaded, a short break in
the mesh can be checked before waiting for distant tiles. This check is made
at most once during a walk. A failed check still allows the normal wait.
Look for `local=1` in the ground search log. Compare `local_checks` with
`local_routes`, which lists journeys where that check found a walking route.
A route can still stall or take time to walk.

Look for `autowalk ground search` in the log. The report lists planned walks
under `ground_routes` and those using a checked link between separate areas
under `ground_joins`. Verify arrival separately. The lists `ground_limits`
and `limited` include searches that ran out of work before a later retry.
A limit leaves open the possibility of another route.

In the same log line, `closest` gives the nearest point found on the
player's connected ground. `nearest` is its distance from the target in game
units. A negative distance means there was no sample. Compare `startLinks`
with `startChecks` to see how many candidate links back to the player's
area were actually tried. The rejection counts cover missing support,
steep ground, obstructions and water. A rejected link can still have a
usable detour. The `steps` count measures local search work.

A short step across a shallow dip has to fit under the player's feet.
The planner checks for solid ground under the span and room for the body
between the two treads. For a stall, `wider_turns` identifies attempts to
rejoin the path beyond the obstruction. The `recovery stall detour` log
records the first two points and the rejoin goal. If it fails, compare
the remaining turn with the player's actual position in
`rechecking route after blocked detour`.

On the dry approach to a crossing, `autowalk crossing uphill step`
records the starting point and the proposed step across a slope, with
the remaining rise and horizontal distance to the same turn. Look for
`crossing detour on dry approach` to confirm the step passed the terrain
check. This correction cannot move the takeoff point.

When the nearest approach to a door fails, the planner can also check
positions around the door's full activation bounds. Look for
`autowalk door approach at` in the log. The position must have ground
support, a walk to it and a clear way to use the door.

### Missing navigation data

A partial guide may end near missing tiles even when both endpoints have loaded.
Even a two-point guide can indicate where to check for missing tiles.
If there is no usable forward walk after the initial retries, the planner
can still check the far side of a long outdoor trip. The mesh log records
`forward=0` for this case.
On an outdoor walk with a long gap, auto-walk can check for missing tiles near
the destination and the end of the guide. It announces the extra wait once. A
second consecutive check with no improvement ends the wait. The usual
limit is 16 retries including the initial checks. If an outdoor path
ends far from the target and a longer detour could still load, the
planner can monitor a wider area. The check can extend to 24 retries
only if the number of missing tiles keeps falling on every extra check.

A new request for a stationary target outdoors can pause before the
first step when the player is on dry ground. The navigator can keep
working while game time is paused. The trace marks this with `loading=1`
and the log pairs `autowalk map pause=1` with `pause=0`. The report gives
the pause count in `map_pauses`. When each pair has timestamps, it adds
the intervals in `map_wall_seconds`. This is the time the player waited,
including any planning work while paused. Do not add it to the search
times. There is no wall duration for an incomplete or missing pair.

The trace clock adds the engine’s frame intervals. A long blocking search
can take more real time than the trace records. The test timeout,
`first_command` and `map_seconds` use that trace clock. The last field
measures the sampled pause intervals and is absent on older traces.

When the game must keep running, auto-walk skips further waits after
the first check for the player's own tile while fighting or using a
timed movement effect. It skips the extra detour wait during
confirmation and for a moving target. If the mesh changes during the last
search, it can check for the turn again without another wait. The nearest
walkable point at the destination can change as new tiles arrive. The planner
projects the destination onto the updated mesh and looks for a walk from the
player before trying the reverse guide again. Look for
`autowalk found walk after projecting the updated destination` in the log.
The report lists these walks under `updated_goals` even if they stop later.

On an incomplete search the player can hear “The map is still loading.”
The engine checks for fewer missing tiles in the same area, some still
missing and work still pending. The note adds no wait. Look for
`autowalk incomplete map` with the original reason, the initial count
(`missing`) and the final count (`remaining`). The report lists these
refusals and stops under `map_loading`. The map may be incidental. A
repeat with the area loaded can test whether it mattered.

The report lists extra waits under `waited_for_detour` and records the count as `detour_waits` for each
journey. The log shows the mesh revision. A positive `missing` count records the
number of distinct unchecked tiles near those points. A zero can also mean
that the extra check did not run. A completed walk takes precedence over a refused intermediate search. That
search can still be counted under `limited`. It contributes no failed steps to the
refusal summary.

### Following a long detour

For an outdoor object or door, the planner can report a path at least one
cell long and twice the straight-line distance. The log gives both lengths
in game units. `long_detours` identifies these journeys in the report.
`longest_detour` gives the longest such path announced during the journey.
The distance on foot before an approved crossing appears in `approach`
on the confirmation line. `longest_approach` keeps the largest of those
distances in game units. If that first walk itself meets both detour
thresholds, the crossing warning includes its length before the choice.
The crossing keeps its own rules for a hit on the approach.

A detour can go further from the target for several minutes. Compare the
remaining path length and the trace before treating increasing distance
as a stall. Check `route_rejoins` for walks that rejoined a planned path
beyond a blocked turn and `last_risers` for adjustments at a final step.

At half health or less after a combat hit on the walk, the game can pause
once on a long detour or when blocked on a shorter walk to a fixed
outdoor target. In the pause log, `long` marks a long detour. The
`bypass` count gives the number of points left in a local correction.
Remaining distance includes that correction. A pause can come before
the first turn if the player is pinned. Check the seconds spent nearly
stationary (`stationary`), without getting closer on the path or to the
target (`noProgress`) and near the same spot (`nearby`). Half a second
stationary, or half a second nearby without progress, is enough. This check
is for walking on the ground, outside a crossing or jump.
Look for `detour paused`, `detour details`, `detour continued` or `detour changed`.
Compare `attack_pauses` with `attack_resumes`, combat hits, health loss and
deaths. Automatic confirmation can resume a walk that kills the character.
Report a deliberate cancellation separately from a navigation stall.

### Starting while swimming

A new request at the water surface can also run before nearby banks have
loaded. After an incomplete search, auto-walk allows three seconds for local
map progress. If fewer tiles are missing, it can wait up to eight seconds in
total. It checks twice a second and retries the full search once, as soon
as the mesh connects or at the end of the wait. Without local progress it
stops. It skips the wait and retry during combat or a timed movement effect.
The log records
`autowalk waiting for shore tiles` and `autowalk rechecking swim after navigation update`.
The report lists these journeys under `waited_for_shore` and `rechecked_shore`
and records counts as `shore_waits` and `shore_rechecks`. A bank that loads during
the first search can trigger an immediate retry.

### Searching beyond the first route

When the navigation mesh and authored pathgrid
cannot connect the trip, [the journey search](../../apps/openmw/mwaccessibility/walkjourney.cpp)
tries supported ground first. It can use the checked ends of both partial paths as starting
points for further exploration. When the destination tile is missing, it can also look for
ledges around the closest point reached on foot. Each proposed takeoff still needs a checked
walk to the edge. An unchecked pathgrid link cannot carry the actor across a gap.

On a dry part of a guide, a ray at the centre of the character can
fall between planks. The search checks for support on both sides
of that sample within the player's footprint. It checks height,
width, clearance and hazards. A wider break still needs a crossing.
`seams` counts those successful checks. None authorizes a jump.

The mixed search keeps the height and swimming state of each position. It can connect short
walks and swims, measured launch points, landings and stretches of damaging ground. For
example, a descent can lead to water, a walk across a bank and another crossing. A landing
alone is insufficient. The search needs a route to a position from which the original
target can be reached. From open water the search also checks both sides of obstacles,
whether the target is on land or underwater. A checked finish stays available while the
search looks for a cheaper path.

A swim can reach a usable bank even when the first walk from it fails.
The mixed search can reuse the measured turns into and across the water
and continue from that bank. It checks every step again and still needs
a connection to the target. In the log, `autowalk channel` gives the water
cost and the number of points in the proposed route. The `check` field
distinguishes an endpoint outside reach (`target`), a failed approach or
swim (`channel`) and a failed continuation from the landing (`onward`).
The decision's `channels` count records how many guides led back to
a bank in the mixed search. The report lists these journeys under
`channel_guides` and sums the checks across decisions for each journey.

Walking and swimming share the search budget, costs and parent links.
The second half of a mixed search reserves a quarter of its remaining
expansions for each newly connected mode. Walking on the starting
cliff counts until there is an actual exit from the water. A jump
to another dry shelf leaves the swim allowance intact. When a swim
connects to a bank, the walk from there gets its own turn. The same
rule applies in reverse to a swimmer walking between two channels. If all options on the starting surface run
out in the first half, it can take a second pass with half steps near
the start. It uses the same remaining budget and the same checks.
`fineSteps` counts those expansions in each decision. The report's
`refined_starts` lists the journeys where they occurred, including
rechecks. These are search attempts. The character may never move.

If the main search runs out near a land target,
the planner can try shorter steps from the closest checked ground, the
closest bank and the closest point on a water leg. Each attempt gets at
most 256 extra nodes. A proposed join
still has to pass the same guide checks, including clearance and hazards.

[Crossing checks](../../apps/openmw/mwaccessibility/walkcrossing.cpp) supply the geometry,
effect durations and estimated costs. [The movement controller](../../apps/openmw/mwaccessibility/autowalker.cpp)
can commit only to the first decision. It checks again at confirmation and takeoff,
then plans from the actual landing. It can stop if conditions change.

### Following a descent to the next walk or swim

If a dry approach ends at a drop, the planner can work backwards from
a usable destination or a bank that leads into water. It tests the walk
to a takeoff and the walk from the **predicted landing**, including
the turns on an intermediate ledge. A lower bank can be reached by
several dry descents. The crossing warning covers one decision. On each
landing, verify that the next offer starts from the actual new position.

The planner can preview movement against solid scenery with the player's
collision shape, speed and air movement. The preview uses a separate
body. It cannot move the player or trigger a scripted collision. Near a
railing the planner also checks headroom, jump height and the result of
a small change in launch position. Moving actors can still intervene.
The health estimate allows for a change in footing. Actual contact with
a slope can reduce the damage. A preview stops once enough movement
has been simulated to accept or rule out that landing.

In `autowalk dry descent`, compare `forecasts` with `rims` for probes of
mapped links and departures across an edge. `sills` counts checks of
standing jumps. `tightSills` counts rails rejected because a single
delayed physics update after takeoff could prevent clearing them.
`unstable` counts changes to a landing near the
alignment limit. `landings` can be positive without a complete route.
Check `joined`, `connected` and `limited` before inferring a way through.
A confirmed `autowalk descent` records the lip, heading, landing,
later damage estimate and any remaining drops on the way to water.

During confirmation, look for `autowalk rechecked dry descent`. The
planner uses the positions from the offer and tests the walking
sections, takeoffs, landings and final reach again. It can do this
even if the map has changed. `descent_rechecks` counts these attempts.
`descent_reconnected` counts complete routes found this way. When
`connected=0`, compare `paths`, `forecasts`, `landings` and `joined`
to see how far the check got. The planner may search again. Only
`autowalk crossing confirmed` records consent.

### Finding a bank and a submerged approach

`AutoWalkBlockedLandingSearchLimit` means a measured drop from above
was blocked and the search for another water entry was incomplete.
Check `blockedDrops` and `limited` together. Once the search has found
a water entry, a limit on the onward swim or dive takes precedence.

For an underwater target, follow the search from the last dry step
through the water to activation reach.

- `bankProbes` counts checks for a short descent into water.
  `bankAdjustments` counts nearby foot positions tried at narrow
  openings. `bankSteps` counts usable entries found this way.
  `entries` and `expandedWater` distinguish finding a transition
  from actually exploring swimming positions.
- If the target cannot be reached from the usual dive points,
  [the underwater search](../../apps/openmw/mwaccessibility/walkdive.cpp)
  starts from the connected surface positions. It gets a separate
  allowance of up to half the mixed search's initial position budget.
  It can turn vertically and horizontally. The planner sweeps the
  player's shape along each leg and checks the length of the dive
  and the breath needed to get back up.
- `diveOrigins`, `diveExpanded`, `diveObstacles`, `diveClosest` and
  `diveLimited` describe this search. A limit can leave routes unexplored.
  Zero origins means that no surface positions were supplied to this
  search. A direct dive can succeed without it. Compare `diveDistance`
  and `diveTurns` with the individual `autowalk dive` entries.
- During movement, `surface obstruction` records a blockage and the
  size of any local correction. It can rejoin the approved swim without
  skipping the dive or changing the landing.

The evidence file separates probes and confirmed movement.
`bank_entries` counts possible short entries. `bank_steps` counts
confirmed short entries. `dry_descents` and `water_descents` count
confirmations of simulated drops. Compare `swim_stalls` with
`swim_rejoins` and the outcome. A planned adjustment still has to work
in the game. Compare damage, hits and the estimate on the same journey.

To investigate a refusal before reaching the water, read these fields
in `evidence.json` in order. Counts include refreshes and rechecks.

- `bank_forecasts`, `bank_landings` and `bank_connections` distinguish
  simulated falls, possible landings and those with a checked walk to
  the edge. A lethal estimate can still produce an offer. These cover drops from the
  current level. For lower terraces, `lower_banks` counts banks found
  and `lower_drops` counts descents in the checked chains.
- `water_entries` counts transitions into swimming that were added to
  the search. `expanded_water` counts swimming positions explored.
  Neither one means the character actually went into the water.
- `dive_obstacles` counts blocked underwater steps. `dive_closest`
  is the smallest logged distance in game units between an expanded
  underwater position and the goal. It is absent or null when no such
  position was explored. It does not measure activation reach.

## Read the planner log

Search `openmw.log` for `autowalk decision`. The line records the start, goal, outcome, localized
reason key, elapsed planning time in milliseconds and whether this was a confirmation recheck.
A `result=refresh` means the game loaded new navigation tiles during a mixed search. The
first search can yield once to check the updated map. Only the subsequent decision counts
as an offer or refusal. The report lists these journeys under `refreshed`.
`expanded` counts positions searched. `expandedWater` counts the subset on a water leg.
`approachNodes` counts extra nodes used for short steps near the destination.
`approachBlocked` counts proposed joins that failed on rechecking.
`risers` counts supported rises checked in a single step on a guide.
The floor has to rise in the direction of travel, have support across
the step and leave space to stand on the far side.
`guided` counts positions added using checked guides.
`corridors` counts additional map queries made from reached positions.
On a refusal, each `autowalk corridor` log entry pairs the proposed
`end` with the last point checked (`last`) and the waypoint being
tested (`next`). The result can be an empty route, a failed step, a
hazard, a mismatch with the ground or swimming height (`support`),
a search limit or a checked guide. A checked guide can still end
short of the destination.

### Checking takeoffs and landings

`jumpSpeed` is the current jump velocity in game units per second. During a ledge search,
`takeoffs` counts clear launches, `landings` counts those with a checked descent and
`wetLandings` counts the subset reaching deep water. `missedApproaches` counts proposals
where the player could not reach the launch by a straight walk or the suggested path.
`deflectedApproaches` counts the subset where a short straight approach looks open
at the centre, but a full-body movement check stops short or slides past the turn.
The `deflected_approaches` count includes repeated checks at confirmation.
On a raised sloping rim, the walker aims closer to the centre before checking the
landing from the real position and both sides. A failed side check still stops the walk.
After touching down, `autowalk supported at landing` records a steep centre sample
with the forecast ledge still underfoot. Check that the player is at rest, that
the movement simulation finds stable support and that the next descent needs
a fresh decision. The walker must never reverse towards the edge in midair.
These probes can overlap. `probedWalkEnd` records a ledge search around the closest
position reached in the dry search. `departures` counts
verified descents passed to the graph when the map cannot supply an onward route.
`waterDepartures` counts those landing in water. The search keeps separate space
for dry and wet landings so that several nearby shelves cannot crowd out a channel.
`closest` measures distance in game units to the planning goal, which can be a surface point
above a dive. A negative value means no graph position was expanded. Otherwise
`nearest` records that position and `nearestSwimming` its movement state. `blocked`, `rejected` and
`hazards` count failed checks, including attempts on side branches.

### Identifying hazards and blocked steps

`hazardChecks` counts detailed footprint checks during graph search.
The planner uses the world collision bounds of scripted hazards to skip checks
outside the reach of all nine footprint rays. It collects those bounds afresh
for every proposal. If it cannot determine the bounds, it checks every sample.
A bound alone never establishes contact. The rays must hit the damaging surface.

`launches`, `fields`, `entries` and `exits` count checked jumps or descents, damaging strips, water entries
and exits added to the search. The `blocked` count is split by the first
failed check. Look for `noSupport` when the ground is out of step range, `steep`
on excessive slopes, `waterBlocked` for deep water or failed channel checks and
`clearance` for obstacles at body or head height. If every failed step
gave the same reason on a walk, the search can report a lack of support,
excessive slope or insufficient room. This requires an exhausted search
with no competing hazard or crossing. A search that hits the node limit
still reports the limit. `blockedDrops` counts obstructions above a water
landing in the connected search. `diveBlocked` and `diveOutOfReach` record attempts
to reach a submerged target from the surface. If the search reaches its
limit in water before it gets close enough to test a dive, the message
identifies the unfinished swim. These counts do not measure player actions.
`limited` means a search used its allotted expansions. It does not prove that the route is
impossible.

### Diagnosing a stop after departure

Check `autowalk crossing stopped` and the trace.
If a waypoint could not be reached, `autowalk crossing stalled` includes the following
point, the distance and whether the character had ground or swimming support.
The reason distinguishes a stall before commitment from one during a water
crossing or the final dive. For an ordinary walk, `autowalk stopped at`
records the next point, distance, remaining waypoints, ground state and recovery
attempt. If the character tries a running sidestep, compare the `from`
position in `autowalk recovery stall step` with `start` in the next
`autowalk repath`. Auto-walk checks the route from the actual position
after the step. On a slope, a raised foot can still overlap the blocked
spot. The local search checks horizontal distance and body height
separately. If it fails, `autowalk no stall detour` records the start,
goal, nearest distance, positions searched and counts of blocked steps.
`occupied` counts checks at the blocked spot or around a person. Other
recovery options may still succeed. When `autowalk recovery stall detour`
has `retry=1`, the local search has tried again. For a distant turn
it leaves room for the character to turn clear of the obstacle on
the way back to the path. `first` records the first point of the detour.

When the turn itself is blocked, look for `replaced` and `goal` in
`autowalk recovery stall detour`. They give the number of nearby points
replaced and the point where the detour should rejoin the path. A
failed attempt to get round that turn logs `autowalk rechecking route
after blocked detour` with the position, attempt count and seconds
without progress. The fresh path gets a chance to move the character
before the next stall check. The overall limits still apply.
The report groups these journeys under `replaced_turns` and
`blocked_detours`. Each journey records the number of points replaced
and the number of replans after a blocked detour.

### Measuring progress and changes of direction

A failed jump check on a raised step logs `step-charge stopped`
with a reason and position. It counts as a stall, even if the player
stopped before the jump. For a timeout or repeated reversal, `autowalk progress check`
records the remaining route length, the best length so far, the horizontal
distance to the goal and the time without progress. A new stable detour
has its own length measurement. If the game replaces it with an ordinary
walk, `autowalk replaced detour` records the old best, the new distance
and the time without progress. Changing the route leaves the clock
running. Routine updates to the same walk keep the previous best.
`repeated=1` records the return to an earlier stalled position and height
after several attempts, even if a detour temporarily left the area.
When recovering near a bank, `autowalk wading onto bank` records where
the character is standing and the exit still ahead. The character is
already on foot. The floor directly under the centre of the body can
still be too low for the usual margin for turning. Check for this line
before `autowalk reached shore` when leaving the water on a ramp.

If the player finds footing on the bottom before a dive, look for
`autowalk wading turn before dive`. A successful `clear=1` check joins
the next surface point in the approved channel. Check that the player
has already been swimming, the entry and dive start stay intact and
the turns under water still follow the approved route. A failed
connection must not authorise a jump or another water entry.
For a foot caught on the bottom, `autowalk surface obstruction`
includes `wading=1`. A detour adds one supported step in the same
channel after a movement preview. It can rejoin a long leg nearby
or bypass one blocked surface turn. It cannot change the approved
dive point or underwater turns. A delay can use up Water Breathing.
Check the new estimate before the dive. The `autowalk wading step`
line counts directions tried, departures
that reached the physics preview and attempts to rejoin the path.
A sideways or slightly backward step still needs a clear return.
If it would cut the same corner on the way back, the walker can
keep the offset past the turn and check both legs of that return.
If another swimmer blocks the surface leg before a dive, both
the detour and the return to the original heading must stay at
the surface. If a second swimmer blocks the first sideways stroke,
`changeSide=1` records a single attempt on the other side of the
same obstruction. After completing a turn, the player can also take
a shorter checked leg back to the original channel. Preserve the
dive start and every underwater turn.

For a detour in the shallows, `autowalk wading approach` records
the point count and the first turn. On the way out of the water,
`autowalk wading exit detour` records a check for a way round on foot
to the approved bank. A successful check has `clear=1` and appears
under `wading_exits` in the report. A correction at a narrow exit
avoids the blocked spot without reserving the extra turning space
of a second attempt on land. If momentum carries the character
past a turn, `autowalk passed detour corner` reports how many points
remain after checking support, clearance and hazards toward the next one.
It includes the horizontal distance to the turn and the height above it.
When the front of the character is already on a higher step, `autowalk
reached detour tread` means the game found the expected lower tread
directly below the centre of the character.

### Checking whether you reached the target

A door on a slope can be in reach from the last point of a partial
path. `autowalk within reach at final step` means that the target
was in reach from the character's actual position as they walked
past that point. Compare `remaining`, the horizontal distance to the
last point, with `projected`, the distance to the intended approach.
The report lists these journeys under `final_step_reach`. They
still need a successful arrival and a clean exit to pass.

If the final approach is blocked, the character may slide along a rock
while the door is already in reach. `autowalk within reach while blocked`
records a successful interaction check from the actual position. The
report lists these separately under `blocked_reach`. Compare `stationary`
with `noProgress` and `nearby` to distinguish a standstill from sliding.

When the route ends short, `autowalk interaction approach` shows whether
the character reached the endpoint, has ground contact and has already
tried a final approach. The remaining distance and rise are measured
to the intended approach point. If the ground at that point is out of
step range, `autowalk rechecking approach from actual footing` records
one more search from the character's position. The `approach_rechecks`
list includes these journeys even if the new approach succeeds.
The separate `stopped short` entry measures distance to the target.
A stall on a stable route can trigger `checking updated navigation`
once if the mesh has changed. A `short step` means both parts of a correction
back to the same turn passed the dry movement checks.

On ordinary walks, `recovery stall actor` records the position and half extents
of a body in the forward probe. A detour `around actor` uses that footprint
and the player's turning clearance. A separate `moving past actor` message
records the fallback attempt to pass through a crowded spot. Neither probe
alone counts as a stop. A terminal `stopped short` entry distinguishes an
actor ahead, a trapped or locked door, target loss, failure to catch up with
a moving target, fall protection and a blocked or out-of-reach interaction.

### Water, headroom and changing effects

A land route can have shallow endpoints but run through deeper water.
`autowalk walking around deep water` records both ends of a detour and
the number of turns. The report lists these journeys in `water_detours`.
It can include a detour found while checking a possible approach, even if
the player took a different route. `autowalk rejected deep water` with
`limited=1` means the local detour search used its budget. The main search
can still try another way. `autowalk rechecking before deep water` records a
stop to check the actual direction of travel, listed in `water_rechecks`.
Compare `from` with the
predicted horizontal `contact`. If the route still leads into deep water
at the same spot, look for `AutoWalkDeepWater` and `check=turn`.

For a short dive from the surface, the search can try a closer dive
point while retaining a clear direct descent as an option. A shortage
of air prompts a decision. It does not rule out that descent.
`autowalk dive estimate` records `toDive`, `underwater`, `surface`,
ordinary `breath` and Water Breathing at the warning and at the dive
(`breathing` and `coverage`). Compare these estimates with
`autowalk diving` and the change in `walkSeconds` since confirmation.
The [crossing checks](crossings/README.md#choosing-a-dangerous-crossing-mw-45)
also measure an immediate attempt to surface after auto-walk ends.

If a new Water Walking effect leaves too little headroom on a swim,
`autowalk remaining channel blocked` records the endpoints of the failed
segment. A `water walking detour to the same bank` needs a new offer and
confirmation. Check the actual total distance on the confirmation.

### Rechecking the crossing before moving

During confirmation, `autowalk rechecked descent` records whether the original
approach, launch, landing and any channel through the water still match.
For swims starting on foot, look for `autowalk rechecked channel`.
For a channel found directly on the mesh, `autowalk rechecked original channel`
records the original guide length in points and whether the physical checks
still gave a connection. A new mesh query can fall short even when the
original channel remains open.
The engine can use an updated map to verify the walk from the bank.
If the map still has a gap, `autowalk rechecked walk from landing` records
the size of the original guide that passed the physical checks again.
A failed check logs `autowalk could not recheck crossing check=` with the stage.
The engine still checks the current risk, effects and destination.
If the offer no longer matches, look for `autowalk crossing changed`.
The reason identifies the first difference found. Compare
`previousDamage` with `currentDamage` and `previousSeconds` with
`currentSeconds`. A longer duration can change whether a spell will
last long enough. If there is no replacement proposal, the current
numbers are zero. If a complete ordinary walk has become available
from the start, the player hears about the alternative. If the original
crossing still checks out, the player can confirm it or cancel and
start a fresh walk. A change in the actual risk before takeoff can also
trigger a new decision. Compare `autowalk takeoff assessment` with the
latest confirmation, including the cost of any later falls.

If the player finds footing short of the last swim point,
`autowalk wading exit` records the remaining distance, rise, support
and whether a walk to the approved bank was possible.

On a confirmed approach, `detour on dry approach` records a correction away from
the final run-up. Another correction requires walking farther along the approach
than the maximum length a detour can add. The planner requires a supported walk
with no damaging terrain. It keeps the approved crossing and skips this correction
for a gap, a sill, damaging ground, Water Walking or Levitation.
On a long straight stretch a detour around a person or creature must
rejoin the slope before the same bank or before the final turns leading
to a drop. `approach occupied` records the position, the number of
proposed detour points, the remaining turns, the distance to the next
one and both body radii. A stalled approach with someone in the
forward probe reports `actor-ahead`. The probe does not establish who
caused the stall.
When the final recheck fails, look for `before-commit` with the reason for a failed takeoff,
landing, swimming channel or terrain check. For a missed takeoff, `autowalk takeoff offset`
records the horizontal and vertical differences from the launch point.
`autowalk descent lip` identifies a rim forecast, the measured sill
height and any extra rise allowed for a sloping takeoff. The log keeps
the full coordinates of the launch, aim and predicted landing. If
the rim check fails at takeoff, `autowalk rim check failed`
distinguishes clearance, jump height, a missing landing straight ahead
or to the side, and disagreement between landings. `side` is the
signed offset from the centre in game units. `drift` compares the two
landing positions and is −1 if there was no pair to compare.
A standing jump logs `autowalk sill` with the initial timing estimate.
Compare `advance` with the `threshold` in `autowalk advancing over sill`.
The second entry records the height when forward movement was requested
and the estimated delay in seconds from input to motion. The controller
uses frame durations during the ascent and keeps the original measured
height, clearance and speed.

On a steep ramp, `rise` is the extra height of the uphill part of the
player's footprint above the centre. The planner verifies the slope out
to the corner and includes the rise in the estimated drop.

## Test the runner without starting OpenMW

```powershell
python scripts/autowalk/test_explore.py
```
