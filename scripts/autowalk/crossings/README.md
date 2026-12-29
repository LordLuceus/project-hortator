# Hazardous crossing checks (MW-42 and MW-45)

Run from the repository root with a working OpenMW profile, Morrowind and a
[route harness](../README.md) build. The full suite needs Tamriel Rebuilt
for Ebon Tower, Gol Mok, Bal Foyen, Hlerynhul, Akamora, Teyn and Marog. The Vivec,
Buckmoth, Sorkvild and platform tests use base-game content. The runner
uses the stock collision fixtures in disposable profiles, clears fish and
suppresses audio and speech.
Use `--visible` on Windows to watch. No Quicksave is needed. Use the runner
below to set the character's skills and effects. The route JSON alone
doesn't grant Slowfall.

Run `python scripts/autowalk/crossings/test_run.py` for offline checks
of save isolation, return-test options, test loads, scripted holds and dive measurements.
A case can use `burden` on its own to load the character without also giving
them a spell or changing their health. The log must show the requested load.
The runner adds one second per prompt response, including Home, and
any deliberate 10- or 25-second wait to the route timeout. These holds
still count toward the elapsed time in the result. The progress,
arrival and consent checks run as usual.

For a start on foot the runner checks the order of water confirmations
and entries into swimming depth. It fails on an unapproved swim even
when the character gets back to shore and reaches the target. The `slip`
fixture deliberately immerses the player before takeoff and checks that
auto-walk discards consent and surfaces without jumping.
See [how the monitor checks permission](../EXPLORATION.md#checking-permission-to-swim).

## Choosing a dangerous crossing (MW-45)

Use the local Broken Broadsword save for the original character and
approach. Change the path to your copy. The harness makes a private
copy per attempt. It keeps the character, enemies and movement settings.
Without `--replay`, these cases use the usual test character instead.
The save and route require the matching Tamriel Rebuilt data.
Use `broadsword-hill` without `--replay` to check the earlier, higher
starting position. An entry search limit and a shortage of air have
separate diagnostics.

```powershell
$save = "path/to/broken_broadsword.omwsave"
python scripts/autowalk/crossings/run.py --replay $save --cases broadsword broadsword-short broadsword-long broadsword-cancel
python scripts/autowalk/crossings/run.py --cases para-ad para-ad-short para-ad-long para-ad-return-risk para-ad-loaded para-ad-drown para-ad-interrupt pier-blocked
```

The first case adds no spell. The short and long cases add timed Water
Breathing for 12 and 180 seconds. `broadsword-partial` and
`para-ad-partial` add 70 and 25 seconds respectively. At the first warning, the
forecast should leave some cover for the dive, with ordinary breath
enough to finish the return. Check the actual time left in `openmw.log`.
A long approach can use up the entire spell. If this changes the risk,
expect a new warning before the dive. The save can have its own effects.
A new attacker can also cause another pause at the dive turn. The replay
accepts the revised risk.

- `autowalk dive estimate` records seconds to the dive, time underwater
  and time to retrace the route. `breathing` is the current spell time.
  `coverage` is the part expected to remain at the dive. Add `breath` for
  ordinary air after expiry. Compare projected damage on the way down
  with total damage on an immediate return.
- `autowalk crossing offered` and `details` record the spoken messages.
  Compare the confirmed risk with `autowalk diving` and the final row
  of `trace.csv`. Subtract `walkSeconds` at first confirmation from
  `walkSeconds` at the dive for actual approach time excluding pauses.
  The return time is an estimate. **The player must surface manually.**
- `para-ad-return-risk` starts with four health and full breath. The
  forecast should put the lethal risk on the return to air. Confirming
  must still let the swimmer reach the door. The door can come within
  reach before the swimmer uses the full estimated time.
- `para-ad-loaded` walks with Speed 35 and a 45-point Burden effect. The
  forecast predicts death before arrival. Check that the character reaches
  the door with no air, that the accepted loss matches the drowning damage
  and that auto-walk releases control at the door.
- `para-ad-drown` checks for normal death after running out of air.
  `para-ad-interrupt` sends the player's forward key while submerged.
  `pier-blocked` still requires a failed search for a clear dive.

In `summary.json`, `trace.dive.estimates` keeps each forecast in order.
`approach_seconds` and `dive_seconds` measure the walk and descent from
the game clock. `submerged_seconds` measures the last uninterrupted time
underwater from the trace, to within one sample. `breath_left` is the
ordinary breath remaining at the end.

To time an immediate return in open water, add `--measure-return` to an
arrival test. The harness must first detect a stop underwater, in reach,
with movement released. It then aims up and applies forward input with
auto-walk off. If the character makes no upward progress for 0.75 seconds,
the harness tries an angled stroke in a new direction. The trace ends
before this separate action. Look for `trace.dive.manual_return` in the
summary, including `seconds`, `minBreath`, the number of `turns` and
`health`. A failed return records `failure` and the time until the
attempt ended. For example, `death-on-return` means the character
reached the target and died after auto-walk released control. Avoid this
check under an overhang.

```powershell
python scripts/autowalk/crossings/run.py --measure-return --replay $save --cases broadsword broadsword-short broadsword-partial broadsword-long
python scripts/autowalk/crossings/run.py --measure-return --cases para-ad para-ad-short para-ad-partial para-ad-long
python scripts/autowalk/crossings/run.py --cases tower tower-lethal tower-lethal-cancel high-protected high-lethal high-cancel high-interrupt
python scripts/autowalk/crossings/run.py --cases high-covered high-delay high-delay-cancel high-expire high-jump-expire
python scripts/autowalk/crossings/run.py --cases high-fly-expire high-fly-lethal dive-fly-expire
python scripts/autowalk/crossings/run.py --cases tall-terraces tall-terraces-lethal tall-terraces-protected tall-terraces-expire
python scripts/autowalk/crossings/run.py --cases tall-terraces-timed tall-terraces-delay tall-terraces-delay-first
python scripts/autowalk/crossings/run.py --cases isolated isolated-direct detour detour-direct rail-direct-blocked
python scripts/autowalk/crossings/run.py --cases gap gap-direct gap-lava gap-lava-stop gap-lava-cancel broken
python scripts/autowalk/crossings/run.py --cases late-gap-lava late-gap-lava-cancel late-landing late-landing-cancel
python scripts/autowalk/crossings/run.py --cases choice-lethal choice-around
python scripts/autowalk/crossings/run.py --cases detour-opens detour-opens-cancel detour-around gap-opens gap-opens-cancel gap-around
python scripts/autowalk/crossings/run.py --cases late-lava late-lava-cancel
python scripts/autowalk/crossings/run.py --cases acid acid-cancel adjoining adjoining-cancel
python scripts/autowalk/crossings/run.py --cases changed-field changed-field-cancel acid-start acid-start-go
python scripts/autowalk/crossings/run.py --cases moving-field moving-field-cancel
python scripts/autowalk/crossings/run.py --cases wider-field wider-field-cancel steady-field
python scripts/autowalk/crossings/run.py --cases lava-lethal lava-cancel drop-lava-stop high-hit slip attack attack-cancel
python scripts/autowalk/crossings/run.py --cases lava-landing lava-landing-cancel lava-end lava-end-cancel
python scripts/autowalk/crossings/run.py --cases island-exhausted island-exhausted-go island-collapse
python scripts/autowalk/crossings/run.py --cases dive-delay-air dive-delay-fly terrace-air-delay
python scripts/autowalk/crossings/run.py --cases guard-tower guard-tower-cover
```

Check the first warning before Home. The lethal cases must log the accepted
`risk` and reach zero health after confirmation and entry, ending with
`reason=death`. In `terrace-air-delay`, a delay changes the air budget
for the later dive. Cancel at the first edge, before either descent.
In `guard-tower-cover`, the first warning accounts for the walk and
surface swim after the landing. The spell should cover the later dive
even with limited ordinary breath. Check both forecasts against the time
left at the dive turn.

`island-collapse` drains fatigue once the player is swimming. Check for
an exhaustion warning, negative fatigue, lost breath and drowning damage
on the agreed surface swim. Compare `slip`, where the player ends up in
water before the planned entry and auto-walk must stop.

The cancellation cases must stay on the starting side. In `high-interrupt`,
the player sends a movement key after going over the edge. Expect
auto-walk to release the controls and a fatal impact to follow.
The short Jump effect in `high-jump-expire` cannot reduce damage at
impact. Expect a single warning accounting for its expiry.
In `high-covered`, a 12-second Slowfall spell protects the landing.
Check the estimated descent time against the time from entry to impact.
The vertical part of this fall depends on gravity and Slowfall. In
`high-delay-cancel`, the delay leaves too little time on the spell.
Expect a fresh warning while the character can still turn back.

In `dive-fly-expire`, Levitation ends before the dive. The target is
deep enough that even at the edge of the arrival radius the character
must put their head underwater. Check for actual immersion and arrival.

In `tall-terraces`, check the combined cost and cancel on the middle
terrace. In `tall-terraces-lethal` and `tall-terraces-expire`, both drops
are approved separately. The second fall kills the player, including
with the short Jump spell. Permanent Slowfall protects both landings in
`tall-terraces-protected`. A timed spell covers both in `tall-terraces-timed`.
In `tall-terraces-delay`, wait on the approach until Slowfall covers
only the first landing. Check that the warning identifies the later
fall and that cancelling keeps the player above both terraces. In
`tall-terraces-delay-first`, accept the revised warning, land on the
middle terrace and cancel the separate choice for the second fall.

In `isolated` there is no way onward from the landing. The `-direct`
cases request one crossing with Alt + Shift + Enter.
`gap-lava` must warn about a jump onto damaging ground even though
there is no route onward. Check death at four health, stopping on
the tile at full health and cancellation before the launch. `broken`
has too little jump range. The landing changes during the approach
in `late-gap-lava` and `late-landing`. Both require a fresh choice
before the first jump or drop.

`detour-direct` also requires the alternative walk around the lava.
With four health left, `choice-lethal` must warn and then take the
lethal shortcut. `choice-around` cancels the same offer, requests an
ordinary walk and must arrive with all four health points.
`rail-direct-blocked` must stay behind a high wall. In `detour-opens`
a dry walkway appears during the warning. The same happens beside a
jump in `gap-opens`. The next decision must offer both routes.
In `detour-around` and `gap-around`, Escape followed by Shift + Enter
must reach the target by walking around the hazard without jumping,
taking damage or getting in the water.
In `late-lava` and `late-lava-cancel`, a damaging surface
appears during an ordinary walk. The character must stop before contact.
Confirm to continue across it or cancel and stay on solid ground.
In `changed-field`, a script replaces lava with acid on the approach.
The revised warning must identify the new surface and its unknown
damage rate. Check that cancelling leaves the player unharmed.
In `moving-field`, the same lava tile slides over the planned stopping
point during a straight approach. Check that both decisions occur on
dry ground before the first damage. In `moving-field-cancel`, stay
clear of the lava after cancelling the new offer.

In `wider-field`, one corner of the original tile slides farther across
the path. Its damage rate stays the same and the exit stays clear. The
new estimate at walking speed should exceed the player's 37 health.
Listen for a revised warning of likely death. Confirm to cross once.
In `wider-field-cancel`, cancel the second warning and check for no
damage. In `steady-field` the tile stays put and one decision suffices.

In `acid-start` and `acid-start-go` the player starts on a scripted
damage tile. Check the warning about damage resuming and compare
the health samples during the pause with those after confirmation.
The script must resume and inflict damage when the player starts to
walk off the tile.
The two `acid` checks use an isolated script that passes a
variable to `HurtStandingActor`. The warning must identify the unknown
rate, and only the approved crossing can take damage. In `adjoining`
there is no room to stop between lava and acid. Listen for both names
in the same choice. In `lava` the two fields are far enough apart to
require separate decisions.
The `attack` fixtures start combat and apply a small hit during the
approach. They require a new decision before takeoff.
`lava-landing` drops onto a damaging surface. `lava-end` walks onto
it. Neither fixture has a dry exit. Both must warn about continued
damage and preserve the option to cancel on the starting side.

## Running other routes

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
of breath, `puzzle-canal-air` must warn about the dive before the
first drop and hold for cancellation.

The two lower approaches climb a ramp to reach a suitable edge. The
Underworks approach also needs a turn underwater. At Para-Ad Grotto,
check for a drowning warning, then confirm and check for arrival.
Repeat with short and lasting Water Breathing.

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
python scripts/autowalk/crossings/run.py --cases broadsword-swimmer para-ad-swimmer
python scripts/autowalk/crossings/run.py --cases broadsword-intercept para-ad-intercept
```

The Narsis cases start near the alchemist’s door. In `narsis-kollop`,
accept one crossing to the submerged shell. The trace must show a
swim, a stretch on foot and a return to swimming before arrival.
The shell may be within reach before the character’s head goes under.
The companion case `narsis-cancel` must stay on land. To vary foot
placement at the turn on the shoal, repeat `narsis-kollop` with
`--fps-limit 30`, `--fps-limit 45` and `--fps-limit 90`. If a foot
catches, check the `wading step` log for a tested departure and a
connection back into the same channel.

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
`overgrown-chest` needs a turn under a low roof. The `-swimmer` cases
place a colliding actor ahead of the swimmer near a turn. Placement
uses the player's heading once, so a change in the initial channel
can't leave the actor out of the way. Require a checked detour around
that actor and arrival at the original destination. The Broadsword and
Para-Ad cases must rejoin the surface leg before diving. These use fresh
starts so the saved game replay has no added swimmer.

The `-intercept` cases add a second swimmer as the player turns to
go round the first. The first sideways stroke must stall. Look for
`Crossing interception`, then one `changeSide=1` before the dive.
The swimmer must still reach the original object or door underwater.
The alternative must clear all three strokes within the original detour
allowance. A shorter turn can help if contact moved the swimmer back.
These fixtures use the default rotating box. With a different collision
shape, the character can slide past the first body without turning.
Reaching the target that way does not exercise the change of side,
so the interception check still fails.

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
requires the wider side of the deck. It uses walking speed because a
running character can slide past without triggering the detour.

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
python scripts/autowalk/crossings/run.py --cases pearl-under pearl-under-cancel pearl-under-breathe
```

The first group uses the [Vivec swim control](../collision/routes/vivec-dive.json).
The second starts in the water near the Ebon Tower pearl. Check the starting
position, submersion and arrival. With only three seconds of breath the
character should wait at the surface for a decision, then dive on
confirmation. With enough Water Breathing the short dive can start
directly. The `pearl-under` cases start underwater. Check for zero
approach time and extra time to swim up after retracing the route.
No approval or approach from an earlier walk is reused.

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
python scripts/autowalk/crossings/run.py --cases side far-side side-cancel side-collapse side-isolated side-plunge
python scripts/autowalk/crossings/run.py --cases side-expire side-dispel island-expire gol-expire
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
  descends into deep water, swims and finishes on land. Cancelling with
  or without protection must leave the player at the start.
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
  must stay put after Escape. `kreshweed-landing-low` checks the
  lethal warning and cancellation at 25 health.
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
  until the spell runs out. With the same landing and the loss of
  protection already disclosed, one confirmation must suffice.
  `kreshweed-long` uses one point for 60 seconds. It must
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
  be verified. In `side-isolated` the lower walkway has no connection
  to the target. A plunge straight ahead ends in water. Check that the
  warning makes no promise of getting ashore and cancel on dry ground.
  `side-plunge` accepts the same drop and must stop in the water.
  In `side-expire`, Water Walking expires as predicted during the drop.
  In `side-dispel` the script removes a lasting effect in mid-air.
  Confirm the new warning in the second case. Both must end with
  `one-way-complete` and released controls at the same landing.
  Compare `island-expire` and `gol-expire`, which continue to shore.
- `tower` uses permanent Slowfall. Expect one announced jump over the lip,
  a descent, a swim and a dive. The unprotected test character has too little
  health to survive the upper damage estimate. `tower-unprotected` cancels
  when warned of possible death. `tower-lethal` starts with eight health,
  accepts the likely fatal fall and checks for death on impact.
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
  swimming after Water Walking ends, with no second prompt for that
  expiry. `gol-cast` waits until the swimmer changes exterior cells.
  A newly cast spell requires a second warning and confirmation after
  the player comes to rest, even if they drift back across the cell
  boundary. All eight routes must end on land without jumping.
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
  `fHoldBreathTime` to three seconds. Both warn before moving.
  `dive-air` accepts the dive. `terrace-air` accepts only the first
  drop and cancels on the dock. `dive-air-spell` and `terrace-air-spell`
  add Water Breathing and must arrive.
- `ministry-drop` and `canal-dive` target the same grate in Vivec.
  A high platform blocks the direct plunge from the Ministry. Cancel
  the proposed fall onto solid ground. With `ministry-lethal` the
  player accepts that fall and dies on impact. `ministry-protected`
  adds Slowfall and checks that the trip to the grate requires another
  decision after landing. `canal-dive` starts from canal level.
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
  health and cancels at the revised lethal warning. The two `-delay-accept` variants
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
