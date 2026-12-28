# Hazardous crossing checks (MW-42)

Run from the repository root with a working OpenMW profile, Morrowind and a
[route harness](../README.md) build. The full suite needs Tamriel Rebuilt
for Ebon Tower, Gol Mok, Bal Foyen, Hlerynhul, Akamora, Teyn and Marog. The Vivec,
Buckmoth, Sorkvild and platform tests use base-game content. The runner
uses the stock collision fixtures in disposable profiles, clears fish and
suppresses audio and speech.
Use `--visible` on Windows to watch. No Quicksave is needed. Use the runner
below to set the character's skills and effects. The route JSON alone
doesn't grant Slowfall.

For a start on foot the runner checks the order of water confirmations
and entries into swimming depth. It fails on an unapproved swim even
when the character gets back to shore and reaches the target.
See [how the monitor checks permission](../EXPLORATION.md#checking-permission-to-swim).

```powershell
.\build_dev.bat
python scripts/autowalk/crossings/run.py
```

To repeat the reported trips with the default Slowfall spell, without it,
from open water, after opening the HUD and from the tomb, run

```powershell
python scripts/autowalk/crossings/run.py --cases kreshweed-spell kreshweed-healthy kreshweed-water kreshweed-hud tomb-grotto
```

See [the expected results](#reported-crossings-and-expected-results) and
[how to read the traces](#reading-the-results-and-trying-other-collision-shapes).

For a Morrowind-only check of the approach, spell changes and separate
crossing decisions, run

```powershell
python scripts/autowalk/crossings/run.py --cases island island-cast island-expire island-wade gap drop lava lava-stop
```

## Checking restarts and the wait for the map

```powershell
python scripts/autowalk/crossings/run.py --cases kothol-foot farusea
python scripts/autowalk/crossings/run.py --cases ahinipalit-close addai-mid endrovel endrovel-mid map-cancel map-hud bapatipi
python scripts/autowalk/crossings/run.py --cases shaamishalk-cancel hlaalu-cancel
```

- `kothol-foot` starts below the last ledge on the way to Kothol.
  `farusea` approaches a different door. When the character stops
  making progress, the door must be within activation reach from the
  actual position. Check for arrival before any recovery step or jump.
- `ahinipalit-close` starts about 9 metres from the target on a previously
  successful uphill walk. It must reach the door without a jump.
- `endrovel` starts at Hlersis. `endrovel-mid` restarts after a slide
  on the way to Endrovel Ancestral Tomb. Both should reach the tomb
  on foot. The new walk gets no hint about which way to turn.
- `addai-mid` restarts on the slope between Marananit and Addai Mine.
  The character can slip past a turn on the hillside. Check for arrival
  on foot. When the original path is within reach again,
  `rejoining route after blocked detour` can include `slipped=1`.
- `map-cancel` cancels while loading the route. `map-hud` opens and closes
  the accessible HUD during that wait, then completes the walk. Check for
  `autowalk map pause=1` and `autowalk map pause=0`. The `loading` column in
  `trace.csv` distinguishes a map wait from a crossing decision.
- `shaamishalk-cancel` and `hlaalu-cancel` each require a long walk to
  the start of a crossing. Check that the warning and Home both include
  that distance. Cancel before the first step.
- `bapatipi` starts at Ghundabalit Egg Mine. The path can lead far away
  from the destination before turning back. Allow several minutes. Check
  for the detour announcement and arrival beyond the bend. These cases
  reduce aggression. See [Following a long detour](../EXPLORATION.md#following-a-long-detour)
  for separate checks with ordinary combat enabled.

The runner requires the pause to be in effect from the first announcement.
During an ordinary decision the trace must show no movement input or
changes in position, health, fatigue or breath. The cases that send
`advance` deliberately unpause to simulate a change before confirmation.

## Checking a series of descents

```powershell
python scripts/autowalk/crossings/run.py --cases chunzefk-mid chunzefk-cancel chunzefk-ledge vas-wreck vas-cancel
python scripts/autowalk/crossings/run.py --cases bosara-barracks bosara-barracks-cancel bosara-barracks-ledge
python scripts/autowalk/crossings/run.py --cases nasinammu-actor ghundabalit-actor
python scripts/autowalk/crossings/run.py --cases nasinammu nasinammu-block nasinammu-cancel nasinammu-ledge nasinammu-slope
python scripts/autowalk/crossings/run.py --cases massunat massunat-cancel madas suran-beach
python scripts/autowalk/crossings/run.py --cases gorne-railing koranyon koranyon-cancel oran-manor oran-manor-cancel
python scripts/autowalk/crossings/run.py --cases tel-mothrivra tel-mothrivra-slope tel-muthada tel-muthada-cancel tel-muthada-ledge
```

- `tel-aruhn-entry` starts in the Tower Living Quarters. Check that the
  body would slide past the first ledge, a second approach works and the
  single approved drop costs no more than the warning.
- `vas-wreck` leaves a low ledge and reaches the cabin on foot.
  Cancelling must leave the character above the drop.
- `nasinammu-actor` and `ghundabalit-actor` put a stationary person on
  a straight stretch well before the first drop. Check for an obstruction
  at that position, a detour with collision still on and a return to the
  approved crossing. The actor must stay put during the detour.
- `chunzefk-mid` and `nasinammu` need two drops. Accept the first and
  decline the next with the corresponding `-cancel` case. Check that the
  walk stops on the terrace. The `-ledge` and `-slope` cases start fresh
  partway along the journey.
- `bosara-barracks` leaves the barracks. The first landing is below the shop.
  The original plan has three descents. Check the combined cost of the
  later falls and cancel on the first landing. Starting from that ledge,
  auto-walk must still be able to descend to the foot of the hill. In
  the full run it finds a walk after the second drop and can skip the third.
- `koranyon` and `oran-manor` need standing jumps over low obstacles.
  Check the first warning for a jump and a health estimate. At Oran
  Manor, check for two separate offers and two jumps. The second offer
  must allow cancellation on the roof.
- `massunat` starts in Uddanu. The feet can end up slightly higher than
  expected at the wall. The jump still needs a fresh check of the crest
  height, the landing and the damage. Only the first descent needs a jump.
- `madas` walks down the beach before diving to the grotto. Check that the
  approach uses the wading route instead of stepping off a nearby shelf.
- `suran-beach` leaves Dirara's Farmhouse for Suran, crosses the water
  and climbs to the manor. A shortcut past one turn in the approach
  must leave room for a detour around the next obstruction.
- `tel-mothrivra` descends twice, then goes around the hill.
  `tel-muthada` warns of the cost of the lower drop before leaving the
  upper ledge. Check the estimated cost of each approved fall against
  the actual loss of health. Look for `dryDescent=1` at confirmation and
  a fresh `autowalk descent lip` check at takeoff.

### From a terrace into water

```powershell
python scripts/autowalk/crossings/run.py --cases puzzle-canal-high puzzle-canal-ledge puzzle-canal-bank puzzle-canal-air
python scripts/autowalk/crossings/run.py --cases puzzle-canal-west puzzle-canal-east puzzle-canal-cancel puzzle-canal-ramp
python scripts/autowalk/crossings/run.py --cases underworks underworks-cancel para-ad para-ad-breathe
```

At the Puzzle Canal in Vivec, `puzzle-canal-high` needs **four separate
decisions**. Check for three landings on foot, followed by a drop into
deep water and the swim to the grate. In the log, `dropsToWater` should
count down from 3 to 0 at takeoff. The `-ledge` and `-bank` cases cancel
on different levels before entering the water. With only three seconds
of breath, the walk must refuse before the first drop.

The two lower approaches climb a ramp to reach a suitable edge. The
Underworks approach also needs a turn underwater. At Para-Ad Grotto,
check for a breath warning that prevents the dive, then repeat with
Water Breathing and check for arrival.

The `gorne-railing` case starts on a high balcony. The current character
can jump the lower walls at Koranyon and Oran Manor. The higher rail at
Gorne is within one physics update of the theoretical maximum. Check that
the character stays put when the jump cannot be verified.

## From the bank to a submerged target

```powershell
python scripts/autowalk/crossings/run.py --cases baris baris-bedroll baris-barrel baris-entrance baris-surface
python scripts/autowalk/crossings/run.py --cases baris-cancel baris-air baris-breathe vesi-kollop vesi-kollop-bedroll vesi-kollop-cancel
python scripts/autowalk/crossings/run.py --cases vassamsi mudan clovis-gold remote-crate overgrown-chest lugrub
python scripts/autowalk/crossings/run.py --cases ules ules-swimmer gol-swimmer
```

The Narsis cases start near the alchemist’s door. In `narsis-kollop`,
accept one crossing to the submerged shell. The trace must show a
swim, a stretch on foot and a return to swimming before arrival.
The shell may be within reach before the character’s head goes under.
The companion case `narsis-cancel` must stay on land.

The Vesi-Dur Grotto cases target Baris the Diver or a nearby Kollop.
The first three Baris cases start at the shore positions from the
playtest. `baris-entrance` starts near the door and `baris-surface`
starts afloat. The JSON locates the placed actor by record and feet
position. The live scanner supplies the aiming point. The approaches
must work without supplied turns. At the bedroll, a person can stand
on a turn. Check for a dry detour if the approach stalls.

Check the brief warning, the details on Home and the confirmed swim.
The route to Baris must turn underwater and finish within activation
range. No return swim is performed. `baris-cancel` repeats the details
before cancelling. `baris-air` and `baris-breathe` repeat with only
three seconds of breath, first without and then with Water Breathing.
Compare with the pearl containers in Vassamsi and Mudan grottos.

In the Underground Stream at Gnisis, `lugrub` descends a long ramp to
the water. A person can block the approach. If so, check for a detour
that regains the ramp before the original entry and finishes the dive
to the axe.

`clovis-gold` checks stepping off a short ledge before turning down.
`remote-crate` starts submerged and comes up for air before a proposal.
`overgrown-chest` needs a turn under a low roof. The two `-swimmer` cases
put a colliding actor in the surface route. Require a checked detour
around that actor and arrival at the original destination.

## Timing a standing jump

To exercise the timing of a standing jump near the limit of your character's
reach, repeat these trips with different frame rate caps. The default cap is
60 frames per second. The frame rate the computer achieves can be lower.
The summary stores the cap. The log records the measured rise, jump speed,
air speed, frame and physics step durations and the initial estimate of the
height at which to move forward. The controller updates this estimate from
the frame durations during ascent. Two slow frames in a row can bring
the start of forward movement earlier. One isolated slow frame has
less influence. `autowalk advancing over sill` logs the
updated threshold, actual height and estimated input delay. Compare the
first forward input in the trace with the first change in horizontal position.
Include `tower-loaded` and `kreshweed-loaded` to exercise a short standing
jump while walking with a heavy load.

```powershell
python scripts/autowalk/crossings/run.py --cases tower-spell-tiles kreshweed-spell --fps-limit 30
```

The Tamriel Rebuilt case near Hlerynhul starts outside Valeti's Apartment
and heads for the Age of Peace. It requires one standing jump, a dry landing
and a walk to the ship. Run it with the Kreshweed spell case to check that
the original crossing still works if the onward walk loads during the warning.
The timing of that update varies. Look for `autowalk rechecked descent`
in the log when the game rechecks a descent found by the mixed search.

```powershell
python scripts/autowalk/crossings/run.py --cases hlerynhul kreshweed-spell
```

## Reaching plants and underwater ingredients

The plant samples also exercise the approach to small targets.
The Saltrice near Zaintiraris needs a walk followed by one swim.
The Stoneflower in Teyn needs a walk uphill, without swimming or jumping.
When the route from the shore changes while paused, look for
`autowalk rechecked channel` in the Saltrice log.

```powershell
python scripts/autowalk/crossings/run.py --cases saltrice stoneflower
```

Two Spotted Gillsieves in Tamriel Rebuilt have different approaches.
From Old Dren Plantation, a long walk with several tight turns leads
to a single swim. Look for `detour on dry approach` if a foot gets caught.
From the guard tower in Ald Iuval, the first landing costs health.
The game must warn about the fall, stay within the estimate and
ask again for the swim and dive.

```powershell
python scripts/autowalk/crossings/run.py --cases plantation guard-tower tel-aruhn-entry
```

## Two descents at Hlormaren

The `hlormaren` case from the outdoor sample walks from the dome
towards the lower keep. It turns for a standing jump near a ledge,
then needs a second decision on the lower level. It must come to a
stop for takeoff, get two approvals and reach the door. Run it at
different frame rates to check braking on the final approach.

## Walking around a person on a deck

To check a blocked walk, run the two deck tests. A stationary NPC appears
after planning, once in the centre and once near the edge. Both require
a measured walk around the NPC with collision still on. The second test
requires the wider side of the deck.

```powershell
python scripts/autowalk/crossings/run.py --cases actor actor-side
```

## Swimming under piers and diving

To check headroom in deep water, run

```powershell
python scripts/autowalk/crossings/run.py --cases pier-swim pier-walk pier-cast pier-low
python scripts/autowalk/crossings/run.py --cases pier-dive pier-under pier-cancel pier-blocked
```

These cases place a low deck on the Vivec crossing and a wider one over
a submerged point using solid crates. The swimmer should pass underneath.
Water Walking requires a detour around the first deck. With `pier-cast`
the swimmer gains Water Walking en route. Check that the player is offered
a new path to the same bank and walks around the deck only after confirming.
Lowering the narrow deck makes the swimmer go round as well.

The wider deck covers a submerged point. With the deck at height 86,
`pier-dive` can swim above the point before diving. At height 40 the
swimmer still fits below the deck, but has to dive at the near edge.
`pier-under` must reach the point this way and `pier-cancel` must stay
at the surface. In `pier-blocked` the deck is at −166, across the
destination. The search must stop before moving and identify the
unfinished dive search.

For short dives from the surface, run

```powershell
python scripts/autowalk/crossings/run.py --cases vivec-dive vivec-dive-air vivec-dive-breathe
python scripts/autowalk/crossings/run.py --cases pearl-dive pearl-dive-air pearl-dive-breathe
```

The first group uses the [Vivec swim control](../collision/routes/vivec-dive.json).
The second starts in the water near the Ebon Tower pearl. Check the starting
position, submersion and arrival. With only three seconds of breath the
character should stay at the surface and hear the reason. With Water
Breathing, the same short dive should be possible. No landing, approval
or approach from an earlier walk is reused.

## Checking the uphill return

For the long uphill walks discovered by the [exploration tests](../EXPLORATION.md), run

```powershell
python scripts/autowalk/crossings/run.py --cases buckmoth sorkvild marog bthuangthuv
```

These tests give the planner the endpoints of actual downhill walks in reverse.
The Ald-ruhn to Buckmoth test can require a route round the far side of the
fort. The longer Marog walk can exceed two minutes, so both tests allow four.
The Dagon Fel walk to Sorkvild's Tower limits the mesh search to 128 nodes.
It checks that hints from the far end lead to a complete forward walk.
The Bal Foyen Docks to Bthuangthuv return can have both ends loaded
while a turn around the hill is missing. On a fresh load the log may
show an extra wait or a mesh connection after a mixed search failed.
The test requires arrival on foot regardless of tile loading order.
All four require arrival on foot without a swim, a jump, a warning or damage.
The creature control in `../calm.lua` sets Fight to zero for these profiles.
It leaves collisions, NPCs and scripts in place.

To check a short or missing path from the far door, run

```powershell
python scripts/autowalk/crossings/run.py --cases milk akamora
```

These start at the actual exits from Odibaal and Abanidanon Egg Mine.
The route to Milk can require walking around the hill to the other side
of the door. The Akamora walk to Darvon Golaren's House can have a long
gap between the partial paths from either end. Allow up to four minutes
for each trip. Both must reach the door on foot without a crossing.
Look for `waiting for detour tiles` and `door approach` in the log.
A complete walk can also be available on the first try.

### Checking a climb from a door exit

These nineteen journeys first failed during exploration. An independent
walk using the movement controls reached each door. The regression tests
give auto-walk only the two endpoints and the door record. Keep the
original exit position. A preselected waypoint can hide the
failure to find a way up.

```powershell
python scripts/autowalk/crossings/run.py --cases telvannis-houses chunzefk veri-tomb verenabi
python scripts/autowalk/crossings/run.py --cases helval ald-verya vemynal kaladryon ahinipalit vedas
python scripts/autowalk/crossings/run.py --cases thalas rivul-farmhouse pamonibu hlorgir pagondha
python scripts/autowalk/crossings/run.py --cases vendro-nelam chunzefk-rothrilis mzungleft akafell-armory
```

The first four pairs are less than 50 metres apart horizontally. Getting
to Verenabi from Ald Balaal can take a walk of about 400 metres. Helval
and Ald Verya test short breaks in the ground mesh. The walks to Vemynal
and Kaladryon can catch on steep turns. At Ahinipalit, a step at the
cave mouth changes the height the character stands at. Verify that the
door really is in activation range after the walk. From Talsilit to Vedas
Egg Mine, the doors are about 57 metres apart but the walk around the
hill can exceed 400 metres. Test this one with a fresh navigation cache.
The two Chunzefk cases approach the same door from different distances.
Compare the walk from Lleris Dalmar's Hideout with the one from
Rothrilis Ancestral Tomb. The second can take longer than the exploration
runner's usual two minutes. From Kothol to Pagondha Cave the entrance
is about 70 metres higher than the start. The walk to Thalas Ancestral
Tomb can take the character well below the starting height before
the ascent. Vemynal, Ahinipalit and Thalas use Morrowind.
The other sixteen need Tamriel Rebuilt.

The runner calms NPCs and creatures and allows four minutes per trip.
Check for an arrival on foot without a jump, swim, warning or loss of
health. The route can vary with map loading order. In `openmw.log`,
`autowalk ground search` records the closest point on connected ground,
the number of gaps checked and the result of the search. A `wider turn`
line shows where a local correction tried to rejoin the path.

### Longer walks found on replay

```powershell
python scripts/autowalk/crossings/run.py --cases assurbalhet age-of-peace
```

Both use Tamriel Rebuilt. From Aviroth Ancestral Tomb to Assurbalhet,
the doors are about 98 metres apart. The climb can take more than
750 metres of walking, so this test allows five minutes. The second
case starts at the exit from Andrelo Ancestral Tomb and targets the
upper level of the Age of Peace. The straight line crosses water,
but the player can approach the ship on foot. Give this walk four
minutes. Both cases reduce aggression and require a dry arrival
without a jump, crossing prompt or injury.

### Descents across separate patches of ground

```powershell
python scripts/autowalk/crossings/run.py --cases hadipasu dun-ahhe alt-bosara
```

These walks start at door exits. In Tamriel Rebuilt, the route from the
Abandoned Shack to Hadipasu crosses a shallow crease and turns just before
the cave. The turn must survive when the planner joins the earlier parts
of the walk. In Alt Bosara the line from Tel Vaerin to the barracks crosses
water. Check that the planner finds a longer way down on dry ground.
In Morrowind, the walk from the Cavern of the Incarnate to Dun-Ahhe
crosses a narrow strip of ground between hillsides. All three trips must
end in activation range without a jump, swim or health loss.

### Rejoining the path after a stall

```powershell
python scripts/autowalk/crossings/run.py --cases ald-niripal addai endrovel necrom-wall rissun arano
```

These trips use the same starting conditions and time limit as the climbs.
Four Tamriel Rebuilt walks must stay dry. The walk from Salandus to
Ald Niripal, Grotto can slide off a path across a steep hillside. Check
that a correction returns to supported ground and keeps following the
route. From Marananit to Addai Mine the descent takes a sharp turn.
After sliding past it the character can step sideways onto the path
and carry on downhill. On the way from Hlersis to Endrovel Ancestral
Tomb the character can slide back on a hillside.
In Necrom a raised wall can block several turns between the Northern
Watchtower and Rilam Arelas' House. Look for `past blocked turns` in
the log if the original route hits the wall.

The other two trips use Morrowind. Approve one swim on each. From
Ashirbadon to Rissun, the character may need to leave the shallows at
an angle to reach dry ground. From Beran Ancestral Tomb to Arano
Ancestral Tomb, the goal is higher even though the journey begins with
a descent. Check that the same crossing can be confirmed and the walk
continues up the steep hillside at the far bank. Both trips must end
on foot with no loss of health.

### Approaches on steep ground

For two more walks over steep terrain, run

```powershell
python scripts/autowalk/crossings/run.py --cases abaelun frossel frossel-slope
```

These use the same creature control. The first two limit the initial map to 96 tiles.
The walk from Shushishi to Abaelun Mine can pass between slopes with
too little room to stand. Check that the player reaches the door without
sliding down and getting stuck. The Sjobal to Frossel walk on Solstheim
checks that the player can still traverse wider slopes. Both require
activation reach without jumping, swimming, a warning or damage.

The `frossel-slope` variant uses 160 tiles. This can put the end of the
approach below the character on a slope. If the character cannot step
back to the planned height, look for `rechecking approach from actual
footing` in the log. This allows one attempt to find another route.
The character can also arrive directly, depending on how much of
the map has loaded and where the character finds footing.

### Last steps to a door and narrow banks

Five more walks come from the exploration sample with exterior grid
starts. They use the actual door exits and reduce creature aggression.

```powershell
python scripts/autowalk/crossings/run.py --cases rimhull drurel firewatch kadanuran pudai
```

- `rimhull` walks from Ice-Mane's Hut in Skaal Village to Rimhull
  (Bloodmoon). The last few units on the slope can determine whether
  the character is in reach of the door. The whole trip must stay dry.
- `drurel` walks from Aren Farmhouse to Drurel Ancestral Tomb (Tamriel
  Rebuilt). A running sidestep near the start used to send the character
  back into the obstruction. The whole trip must stay dry.
- `firewatch` walks from Gorinia's House to the East Empire Company
  (Tamriel Rebuilt). NPC aggression is reduced too. A short downhill
  turn at the start can catch the player. A retry used to walk into
  that same obstruction. The whole trip must stay dry. On this walk
  and `drurel`, check the recovery log for `around stalled approach`.
  The `replaced` count gives the number of nearby turns replaced by
  a checked walk to the next part of the route. An unobstructed walk
  may have no recovery at all.
- `kadanuran` walks from Evori Zerum's Shack in Felms Ithul to Kadanuran
  (Tamriel Rebuilt). A steep section can catch the player while wading out.
- `pudai` walks from Shara to Pudai Egg Mine (Morrowind). A swim can
  reach the right bank before the planner has a walk to the door.

The last two require one approved swim, no health loss and an arrival
on foot. The chosen bank and any short detour can vary.

On the way to Rimhull, the end of the actual walk can be well short of
the point projected onto the map. A step at full speed can take the
character past the end. Use `--fps-limit 30` and repeat at the default
60. Look for `autowalk within reach at final step` if the character
gets within activation reach on the last step. At Kadanuran, a short
sideways step to the approved bank can fit where a wide turn uphill
would put the player back into deep water. Compare the dry steps in
the trace to `autowalk wading exit detour` in the log.

### Replanning after a blocked detour

```powershell
python scripts/autowalk/crossings/run.py --cases alver-barrel shipping-office
```

Both Tamriel Rebuilt walks must stay on foot, reach the target and
leave it untouched. `alver-barrel` starts outside Alver Farmhouse and
climbs to a barrel. `shipping-office` starts at the exit from the
Diamond Dancer and ends at the Shipping Office in Hlerynhul. The
first profile reduces creature aggression. The second reduces both
NPC and creature aggression.

Look for `autowalk rechecking route after blocked detour`. A fresh
path can start within a step of the player. The old timer used to
trigger another recovery immediately, before the character could
try the new heading. The attempt count and overall time without
progress still apply. The game can also choose a clear path with
no detour. The tests allow either way of getting there.

### Water between shallow points

These Tamriel Rebuilt cases came from generated walks in unnamed exterior
cells. The game chooses every turn.

```powershell
python scripts/autowalk/crossings/run.py --cases lliryn-shallows lliryn-tomb oran-shack oran-cancel
```

- `lliryn-shallows` follows a stretch of the coast on the way from Balsin
  Mine to Lliryn Ancestral Tomb. The walking route must stay out of swimming
  depth even though a straight line between two shallow areas can cross a
  deeper patch. No approval is available.
- `lliryn-tomb` starts from the same recorded position and continues
  to the tomb door. Keep the whole approach on foot. This profile sets
  Fight to zero for NPCs as well as creatures, matching the original
  exploration sample. With creature aggression alone reduced, an NPC
  can kill the character after the walk through the shallows. All
  actors keep their collision. On the earlier build
  a longer leg between turns took the player into swimming depth. The game
  got the player back to shore and still reported an arrival.
- `oran-shack` goes from the Eastern Tower at Oran Plantation to the
  Southern Slave Shack. It requires an offer before swimming, one
  confirmation and arrival on foot without losing health.
- `oran-cancel` declines that crossing. It must leave the character at
  the start without entering the water.

## Starting a swim below the Plaza in Vivec

The swim below the Plaza reuses the start and door in the
[collision control](../collision/routes/vivec-swim.json).

```powershell
python scripts/autowalk/crossings/run.py --cases vivec-plaza vivec-plaza-cancel
```

These two cases wait for map generation within 16 tiles at startup. They
keep the ordinary navigation mesh query allowance. The player starts in
the water with no short way out. After approval, the player must swim to
a bank with fatigue remaining and walk to the door without jumping or
losing health. Cancellation must leave the character at the start. The
[collision runner](../collision/README.md) limits the query to 16 nodes
for its separate refusal check. A tile is a section of the map. A node
is a position considered in a search.

The early start waits for five tiles of navigation coverage around the
player. The available banks can change during the search. Depending on
the bank, the character may need to walk around a steep patch after
leaving the water. A cylinder can slide back down even where a rotating
box can get past. Both shapes have to reach the door.

```powershell
python scripts/autowalk/crossings/run.py --cases vivec-plaza-early
python scripts/autowalk/crossings/run.py --cases vivec-plaza-early --shape off2
```

## Indirect descents at Ebon Tower and Vivec

For the indirect descent from Ebon Tower and a sideways drop onto a dry
walkway at Vivec, run

```powershell
python scripts/autowalk/crossings/run.py --cases kreshweed kreshweed-cancel kreshweed-unprotected
python scripts/autowalk/crossings/run.py --cases side far-side side-cancel side-collapse side-isolated
python scripts/autowalk/crossings/run.py --cases kreshweed-no-run tower-no-run
python scripts/autowalk/crossings/run.py --cases kreshweed-sparse tower-sparse
python scripts/autowalk/crossings/run.py --cases kreshweed-sparse-spell tower-sparse-spell
python scripts/autowalk/crossings/run.py --cases kreshweed-sparse-restart tower-sparse-restart
python scripts/autowalk/crossings/run.py --cases kreshweed-spell-tiles tower-spell-tiles
python scripts/autowalk/crossings/run.py --cases kreshweed-loaded kreshweed-loaded-run kreshweed-heavy tower-loaded
```

Each crossing starts with a fresh profile and leaves navigation cache
writes disabled. The `sparse` cases cap navigation queries at 16 nodes in their disposable
profiles. This reproduces a partial corridor even after all the tiles load.
They cover permanent Slowfall, the default timed spell and a fresh start on
the hillside with no spell. Each route must include a checked graph crossing
and reach the original target.

The `tiles` cases limit the map to 96 tiles. The navigation mesh may have no path
towards a distant shore even after loading finishes. For the plant, check that
`probedWalkEnd=1` appears in the log. The search must inspect ground it reached
on foot for another descent. Both tests require approval and arrival with the
default timed spell.

The Morrowind `far-side` case uses a longer upper walkway and only eight
map tiles. It checks the same ledge search on dry ground, followed by a
descent to the side and a walk back towards the target. An arrival by
swimming or without the extra ledge search fails this test.

## Reported crossings and expected results

For the original descent and water crossing reports, run

```powershell
python scripts/autowalk/crossings/run.py --cases tower tower-unprotected tower-fly tower-cancel
python scripts/autowalk/crossings/run.py --cases gol gol-walk gol-cast gol-expire gol-wade gol-fly gol-cancel
python scripts/autowalk/crossings/run.py --cases tomb-grotto-tiles gol-walk-tiles gol-expire-tiles
python scripts/autowalk/crossings/run.py --cases ahemmusa ferila
```

The object fixtures store the references' authored positions. The engine
computes the nearest point on their bounds from the current approach. The
Ebon Tower targets are Kreshweed B and a pearl-bearing shell. The Gol Mok
target is the Vesi-Dur Grotto door. All three require actual activation
reach. The second land-to-land swim crosses the water at Vivec.

### Kreshweed and the Ebon Tower pearl

- `kreshweed` starts where the previous walk to a sack ended. The scanner
  places the plant 105 metres northwest and 23 metres down. Check the
  details on Home for the move to a different edge. After confirmation
  the character walks along the upper level and turns. Check for a full
  stop before the jump over the low lip with Slowfall. The character
  descends into deep water, swims and finishes on land. Both cancellation
  and refusal for the unprotected character must leave the player at the start.
- `kreshweed-no-run` and `tower-no-run` repeat the two Ebon Tower trips
  with Always Run off. The swimmer must get past the sloping bank without
  stalling, reach the plant on foot or dive to the shell, and finish
  within activation range.
- `kreshweed-hud` and `island-hud` open the accessible HUD during a swim.
  The walk must resume without another confirmation after the HUD closes.
  `kreshweed-water` starts in open water beyond local shore recovery range.
  Expect a fresh swim offer, a HUD pause and arrival on land.
  `kreshweed-water-cancel` declines the swim and checks for movement.
- `kreshweed-landing`, `kreshweed-restart` and `tower-restart` start on
  the hillside after landing with 54 health and no Slowfall. Expect a new
  warning for the remaining descent and swim, then arrival at the plant
  or shell without another jump or further damage. `kreshweed-landing-cancel`
  must stay put after Escape. `kreshweed-landing-low` checks refusal
  at 25 health.
- `kreshweed-listen` reads the full plan six times with Home. The initial
  warning must be short, the spell countdown must stay fixed and Escape
  must release the pause. The suite also checks for the pause tag before
  each normal decision and verifies that confirmation releases it.
- `kreshweed-healthy` and `tower-healthy` make the same walks with 60
  health and no spell. They must report a survivable risk, wait for
  confirmation and arrive. Actual damage can be less than the estimate.
- `kreshweed-spell` and `tower-spell` use the default Slowfall spell
  (30 points for 10 seconds), 60 health and a load of 289.3 with Always
  Run off. The first decision must have at least five seconds left on
  the spell, allowing for setup and the initial check for the player's
  navigation tile. A longer wait for the detour must pause the game.
  The live effect at confirmation must match the initial countdown
  within a tenth of a second, even after listening to the details.
  Check the countdown and damage warning, a confirmed descent
  with a hillside landing, and arrival after the spell expires. Health
  loss must stay within the announced estimate. `kreshweed-expire`
  uses `advance` ten times to simulate an external loss of the pause
  until the spell runs out. The first confirmation
  must produce a fresh warning and cancellation must leave the player
  at the start. `kreshweed-long` uses one point for 60 seconds. It must
  protect the landing and expire during the swim without a second prompt.
- `kreshweed-loaded` and `kreshweed-loaded-run` use Burden to reproduce
  the saved character's 289.3 load out of 330 capacity with Always Run
  off and on. Both must clear the low wall and reach the plant. At
  319.3 in `kreshweed-heavy`, the jump is out of reach even with Slowfall.
  `tower-loaded` checks the same 289.3 load on the route to the shell.
  The unprotected cases must explain the risk of a lethal fall.

### Sideways descents and Levitation

- `side` has no landing directly ahead. Expect a descent to the side and a
  walk back to the goal without jumping or entering the water. In
  `side-collapse` the landing disappears after confirmation. The character
  must stop on the upper level and report that the landing could not
  be verified. The same check applies to `side-collapse`. In `side-isolated` the lower walkway does
  not connect to the target, so auto-walk must refuse.
- `tower` uses permanent Slowfall. Expect one announced jump over the lip,
  a descent, a swim and a dive. The unprotected test character has too little
  health for the predicted fall. It must stay put.
- `tower-fly` and `gol-fly` use Levitation. Expect a warning and a flight
  over the water with no jump. Only the underwater target requires a dive.

### Slopes, tombs and grotto entrances

- `nchulegfth` walks from Evos to the Hall of Bthuchend. A step at
  the mesh endpoint can put the character above the expected floor.
  The door must be within activation reach on arrival, including when
  the approach requires a final short step on foot.
- `grotto-bank` starts in shallow water by Vesi-Dur Grotto, where the
  body can step past a turn on the approach and slide back down the rock.
  `raal` runs from Ilvi Ancestral Tomb to Raal Grotto. Both use reduced
  creature aggression. Check for arrival on foot without jumping, swimming
  or requesting a crossing.
- `tomb-grotto` starts outside Ules Ancestral Tomb with a load of 289.3
  and Always Run off. Check the approach to the water, a single confirmed
  swim, a walkable landing and activation reach at Vesi-Dur Grotto.
  `tomb-cancel` must stay at the tomb. Both use the Gol Mok staging cell
  and require Tamriel Rebuilt.
- `tomb-grotto-tiles`, `gol-walk-tiles` and `gol-expire-tiles` limit the
  initial map to 96 tiles. These approaches to Vesi-Dur Grotto can require
  a different departure, a turn through shallows and a short step at the bank.
  The same checks for warnings, swimming, health and arrival still apply.
- `ahemmusa` starts outside a tent at Ahemmusa Camp and targets Eluba-Addon
  Grotto. `ferila` starts outside Vesi-Dur Grotto and targets Ferila Telano's
  house in Gol Mok. Both use reduced creature aggression. Check for one
  decision on the first trip and two separate decisions on the second.

### Changes to Water Walking

- `gol` and `island` swim. Add `-walk` for Water Walking before departure,
  `-cast` to apply it while swimming or `-expire` to start with a timed
  spell. The expiry checks use 14 seconds on the shorter island trip and
  15 seconds at Gol Mok so the effect ends before the shallows on either
  approach. Both require a remaining-time warning and actual
  swimming after Water Walking ends. `gol-cast` waits until the swimmer
  changes exterior cells. A change
  in effects requires a second warning and confirmation after the player
  has come to rest, even if they drift back across the cell boundary. All
  eight routes must end on land without jumping.
- `gol-wade` and `island-wade` remove Water Walking over shallow ground
  after the character has crossed deep water. At the shoal on the Gol Mok
  route, check for a new prompt while standing on the bottom and a further
  swim. At the island, the entire remaining channel must be walkable.
  Expect a handoff to ordinary navigation without another swim prompt.

### Cancelling or changing a proposal

- `island-block` waits for the `a11y_crossing` pause before placing crates
  across the proposed channel. This keeps the obstruction out of the initial
  search even when navigation tiles load slowly. The test uses `advance` to
  let physics process the crates before confirming. Confirmation must reject
  the changed crossing without moving.
- `nasinammu-block` closes off the door below two proposed descents
  during the first warning. Both landings must still be possible. The
  walk must reject the onward route and stay above the first drop.
- `wait`, `repeat`, `move`, `reselect` and `change` check no response,
  key repeat and Home, displacement, a different selection and a changing
  magic effect. None may drive the player forward. Check for separate
  reasons when the player moves, the target changes or a magic effect
  changes. The cancellation cases send Escape through the scanner.

### Multiple hazards and blocked landings

- `platform.lua` adds temporary platforms over water. `dive` and
  `dive-slow` check a plunge with and without Slowfall. `dive-breathe`,
  `dive-fly` and `dive-walk` check Water Breathing, Levitation and the
  refusal to dive with Water Walking. `drop` ends on solid ground. In
  `collapse` the platform disappears during the approach. The player
  must stop on the upper level.
  `gap` has a reachable landing and `broken` has no safe jump.
- `terraces` needs two separate drops. `gap-drop` needs a gap jump and
  then a descent. Both must reach the bottom, with a new offer after
  landing in the middle. `terraces-stop` and `gap-stop` cancel the
  second crossing and check that the character stays on the middle
  platform. Run these four with `--cases terraces gap-drop terraces-stop gap-stop`.
- `terrace-dive` follows a first descent onto a dock with a separate
  descent into water and a dive. `terrace-dive-stop` cancels at the dock.
  `rail-dive` adds a low sill at the first descent. `rail-blocked` raises
  the same barrier beyond jumping height and must leave the character still.

### Diving and breath reserves

- `dive-air` and `terrace-air` use a disposable plugin that sets
  `fHoldBreathTime` to three seconds. Both must refuse before moving,
  including when a one-way descent precedes the dive. `dive-air-spell`
  and `terrace-air-spell` add Water Breathing and must arrive.
- `ministry-drop` and `canal-dive` target the same grate in Vivec.
  The former must decline a drop obstructed by a high platform. The
  latter reaches the grate from canal level after a confirmed crossing.
  The grate can support the player's feet at the end of the swim. The
  harness checks activation reach at the actual stopping position.
  `arena-dive` allows three minutes for a long surface swim and dive.
  `tower-water` starts a fresh swim to a pearl after a previous descent.
- `high-water` descends from a balcony into open water. `high-shelf`
  places a platform high above an otherwise clear swim channel. The
  landing must be rejected before the character moves.
- `island-tired` starts with 30 fatigue and Always Run enabled. Check for
  slower surface swimming, a positive reserve and arrival on dry land.

### Falls, traps and damaging surfaces

- `drop-delay` and `kreshweed-delay` use a timed Slowfall spell. The
  `delay` action confirms the route and holds movement for ten seconds
  while the game runs. The walker must request a new decision before
  takeoff. Both tests cancel it. `kreshweed-lethal` starts with less
  health and must stop before jumping. The two `-delay-accept` variants
  accept the new warning and must arrive. `dive-delay-air` with reduced
  breath and `dive-delay-fly` check timed Water Breathing and Levitation.
  Each must stop at the edge before entering the water.
- `high` and `high-slow` check a survivable fall, the damage warning and
  the protection provided by Slowfall. `high-hit` adds a separate damage
  burst at the landing. The safety check must still return the player to
  the upper platform.
- `edge-lava` places a raised tile to one side of the centre line. The
  character must keep both feet clear through the turn and arrive
  without injury or a crossing prompt.
- `floor-trap` adds a test-only door record with a damage script on
  the floor. It must take the same precautions as for an activator.
  Check for a dry detour, no prompt and no damage.
- `detour` has enough dry room to go around the lava without a prompt or
  damage. `lava` crosses two separate damaging tiles. `lava-stop` cancels at the
  second warning. Check that the player is on safe ground between them.
- `lava-contact` checks actual health loss on the first strip and
  the revised health in the warning before the second. Both the brief
  announcement and Home must include the estimate and current health.
- `lava-drop` and `drop-lava` combine a damaging strip with a descent in
  both orders. `drop-lava-stop` must stay on the lower platform without
  touching the lava after cancelling the second offer.

## Reading the results and trying other collision shapes

The normal game log also carries a short movement history. Search for
`[a11y] walk trace` to find an event and `[a11y] walk sample` for the
preceding movement. Sample times in seconds are relative to the start
of the walk and exclude time paused. A report contains at most 64
samples. Subsequent reports show only new samples. Compare `high`,
`high-shelf` and `gap-stop` for a damaging fall, a refusal and a
cancellation. A clean walk without a recovery produces no trace dump.

Inspect `summary.json` in the printed directory. Each case has a
`trace.csv` with movement commands, position, health, fatigue, breath and a
`prompt` flag. Compare its pauses to the offers, confirmations, entries
and completions in `openmw.log`. Each case requires a clean engine exit.
The harness defaults to the rotating box (`off1`). Repeat the reported
trips with OpenMW's default axis-aligned box (`off0`) and the cylinder
(`off2`). At Gol Mok a route under a low pier may lack room for the
character to stand. Check that the player reaches the door without jumping,
even if the approach along the shore differs. At Vivec, the uphill corner
of a box can touch a sloped bank during entry. That should still allow the
player to wade out and swim.

```powershell
python scripts/autowalk/crossings/run.py --cases kreshweed side tower gol-walk gol-cast island --shape off0
python scripts/autowalk/crossings/run.py --cases kreshweed side tower gol-walk gol-cast island --shape off2
```

To hear the warnings, select a target in normal gameplay, press
Shift + Enter, then use Home for details, Escape to cancel or a second
Shift + Enter to confirm.

## Ordinary routes and safety checks

Run the [ordinary collision controls](../collision/README.md) separately
to check supported land routes, accidental immersion and blocked jumps.

```powershell
$routes = 'vivec-boat', 'vivec-waterfront', 'sadrith-entry', 'vivec-shore', 'vivec-dive'
python scripts/autowalk/collision/run.py --cases $routes --configs off1
python scripts/autowalk/collision/run.py --cases vivec-dock vivec-blocked --configs off1 --obstruct
python scripts/autowalk/collision/run.py --cases vivec-charge vivec-charge-turn vivec-charge-edge --configs off1
```
