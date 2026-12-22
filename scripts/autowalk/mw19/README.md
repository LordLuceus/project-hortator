# MW-19 collision comparison

These placements reproduce the starts used to compare player collision shapes in OpenMW. Each direction starts a
new game so a failed approach cannot change the next test. Treat these as diagnostic routes. Some configurations
fail on the tested revision.

See the [extended comparison](../collision/README.md) for the narrow tomb passages, cave,
stairs, bridge and outdoor terrain. It uses the same movement stats and collision settings.

- [Climb](arkngthand-climb.json) starts at the lower door in Arkngthand, Hall of Centrifuge and targets the
  entrance to the Molag Amur Region.
- [Descent](arkngthand-descent.json) starts near that entrance and targets the door to the Cells of Hollow Hand.
  The two doors share a record ID. Their placement coordinates distinguish them.
- [Return](arkngthand-return.json) checks the climb from the arrival position of the lower doorway.
- [Archer](andrano-archer.json) and [shrine](andrano-shrine.json) repeat both directions of the
  Andrano pit gallery using scanner targets. Run them with the collision runner to clear the tomb first.
- The [ash room](andrano-ashes-return.json), [lower chamber](andrano-lower-return.json) and
  [chapel](andrano-chapel-return.json) returns start inside the room and go through the initially
  closed door to the start of the corresponding outward trip.
- [Chapel to skull](andrano-chapel-skull.json) starts near the lectern like the chapel return,
  then targets the quest skull through the next door.
- From the lower chamber, target the [west chest](andrano-lower-west.json) or the
  [skull](andrano-lower-skull.json). Only the skull route requires going through the junction door.
- [Mzahnch climb](mzahnch-up.json) and [descent](mzahnch-down.json) test a second Dwemer ruin.
  Run them with the collision runner for the cleared dungeon and the check for unguarded drops.
- [Lighthouse activation](lighthouse-stand.json) checks the scanner at the foot of the stairs in
  Seyda Neen. The collision runner faces the player south toward the lower door.
- [Last turn](pelagiad-last.json) starts one turn below the Pelagiad Guard Tower roof hatch.
  Compare the remaining path with a full climb from the basement.
- [Bank return](bank-renee-exit.json) starts downstairs near Renee in Old Ebonheart, Briricca Private Bank
  and targets the exit. It requires Tamriel Rebuilt. Pair it with
  [the entrance route](../bank-entrance-renee.json).

For a basic placement check, use the normal [route harness](../README.md) from the project root.

```powershell
python scripts/test_autowalk.py scripts/autowalk/mw19/arkngthand-climb.json --repeat 3
python scripts/test_autowalk.py scripts/autowalk/mw19/arkngthand-descent.json
python scripts/test_autowalk.py scripts/autowalk/mw19/bank-renee-exit.json
```

These commands use the default fresh character and cell state. A fresh hall contains live opponents.
To repeat the two Arkngthand walks with the MW-19 character and the hall cleared, use the
[collision runner](../collision/README.md). For example, to check stock Rotating Box, run

```powershell
python scripts/autowalk/collision/run.py --configs off1 --cases arkngthand-descent arkngthand-climb --repeat 3
python scripts/autowalk/collision/run.py --configs off0 off1 --cases arkngthand-climb arkngthand-return --walk --repeat 3
```

The second command checks both return starts with always-run disabled. Record health loss as well
as the final position. A hazard arrest can put the player back on the ramp after landing damage.

For the full set of measurements, use the separate evidence kit or reproduce the following conditions
in isolated profiles.

## Comparison conditions

- Leave Surus Velvus, Frink Ruuz and Cristus Lync dead and present. Removing these references can change which
  navigation meshes are available. Start the climb facing yaw −3.0137 radians and the descent facing south.
- Use the same male Dark Elf with always-run enabled, Speed 100, Athletics 43, Acrobatics 52, carried weight
  244.3 of 330, run speed 339.168 and current health 51.273. Health matters for fall arrest.
- Run each route with `[Game] actor collision shape type` set to 0, 1 and 2, first with stock actor meshes and
  then with the Jammings Off mesh-only data. Use a fresh navigation cache for each launch. In the bank,
  test the Bar Door both ways. Record separately whether the stair door was open at the start of the return.
- Check the winning `meshes/xbase_anim.nif` and `meshes/base_anim.nif`, the effective shape and the player's
  half-extents inside the cell. The configured number alone does not identify the collision geometry.

## Results with always-run enabled at e356917c67

| Actor meshes | Setting | Effective shape | Half-extents | Descent | Clean climbs |
| --- | --- | --- | --- | --- | --- |
| Stock | 0 | Axis-Aligned Bounding Box | 29.28, 28.48, 66.5 | Pass | 3 of 3 |
| Stock | 1 | Rotating box | 29.28, 28.48, 66.5 | Pass | 3 of 3 |
| Stock | 2 | Cylinder | 29.28, 28.48, 66.5 | Pass | 0 of 3 |
| Jammings Off | 0 | Rotating box | 22, 22, 65 | Pass | 0 of 3 |
| Jammings Off | 1 | Rotating box | 22, 22, 65 | Pass | 0 of 3 |
| Jammings Off | 2 | Rotating box | 22, 22, 65 | Pass | 0 of 3 |

A clean climb reaches activation range without a platform fall, intervention by fall arrest or manual correction.
The comparison additionally activated both doors and checked the destination. The normal harness stops at reach.
All 12 failed climbs left the upper platform near (−843, 2627, 1368) after turning toward (−782, 2836, 1539).
Fall arrest caught each plunge. With direct movement, aiming farther west toward (−1024, 2695) before turning
allowed all four affected configurations to walk the entire climb without jumping. See MW-20 for the traces.

The table applies to the hall with the three defeated actors present and a 60 fps limit. In a separate
empty-hall test, stock Rotating Box fell once in three climbs. With Jammings Off, the player had no matching navigation mesh. All
three modded settings took a direct line off an earlier ledge without arming fall arrest. See MW-22.

## Paired climb checks

The [extended results](../collision/README.md#findings-on-e356917c67) include three attempts per
pace from each of the two lower starts with the defeated actors present. Both stock boxes passed
all six running climbs. At walking pace the stock Axis-Aligned Bounding Box passed all six. Stock Rotating
Box passed one of three from the logged position and none from the doorway. The other five walks
lost 17 to 18 health before hazard arrest moved the player back. Stock Cylinder and all three
Jammings Off settings failed all six climbs at both paces.

The paired comparison uses a 60 fps limit. Repeat both starts at other limits before
evaluating the upper turn. With the default 300 fps cap, stock 0 passed six climbs at
each pace. Stock 1 fell on all six runs and all six walks. Fall arrest caught the runs
before landing. The six walks lost health before hazard arrest moved the player back.
Stock 1 also fell on all six runs at 120. At 144 the same starting point could give
a clean run or a fall.

```powershell
$climbs = 'arkngthand-climb', 'arkngthand-return'
python scripts/autowalk/collision/run.py --cases $climbs --configs off0 off1 --fps-limit 300 --repeat 3
python scripts/autowalk/collision/run.py --cases $climbs --configs off0 off1 --fps-limit 300 --repeat 3 --walk
```

## Bank checks

Score dialogue or the exterior transition as well as movement. A jump elsewhere on the route does not
establish how the character crossed the counter. Inspect the height near (3036, 3034) at the bar.
The floor is near z 15105. In direct movement tests, the smaller modded character walked through the
open gap. Stock Rotating Box could pass sideways near x 3036.63. With the bar closed, a running jump
could get across. The locked cell and interaction through the floor remained blocked in all six settings.

The bank comparison used three trials with each Bar Door state in each direction and at each pace.
Each trip to Renee started at the entrance. Each exit started near Renee with the stair door open.
Runs had always-run enabled and walks had it disabled. The two conversations with Accius and Marlena
are separate checks.

| Meshes and setting | Run to Renee | Run out | Walk to Renee | Walk out |
| --- | --- | --- | --- | --- |
| Stock 0 | 0/6 | 0/6 | 0/6 | 0/6 |
| Stock 1 | 3/6 | 6/6 | 0/6 | 4/6 |
| Stock 2 | 6/6 | 6/6 | 6/6 | 6/6 |
| Jammings Off 0 | 3/6 | 6/6 | 3/6 | 4/6 |
| Jammings Off 1 | 3/6 | 6/6 | 4/6 | 5/6 |
| Jammings Off 2 | 3/6 | 5/6 | 3/6 | 5/6 |

With Jammings Off and the bar open, running to Renee passed 9/9 and walking passed 1/9. With
the bar closed, running passed 0/9 and walking passed 9/9. The successful walks used recovery
jumps. Check the actual counter crossing even when the character eventually reaches dialogue.
Starting downstairs with the stair door closed changed the result again. All twelve walking
exits failed in that separate check, including the two with stock Cylinder.

See MW-21 and MW-23 through MW-25 for the failed approaches and returns. The MW-19 evidence bundle
includes the profile setup, exact inputs, per-frame traces, announcements and test-only instrumentation.
