#include "autowalker.hpp"
#include "walkreachability.hpp"
#include "walktarget.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <components/accessibility/accessibilitymanager.hpp>
#include <components/debug/debuglog.hpp>
#include <components/detournavigator/agentbounds.hpp>
#include <components/detournavigator/areatype.hpp>
#include <components/detournavigator/flags.hpp>
#include <components/detournavigator/navigatorutils.hpp>
#include <components/detournavigator/stats.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadmgef.hpp>
#include <components/esm3/loadskil.hpp>
#include <components/misc/constants.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/luamanager.hpp"
#include "../mwbase/mechanicsmanager.hpp"
#include "../mwbase/world.hpp"
#include "../mwgui/accessibility/speech.hpp"

#include "../mwmechanics/creaturestats.hpp"
#include "../mwmechanics/movement.hpp"
#include "../mwmechanics/npcstats.hpp"
#include "../mwmechanics/pathfinding.hpp"
#include "../mwmechanics/pathgrid.hpp"

#include "../mwphysics/collisiontype.hpp"
#include "../mwphysics/raycasting.hpp"

#include <components/esm3/loadpgrd.hpp>

#include "../mwworld/cellref.hpp"
#include "../mwworld/cellstore.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/doorstate.hpp"
#include "../mwworld/esmstore.hpp"
#include "../mwworld/player.hpp"
#include "../mwworld/ptr.hpp"
#include "../mwworld/refdata.hpp"
#include "../mwworld/worldmodel.hpp"

#include "scanner.hpp"

namespace
{
    // Prefer a close approach. Actors and objects also require a clear
    // activation path. Exact waypoints use all three coordinates.
    constexpr float kArrivalDistance = 48.0f;
    constexpr float kWaypointTolerance = 32.0f;
    constexpr float kRepathInterval = 1.0f; // seconds

    // How long to hold a walk request while the navmesh finishes building in the
    // background (seconds). Kept SHORT: this gate only exists to dodge a
    // known-bad bee-line, and on timeout we proceed with the ordinary route
    // anyway, so a long stall would just feel like the mod ignoring the key.
    // The race it targets resolves in well under a second in practice.
    constexpr float kNavMeshWaitTimeout = 2.0f;

    // Half-extents of the box searched when probing whether the navmesh covers
    // the player. Deliberately generous vertically: the player can stand a
    // little above the mesh surface (on a step, a rug, mid-settle after a door
    // transition) and we don't want that read as "no navmesh".
    constexpr float kNavMeshProbeHoriz = 128.0f;
    constexpr float kNavMeshProbeVert = 256.0f;

    // A vertical gap (player-to-target Z) larger than this is a genuine
    // elevation difference -- a different floor / balcony -- worth calling out
    // by ear ("N metres above you") rather than the generic "stopped short".
    // ~128 units is roughly waist-to-shoulder height; a full interior storey is
    // ~256, so this clears slopes, low daises and rugs but flags real levels.
    constexpr float kVerticalGapNotable = 128.0f;

    // Flying vertical-first climb (see the flying branch in onFrame). When
    // levitating toward a target high overhead, the ground-hugging navmesh route
    // would skim the player under the target's dais where they can't rise; instead
    // we climb steeply in the open first, then cruise in level. Tuned against
    // Divayth Fyr in Tel Fyr (target ~440 units up).
    constexpr float kFlyHeadProbeStart = 40.0f; // raycast origin above player pos
    constexpr float kFlyHeadProbeLen = 600.0f; // how far up we probe for a ceiling
    constexpr float kFlyClimbGap = 150.0f; // target must be at least this far above to climb
    constexpr float kFlyMinHeadClear = 120.0f; // need at least this much room overhead
    constexpr float kFlyClimbFullGap = 400.0f; // gap at/above which we climb at max angle
    // Climb pitch ramps from "min" (gentle, near kFlyClimbGap) to "max" (steep,
    // at kFlyClimbFullGap). Max is capped below vertical so we retain a little
    // forward drift and never stall exactly straight up. Radians.
    constexpr float kFlyClimbMinPitch = 0.35f * 3.14159265358979323846f; // ~63 deg
    constexpr float kFlyClimbMaxPitch = 0.45f * 3.14159265358979323846f; // ~81 deg

    // Flying vertical-first DESCENT (the mirror of the climb above; see the
    // flying branch in onFrame). Descending is NOT symmetric with climbing: when
    // the target is below, the player is normally standing on the very floor that
    // separates them, so there is nothing to "descend into" straight down -- the
    // ground-hugging route just walks around the upper platform until it runs out
    // and we report "target is N metres below". What a sighted player does is spot
    // the OPENING (a Telvanni tower's levitation shaft, a stairwell void, a
    // balcony edge) and drop through it. So instead of only probing straight down
    // we sample a ring of nearby points for a clear vertical drop and steer to the
    // best one, then descend through it.
    constexpr float kFlyDescendGap = 150.0f; // target must be this far below to seek a shaft
    constexpr float kFlyFloorProbeStart = 20.0f; // drop-probe origin below player pos
    constexpr float kFlyFloorProbeLen = 600.0f; // how far down we probe for a floor
    // A drop counts as "open" when we can see this far straight down. Roughly two
    // storeys (kFloorHeight ~230): enough to be a genuine shaft/void rather than a
    // shallow lip or a step down, so we don't dive at every ledge.
    constexpr float kFlyMinDropClear = 260.0f;
    // Ring search for an opening: sample this many bearings at these radii around
    // the player. Radii stay within a room's width so we never wander off looking
    // for a hole in the next hall. 8 bearings x 3 radii = 24 cheap raycasts, only
    // while actively seeking a shaft (not every frame of every flight).
    constexpr int kFlyShaftBearings = 8;
    constexpr float kFlyShaftRadius1 = 110.0f;
    constexpr float kFlyShaftRadius2 = 220.0f;
    constexpr float kFlyShaftRadius3 = 330.0f;
    // Once within this horizontal distance of the chosen opening, stop steering
    // toward it and pitch down through it. Slightly forgiving so we commit to the
    // drop rather than circling the exact centre.
    constexpr float kFlyShaftArriveDist = 70.0f;
    // Re-run the ring search at most this often (seconds) while seeking, so a
    // moving/failed search doesn't burn raycasts every frame.
    constexpr float kFlyShaftSearchInterval = 0.5f;
    // Descent pitch, ramped like the climb (gentle when nearly level with the
    // target, steep when far above it). Positive pitch aims down.
    constexpr float kFlyDescendFullGap = 400.0f;
    constexpr float kFlyDescendMinPitch = 0.30f * 3.14159265358979323846f; // ~54 deg
    constexpr float kFlyDescendMaxPitch = 0.45f * 3.14159265358979323846f; // ~81 deg

    // How far from a requested destination we'll look for a walkable navmesh
    // point. Many useful targets (doors, levers, wall-mounted activators, items
    // on tables) sit slightly off the navmesh -- flush against a wall or up on
    // furniture -- so pathing to their exact position fails and we fall back to
    // a straight line that marches into geometry. Snapping the destination to
    // the nearest walkable point first (within this radius) gives the
    // pathfinder a reachable goal right in front of the target. ~3 metres is
    // generous enough to bridge a doorway/wall gap without grabbing a point in
    // a different room.
    constexpr float kNavMeshSnapRadius = 210.0f;

    // PATHGRID FALLBACK (multi-level interiors). The runtime navmesh only
    // connects surfaces within Recast's climb/slope limits (34u step, 46deg), so
    // the steep stairs in Dwemer ruins / multi-storey interiors split a cell into
    // DISCONNECTED navmesh islands: a route to a lower- or upper-tier target
    // comes back as a partial path that dies at the lip of the current level.
    // Bethesda hand-authored a pathgrid for every interior that DOES cross those
    // stairs (it's how vanilla NPCs walk them), so when the navmesh route falls
    // well short we rebuild on the pathgrid instead. Confirmed in Arkngthand:
    // navmesh ended 630-780u short while the pathgrid reached within ~60u.
    //
    // Keep the distance heuristic for swimming and flying. A walker's
    // ability to interact is checked separately, including on adjacent floors.
    constexpr float kPathgridFallbackShortfall = 160.0f;
    // Compare partial alternatives only when they materially improve the
    // approach. A land route still needs a traversable link into reach.
    constexpr float kPathgridFallbackImprovement = 96.0f;

    // Stuck-detection tuning.
    //
    // kStuckTimeout: how long the body may stay physically wedged (commanding
    // forward motion but not actually moving) before we trigger a recovery
    // wiggle. This is a PHYSICAL-movement check, so a normal navmesh detour
    // around a wall -- which still moves the body -- never trips it.
    //
    // kNoProgressTimeout: a much longer backstop on goal progress. If we're
    // moving but never actually getting closer to the target (circling, path
    // oscillation, a moving NPC we can't catch), give up after this. It's
    // generous so that legitimate detours, which can spend several seconds not
    // reducing goal distance, are never mistaken for being stuck.
    constexpr float kStuckTimeout = 1.0f; // seconds wedged in place
    constexpr float kNoProgressTimeout = 10.0f; // seconds without nearing goal

    // FALL-ARREST. Some routes (notably with collision-box-shrinking mods like
    // "Jammings off", which give the player a slimmer navmesh agent) send the
    // auto-walker over a lip the navmesh wrongly treats as walkable -- e.g. the
    // Arkngthand Dwemer crest, where a 22-wide agent's mesh leaves a fatal drop a
    // 29-wide agent's doesn't. We can't reliably PREDICT such a drop (interior
    // walkways curve around pits, so probing the straight line to the next
    // waypoint false-positives constantly). So we REACT instead: every grounded
    // frame we remember recent firmly-standing positions; the instant the player
    // pitches into a plunge while auto-walking (steep downward velocity, not on
    // ground, not levitating, and we didn't make them jump), we TELEPORT them back
    // to safe ground, kill the fall, stop, and announce honestly. Because the catch
    // undoes the fall, the message is actionable (the player is alive and standing)
    // rather than a useless call-out at the moment of death. kPlungeVel is the
    // downward speed (units/s) that counts as a real plunge, not a slope/step.
    constexpr float kPlungeVel = 250.0f; // downward units/sec => falling, not stepping
    // We keep grounded positions from the last kSafeTrailWindow seconds and snap
    // back to the HIGHEST one (the crest the player crossed before the descent),
    // not the most recent (which is partway down the killer slope). ~2.5s at run
    // speed is ~12-15m of trail -- enough to clear a crest-and-descent like the
    // Arkngthand one (~1.5s of downhill) but short enough to stay in the same area.
    constexpr float kSafeTrailWindow = 2.5f; // seconds of grounded history to keep
    // A single-frame vertical-velocity spike is NOT a fall. vertVel is derived as
    // (z - prevZ)/dt, so at 64fps a harmless 4-unit step-down reads as ~-255 u/s --
    // right at kPlungeVel -- and the faster the framerate the smaller the step that
    // trips it (the noise floor scales with 1/dt). A real plunge, by contrast, is
    // airborne and descending for many consecutive frames. So we additionally
    // require the body to have been continuously airborne-and-descending for at
    // least kMinFallTime seconds before arresting. This is frame-rate independent
    // (time-based, not frame-count) and easily satisfied by a genuine fall: under
    // gravity it takes ~0.4s to even reach kPlungeVel, by which point the timer is
    // well past this threshold -- while a one-frame step/ledge jitter never comes
    // close. This is the primary defence against false positives where the player
    // is merely walking along a ledge above a drop.
    constexpr float kMinFallTime = 0.2f; // seconds of sustained airborne descent

    // Arrest only if the predicted fall would cost at least this fraction of the
    // player's CURRENT health. Self-tuning: a sturdy warrior shrugs off a fall a
    // frail mage wouldn't, and we respect that rather than using a fixed
    // distance. 0.5 = "would take at least half your current health" -- a
    // genuinely dangerous fall worth stopping for, not a survivable scrape.
    constexpr float kFallDangerHealthFraction = 0.5f;

    // HAZARD-ARREST tuning. Auto-walk can route the player across a damaging
    // surface they can't survive -- most notably LAVA (e.g. Shushishi has a
    // walk-in lava pit guarding a levitation-only treasure room; auto-walk
    // toward a target in that room marches you straight into it). OpenMW has no
    // "lava" concept at all -- lava is just a magma-textured water surface and
    // the damage is applied by data-file scripts -- so we cannot detect the
    // hazard by type. Instead we watch the player's HEALTH: sustained damage
    // taken while NOT in combat means we walked into an environmental hazard, so
    // we snap back to safe ground and stop (the fall-arrest idea, generalised
    // from "don't fall to your death" to "don't walk into a damage field").
    //
    // We accumulate non-combat damage across a burst and reset the accumulator
    // once kHazardGraceTime passes with no further damage. This is what tells a
    // real hazard (lava ticks continuously, many HP/sec -- the accumulator
    // climbs fast and never resets) from a slow incidental tick (a weak poison/
    // disease at a point or two every few seconds -- grace expires between ticks
    // and the accumulator keeps resetting, so it never arms). kHazardDmgArm is
    // the accumulated non-combat damage that arms the catch: high enough to
    // ignore a trivial one-off tick, low enough that lava trips it within ~1s.
    constexpr float kHazardGraceTime = 0.5f; // seconds without damage that ends a burst
    constexpr float kHazardDmgArm = 10.0f; // accumulated non-combat HP loss that arms the catch

    // Oscillation ("limit cycle") detection. Distinct from the physical-wedge
    // check: here the body IS moving (full running speed) but in a loop, so we
    // make no net headway -- e.g. a coarse stair route whose next waypoint flips
    // across us and steers us alternately up then back down. We anchor a
    // reference point and, as long as we stay within kOscBubbleRadius of it while
    // commanding movement, count time; if we never break out of the bubble for
    // kOscTimeout we declare an oscillation and recover/give up. The radius is a
    // couple of body-widths (big enough to ignore normal weaving, small enough
    // that real travel escapes it within a second), and the timeout is long
    // enough that a legitimate tight switchback isn't misread. The anchor
    // re-seeds the instant we travel clear of it, so only true confinement trips.
    constexpr float kOscBubbleRadius = 160.0f; // ~2.3 m
    constexpr float kOscTimeout = 6.0f; // seconds confined => circling

    // DIAGNOSTIC TOGGLE for the verbose per-frame stair-follow log in onFrame.
    // OFF by default: it fires ~5x/sec for the entire duration of every walk and
    // would flood openmw.log during normal play. Flip to true and rebuild to
    // re-enable it when debugging steering / oscillation behaviour. (The sparse
    // per-repath "[a11y] autowalk repath:" log in rebuildPath stays on always --
    // it's low-volume and pinpoints routing/pathgrid-fallback decisions.)
    constexpr bool kLogStairDiag = false;

    // A/B BUILD SWITCH for the architecture-derived levitation shaft.
    //
    // Set to false to get the pre-shaft behaviour: the descent falls back to the
    // blind ring probe (findDescentOpening) exactly as it did before commit
    // 9de963b391, and the Alt+L readout / walk-to-shaft keys still work but no
    // longer influence routing. This exists so a suspected regression can be
    // tested against a build that differs ONLY in this one decision -- comparing
    // against an older checkout would also drag in every other change since.
    //
    // Kept as a constant rather than a setting deliberately: it must be provable
    // from the binary which behaviour is in play (see the startup log line).
    constexpr bool kUseArchitectureShaft = true;

    // Low-volume log of every shaft decision (one line per search, ~2/sec while
    // descending, nothing at all when not). Safe to leave on in a test build:
    // unlike kLogStairDiag it does not fire during ordinary walking.
    constexpr bool kLogShaftDiag = false;

    // How far a target actor must have moved from where it stood when the walk
    // began before we treat it as a "moving target" (a wandering NPC). Past this
    // we suppress the no-progress backstop -- which measures all-time-closest
    // approach and would otherwise falsely give up the moment the NPC wanders
    // away after we'd gotten close -- and announce once that the target is
    // moving. ~150u (~2 m) is well beyond idle-animation jitter but trips as
    // soon as an NPC actually walks.
    constexpr float kTargetMovedThreshold = 150.0f;

    // Moving-target suppression of the give-up backstops (see kTargetMovedThreshold)
    // is only legitimate while we're actually CLOSING ON / ORBITING the NPC. If the
    // target is unreachable -- e.g. a wandering NPC across a vertical gap the route
    // can't bridge -- suppressing the backstops forever makes auto-walk chase in
    // place until the user cancels (observed: 90 s pinned ~2100u away, navShortfall
    // frozen, doing nothing). So the suppression is REVOKED when we are both FAR
    // from the target and making no headway: if we stay farther than
    // kMovingTargetFarDist from the target for kMovingTargetStuckTimeout while the
    // moving flag is latched, we give up honestly (announce + offer teleport).
    // kMovingTargetFarDist is generous (well beyond any actor-arrival distance /
    // normal chase orbit) so a real reachable chase never trips it; the timeout is a
    // bit longer than the static no-progress backstop to give an erratic-but-
    // reachable NPC extra rope.
    constexpr float kMovingTargetFarDist = 700.0f; // ~10 m: clearly not near the NPC
    constexpr float kMovingTargetStuckTimeout = 15.0f; // s far + no progress => give up

    // Below this per-frame horizontal speed (units/sec) we consider the body
    // "not moving". Running speed is many hundreds of units/sec, so this only
    // catches a genuine wedge, not slow turning. ~30 u/s is well under a walk.
    constexpr float kMinMoveSpeed = 30.0f;

    // A recovery step or jump needs space for the predicted landing.
    constexpr float kRecoveryDuration = 0.6f;
    constexpr int kMaxRecoveryAttempts = 6;

    // Detect a genuine lip before trying a standing hop or a run-up.
    constexpr float kStepChargeProbeFeet = 8.0f; // ray height that should HIT the riser
    constexpr float kStepChargeProbeKnee = 40.0f; // ray height that should be CLEAR above it
    constexpr float kStepChargeProbeReach = 60.0f; // how far ahead to probe (units)
    constexpr float kStepChargeWpAbove = 40.0f; // waypoint must be at least this far above
    // ...but NOT arbitrarily far above. A real step/raised threshold is at most
    // about a storey up; a waypoint tens of metres overhead means we are looking
    // at a long steep SLOPE or a far-above goal, not a step -- and a run-up can
    // never "mount" that, so charging at it loops forever. Cap the rise so the
    // maneuver only engages on genuine step-height obstacles. (Observed a hillside
    // with wpDz ~= 1280 units spin the walker in an endless run-up.)
    constexpr float kStepChargeWpAboveMax = 300.0f; // ~4.3 m; above this it is a slope, not a step
    // Only engage after a SUSTAINED physical wedge, not a single slow frame. On a
    // slope the body keeps creeping forward each frame, so its wedge timer never
    // accumulates -- which is exactly what tells a true dead stop (Wolverine Hall
    // door) apart from a slow climb we should just keep walking up.
    constexpr float kStepChargeWedgeTime = 0.5f; // seconds wedged before a run-up
    constexpr float kStepChargeMaxSpeed = 60.0f; // only trigger when nearly wedged (units/sec)
    // Back-off: reverse along the path we came until we've opened this much runway
    // (or the timeout trips, so we never reverse forever into a hazard).
    constexpr float kStepChargeBackDist = 220.0f; // ~3.1 m of run-up room
    constexpr float kStepChargeBackTimeout = 1.5f; // seconds max reversing
    constexpr float kStepChargeTimeout = 2.f; // maximum time to line up for takeoff
    constexpr int kStepChargeMaxAttempts = 3; // cycles before deferring to stuck logic

    // Recovery-wiggle squeeze tuning. When wedged we now probe both sides and
    // sidestep toward open space (chooseRecoverySide) at full strength rather
    // than the old half-hearted alternating strafe -- this is what gets us
    // around an NPC standing in a chokepoint (actors aren't in the navmesh).
    // kRecoveryProbeLen: how far to the side we raycast to judge "open"; about a
    // body-and-a-half so we detect a wall/NPC right beside us but not distant
    // scenery. kRecoverySideStrength: full-strength strafe (was 1.0 nominal but
    // paired with forward 0.5; we now bias harder sideways to clear the body).
    constexpr float kRecoveryProbeLen = 120.0f;
    constexpr float kRecoverySideStrength = 1.0f;

    // How far ahead to probe for an actor blocking the path once recovery has
    // failed. Short -- we only care about someone right in our face (a doorway
    // plug), not an NPC across the room. ~100u is about one body-depth ahead.
    constexpr float kBlockerProbeLen = 100.0f;

    // How far ahead to probe for a closed door blocking the path. A touch longer
    // than the actor probe: the player wedges against the door's flat collision
    // plane with the capsule's radius between body centre and the surface, so we
    // need a little extra reach to register the hit. ~150u (~2 m).
    constexpr float kDoorProbeLen = 150.0f;

    // How far ahead the PROACTIVE (on-approach) door probe looks. Longer than
    // the contact probe so the door is opened and swinging before we reach it,
    // rather than after we have already wedged against it. ~3.4 m, chosen from
    // the 2026-08-21 census-office log rather than guessed: see the fan comment
    // below for why 180 units was too short to ever reach the door.
    constexpr float kDoorApproachProbeLen = 240.0f;

    // Seconds between proactive door probes. A raycast per frame is wasteful and,
    // worse, could re-activate a door on the frame after we opened it (before the
    // engine reports it as moving), toggling it shut again.
    constexpr float kDoorScanInterval = 0.25f;

    // The approach scan casts a FAN of rays, not one. A single ray -- along the
    // facing OR along the path bearing -- assumes we are pointed at whatever is
    // blocking us, and that assumption fails exactly when it matters. Measured
    // 2026-08-21 in the census office: the walk orbited a waypoint (a ~55-unit
    // circle) with the shut door 164 units outside the circle, so of 27 probes,
    // the 5 aimed within 25 degrees of the door were all 208+ units away (beyond
    // the probe), while the 13 within probe range averaged 112 degrees of aim
    // error. Never both at once, so the door was never seen. A door blocking you
    // is a fact about geometry, not about your heading; sweeping a fan removes the
    // dependency on being aimed correctly.
    //
    // Width and length are taken FROM that log, not guessed. Replaying the 24
    // orbit probes against candidate settings: +/-60 degrees at the original
    // 180-unit length would have caught ZERO of them, because the orbit's closest
    // approach to the door was 110 units but its FAR side sat 220 units away --
    // length, not width, was the binding constraint. 240 units clears the whole
    // orbit with margin; +/-90 degrees then sees the door on 15 of 24 probes
    // (~0.25 s to first detection, versus the 7.4 s it actually took). 7 rays
    // keeps the spacing at 30 degrees, comfortably finer than a doorway's angular
    // width at these ranges.
    constexpr int kDoorFanRays = 7;
    constexpr float kDoorFanHalfWidthDeg = 90.0f;
    constexpr float kDoorFanDeg2Rad = 0.0174532925f;

    // How long a door we just opened is exempt from being probed again. Long enough
    // to cover a full swing (so we never toggle it shut mid-open), short enough that
    // a door which failed to open -- e.g. an NPC standing in its arc -- gets retried
    // rather than written off for the rest of the walk.
    constexpr float kDoorReopenGuard = 2.0f; // seconds

    // After opening a blocking door, walk BACKWARD for this long so the door has
    // room to swing (the engine won't rotate a door into the player's body, so a
    // door we're flush against never opens). A short reverse-step is enough to
    // clear the swing arc; normal forward steering then resumes and carries us
    // through. Suppresses stuck/recovery during the back-off (we're deliberately
    // not making forward progress).
    constexpr float kDoorBackoffDuration = 0.6f; // seconds

    // Once we phase through a blocking NPC (temporarily disabling its collision),
    // restore that collision as soon as the player has moved this far from where
    // phasing began -- i.e. we've cleared the doorway and are past the body.
    // ~150u (~2 m) is comfortably more than a body-depth, so we don't re-collide
    // with the NPC the moment its collision comes back.
    constexpr float kPhaseClearDistance = 150.0f;

    // Progressive (cross-cell) mode. A target farther than this from the player
    // is assumed to be off the loaded navmesh, so we use the carrot approach
    // (raycast toward it) rather than expecting a direct path. Roughly one cell
    // (8192 units); within that the normal navmesh snap/path handles it.
    constexpr float kProgressiveDistance = 7000.0f;

    // How often (seconds) to announce remaining distance on a long progressive
    // walk, and the minimum improvement that makes a callout worth speaking.
    constexpr float kCalloutInterval = 25.0f;
    constexpr float kCalloutMinProgress = 200.0f;

    // Route-hazard scanning (warn-and-continue). We sample the planned path's
    // waypoints and flag two danger classes the auto-walk would otherwise march
    // the player into without warning.
    //
    // kWaterDepthWarn: how far a path point must sit BELOW the local water
    // surface before we call it a real "deep water" crossing worth warning
    // about, rather than harmless ankle/knee-deep wading. Morrowind units are
    // ~70/metre; ~90u puts the water well above the waist (near the swim point),
    // i.e. you'd actually be swimming and at drowning/slaughterfish risk.
    constexpr float kWaterDepthWarn = 90.0f;
    // kDropWarn: a descent (in units) between consecutive path points big enough
    // to be a dangerous fall rather than a step/slope. ~350u (~5 m) is well past
    // a safe step-down and into fall-damage territory. Normal navmesh routes
    // don't include drops like this; this mainly catches the straight-line and
    // progressive "carrot" fallbacks, which bee-line regardless of cliffs --
    // exactly where auto-walk fall deaths come from.
    constexpr float kDropWarn = 350.0f;

    std::optional<float> waterLevelAt(const MWWorld::Ptr& player, const osg::Vec3f& p)
    {
        // Water surface height at a world point. Interiors use the player's
        // current cell (a route on the loaded mesh won't leave it); exteriors
        // resolve the cell the point falls in, since a long route crosses
        // several cells with different water levels (the sea vs an inland pool).
        // nullopt when that cell has no water at all.
        const auto* playerCell = player.getCell()->getCell();
        if (!playerCell->isExterior())
        {
            if (!playerCell->hasWater())
                return std::nullopt;
            return player.getCell()->getWaterLevel();
        }
        const auto worldspace = playerCell->getWorldSpace();
        const ESM::ExteriorCellLocation loc = ESM::positionToExteriorCellLocation(p.x(), p.y(), worldspace);
        try
        {
            const MWWorld::CellStore& store
                = MWBase::Environment::get().getWorldModel()->getExterior(loc, /*forceLoad=*/false);
            if (!store.getCell()->hasWater())
                return std::nullopt;
            return store.getWaterLevel();
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }

    MWAccessibility::WalkSurface walkSurface(MWBase::World& world, const MWWorld::Ptr& player)
    {
        const auto half = world.getHalfExtents(player);
        const float swimDepth = 2 * world.getHalfExtents(player, true).z()
            * world.getStore().get<ESM::GameSetting>().find("fSwimHeightScale")->mValue.getFloat();
        return { *world.getRayCasting(), half, [player, swimDepth](const osg::Vec3f& p) {
                    const auto water = waterLevelAt(player, p);
                    return water && p.z() + swimDepth < *water + 10.f;
                } };
    }

    // Physics keeps a door in Opening when its next rotation would push
    // through an actor. Find a supported spot outside the sweep on our side.
    std::deque<osg::Vec3f> clearDoorSwing(
        MWBase::World& world, const MWWorld::Ptr& player, const MWWorld::Ptr& door, const osg::Vec3f& position)
    {
        const auto hinge = door.getRefData().getPosition().asVec3();
        const auto half = world.getHalfExtents(door);
        const auto surface = walkSurface(world, player);
        const float reach = 2 * std::max(half.x(), half.y()) * door.getCellRef().getScale()
            + std::max(surface.mHalf.x(), surface.mHalf.y()) + 6.f;
        auto away = position - hinge;
        away.z() = 0;
        const float distance = away.normalize();
        if (distance < 1.f || distance >= reach)
            return {};
        return surface.detour(position, position + away * (reach - distance), [&](const osg::Vec3f& p) {
            const auto offset = p - hinge;
            return offset * away > 0 && std::hypot(offset.x(), offset.y()) >= reach;
        });
    }

    // Shallow polys can skirt swimming depth. Replace the whole low stretch
    // between supported anchors so that a later replan cannot cut across it.
    bool avoidDeepWater(const MWAccessibility::WalkSurface& surface, const osg::Vec3f& start,
        MWMechanics::PathFinder& route, bool& stable)
    {
        const auto tooDeep = [&](const osg::Vec3f& p) { return surface.mDeepWater(p - osg::Vec3f(0, 0, 20)); };
        const auto& path = route.getPath();
        auto from = start;
        MWMechanics::PathFinder corrected;
        for (std::size_t i = 0; i < path.size(); ++i)
        {
            if (tooDeep(path[i]))
            {
                while (i < path.size() && tooDeep(path[i]))
                    ++i;
                if (i == path.size() || surface.mDeepWater(from))
                    return false;
                const auto bypass = surface.detour(from, path[i],
                    [&](const osg::Vec3f& p) { return (p - path[i]).length() < 45.f && surface.connects(p, path[i]); });
                if (bypass.empty())
                    return false;
                for (const auto& point : bypass)
                    corrected.addPointToPath(point);
                stable = true;
            }
            corrected.addPointToPath(path[i]);
            from = path[i];
        }
        route = std::move(corrected);
        return true;
    }

    // A projected destination can be behind a door frame or inside an
    // obstacle. Look back along the route for a supported approach.
    std::optional<osg::Vec3f> trimToReach(const MWAccessibility::WalkSurface& surface, const osg::Vec3f& start,
        MWMechanics::PathFinder& route, float range, const std::function<bool(const osg::Vec3f&)>& reachable)
    {
        const auto& points = route.getPath();
        for (std::size_t end = points.size(); end > 0 && range > 0.f; --end)
        {
            const auto& last = points[end - 1];
            auto back = (end == 1 ? start : points[end - 2]) - last;
            const float length = std::min(back.normalize(), range);
            range -= length;
            const int count = static_cast<int>(std::ceil(length / 16.f));
            for (int i = 1; i <= count; ++i)
            {
                const auto p = last + back * (length * i / count);
                const auto floor = surface.step(p, p, true);
                if (!floor || !reachable(*floor))
                    continue;

                MWMechanics::PathFinder shorter;
                for (std::size_t j = 0; j + 1 < end; ++j)
                    shorter.addPointToPath(points[j]);
                shorter.addPointToPath(*floor);
                route = std::move(shorter);
                return floor;
            }
        }
        return std::nullopt;
    }

    // A lower floor can continue underneath a raised tread. Verify the
    // approach, a short hop and the rest of the ramp separately, so the
    // player never aims through the underside of a staircase.
    std::optional<osg::Vec3f> raisedLanding(
        const MWAccessibility::WalkSurface& surface, const osg::Vec3f& from, const osg::Vec3f& to, float jump)
    {
        auto forward = to - from;
        const float rise = forward.z();
        forward.z() = 0.f;
        const float length = forward.normalize();
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        if (radius <= 0.f || jump <= 0.f || rise < Constants::sStepSizeUp || length > 850.f || length < 3 * radius)
            return std::nullopt;
        const osg::Vec3f right(forward.y(), -forward.x(), 0.f);
        for (float back = 0.f; back <= 4 * radius && back + 3 * radius < length; back += 0.5f * radius)
        {
            for (float side : { 0.f, -0.5f, 0.5f, -1.f, 1.f, -1.5f, 1.5f })
            {
                const auto probe
                    = to - forward * back + right * (side * radius) - osg::Vec3f(0, 0, rise * back / length);
                const auto landing = surface.step(probe, probe, false);
                if (!landing || landing->z() < from.z() + Constants::sStepSizeUp)
                    continue;
                auto direction = *landing - from;
                direction.z() = 0.f;
                direction.normalize();
                const auto takeoff = *landing - direction * (3.f * radius);
                const auto floor = surface.follow(from, takeoff);
                if (!floor || !surface.canHopOntoStep(*floor, *landing, direction, jump))
                    continue;
                const auto end = surface.follow(*landing, to);
                if (end && std::abs(end->z() - to.z()) <= Constants::sStepSizeUp)
                    return landing;
            }
        }
        return std::nullopt;
    }

    MWMechanics::PathFinder checkedPathgrid(const MWAccessibility::WalkSurface& surface, const osg::Vec3f& start,
        const std::deque<osg::Vec3f>& points, const std::function<bool(const osg::Vec3f&)>& reachable, float jump)
    {
        const auto half = surface.mHalf;
        const float radius = std::max(half.x(), half.y());
        const auto& physics = surface.mPhysics;
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        MWMechanics::PathFinder result;
        auto from = start;
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            const bool last = i + 1 == points.size();
            const auto& point = points[i];
            if (reachable(from))
            {
                // Leave a margin for waypoint tolerance at the edge of reach.
                auto further = point - from;
                if (further.normalize() > 24.f)
                {
                    const auto extra = surface.follow(from, from + further * 24.f);
                    if (extra && reachable(*extra))
                        result.addPointToPath(*extra);
                }
                if (!result.isPathConstructed())
                    result.addPointToPath(from);
                return result;
            }
            if (i > 0 && !last)
            {
                const auto offset = MWAccessibility::uphillTurnOffset(points[i - 1], point, points[i + 1], radius);
                if (offset.length2() > 0.f)
                {
                    const auto ahead = point + offset;
                    const osg::Vec3f up(0, 0, half.z() + radius);
                    const auto floor = physics.castRay(ahead + up, ahead - osg::Vec3f(0, 0, 12), mask);
                    if (floor.mHit && floor.mHitNormal.z() > 0.65f && floor.mHitPos.z() < points[i + 1].z()
                        && !physics.castSphere(point + up, ahead + up, radius, mask).mHit)
                    {
                        // A wider turn can run past the edge of a landing.
                        // Keep the original tread if the extra room is absent.
                        if (const auto extended = surface.follow(from, floor.mHitPos))
                        {
                            from = *extended;
                            result.addPointToPath(from);
                            continue;
                        }
                    }
                }
            }
            auto floor = surface.follow(from, point);
            if (!last && (!floor || point.z() - floor->z() > Constants::sStepSizeUp))
            {
                if (const auto step = raisedLanding(surface, from, point, jump))
                {
                    Log(Debug::Info) << "[a11y] autowalk raised landing " << step->x() << "," << step->y() << ","
                                     << step->z();
                    floor = surface.follow(*step, point);
                    if (floor && (*step - *floor).length2() > 1.f)
                        result.addPointToPath(*step);
                }
            }
            if (floor && (!last || reachable(*floor)))
            {
                from = *floor;
                result.addPointToPath(from);
                continue;
            }

            // Repair a short break locally, including an obstructed final
            // segment. The last point must be an actual interaction spot.
            if ((point - from).length() > 850.f)
                return {};
            const auto around = surface.detour(from, point, [&](const osg::Vec3f& p) {
                if (reachable(p))
                    return true;
                return !last && std::hypot(p.x() - point.x(), p.y() - point.y()) < radius
                    && std::abs(p.z() - point.z()) < half.z();
            });
            if (around.empty())
            {
                Log(Debug::Info) << "[a11y] autowalk rejected unsupported link " << i << " of " << points.size()
                                 << " jump=" << jump << " from " << from.x() << "," << from.y() << "," << from.z()
                                 << " to " << point.x() << "," << point.y() << "," << point.z();
                return {};
            }
            for (const auto& waypoint : around)
                result.addPointToPath(waypoint);
            from = around.back();
        }
        return result;
    }

    DetourNavigator::Flags playerNavigatorFlags(bool landOnly = false)
    {
        // Keep authored links out of the primary land route. They may cross a
        // gap between independent surfaces and need physical validation first.
        if (landOnly)
            return DetourNavigator::Flag_walk | DetourNavigator::Flag_openDoor;
        return DetourNavigator::Flag_walk | DetourNavigator::Flag_swim
            | DetourNavigator::Flag_openDoor | DetourNavigator::Flag_usePathgrid;
    }

    DetourNavigator::AreaCosts defaultAreaCosts()
    {
        DetourNavigator::AreaCosts costs;
        // Defaults from DetourNavigator are reasonable for the player.
        return costs;
    }

    void speakQueued(const std::string& text)
    {
        Accessibility::AccessibilityManager::instance().speak(
            text, /*interrupt=*/false);
    }

    // Predict the fall damage \p player would take from a fall of \p fallHeight
    // units, mirroring the engine's getFallDamage (mwmechanics/character.cpp):
    // acrobatics and any active Jump effect reduce the effective height, then
    // the GMST curve converts it to HP. Kept in lock-step with the engine so the
    // fall-arrest danger test reflects the damage the player would ACTUALLY take
    // -- a strong character survives a fall a weak one wouldn't, and we respect
    // that instead of arresting on a fixed distance. Returns 0 below the
    // damage-onset distance.
    float predictFallDamage(const MWWorld::Ptr& player, float fallHeight)
    {
        const MWWorld::Store<ESM::GameSetting>& store
            = MWBase::Environment::get().getWorld()->getStore().get<ESM::GameSetting>();
        const float fallDistanceMin = store.find("fFallDamageDistanceMin")->mValue.getFloat();
        if (fallHeight < fallDistanceMin)
            return 0.0f;

        const float acrobaticsSkill = player.getClass().getSkill(player, ESM::Skill::Acrobatics);
        const float jumpSpellBonus = player.getClass()
                                         .getCreatureStats(player)
                                         .getMagicEffects()
                                         .getOrDefault(ESM::MagicEffect::Jump)
                                         .getMagnitude();
        const float fallAcroBase = store.find("fFallAcroBase")->mValue.getFloat();
        const float fallAcroMult = store.find("fFallAcroMult")->mValue.getFloat();
        const float fallDistanceBase = store.find("fFallDistanceBase")->mValue.getFloat();
        const float fallDistanceMult = store.find("fFallDistanceMult")->mValue.getFloat();

        float x = fallHeight - fallDistanceMin;
        x -= (1.5f * acrobaticsSkill) + jumpSpellBonus;
        x = std::max(0.0f, x);

        const float a = fallAcroBase + fallAcroMult * (100.0f - acrobaticsSkill);
        x = fallDistanceBase + fallDistanceMult * x;
        x *= a;
        return x;
    }
}

namespace MWAccessibility
{
    AutoWalker::AutoWalker() = default;
    AutoWalker::~AutoWalker() = default;

    std::string AutoWalker::routeFailure(const std::string& name) const
    {
        switch (mBlockage.mType)
        {
            case WalkBlockage::Type::Unsafe:
                return name + ". #{Interface:AutoWalkUnsafe}";
            case WalkBlockage::Type::Obstacle:
                return name + ". #{Interface:AutoWalkObstacle}";
            case WalkBlockage::Type::Hazard:
                return name + ". #{Interface:AutoWalkHazard}";
            case WalkBlockage::Type::Shore:
                return name + ". #{Interface:AutoWalkShore}";
            case WalkBlockage::Type::Locked:
                return name + ". #{Interface:AutoWalkLocked}";
            case WalkBlockage::Type::Trapped:
                return name + ". #{Interface:AutoWalkTrapped}";
            case WalkBlockage::Type::Narrow:
                return name + ". #{Interface:AutoWalkNarrow}";
            default:
                return name + ". #{Interface:AutoWalkNoRoute}";
        }
    }

    bool AutoWalker::start(const MWWorld::Ptr& target)
    {
        if (target.isEmpty())
            return false;
        mTarget = target;
        mHasPtrTarget = true;
        mWaypointKind = WaypointKind::Nearby; // Scanner checks the actual object from the arrival position.
        // Clear the arrival latch and any silent-arrival request from the
        // previous walk. Done at START, deliberately NOT in resetProgress():
        // cancel() calls resetProgress(), and arrival calls cancel(), so
        // clearing it there wiped the very flag arrival had just set -- a
        // chained road walk then saw "did not arrive" and stopped after one leg.
        mArrivedCleanly = false;
        mShoreAttempts = 0;
        mUnreachable = false;
        mBlockage = {};
        mSilentArrival = false;
        mTargetName = std::string(target.getClass().getName(target));
        mActive = true;
        resetProgress();
        // Capture where the target stood at walk start, so onFrame can tell if
        // it's a wandering actor that has since moved (see mTargetMoving).
        mTargetStartPos = targetPosition();
        if (kLogShaftDiag)
            Log(Debug::Warning) << "[a11y] shaftdiag: BUILD archShaft=" << (kUseArchitectureShaft ? 1 : 0)
                                << " walkTo=" << mTargetName;
        // Hold the walk if the navmesh isn't ready yet (see navMeshReadyForPlayer).
        // Starting now would build a straight-line route into the scenery.
        if (!navMeshReadyForPlayer())
        {
            mAwaitingNavMesh = true;
            mNavMeshWaitTime = 0.0f;
            return true;
        }
        if (!rebuildPath(/*initial=*/true))
        {
            cancel();
            return false;
        }
        return true;
    }

    bool AutoWalker::start(const osg::Vec3f& target, const std::string& name, WaypointKind kind)
    {
        mTarget = MWWorld::Ptr();
        mTargetPos = target;
        mHasPtrTarget = false;
        mWaypointKind = kind;
        // See the Ptr overload: cleared at start, not in resetProgress().
        mArrivedCleanly = false;
        mShoreAttempts = 0;
        mUnreachable = false;
        mBlockage = {};
        mSilentArrival = false;
        mTargetName = name;
        mActive = true;
        resetProgress();
        // A fixed waypoint never moves; record it anyway for symmetry.
        mTargetStartPos = target;
        if (kLogShaftDiag)
            Log(Debug::Warning) << "[a11y] shaftdiag: BUILD archShaft=" << (kUseArchitectureShaft ? 1 : 0)
                                << " walkTo=" << name;
        // Hold the walk if the navmesh isn't ready yet (see navMeshReadyForPlayer).
        if (!navMeshReadyForPlayer())
        {
            mAwaitingNavMesh = true;
            mNavMeshWaitTime = 0.0f;
            return true;
        }
        if (!rebuildPath(/*initial=*/true))
        {
            cancel();
            return false;
        }
        return true;
    }

    osg::Vec3f AutoWalker::targetPosition() const
    {
        if (mHasPtrTarget)
            return mTarget.getRefData().getPosition().asVec3();
        return mTargetPos;
    }

    void AutoWalker::faceTarget(const MWWorld::Ptr& player, const osg::Vec3f& targetPos)
    {
        const osg::Vec3f playerPos = player.getRefData().getPosition().asVec3();
        const osg::Vec3f delta = targetPos - playerPos;
        const float horiz = std::sqrt(delta.x() * delta.x() + delta.y() * delta.y());
        // Yaw 0 = +Y = north, increasing toward +X = east (engine convention);
        // pitch tilts toward the target's height so it's centred, not just
        // level. Matches the scanner's "face" behaviour.
        const float yaw = std::atan2(delta.x(), delta.y());
        const float pitch = -std::atan2(delta.z(), horiz);
        MWBase::Environment::get().getWorld()->rotateObject(
            player, osg::Vec3f(pitch, 0.0f, yaw), MWBase::RotationFlag_none);
    }

    void AutoWalker::announceStoppedShort(const MWWorld::Ptr& player, const osg::Vec3f& targetPos, float trueDist)
    {
        // Line the player up with the target so it's dead ahead, then state the
        // gap plainly: horizontal distance and, when meaningful, the elevation
        // difference. We deliberately give NO advice ("find stairs", "use the
        // beacon") -- a blind player can't visually hunt for a ramp, and the
        // beacon only helps in the horizontal plane, so such tips are noise. The
        // honest facts (how far, how far up/down) are what's actionable.
        faceTarget(player, targetPos);
        const float metres = trueDist / 69.99f;
        const float vertGap = targetPos.z() - player.getRefData().getPosition().asVec3().z();
        char buf[160];
        if (std::abs(vertGap) > kVerticalGapNotable)
        {
            const char* dir = vertGap > 0.0f ? "above" : "below";
            std::snprintf(buf, sizeof(buf), "%s is %.0f metres ahead and %.0f metres %s.", mTargetName.c_str(),
                metres, std::abs(vertGap) / 69.99f, dir);
        }
        else
        {
            std::snprintf(buf, sizeof(buf), "%s is %.0f metres ahead.", mTargetName.c_str(), metres);
        }
        speakQueued(buf);
    }

    void AutoWalker::announceShaftBlocked(float playerZ, float blockageZ) const
    {
        // State the fact and where it is, and stop. No advice about switches or
        // levers: we know something is in the shaft, not what would move it, and
        // guessing would be exactly the confident-but-wrong speech that a
        // speech-only interface cannot afford.
        const float gap = blockageZ - playerZ;
        char buf[160];
        if (std::abs(gap) > kVerticalGapNotable)
        {
            std::snprintf(buf, sizeof(buf), "Shaft is blocked %.0f metres %s.", std::abs(gap) / 69.99f,
                gap > 0.0f ? "up" : "down");
        }
        else
        {
            std::snprintf(buf, sizeof(buf), "Shaft is blocked here.");
        }
        speakQueued(buf);
    }

    float AutoWalker::chooseRecoverySide(const MWWorld::Ptr& player, const osg::Vec3f& playerPos, float yaw,
        float fallbackDir) const
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        const MWPhysics::RayCastingInterface* rayCasting = world ? world->getRayCasting() : nullptr;
        if (!rayCasting)
            return fallbackDir;

        // Cast a short ray to the player's left and right, from roughly chest
        // height, to see which side has more open space to sidestep into.
        // Engine yaw: 0 = +Y (north), increasing toward +X (east). The forward
        // unit is (sin yaw, cos yaw); the rightward unit is (cos yaw, -sin yaw).
        const osg::Vec3f right(std::cos(yaw), -std::sin(yaw), 0.0f);
        const osg::Vec3f chest = playerPos + osg::Vec3f(0.0f, 0.0f, 32.0f);

        // We hit-test against everything physical EXCEPT the player; an NPC
        // (CollisionType_Actor) blocking one side counts as "blocked" just like
        // a wall, which is exactly the doorway case. A clear ray (no hit) means
        // that side is open.
        const int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_Door
            | MWPhysics::CollisionType_Actor | MWPhysics::CollisionType_HeightMap;
        const std::vector<MWWorld::ConstPtr> ignore{ player };

        auto sideClearance = [&](const osg::Vec3f& dir) -> float {
            const osg::Vec3f to = chest + dir * kRecoveryProbeLen;
            const MWPhysics::RayCastingResult res = rayCasting->castRay(chest, to, ignore, {}, mask);
            if (!res.mHit)
                return kRecoveryProbeLen; // fully open
            return (res.mHitPos - chest).length();
        };

        const float rightClear = sideClearance(right);
        const float leftClear = sideClearance(-right);

        // Prefer the noticeably more open side; if they're close, keep the
        // caller's alternating fallback so we still explore both over attempts.
        constexpr float kMeaningfulDiff = 24.0f;
        if (rightClear > leftClear + kMeaningfulDiff)
            return 1.0f;
        if (leftClear > rightClear + kMeaningfulDiff)
            return -1.0f;
        return fallbackDir;
    }

    MWWorld::Ptr AutoWalker::detectBlockingActor(
        const MWWorld::Ptr& player, const osg::Vec3f& playerPos, float yaw) const
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        const MWPhysics::RayCastingInterface* rayCasting = world ? world->getRayCasting() : nullptr;
        if (!rayCasting)
            return MWWorld::Ptr();

        // Cast straight ahead from chest height. Forward unit for engine yaw
        // (0 = +Y north, increasing toward +X east) is (sin yaw, cos yaw).
        const osg::Vec3f forward(std::sin(yaw), std::cos(yaw), 0.0f);
        const osg::Vec3f chest = playerPos + osg::Vec3f(0.0f, 0.0f, 32.0f);
        const osg::Vec3f to = chest + forward * kBlockerProbeLen;

        // A shoulder can be pinned between a person and a wall while the
        // centre ray passes through a sliver of empty space. Check the full
        // width, stopping each probe at the first solid obstruction.
        const auto half = world->getHalfExtents(player);
        const auto side = osg::Vec3f(forward.y(), -forward.x(), 0) * std::max(half.x(), half.y());
        const int mask = MWPhysics::CollisionType_Actor | MWPhysics::CollisionType_World
            | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        for (const float scale : { 0.f, 0.9f, -0.9f })
        {
            const auto offset = side * scale;
            const auto hit = rayCasting->castRay(chest + offset, to + offset, { player }, {}, mask);
            if (hit.mHit && !hit.mHitObject.isEmpty() && hit.mHitObject != mTarget
                && hit.mHitObject.getClass().isActor())
                return hit.mHitObject;
        }
        return MWWorld::Ptr();
    }

    float AutoWalker::pathBearingOrFacing(const MWWorld::Ptr& player, const osg::Vec3f& playerPos) const
    {
        // Probe along the ROUTE, not the body's current facing. Once a recovery
        // wiggle is running the player is strafing hard sideways
        // (kRecoverySideStrength with only 0.2 forward), so a facing-aligned ray
        // sweeps past the door instead of into it and the probe reports "no door
        // here" -- which is exactly how a shut door survived wiggle after wiggle
        // while the player circled in front of it. The path bearing keeps
        // pointing at the doorway we are trying to get through.
        if (mPathFinder.isPathConstructed() && !mPathFinder.getPath().empty())
            return mPathFinder.getZAngleToNext(playerPos.x(), playerPos.y());
        return player.getRefData().getPosition().rot[2];
    }

    AutoWalker::DoorProbe AutoWalker::tryOpenBlockingDoor(const MWWorld::Ptr& player,
        const osg::Vec3f& playerPos, float yaw, float probeLen, bool announce, bool blockOnUnopenable)
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        const MWPhysics::RayCastingInterface* rayCasting = world ? world->getRayCasting() : nullptr;
        if (!rayCasting)
            return DoorProbe::None;

        // Cast straight ahead from chest height, hit-testing ONLY doors.
        const osg::Vec3f forward(std::sin(yaw), std::cos(yaw), 0.0f);
        const osg::Vec3f chest = playerPos + osg::Vec3f(0.0f, 0.0f, 32.0f);
        const osg::Vec3f to = chest + forward * probeLen;
        const std::vector<MWWorld::ConstPtr> ignore{ player };
        const MWPhysics::RayCastingResult res
            = rayCasting->castRay(chest, to, ignore, {}, MWPhysics::CollisionType_Door);
        if (!res.mHit || res.mHitObject.isEmpty())
            return DoorProbe::None;

        MWWorld::Ptr door = res.mHitObject;
        if (!isClosedWalkDoor(door))
            return DoorProbe::None;
        // A side door can swing across a path that never goes through it.
        if (!blockOnUnopenable && !mPathFinder.getPath().empty())
        {
            auto from = chest;
            bool crosses = false;
            for (auto point : mPathFinder.getPath())
            {
                point.z() += 32.f;
                if (world->hasCollisionWithDoor(door, from, point))
                {
                    crosses = true;
                    break;
                }
                if ((point - chest).length() > probeLen)
                    break;
                from = point;
            }
            if (!crosses)
                return DoorProbe::None;
        }


        // The door we're WALKING TO is never a blocker -- it's the destination.
        // Without this, walking to a teleport door (e.g. an Ashlander yurt's load
        // door) tripped the getTeleport() guard below and stopped the walk with
        // "leads elsewhere" the instant we got close, instead of arriving so the
        // player can step through on their own. (Auto-open exists only to clear a
        // shut door BLOCKING the route to some other target; a teleport door is
        // never auto-opened anyway, so treating the target door as an obstacle was
        // pure false-positive.) Let arrival handle it.
        if (mHasPtrTarget && !mTarget.isEmpty() && door == mTarget)
            return DoorProbe::None;

        // Don't re-activate the door we just opened: getDoorState still reports
        // Idle on the frame we request the swing, so a second probe would toggle
        // it straight back shut.
        if (!mLastOpenedDoor.isEmpty() && mLastOpenedDoorTimer > 0.0f && door == mLastOpenedDoor)
            return DoorProbe::None;
        const std::string doorName = std::string(door.getClass().getName(door));
        const std::string spoken = doorName.empty() ? std::string("the door") : doorName;

        // A closed door is squarely across the path. Decide whether it's safe to
        // open. A locked or trapped door is never auto-opened; the only question
        // is whether it should also STOP the walk.
        //
        // That depends on whether the door is actually IN OUR WAY, and only the
        // caller knows. A contact probe (`blockOnUnopenable`) fires solely from a
        // stall handler, so we are physically wedged and the door in front of us
        // is the reason -- stopping with an honest reason beats grinding the
        // recovery wiggle into something that will never give. The approach scan
        // is the opposite: it sweeps a wide fan several metres ahead precisely so
        // it can find doors we are not aimed at, which means it also sees doors
        // we are merely walking PAST. Cancelling the walk for one of those is a
        // pure false positive -- reported 2026-08-21, where every locked house in
        // a town stopped the walk. Treat them like teleport doors there: not our
        // blocker, keep walking. If such a door really is across the route, we
        // will wedge on it and the contact probe will then say so.
        //
        //  - TRAPPED: actuating the door springs its trap on the player, which can
        //    be lethal. We must never auto-open it -- the player has to disarm or
        //    knowingly trigger it themselves. Checked FIRST: a trap is the most
        //    dangerous property and a door can be both trapped and locked. (Note
        //    the safety property is unchanged by blockOnUnopenable: we do not open
        //    it either way, we only choose whether to keep walking.)
        if (!door.getCellRef().getTrap().empty())
        {
            if (!blockOnUnopenable)
                return DoorProbe::None;
            speakQueued(spoken + " is trapped. Stopping.");
            return DoorProbe::Blocked;
        }
        //  - LOCKED: we can't pick it mid-walk. Say so once and stop, instead of
        //    spinning recovery sidesteps against a door that will never give.
        if (door.getCellRef().isLocked())
        {
            if (!blockOnUnopenable)
                return DoorProbe::None;
            speakQueued(spoken + " is locked. Stopping.");
            return DoorProbe::Blocked;
        }
        //  - TELEPORT: leads to another cell. We deliberately do NOT treat this as
        //    a blocker or auto-open it (opening would teleport the player somewhere
        //    they didn't choose). Testing (2026-07-12) confirmed a teleport door's
        //    collision is solid and never opens from a walk, so letting the walk
        //    continue just wedges into it and defers to the normal stuck handling
        //    -- no risk of an unwanted teleport. Return None (not our blocker).
        if (door.getCellRef().getTeleport())
            return DoorProbe::None;

        // Safe: closed, idle, in-cell, unlocked, untrapped. Open it via the
        // normal activation path (Lua objectActivated -> Door::activate ->
        // ActionDoor) rather than World::activateDoor directly: that path also
        // plays the open SOUND and runs the proper door semantics (calling
        // activateDoor straight just rotates it silently).
        MWBase::Environment::get().getLuaManager()->objectActivated(door, player);
        mLastOpenedDoor = door;
        mLastOpenedDoorTimer = kDoorReopenGuard;
        // Routine doors opened cleanly on approach are silent: on a corridor of
        // doors the announcement was pure chatter, and speech time is contended
        // with things the player actually needs to hear. The unsafe cases above
        // (locked/trapped) always speak, and the caller still announces when it
        // had to recover first -- i.e. when something actually went wrong.
        if (announce)
            speakQueued((doorName.empty() ? std::string("A door") : doorName) + ". Opening.");
        return DoorProbe::Opened;
    }

    bool AutoWalker::handleGiveUp(
        const MWWorld::Ptr& player, const osg::Vec3f& playerPos, const osg::Vec3f& targetPos)
    {
        // Probe straight ahead: is a person plugging the way? (A stationary NPC
        // in a doorway -- actors aren't in the navmesh and physics won't let two
        // bodies share space, so wiggling can never pass.)
        const float yaw = player.getRefData().getPosition().rot[2];
        const MWWorld::Ptr blocker = detectBlockingActor(player, playerPos, yaw);

        // A blocker is in the way and we're not already phasing through someone:
        // temporarily disable JUST that NPC's collision so the player slips past,
        // announce it, refresh the progress/recovery budget, and KEEP WALKING
        // (return false = don't cancel). Collision is restored once we've cleared
        // them (onFrame) or on any walk end (cancel -> restorePhasing).
        if (!blocker.isEmpty() && mPhasingActor.isEmpty())
        {
            const std::string blockerName = std::string(blocker.getClass().getName(blocker));
            beginPhasing(blocker, playerPos);
            speakQueued((blockerName.empty() ? std::string("Someone") : blockerName)
                + " is blocking the way. Moving past.");
            // Fresh budget so the timers that just expired don't instantly fire
            // again before we've had a chance to walk through the now-open gap.
            mBestDistToGoal = std::numeric_limits<float>::max();
            mBestPathRemaining = std::numeric_limits<float>::max();
            mTimeSinceProgress = 0.0f;
            mTimeSinceMove = 0.0f;
            mRecoveryAttempts = 0;
            mRecoveryTimer = 0.0f;
            return false; // keep walking
        }

        // Either there's no person blocking (genuine geometry/unreachable) or we
        // ALREADY phased through someone and are still stuck -- give up honestly.
        if (!blocker.isEmpty())
        {
            // Phasing didn't get us through (e.g. a second blocker, or a true
            // dead-end past the first). Name them and stop.
            const std::string blockerName = std::string(blocker.getClass().getName(blocker));
            speakQueued((blockerName.empty() ? std::string("Something") : blockerName)
                + " is blocking the way to " + mTargetName + ".");
        }
        else if (mFinalApproach || mProgressive)
        {
            // Stopped short on a final/progressive approach: target not reachable
            // on foot from here -- give the honest beacon hint.
            const float dx = targetPos.x() - playerPos.x();
            const float dy = targetPos.y() - playerPos.y();
            announceStoppedShort(player, targetPos, std::sqrt(dx * dx + dy * dy));
        }
        else
        {
            MWGui::A11y::say(routeFailure(mTargetName));
        }
        return true; // cancel the walk
    }

    bool AutoWalker::detectClimbableStep(
        const MWWorld::Ptr& player, const osg::Vec3f& playerPos, float yaw) const
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        if (!world)
            return false;
        const auto* rc = world->getRayCasting();
        if (!rc)
            return false;
        // fwd = unit heading (yaw 0 faces +Y; +X at 90 deg).
        const osg::Vec3f fwd(std::sin(yaw), std::cos(yaw), 0.0f);
        const int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
            | MWPhysics::CollisionType_Door;
        const osg::Vec3f feetFrom = playerPos + osg::Vec3f(0.0f, 0.0f, kStepChargeProbeFeet);
        const osg::Vec3f kneeFrom = playerPos + osg::Vec3f(0.0f, 0.0f, kStepChargeProbeKnee);
        const auto feetHit = rc->castRay(feetFrom, feetFrom + fwd * kStepChargeProbeReach, { player }, {}, mask);
        const auto kneeHit = rc->castRay(kneeFrom, kneeFrom + fwd * kStepChargeProbeReach, { player }, {}, mask);
        // Low ray blocked, higher ray clear -> a step whose top is between the two
        // probe heights, right ahead: surmountable with a run-up.
        return feetHit.mHit && !kneeHit.mHit;
    }

    float AutoWalker::probeDropClearance(const MWWorld::Ptr& player, const osg::Vec3f& from) const
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        if (!world)
            return 0.0f;
        const auto* rc = world->getRayCasting();
        if (!rc)
            return 0.0f;
        const osg::Vec3f start = from - osg::Vec3f(0.0f, 0.0f, kFlyFloorProbeStart);
        const osg::Vec3f end = start - osg::Vec3f(0.0f, 0.0f, kFlyFloorProbeLen);
        const auto r = rc->castRay(start, end, { player }, {},
            MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
                | MWPhysics::CollisionType_Door);
        // No hit within the probe = clear as far as we can see: report the full
        // probe length rather than a sentinel, so callers can compare distances.
        return r.mHit ? (start - r.mHitPos).length() : kFlyFloorProbeLen;
    }

    const VerticalShaft* AutoWalker::shaftForJourney(
        const MWWorld::Ptr& player, const osg::Vec3f& playerPos, const osg::Vec3f& targetPos)
    {
        // Cache per cell: scanning every ref is far too costly to redo twice a
        // second, and a cell's architecture cannot change under us.
        const MWWorld::CellStore* cell = player.getCell();
        if (!cell)
            return nullptr;
        if (cell != mShaftCacheCell)
        {
            mShaftCacheCell = cell;
            mShaftCache = collectCellShafts(player);
        }
        if (mShaftCache.empty())
            return nullptr;
        return bestShaftForTravel(mShaftCache, playerPos.x(), playerPos.y(), playerPos.z(), targetPos.z());
    }

    bool AutoWalker::findDescentOpening(
        const MWWorld::Ptr& player, const osg::Vec3f& playerPos, const osg::Vec3f& targetPos, osg::Vec3f& outSpot) const
    {
        // Sample a ring of bearings at a few radii and keep the opening that both
        // clears kFlyMinDropClear and sits closest to the target's horizontal
        // position -- so in a Telvanni tower we pick the shaft on the target's
        // side rather than an unrelated void behind us. Purely read-only probing:
        // this never moves the player, it just nominates a spot to steer at.
        const float radii[] = { kFlyShaftRadius1, kFlyShaftRadius2, kFlyShaftRadius3 };
        bool found = false;
        float bestScore = std::numeric_limits<float>::max();
        for (const float radius : radii)
        {
            for (int i = 0; i < kFlyShaftBearings; ++i)
            {
                const float bearing
                    = (2.0f * 3.14159265358979323846f * static_cast<float>(i)) / static_cast<float>(kFlyShaftBearings);
                const osg::Vec3f candidate
                    = playerPos + osg::Vec3f(std::sin(bearing) * radius, std::cos(bearing) * radius, 0.0f);
                if (probeDropClearance(player, candidate) < kFlyMinDropClear)
                    continue;
                // Prefer openings nearer the target horizontally; break ties toward
                // the closer ring so we don't cross a room when a hole is at hand.
                const float dx = targetPos.x() - candidate.x();
                const float dy = targetPos.y() - candidate.y();
                const float score = std::sqrt(dx * dx + dy * dy) + radius * 0.25f;
                if (score < bestScore)
                {
                    bestScore = score;
                    outSpot = candidate;
                    found = true;
                }
            }
        }
        return found;
    }

    void AutoWalker::beginPhasing(const MWWorld::Ptr& blocker, const osg::Vec3f& playerPos)
    {
        if (!mPhasingActor.isEmpty() || blocker.isEmpty())
            return;
        MWBase::World* world = MWBase::Environment::get().getWorld();
        if (!world)
            return;
        world->enableActorCollision(blocker, false);
        mPhasingActor = blocker;
        mPhaseStartPos = playerPos;
    }

    void AutoWalker::restorePhasing()
    {
        if (mPhasingActor.isEmpty())
            return;
        MWBase::World* world = MWBase::Environment::get().getWorld();
        // Only re-enable if the actor is still valid (alive, cell loaded);
        // re-enabling a stale Ptr would be a no-op at best. We clear our handle
        // either way so we never try to touch it again.
        if (world && !mPhasingActor.isEmpty() && mPhasingActor.getCellRef().getCount() > 0)
            world->enableActorCollision(mPhasingActor, true);
        mPhasingActor = MWWorld::Ptr();
    }

    void AutoWalker::resetLeg()
    {
        mFinalApproach = false;
        mTimeSinceRepath = 0.0f;
        mPartialWait = mDoorWait = 0.f;
        mBypass.clear();
        mPartialRetries = 0;
        mLeavingWater = false;
        // Clear any deferred-start hold: a fresh walk re-probes the navmesh
        // itself, and a stale flag here would silently freeze the new walk.
        mAwaitingNavMesh = false;
        mNavMeshWaitTime = 0.0f;
        mBestDistToGoal = std::numeric_limits<float>::max();
        mBestPathRemaining = std::numeric_limits<float>::max();
        mTimeSinceProgress = 0.0f;
        // Seed mLastPos / the oscillation anchor from the player so the first
        // frame's speed reading is sane (otherwise a zero-init mLastPos yields a
        // huge bogus displacement) and the bubble is centred where we start.
        MWBase::World* world = MWBase::Environment::get().getWorld();
        if (world)
        {
            MWWorld::Ptr player = world->getPlayerPtr();
            if (!player.isEmpty())
                mLastPos = player.getRefData().getPosition().asVec3();
        }
        mOscAnchor = mLastPos;
        mRecoveryOrigin = mLastPos;
        mTimeInOscBubble = 0.0f;
        mTimeSinceMove = 0.0f;
        mRecoveryTimer = 0.0f;
        mRecoveryAttempts = 0;
        mRecoveryDir = 0.f;
        mLastHeading = {};
        mReversals = 0;
        mRecoveryJump = false;
        mDoorBackoffTimer = 0.0f;
        mStepChargePhase = StepCharge::None;
        mStepChargeTimer = 0.0f;
        mStepChargeAttempts = 0;
        mSeekingShaft = false;
        mShaftSearchTimer = 0.0f;
        mReportedShaftBlocked = false;
        mProgressive = false;
        mTimeSinceCallout = 0.0f;
        mLastCalloutDist = std::numeric_limits<float>::max();
        mPathHadWater = false;
        mPathHadDrop = false;
        mTargetMoving = false;
        mConversationApproach = false;
        mApproachingJump = false;
        mJumpStarted = false;
        mJumpTime = 0.f;
        mMovingTargetStuckTime = 0.0f;
        mAnnouncedTargetMoving = false;
        mHasPrevZ = false;
        mFallTime = 0.f;
    }

    void AutoWalker::resetProgress()
    {
        resetLeg();
        mSafeTrail.clear();
        mWalkClock = 0.0f;
        mHasPrevHealth = false;
        mHazardDamage = 0.0f;
        mHazardGrace = 0.0f;
    }

    void AutoWalker::cancel()
    {
        if (mActive)
        {
            MWWorld::Ptr player
                = MWBase::Environment::get().getWorld()->getPlayerPtr();
            if (!player.isEmpty())
            {
                // Stop driving the player's controls. Player input is
                // now mediated by Lua actor-controls, so write through
                // that interface to avoid being clobbered next frame.
                auto* controls
                    = MWBase::Environment::get().getLuaManager()->getActorControls(player);
                if (controls)
                {
                    controls->mMovement = 0.0f;
                    controls->mSideMovement = 0.0f;
                    controls->mYawChange = 0.0f;
                    controls->mChanged = true;
                }
            }
        }
        // Safety: never leave a phased-through NPC permanently non-solid. Any
        // walk end routes through cancel(), so restoring here covers every exit.
        restorePhasing();
        mActive = false;
        mAwaitingNavMesh = false;
        mNavMeshWaitTime = 0.0f;
        mTarget = MWWorld::Ptr();
        mHasPtrTarget = true;
        mWaypointKind = WaypointKind::Nearby;
        mDoorScanCooldown = 0.0f;
        mLastOpenedDoor = MWWorld::Ptr();
        mLastOpenedDoorTimer = 0.0f;
        mTargetName.clear();
        mPathFinder.clearPath();
        resetProgress();
    }

    bool AutoWalker::navMeshReadyForPlayer() const
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        if (world == nullptr)
            return false;
        DetourNavigator::Navigator* navigator = world->getNavigator();
        // No navigator at all: nothing to wait for. Some interiors genuinely
        // have no navmesh and rely on the pathgrid, so treat this as "ready"
        // and let rebuildPath's normal fallbacks handle it. Waiting forever for
        // a mesh that will never exist would break those cells entirely.
        if (navigator == nullptr)
            return true;

        MWWorld::Ptr player = world->getPlayerPtr();
        if (player.isEmpty())
            return false;

        // FLYING / SWIMMING: the player is deliberately off the ground, so there
        // is legitimately no navmesh beneath them -- a levitating approach from
        // high in the air is a NORMAL way to travel, not a half-loaded cell.
        // Gating on the mesh here would refuse the very journeys that need it
        // most (long trips flown in from altitude, then handed to auto-walk to
        // descend onto the target). The flying follower doesn't depend on the
        // mesh existing under us anyway: it steers in 3D toward waypoints and
        // falls back to a bee-line, which is correct in open air.
        if (world->isFlying(player) || world->isSwimming(player))
            return true;

        // Nothing left to build? Then whatever the mesh looks like now is what
        // we're going to get, so waiting cannot help. This distinguishes "the
        // tile isn't built YET" (jobs outstanding -- worth waiting for) from
        // "this spot simply has no navmesh" (no jobs -- waiting would hang).
        // Checked BEFORE the position probe so a genuinely mesh-free spot never
        // stalls the walk.
        const DetourNavigator::Stats stats = navigator->getStats();
        const std::size_t pending
            = stats.mUpdater.mJobs + stats.mUpdater.mPushed + stats.mUpdater.mProcessing;
        if (pending == 0)
            return true;

        const osg::Vec3f pos = player.getRefData().getPosition().asVec3();
        const DetourNavigator::AgentBounds bounds = world->getPathfindingAgentBounds(player);
        const DetourNavigator::Flags flags = playerNavigatorFlags();

        // Can the navmesh place the player on it? If the tile under our feet
        // hasn't been built yet this fails, which is precisely the condition
        // that makes every subsequent path attempt collapse to a bee-line.
        const osg::Vec3f halfExtents(kNavMeshProbeHoriz, kNavMeshProbeHoriz, kNavMeshProbeVert);
        return DetourNavigator::findNearestNavMeshPosition(*navigator, bounds, pos, halfExtents, flags).has_value();
    }

    bool AutoWalker::rebuildPath(bool initial)
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        MWWorld::Ptr player = world->getPlayerPtr();
        if (player.isEmpty() || (mHasPtrTarget && mTarget.isEmpty()))
            return false;

        osg::Vec3f start = player.getRefData().getPosition().asVec3();
        // Route toward the target's real GEOMETRY, not its reference origin. For
        // most objects these coincide, but some references (notably an Ashlander
        // yurt's load door) store their node origin far from the mesh -- the
        // yurt door pivots tent-centre while the openable flap sits several
        // metres away, so origin-based pathing walks to the wrong side of the
        // tent and wedges, never reaching activation range of the actual door.
        // nearestBoundsPoint returns the point on the target's visual bounding
        // box nearest the player -- i.e. the face of the real mesh we should walk
        // up to, and exactly what the activation-reach check measures against.
        // Only for non-actor object targets: actors move (their bbox chases them
        // and we already widen arrival by body radius) and bare waypoints have no
        // Ptr, so both keep the plain position.
        osg::Vec3f rawEnd = targetPosition();
        if (mHasPtrTarget && !mTarget.isEmpty() && !mTarget.getClass().isActor())
        {
            const osg::Vec3f probe = walkBoundsProbe(start, rawEnd, mTarget.getClass().isDoor());
            rawEnd = Scanner::nearestBoundsPoint(probe, mTarget);
        }

        // Pathgrid fallbacks and conversation spots suppress periodic re-paths
        // until the target moves. Reconsider both on every rebuild.
        mStablePath = false;

        // Fall-arrest defaults OFF and is armed only for coarse route types that
        // can cross a lethal drop (progressive carrot/bee-line, pathgrid
        // fallback, straight-line last resort). A clean navmesh route leaves it
        // off -- Recast's slope/ledge constraints already guarantee no fatal
        // drop, and that route was the only source of fall-arrest false catches.
        mFallArrestEnabled = false;

        DetourNavigator::AgentBounds bounds = world->getPathfindingAgentBounds(player);
        const bool map = !mHasPtrTarget && mWaypointKind == WaypointKind::Map;
        const bool road = !mHasPtrTarget && mWaypointKind == WaypointKind::Road;
        // A map's placeholder height and the terrain under a bridge do
        // not request a swim. Keep intentional underwater positions distinct.
        mLandRoute = !world->isFlying(player) && world->getRayCasting() && player.isInCell()
            && (map || road || !walkSurface(*world, player).mDeepWater(rawEnd));
        const auto flags = playerNavigatorFlags(mLandRoute);
        if (mLandRoute && world->isSwimming(player))
        {
            mPathFinder.clearPath();
            return true;
        }
        if (!mLandRoute && world->isSwimming(player) && !world->isFlying(player) && world->getRayCasting()
            && (rawEnd - start).length() < 512.f)
        {
            // A swim polygon represents the surface, even for an underwater
            // destination. Preserve the requested depth on an unobstructed leg.
            const auto half = world->getHalfExtents(player);
            const osg::Vec3f up(0, 0, half.z());
            constexpr int mask
                = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
            if (!world->getRayCasting()->castSphere(start + up, rawEnd + up, std::max(half.x(), half.y()), mask).mHit)
            {
                mStablePath = true;
                mEffectiveTarget = rawEnd;
                mPathFinder.buildStraightPath(rawEnd);
                return true;
            }
        }
        DetourNavigator::AreaCosts costs = defaultAreaCosts();
        DetourNavigator::Navigator* navigator = world->getNavigator();
        // PathFinder can synthesize a straight route for an unregistered agent.
        if (navigator && !navigator->getNavMesh(bounds) && !world->isFlying(player) && !world->isSwimming(player))
        {
            mPathFinder.clearPath();
            mUnreachable = true;
            return false;
        }

        // PROGRESSIVE (cross-cell) mode. Only a 3x3 cell grid is loaded around
        // the player, so a target farther than ~one cell is off the navmesh and
        // can't be pathed to directly. Rather than blindly bee-lining into
        // whatever scenery lies between (the old straight-line fallback), steer
        // toward a "carrot": the farthest walkable navmesh point along the
        // straight line to the target (raycast). Each re-path advances the
        // carrot as new cells stream in, so we cross open terrain cell by cell.
        // We only do this once we're sure the target really is beyond the mesh
        // (a near target keeps the precise snap-and-path behaviour below).
        const float horizToTarget = std::sqrt(
            (rawEnd.x() - start.x()) * (rawEnd.x() - start.x()) + (rawEnd.y() - start.y()) * (rawEnd.y() - start.y()));
        mProgressive = false;
        if (navigator && !mHasPtrTarget && horizToTarget > kProgressiveDistance)
        {
            const std::optional<osg::Vec3f> carrot
                = DetourNavigator::raycast(*navigator, bounds, start, rawEnd, flags);
            // Use the carrot only if it actually advances us a worthwhile
            // distance toward the goal; a carrot right on top of the player
            // means a wall is immediately in the way, so let the no-progress
            // backstop handle it via the normal (non-progressive) path below.
            if (carrot.has_value())
            {
                const float carrotHoriz = std::sqrt((carrot->x() - start.x()) * (carrot->x() - start.x())
                    + (carrot->y() - start.y()) * (carrot->y() - start.y()));
                if (carrotHoriz > kArrivalDistance * 2.0f)
                {
                    mProgressive = true;
                    // Progressive routing bee-lines toward a carrot along the
                    // straight line and can cross unmapped terrain / drops, so
                    // arm fall-arrest for this route.
                    mFallArrestEnabled = true;
                    mEffectiveTarget = *carrot;
                    mPathFinder.clearPath();
                    mPathFinder.buildPathByNavMesh(
                        player, start, *carrot, bounds, flags, costs, kArrivalDistance, MWMechanics::PathType::Partial);
                    if (mLandRoute
                        && (!mPathFinder.isPathConstructed()
                            || !avoidDeepWater(walkSurface(*world, player), start, mPathFinder, mStablePath)))
                    {
                        mBlockage.mType = WalkBlockage::Type::Unsafe;
                        mUnreachable = true;
                        return false;
                    }
                    if (!mPathFinder.isPathConstructed())
                        mPathFinder.buildStraightPath(*carrot);
                    warnRouteHazards();
                    return mPathFinder.isPathConstructed();
                }
            }
        }

        // Snap the destination to the nearest walkable navmesh point. Many
        // targets (doors flush against walls, levers, items on tables) sit just
        // off the navmesh, so pathing to their exact position fails and we'd
        // fall back to a straight line into the geometry. Snapping gives the
        // pathfinder a reachable goal right in front of the target. If nothing
        // walkable is found nearby (e.g. interiors with no navmesh, where we
        // rely on the pathgrid), keep the raw position.
        osg::Vec3f end = rawEnd;
        bool snappedOk = false;
        if (navigator)
        {
            // Project a two-dimensional map pin in a narrow vertical column
            // first. The player's Z can be far above or below the destination.
            const float vertical = map ? Constants::CellSizeInUnits : kNavMeshSnapRadius;
            const auto project = [&](float radius) {
                return DetourNavigator::findNearestNavMeshPosition(
                    *navigator, bounds, rawEnd, { radius, radius, vertical }, flags);
            };
            auto snapped = map ? project(kArrivalDistance) : std::nullopt;
            if (!snapped)
                snapped = project(kNavMeshSnapRadius);
            if (snapped.has_value())
            {
                end = *snapped;
                snappedOk = true;
            }
        }
        mEffectiveTarget = end;

        mPathFinder.clearPath();
        // A missing path is different from a direct path. Keep the two separate
        // until we can test the actual support between the endpoints.
        mPathFinder.buildPathByNavMesh(
            player, start, end, bounds, flags, costs, kArrivalDistance, MWMechanics::PathType::Partial);
        const bool waitingForTiles
            = mLandRoute && player.getCell()->isExterior() && (!snappedOk || !mPathFinder.isPathConstructed());
        if (mLandRoute && !avoidDeepWater(walkSurface(*world, player), start, mPathFinder, mStablePath))
            mPathFinder.clearPath();
        const bool navPathOk = mPathFinder.isPathConstructed();
        if (navPathOk && mLandRoute && std::abs(start.z() - end.z()) > kVerticalGapNotable)
            mStablePath = true;

        // How far short of the true target does the navmesh route end? A large
        // value means the route stopped well before the goal -- typically the lip
        // of a navmesh island in a multi-level interior (steep Dwemer stairs that
        // Recast won't connect), where a hand-authored pathgrid does cross.
        auto shortfall = [&](const osg::Vec3f& pathEnd) {
            if (mLandRoute && !map && !road)
                return (rawEnd - pathEnd).length();
            return std::sqrt((rawEnd.x() - pathEnd.x()) * (rawEnd.x() - pathEnd.x())
                + (rawEnd.y() - pathEnd.y()) * (rawEnd.y() - pathEnd.y()));
        };
        const float navShortfall
            = navPathOk ? shortfall(mPathFinder.getPath().back()) : std::numeric_limits<float>::max();

        // A complete path can still depend on a door we cannot open or an
        // authored connection too narrow for the player. Preserve existing
        // fallbacks for partial paths and targets far off the navigation mesh.
        // A projection may be on another floor. Try nearby positions on the
        // target's level and require a complete path and a clear interaction.
        const auto findApproach = [&]() {
            if (!navigator || !world->getRayCasting())
                return false;
            // Require a continuous walkable surface. Retrying with door or
            // pathgrid links could silently reuse the very link we rejected.
            constexpr auto walk = DetourNavigator::Flag_walk;
            constexpr int samples = 16;
            const float heading = std::atan2(start.y() - rawEnd.y(), start.x() - rawEnd.x());
            const float radius = 0.8f * world->getMaxActivationDistance();
            const osg::Vec3f extent(kArrivalDistance, kArrivalDistance, kArrivalDistance);
            for (int i = 0; i < samples; ++i)
            {
                const int step = i % 2 ? (i + 1) / 2 : -i / 2;
                const float angle = heading + step * (2.f * std::numbers::pi_v<float> / samples);
                const auto probe = rawEnd + osg::Vec3f(std::cos(angle), std::sin(angle), 0.f) * radius;
                const auto spot = DetourNavigator::findNearestNavMeshPosition(*navigator, bounds, probe, extent, walk);
                if (!spot || Scanner::activationReach(mTarget, *spot) != Scanner::ActivationReach::Clear)
                    continue;
                MWMechanics::PathFinder approach;
                approach.buildPathByNavMesh(
                    player, start, *spot, bounds, walk, costs, 0.f, MWMechanics::PathType::Full);
                const auto& path = approach.getPath();
                if (path.empty() || (path.back() - *spot).length() > 1.f
                    || !avoidDeepWater(walkSurface(*world, player), start, approach, mStablePath))
                    continue;
                mEffectiveTarget = approach.getPath().back();
                mConversationApproach = true;
                mPathFinder = std::move(approach);
                mBlockage = {};
                mStablePath = true;
                warnRouteHazards();
                return true;
            }
            return false;
        };

        const bool checkApproach = initial || mConversationApproach;
        mConversationApproach = false;

        const auto reachable = [&](const osg::Vec3f& feet) {
            if (mHasPtrTarget)
                return Scanner::activationReach(mTarget, feet) == Scanner::ActivationReach::Clear;
            if (!reachedWalkPoint(
                    mWaypointKind, feet, rawEnd, end, kArrivalDistance, world->getMaxActivationDistance()))
                return false;
            // Accept a nearby endpoint only on walkable ground. The route
            // must still connect to it, including any direct pathgrid link.
            return !mLandRoute || mWaypointKind == WaypointKind::Exact
                || walkSurface(*world, player).step(feet, feet, true).has_value();
        };
        bool connected = navPathOk && reachable(mPathFinder.getPath().back());
        const float approachRange = road ? kRoadTileSize : world->getMaxActivationDistance();
        if (mLandRoute && navPathOk && !connected && mWaypointKind != WaypointKind::Exact
            && navShortfall <= 2 * approachRange)
        {
            if (const auto spot
                = trimToReach(walkSurface(*world, player), start, mPathFinder, approachRange, reachable))
            {
                Log(Debug::Info) << "[a11y] autowalk trimmed route to a walkable approach";
                end = mEffectiveTarget = *spot;
                mStablePath = true;
                mConversationApproach = mHasPtrTarget;
                connected = true;
            }
        }
        if (mLandRoute && !connected && mHasPtrTarget && findApproach())
            return true;
        if (mLandRoute && !connected && player.getCell()->isExterior())
        {
            // The nearest dry polygon can be separated from a dock by a small gap in
            // the mesh. Search from its edge for a physically connected interaction spot.
            const auto edge = navPathOk ? mPathFinder.getPath().back() : start;
            if ((edge - end).length() < 1100.f && std::abs(edge.z() - end.z()) < 512.f)
            {
                const auto surface = walkSurface(*world, player);
                const auto link = surface.detour(edge, end, reachable);
                if (!link.empty())
                {
                    if (!initial)
                        Log(Debug::Info) << "[a11y] autowalk recovery detour from partial route, " << link.size()
                                         << " waypoints";
                    for (const auto& point : link)
                        mPathFinder.addPointToPath(point);
                    mEffectiveTarget = link.back();
                    mFallArrestEnabled = true;
                    mStablePath = true;
                    connected = true;
                    mConversationApproach = mHasPtrTarget;
                }
            }
        }

        // The AI pathfinder can append the destination to a pathgrid, even
        // when there is no connecting edge. Never rank that endpoint alone.
        bool usedPathgrid = false;
        float pgShortfall = -1.f;
        if (!connected && (mLandRoute || navShortfall > kPathgridFallbackShortfall) && player.isInCell())
        {
            const auto* grid = world->getStore().get<ESM::Pathgrid>().search(*player.getCell()->getCell());
            if (grid && !grid->mPoints.empty())
            {
                MWMechanics::PathFinder candidate;
                candidate.buildPath(player, start, end, MWMechanics::PathgridGraph(*grid), bounds,
                    flags | DetourNavigator::Flag_usePathgrid, costs, kArrivalDistance, MWMechanics::PathType::Full);
                if (candidate.isPathConstructed())
                {
                    pgShortfall = shortfall(candidate.getPath().back());
                    // Even a small shortfall can mean a different floor. For land
                    // trips, require a traversable route into interaction range.
                    if (mLandRoute)
                        candidate = checkedPathgrid(walkSurface(*world, player), start, candidate.getPath(), reachable,
                            world->isSlowFalling(player) ? 0.f : player.getClass().getJump(player));
                    if (candidate.isPathConstructed()
                        && (mLandRoute || pgShortfall < navShortfall - kPathgridFallbackImprovement))
                    {
                        mPathFinder = std::move(candidate);
                        mStablePath = true;
                        mFallArrestEnabled = true;
                        usedPathgrid = true;
                    }
                }
            }
        }

        // A validated fallback can still require a door operation or a
        // planned jump. Check the selected route with all its permitted links.
        const DetourNavigator::Flags routeFlags = usedPathgrid ? (flags | DetourNavigator::Flag_usePathgrid) : flags;
        const bool npc = mHasPtrTarget && mTarget.getClass().isNpc();
        if (checkApproach && snappedOk && !mPathFinder.getPath().empty() && player.isInCell()
            && player.getCell()->getCell() && !player.getCell()->getCell()->isExterior() && !world->isFlying(player)
            && !world->isSwimming(player) && (usedPathgrid || (mPathFinder.getPath().back() - end).length() < 1.f)
            && (rawEnd - end).length() < kVerticalGapNotable && (npc || (start - rawEnd).length() > kArrivalDistance)
            && (isWalkRouteBlocked(*world, player, mTarget, bounds, routeFlags, mPathFinder.getPath(), mBlockage)
                || (npc && std::abs(start.z() - rawEnd.z()) < kVerticalGapNotable)))
        {
            // A blocked route to the NPC's feet may still leave a clear conversation
            // across a counter. Try the player's side first, then fan out around the NPC.
            if (npc)
            {
                mConversationApproach = true;
                if (Scanner::isWithinActivationReach(mTarget))
                {
                    mBlockage = {};
                    mEffectiveTarget = start;
                    mPathFinder.buildStraightPath(start);
                    return true;
                }

                if ((!mLandRoute || connected) && findApproach())
                    return true;
                if (mBlockage.mType == WalkBlockage::Type::None)
                {
                    mConversationApproach = false;
                    if (connected || usedPathgrid)
                        return true;
                    mBlockage.mType = WalkBlockage::Type::Unsafe;
                }
            }
            if (mBlockage.mType == WalkBlockage::Type::Narrow && !mApproachingJump)
            {
                const bool aligned
                    = alignPassageJump(*world->getRayCasting(), mBlockage, world->getHalfExtents(player));
                const auto runUp = mBlockage.mCentre - mBlockage.mDirection * 110.f;
                const auto landing = mBlockage.mCentre + mBlockage.mDirection * 110.f;
                const osg::Vec3f extent(32, 32, 24);
                constexpr auto walk = DetourNavigator::Flag_walk;
                const auto goal = DetourNavigator::findNearestNavMeshPosition(*navigator, bounds, runUp, extent, walk);
                const auto farSide
                    = DetourNavigator::findNearestNavMeshPosition(*navigator, bounds, landing, extent, walk);
                if (aligned && goal && farSide)
                {
                    mPathFinder.buildPathByNavMesh(player, start, *goal, bounds, walk | DetourNavigator::Flag_openDoor,
                        costs, 0.f, MWMechanics::PathType::Full);
                    if (!mPathFinder.getPath().empty() && (mPathFinder.getPath().back() - *goal).length() < 1.f)
                    {
                        mConversationApproach = false;
                        mApproachingJump = true;
                        mStablePath = true;
                        return true;
                    }
                }
            }
            mPathFinder.clearPath();
            mUnreachable = true;
            return false;
        }

        if (mLandRoute && !connected && !usedPathgrid)
        {
            if ((end - start).length() < 700.f && reachable(end) && walkSurface(*world, player).connects(start, end))
            {
                mPathFinder.buildStraightPath(end);
                mFallArrestEnabled = true;
                mStablePath = true;
            }
            else
            {
                // A missing destination tile at startup can be temporary. Stay
                // put during generation, with a bounded wait even if jobs persist.
                mPathFinder.clearPath();
                const unsigned retryLimit = waitingForTiles ? 8 : 4;
                if (navigator && mPartialRetries < retryLimit)
                {
                    const auto stats = navigator->getStats();
                    if (stats.mUpdater.mJobs + stats.mUpdater.mProcessing + stats.mUpdater.mPushed > 0)
                    {
                        ++mPartialRetries;
                        mPartialWait = waitingForTiles ? 1.25f : 1.f;
                        return true;
                    }
                }
                Log(Debug::Info) << "[a11y] autowalk rejected disconnected route, navShortfall=" << navShortfall
                                 << " pgShortfall=" << pgShortfall << " height=" << rawEnd.z() - start.z();
                mBlockage.mType = WalkBlockage::Type::Unsafe;
                mUnreachable = true;
                return false;
            }
        }

        // Only free movement (flight or an intentional swim) can use a direct line here.
        if (!mPathFinder.isPathConstructed())
        {
            if (mLandRoute || mPartialRetries > 0)
                return false;
            mPathFinder.buildStraightPath(end);
            // A blind bee-line ignores all geometry and can run straight off a
            // ledge, so arm fall-arrest for this route.
            mFallArrestEnabled = true;
        }

        if (mLandRoute && !mHasPtrTarget && mWaypointKind != WaypointKind::Exact)
            mEffectiveTarget = mPathFinder.getPath().back();

        // Skip a coarse pathgrid point just behind us on a staircase without
        // dropping the turns of a route that doubles back on itself.
        while (mPathFinder.getPath().size() > 1)
        {
            const auto& path = mPathFinder.getPath();
            std::size_t next = 1;
            if (!passedWalkWaypoint(start, path[0], path[1], 2 * kWaypointTolerance))
            {
                if (!mLandRoute || !usedPathgrid || path.size() < 3
                    || !retracesWalkStart(start, path[0], path[1], path[2], kWaypointTolerance))
                    break;
                next = 2;
            }
            if (mLandRoute && mStablePath && !walkSurface(*world, player).connects(start, path[next]))
                break;
            for (std::size_t i = 0; i < next; ++i)
                mPathFinder.popFrontPoint();
        }

        // [a11y] DIAGNOSTIC (temporary): multi-level navmesh-island bug. Logs the
        // agent bounds, the navmesh route's shortfall, and the pathgrid-fallback
        // decision so we can confirm the fix in game (e.g. Arkngthand).
        {
            osg::Vec3f pathEnd = end;
            if (mPathFinder.isPathConstructed() && !mPathFinder.getPath().empty())
                pathEnd = mPathFinder.getPath().back();
            Log(Debug::Warning) << "[a11y] autowalk repath: agentHalfExtents=(" << bounds.mHalfExtents.x() << ","
                                << bounds.mHalfExtents.y() << "," << bounds.mHalfExtents.z()
                                << ") shapeType=" << static_cast<int>(bounds.mShapeType)
                                << " start=(" << start.x() << "," << start.y() << "," << start.z() << ")"
                                << " rawEnd=(" << rawEnd.x() << "," << rawEnd.y() << "," << rawEnd.z() << ")"
                                << " snappedOk=" << snappedOk << " navPathOk=" << navPathOk
                                << " navShortfall=" << navShortfall << " usedPathgrid=" << usedPathgrid
                                << " pgShortfall=" << pgShortfall << " pathSize=" << mPathFinder.getPathSize()
                                << " pathEnd=(" << pathEnd.x() << "," << pathEnd.y() << "," << pathEnd.z() << ")";
        }

        warnRouteHazards();
        return mPathFinder.isPathConstructed();
    }

    void AutoWalker::warnRouteHazards()
    {
        // Only meaningful for the long progressive (cross-cell, carrot-driven)
        // walk. On a normal in-cell navmesh route the warning is useless or
        // misleading: the pathfinder already routes AROUND cliffs (so the drop
        // warning never legitimately fires), and a short water crossing is
        // announced at the same instant the player hears themselves splash in --
        // far too late to act on. The hazards only matter on the bee-line/
        // partial progressive route, which interpolates Z smoothly and can sail
        // the player over a cliff or into open water before the navmesh catches
        // up. mProgressive is set by rebuildPath right before it calls us.
        if (!mProgressive)
            return;

        MWBase::World* world = MWBase::Environment::get().getWorld();
        if (!world || !mPathFinder.isPathConstructed())
            return;
        MWWorld::Ptr player = world->getPlayerPtr();
        if (player.isEmpty())
            return;

        const std::deque<osg::Vec3f>& path = mPathFinder.getPath();
        if (path.empty())
            return;

        const MWWorld::Cell* playerCell = player.getCell()->getCell();
        const bool exterior = playerCell->isExterior();
        const ESM::RefId worldspace = playerCell->getWorldSpace();

        // Ground (terrain heightmap) height at a world point -- exteriors only;
        // interiors have no heightmap. This is the HONEST reference for both
        // hazards: a swim route's waypoints sit AT the water surface (the
        // navmesh treats water as walkable), so comparing waypoint-Z to the
        // surface shows ~zero depth; the seabed height vs the surface is what
        // actually reveals deep water. Likewise a straight-line/progressive
        // bee-line interpolates Z smoothly and hides the cliff it crosses, while
        // the terrain height beneath that line still drops away.
        auto groundAt = [&](const osg::Vec3f& p) -> std::optional<float> {
            if (!exterior)
                return std::nullopt;
            return world->getTerrainHeightAt(p, worldspace);
        };

        // Build the full point sequence we traverse: the player's current
        // position first, then every path waypoint. Seeding with the player
        // matters because the straight-line fallback stores ONLY the destination
        // (a single point), so without the start there'd be no segment to test
        // -- and that bee-line is the main fall-death vector we're guarding.
        std::vector<osg::Vec3f> points;
        points.reserve(path.size() + 1);
        points.push_back(player.getRefData().getPosition().asVec3());
        for (const osg::Vec3f& wp : path)
            points.push_back(wp);

        // Sample each segment ~150u apart (waypoints can be far apart, with a
        // lake or cliff edge between two of them that point-only testing skips).
        // At each sample compare the terrain beneath against the water surface
        // and against the previous sample's terrain.
        constexpr float kSampleStep = 150.0f;
        // How far the path itself (the deck you'd actually walk) may sit above
        // the water surface before we treat the crossing as a safe bridge/jetty
        // rather than a swim. Without this guard, routing over the Vivec bridges
        // -- deep water far below, but a solid walkway above -- would false-warn.
        constexpr float kBridgeClearance = 60.0f;
        bool water = false;
        bool drop = false;
        float maxDrop = 0.0f;
        std::optional<float> prevGround;
        for (std::size_t i = 1; i < points.size(); ++i)
        {
            const osg::Vec3f a = points[i - 1];
            const osg::Vec3f b = points[i];
            const osg::Vec3f seg = b - a;
            const float segLen = seg.length();
            const int steps = std::max(1, static_cast<int>(segLen / kSampleStep));
            for (int s = 1; s <= steps; ++s)
            {
                const float t = static_cast<float>(s) / static_cast<float>(steps);
                const osg::Vec3f sample = a + seg * t;
                const std::optional<float> ground = groundAt(sample);

                // Deep water: the surface stands well above the terrain (seabed)
                // here, AND the path we'd walk isn't elevated above that surface
                // on a bridge/jetty. The seabed reference is what catches a swim
                // whose waypoints ride at the surface. Interiors have no terrain,
                // so fall back to the sample Z for the rare interior pool.
                if (const std::optional<float> level = waterLevelAt(player, sample))
                {
                    const float seabed = ground.value_or(sample.z());
                    const bool deep = (*level - seabed) >= kWaterDepthWarn;
                    const bool onDeck = sample.z() > *level + kBridgeClearance;
                    if (deep && !onDeck)
                        water = true;
                }

                // Drop: the terrain beneath the route falls away sharply between
                // consecutive samples. A real navmesh route follows connected
                // walkable ground and won't sheer-drop; this fires on the
                // bee-line/progressive fallbacks crossing a ledge -- the fall
                // case. Exteriors only (needs the heightmap).
                if (ground && prevGround)
                {
                    const float descent = *prevGround - *ground;
                    if (descent >= kDropWarn)
                    {
                        drop = true;
                        maxDrop = std::max(maxDrop, descent);
                    }
                }
                prevGround = ground;
            }
        }

        // Speak only on a RISING edge per hazard type: warn when a hazard newly
        // appears in the path, stay silent while it persists across re-paths,
        // and re-arm once it clears so a later, separate hazard warns again.
        const bool newWater = water && !mPathHadWater;
        const bool newDrop = drop && !mPathHadDrop;
        mPathHadWater = water;
        mPathHadDrop = drop;

        if (!newWater && !newDrop)
            return;

        // One consolidated, queued line so it doesn't stomp other speech. The
        // suggestion names the relevant escape so the player knows what to cast.
        std::string msg = "Warning: route ";
        if (newWater && newDrop)
        {
            const float metres = maxDrop / 69.99f;
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.0f metre", metres);
            msg += "crosses deep water and has a " + std::string(buf)
                + " drop. Consider Water Walking or Levitation.";
        }
        else if (newWater)
        {
            msg += "crosses deep water. Consider Water Walking or Levitation.";
        }
        else
        {
            const float metres = maxDrop / 69.99f;
            char buf[96];
            std::snprintf(buf, sizeof(buf),
                "has a %.0f metre drop. Consider Levitation or Slow Fall.", metres);
            msg = "Warning: route " + std::string(buf);
        }
        speakQueued(msg);
    }

    // A swung door or steep rock can block one side of the approach.
    // Find a supported parallel lane and keep the original route beyond it.
    bool AutoWalker::tryBypass(const MWWorld::Ptr& player, const osg::Vec3f& position)
    {
        if (mPathFinder.getPath().empty() || !player.isInCell())
            return false;
        MWBase::World* world = MWBase::Environment::get().getWorld();
        const auto* physics = world->getRayCasting();
        auto forward = mPathFinder.getPath().front() - position;
        forward.z() = 0.f;
        const float distance = forward.normalize();
        const auto half = world->getHalfExtents(player);
        const float radius = std::max(half.x(), half.y());
        if (!physics || distance < radius || !world->isOnGround(player))
            return false;
        const osg::Vec3f side(forward.y(), -forward.x(), 0.f);
        const int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_Door | MWPhysics::CollisionType_HeightMap;
        const osg::Vec3f up(0, 0, 40);
        const auto step = forward * std::min(distance, radius * 3);
        const auto surface = walkSurface(*world, player);
        const auto clear = [&](const osg::Vec3f& from, const osg::Vec3f& delta) {
            return !physics->castSphere(from + up, from + up + delta, radius * 0.9f, mask).mHit;
        };
        // Follow the floor on both legs. A level sweep would run into the
        // rising ground on a ramp or pass over a missing step on a descent.
        const auto lane = [&](const osg::Vec3f& p) -> std::optional<osg::Vec3f> {
            const auto end = surface.follow(p, p + step);
            if (!end || !surface.connects(p, *end) || !clear(p, *end - p))
                return std::nullopt;
            for (float offset : { -radius, radius })
            {
                const auto edge = up + side * offset;
                if (physics->castRay(p + edge, *end + edge, { player }, {}, mask | MWPhysics::CollisionType_Actor).mHit)
                    return std::nullopt;
            }
            return end;
        };
        // At the foot of a slope the leading edge of a box can be on a
        // steeper face than the centre ray, even when the chest is clear.
        if (const auto direct = lane(position); direct && direct->z() - position.z() < radius * 0.5f)
            return false;
        for (float scale : { 0.75f, -0.75f, 1.5f, -1.5f, 2.5f, -2.5f, 3.5f, -3.5f })
        {
            const auto corner = surface.follow(position, position + side * (scale * radius));
            if (!corner || !surface.connects(position, *corner) || !clear(position, *corner - position))
                continue;
            const auto end = lane(*corner);
            if (!end)
                continue;
            mBypass = { *corner, *end };
            mBypassTime = 3.f;
            return true;
        }
        return false;
    }

    bool AutoWalker::updatePassageJump(const MWWorld::Ptr& player, float dt)
    {
        auto& env = MWBase::Environment::get();
        MWBase::World* world = env.getWorld();
        auto* controls = env.getLuaManager()->getActorControls(player);
        const auto pos = player.getRefData().getPosition().asVec3();
        const auto& dir = mBlockage.mDirection;
        const float remaining = (mBlockage.mCentre - pos) * dir;
        const auto stop = [&]() {
            MWGui::A11y::say(routeFailure(mTargetName));
            cancel();
            return true;
        };
        if (!controls)
            return stop();

        mJumpTime += dt;
        if (!mJumpStarted)
        {
            if (mPathFinder.getPath().empty())
                return stop();
            while (mPathFinder.getPath().size() > 1 && (pos - mPathFinder.getPath().front()).length() < 30.f)
            {
                mPathFinder.popFrontPoint();
                mJumpTime = 0.f;
                mBestDistToGoal = std::numeric_limits<float>::max();
            }
            const float distance = (pos - mPathFinder.getPath().front()).length();
            if (distance + 8.f < mBestDistToGoal)
            {
                mBestDistToGoal = distance;
                mJumpTime = 0.f;
            }
            if (mJumpTime > 0.7f && mRecoveryAttempts < 2 && tryBypass(player, pos))
            {
                ++mRecoveryAttempts;
                mJumpTime = 0.f;
                return true;
            }
            if (mJumpTime > 3.f)
                return stop();
            // The navmesh point is a guide for the run-up. Allow some leeway along
            // the approach while keeping the player in the checked jump corridor.
            if (mPathFinder.getPath().size() == 1 && distance < 18.f
                && std::abs((mBlockage.mCentre - pos) * osg::Vec3f(dir.y(), -dir.x(), 0)) < 6.f
                && isInJumpRunUp(mBlockage, pos) && world->isOnGround(player))
            {
                if (!canJumpPassage(*world->getRayCasting(), mBlockage, world->getHalfExtents(player)))
                    return stop();
                mJumpStarted = true;
                mJumpTime = 0.f;
                Log(Debug::Info) << "[a11y] autowalk planned passage jump from " << pos.x() << "," << pos.y() << ","
                                 << pos.z();
                MWGui::A11y::say("#{Interface:AutoWalkJump}");
            }
        }
        if (mJumpStarted && remaining < -70.f && world->isOnGround(player)
            && std::abs(pos.z() - mBlockage.mCentre.z()) < 16.f)
        {
            resetLeg();
            mBlockage = {};
            if (!rebuildPath(true) || mApproachingJump)
                return stop();
            // Keep the new route through the interior. Periodic snapping of a
            // door on another floor can put the next waypoint behind us again.
            mStablePath = true;
            return false;
        }
        if (mJumpStarted && mJumpTime > 3.5f)
            return stop();

        // Release forward input over the landing area. A fast runner may
        // still be airborne here, so wait for contact before re-pathing.
        if (mJumpStarted && remaining < -90.f)
        {
            controls->mMovement = 0.f;
            controls->mSideMovement = 0.f;
            controls->mJump = false;
            controls->mRun = false;
            controls->mChanged = true;
            return true;
        }

        auto aim = mJumpStarted ? mBlockage.mCentre + dir * 180.f : mPathFinder.getPath().front();
        if (!mJumpStarted && mPathFinder.getPath().size() == 1 && (aim - pos).length() < 32.f)
            aim = mBlockage.mCentre - dir * 110.f;
        const auto delta = aim - pos;
        const float yaw = std::atan2(delta.x(), delta.y());
        const float turn
            = std::remainder(yaw - player.getRefData().getPosition().rot[2], 2 * std::numbers::pi_v<float>);
        controls->mYawChange = std::clamp(turn, -6.f * dt, 6.f * dt);
        controls->mPitchChange = 0.f;
        controls->mMovement = std::abs(turn) < 0.15f ? 1.f : 0.f;
        controls->mSideMovement = 0.f;
        // Keep the player's normal run setting until the jump requires a sprint.
        if (mJumpStarted)
            controls->mRun = true;
        controls->mJump = mJumpStarted && remaining <= 76.f && remaining > 30.f
            && pos.z() < mBlockage.mCentre.z() + 8.f && world->isOnGround(player);
        controls->mChanged = true;
        return true;
    }

    bool AutoWalker::beginRecovery(const MWWorld::Ptr& player, const osg::Vec3f& pos, bool oscillating)
    {
        auto& world = *MWBase::Environment::get().getWorld();
        const float yaw = player.getRefData().getPosition().rot[2];
        // The narrow bypass has already been tried. A static-geometry
        // search would keep sending us through the same blocking actor.
        if (!detectBlockingActor(player, pos, yaw).isEmpty())
        {
            if (handleGiveUp(player, pos, targetPosition()))
                cancel();
            return false;
        }
        const float preferred = chooseRecoverySide(player, pos, yaw, mRecoveryDir == 0.f ? -1.f : -mRecoveryDir);
        const auto trigger = oscillating ? "reversal" : "stall";
        const auto& cls = player.getClass();
        const float speed = std::max(1.f, cls.getRunSpeed(player));
        if (world.isOnGround(player) && world.getRayCasting())
        {
            const auto surface = walkSurface(world, player);
            const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
            // A corner can block a direct sidestep as well as the next route leg.
            // Look for a supported path around it before applying a jump impulse.
            if (mLandRoute && mRecoveryAttempts <= 2 && !mPathFinder.getPath().empty())
            {
                // A new obstruction can cover the corner itself. Rejoin the
                // following leg only if we can physically walk the replacement.
                const auto& nodes = mPathFinder.getPath();
                const bool skipCorner = nodes.size() > 1 && (nodes.front() - pos).length() < 3 * radius
                    && (nodes[1] - pos).length() < 512.f;
                const auto goal = nodes[skipCorner ? 1 : 0];
                const float remaining = (goal - pos).length();
                auto path = surface.detour(pos, goal, [&](const osg::Vec3f& p) {
                    const float distance = (goal - p).length();
                    return (distance < radius && !skipCorner)
                        || (distance < 512.f && (distance < radius || distance + 3 * radius < remaining)
                            && surface.connects(p, goal));
                });
                if (!path.empty())
                {
                    if (skipCorner)
                        mPathFinder.popFrontPoint();
                    mStablePath = true;
                    mBypass = std::move(path);
                    mBypassTime = 5.f;
                    mTimeSinceMove = 0.f;
                    Log(Debug::Info) << "[a11y] autowalk recovery " << trigger << " detour " << mBypass.size();
                    return true;
                }
            }
            for (const float side : { preferred, -preferred })
            {
                // A long ray down one side can still miss a corner pinning
                // the body. If that sidestep got nowhere, try the other side.
                if (side == mRecoveryDir && (pos - mRecoveryOrigin).length2() < radius * radius)
                    continue;
                const osg::Vec3f right(std::cos(yaw), -std::sin(yaw), 0);
                auto dir = right * side + osg::Vec3f(std::sin(yaw), std::cos(yaw), 0) * 0.2f;
                dir.normalize();
                const float distance = std::min(radius * 2.5f, speed * kRecoveryDuration);
                if (!surface.connects(pos, pos + dir * (distance + radius)))
                    continue;
                mRecoveryOrigin = pos;
                mRecoveryDir = side;
                std::optional<float> jump;
                if (mRecoveryAttempts > 1 && !world.isSlowFalling(player))
                    jump = surface.safeJumpDuration(pos, dir, speed, cls.getJump(player), kRecoveryDuration);
                // Don't turn back to the route mid-flight. The landing check
                // covers this direction through the last possible touchdown.
                mRecoveryJump = jump.has_value();
                mRecoveryTimer = jump.value_or(distance / speed);
                Log(Debug::Info) << "[a11y] autowalk recovery " << trigger << (mRecoveryJump ? " jump" : " step")
                                 << " direction=" << dir.x() << "," << dir.y() << " from=" << pos.x() << "," << pos.y()
                                 << "," << pos.z();
                return true;
            }
        }
        Log(Debug::Info) << "[a11y] autowalk recovery " << trigger << " no safe landing";
        if (!mPathFinder.getPath().empty())
        {
            const auto& next = mPathFinder.getPath().front();
            Log(Debug::Info) << "[a11y] autowalk stopped at " << pos.x() << "," << pos.y() << "," << pos.z() << " next "
                             << next.x() << "," << next.y() << "," << next.z();
        }
        mBlockage.mType = WalkBlockage::Type::Obstacle;
        MWGui::A11y::say(routeFailure(mTargetName));
        cancel();
        return false;
    }

    bool AutoWalker::updateStepCharge(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt)
    {
        auto& env = MWBase::Environment::get();
        auto& world = *env.getWorld();
        auto* controls = env.getLuaManager()->getActorControls(player);
        if (!controls)
        {
            cancel();
            return true;
        }

        const auto stop = [&](const char* reason) {
            Log(Debug::Info) << "[a11y] autowalk step-charge stopped: " << reason;
            controls->mJump = controls->mRun = false;
            controls->mPitchChange = 0.f;
            mBlockage.mType = WalkBlockage::Type::Obstacle;
            MWGui::A11y::say(routeFailure(mTargetName));
            cancel();
            return true;
        };
        mStepChargeTimer += dt;
        const bool stationary = (pos - mLastPos).length2() < 0.25f;
        mLastPos = pos;
        const float yaw = player.getRefData().getPosition().rot[2];
        const auto& cls = player.getClass();
        const auto& stats = cls.getCreatureStats(player);
        const bool running = stats.getStance(MWMechanics::CreatureStats::Stance_Run);
        const bool ground = world.isOnGround(player);
        constexpr float turnTolerance = 0.001f;
        constexpr float circle = 2.f * std::numbers::pi_v<float>;

        if (world.isSlowFalling(player) || world.isFlying(player) || world.isSwimming(player)
            || stats.getStance(MWMechanics::CreatureStats::Stance_Sneak) || controls->mSneak || !world.getRayCasting())
            return stop("movement changed");

        controls->mSideMovement = controls->mYawChange = controls->mPitchChange = 0.f;
        controls->mJump = false;
        controls->mRun = true;
        controls->mMovement = 0.f;
        controls->mChanged = true;
        if (mStepChargePhase == StepCharge::Align)
        {
            if (mStepChargeTimer > kStepChargeTimeout || mPathFinder.getPath().empty())
                return stop("could not line up");

            // The run flag and rotation take effect on a later update. Finish
            // reversing and turning before reading the stance-dependent impulse.
            const float target = mPathFinder.getZAngleToNext(pos.x(), pos.y());
            const float turn = std::remainder(target - yaw, circle);
            if (std::abs(turn) > turnTolerance)
            {
                controls->mYawChange = std::clamp(turn, -6.f * dt, 6.f * dt);
                return true;
            }
            if (!stationary || !running || !ground)
                return true;

            const osg::Vec3f forward(std::sin(yaw), std::cos(yaw), 0);
            const float speed = cls.getRunSpeed(player);
            const float jump = cls.getJump(player);
            const auto duration = walkSurface(world, player).safeJumpDuration(pos, forward, speed, jump);
            if (!duration)
                return stop("no safe landing");

            mStepChargeAnchor = pos;
            mStepChargeYaw = yaw;
            mStepChargeSpeed = speed;
            mStepChargeJump = jump;
            mStepChargeDuration = *duration;
            mStepChargePhase = StepCharge::Takeoff;
            mStepChargeTimer = 0.f;
            controls->mMovement = 1.f;
            controls->mJump = true;
            Log(Debug::Info) << "[a11y] autowalk step-charge jump yaw=" << yaw << " duration=" << *duration
                             << " speed=" << speed << " jump=" << jump << " from=" << pos.x() << "," << pos.y() << ","
                             << pos.z();
            return true;
        }

        // A forced turn, speed change or shove invalidates the sampled corridor.
        const osg::Vec3f side(std::cos(mStepChargeYaw), -std::sin(mStepChargeYaw), 0);
        if (!running || std::abs(std::remainder(yaw - mStepChargeYaw, circle)) > turnTolerance
            || std::abs(cls.getRunSpeed(player) - mStepChargeSpeed) > 1.f
            || std::abs((pos - mStepChargeAnchor) * side) > world.getHalfExtents(player).x() * 0.5f)
            return stop("left checked trajectory");

        if (mStepChargePhase == StepCharge::Takeoff)
        {
            // The input pulse precedes the physics update. Fatigue can lower
            // the impulse, but a stronger launch could overrun the checked ground.
            const float jump = cls.getJump(player);
            if (jump <= 0.f || jump > mStepChargeJump + 0.1f)
                return stop("jump changed");
            if (mStepChargeTimer > 0.2f)
                return stop("missed takeoff");
            if (!ground)
            {
                mStepChargePhase = StepCharge::Flight;
                mStepChargeTimer = 0.f;
            }
        }
        // Count from observed takeoff. Neither the initial rise nor an
        // early touchdown authorizes turning away from the checked runout.
        if (mStepChargePhase == StepCharge::Flight && ground && mStepChargeTimer >= mStepChargeDuration)
        {
            Log(Debug::Info) << "[a11y] autowalk step-charge complete after " << mStepChargeTimer;
            mStepChargePhase = StepCharge::None;
            mTimeSinceMove = mTimeSinceProgress = mTimeInOscBubble = 0.f;
            mOscAnchor = pos;
            return false;
        }
        if (mStepChargeTimer > mStepChargeDuration + 1.f)
            return stop("missed landing");
        // If still airborne at the end of the runout, release forward input
        // and wait for contact without turning or initiating another jump.
        controls->mMovement = mStepChargeTimer < mStepChargeDuration ? 1.f : 0.f;
        return true;
    }

    bool AutoWalker::checkHazard(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt)
    {
        auto& env = MWBase::Environment::get();
        auto& world = *env.getWorld();
        const float health = player.getClass().getCreatureStats(player).getHealth().getCurrent();
        if (mHasPrevHealth && health < mPrevHealth && env.getMechanicsManager()->getActorsFighting(player).empty())
        {
            mHazardDamage += mPrevHealth - health;
            mHazardGrace = kHazardGraceTime;
        }
        else if (mHazardGrace > 0.f && (mHazardGrace -= dt) <= 0.f)
            mHazardDamage = 0.f;
        mPrevHealth = health;
        mHasPrevHealth = true;

        // Test the burst against *previous* safe ground, including on the
        // frame we leave the water. A landing in the hazard is not a refuge.
        if (mHazardDamage >= kHazardDmgArm && !mSafeTrail.empty())
        {
            const auto highest = std::max_element(mSafeTrail.begin(), mSafeTrail.end(),
                [](const auto& a, const auto& b) { return a.second.z() < b.second.z(); });
            const auto snap = highest->second;
            Log(Debug::Warning) << "[a11y] autowalk hazard-arrest: caught damage field hazardDamage=" << mHazardDamage
                                << " (arm=" << kHazardDmgArm << ") at pos=(" << pos.x() << "," << pos.y() << ","
                                << pos.z() << ") snapped to (" << snap.x() << "," << snap.y() << "," << snap.z()
                                << ") snapBackHoriz=" << std::hypot(snap.x() - pos.x(), snap.y() - pos.y())
                                << " trail=" << mSafeTrail.size();
            world.moveObject(player, snap, /*movePhysics=*/true);
            world.queueMovement(player, osg::Vec3f());
            if (auto* controls = env.getLuaManager()->getActorControls(player))
            {
                controls->mPitchChange = 0.f;
                controls->mJump = controls->mRun = false;
            }
            mBlockage.mType = WalkBlockage::Type::Hazard;
            MWGui::A11y::say(routeFailure(mTargetName));
            cancel();
            return true;
        }

        // Retain the last safe crest throughout a swim or a burst of damage.
        // Fall protection uses this same trail when descending a steep slope.
        mWalkClock += dt;
        if (!mLeavingWater && mHazardGrace <= 0.f && world.isOnGround(player) && !world.isFlying(player)
            && !world.isSwimming(player))
        {
            mSafeTrail.emplace_back(mWalkClock, pos);
            while (mWalkClock - mSafeTrail.front().first > kSafeTrailWindow)
                mSafeTrail.pop_front();
        }
        return false;
    }

    bool AutoWalker::recoverShore(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt)
    {
        auto& env = MWBase::Environment::get();
        auto& world = *env.getWorld();
        if (!mLandRoute || world.isFlying(player))
            return false;
        const bool swimming = world.isSwimming(player);
        if (!swimming && !mLeavingWater)
            return false;
        auto* controls = env.getLuaManager()->getActorControls(player);
        if (!controls)
        {
            cancel();
            return true;
        }

        controls->mMovement = controls->mSideMovement = 0.f;
        controls->mYawChange = controls->mPitchChange = 0.f;
        controls->mRun = controls->mJump = false;
        controls->mChanged = true;
        if (!swimming && world.isOnGround(player) && !walkSurface(world, player).mDeepWater(pos - osg::Vec3f(0, 0, 4)))
        {
            Log(Debug::Info) << "[a11y] autowalk reached shore";
            world.rotateObject(
                player, osg::Vec3f(0, 0, player.getRefData().getPosition().rot[2]), MWBase::RotationFlag_none);
            resetLeg();
            if (!rebuildPath(true))
            {
                MWGui::A11y::say(routeFailure(mTargetName));
                cancel();
            }
            return true;
        }
        const auto stop = [&]() {
            Log(Debug::Info) << "[a11y] autowalk no safe shore after " << mSwimTime << " seconds";
            mBlockage.mType = WalkBlockage::Type::Shore;
            MWGui::A11y::say(routeFailure(mTargetName));
            cancel();
            return true;
        };
        if (!mLeavingWater)
        {
            if (++mShoreAttempts > 2)
                return stop();
            mLeavingWater = true;
            mBestShoreDistance = std::numeric_limits<float>::max();
            mSwimTime = mSwimStall = 0.f;
            mShore.reset();
            Log(Debug::Info) << "[a11y] autowalk surfacing";
        }
        mSwimTime += dt;
        const auto& stats = player.getClass().getNpcStats(player);
        const float yaw = player.getRefData().getPosition().rot[2];
        const float depth = player.getCell()->getWaterLevel() - pos.z();
        const float surfaceDepth = 2 * world.getHalfExtents(player, true).z()
            * world.getStore().get<ESM::GameSetting>().find("fSwimHeightScale")->mValue.getFloat();
        const bool submerged = world.isSubmerged(player) || depth > surfaceDepth + 4.f;
        if (mSwimTime > 15.f || (!submerged && stats.getFatigue().getCurrent() <= 5.f))
            return stop();
        float distance = depth;
        if (!submerged && !mShore)
        {
            mShore = walkSurface(world, player).shore(pos, targetPosition());
            if (!mShore)
                return stop();
            mBestShoreDistance = std::numeric_limits<float>::max();
            Log(Debug::Info) << "[a11y] autowalk swimming to shore " << mShore->x() << " " << mShore->y();
        }
        float heading = yaw;
        if (mShore && !submerged)
        {
            const auto delta = *mShore - pos;
            heading = std::atan2(delta.x(), delta.y());
            distance = std::hypot(delta.x(), delta.y());
        }
        if (distance + 4.f < mBestShoreDistance)
        {
            mBestShoreDistance = distance;
            mSwimStall = 0.f;
        }
        else if ((mSwimStall += dt) > 1.5f)
            return stop();
        world.rotateObject(player, osg::Vec3f(submerged ? -1.55f : -0.15f, 0, heading), MWBase::RotationFlag_none);
        controls->mMovement = 1.f;
        return true;
    }

    void AutoWalker::onFrame(float dt)
    {
        if (!mActive)
            return;

        MWBase::World* world = MWBase::Environment::get().getWorld();
        MWWorld::Ptr player = world->getPlayerPtr();
        if (player.isEmpty())
        {
            cancel();
            return;
        }

        // If a Ptr target has become invalid (deleted, cell unloaded), give up
        // cleanly. Position targets (waypoints) never "go away", so skip this.
        if (mHasPtrTarget && (mTarget.isEmpty() || mTarget.getCellRef().getCount() <= 0))
        {
            speakQueued("Lost target.");
            cancel();
            return;
        }

        // Monitor the whole trip, including holds, surfacing and the first
        // grounded frame after swimming, before any recovery can return early.
        const osg::Vec3f playerPos = player.getRefData().getPosition().asVec3();
        if (checkHazard(player, playerPos, dt))
            return;

        // DEFERRED START: we're holding this walk until the navmesh covers the
        // player (see navMeshReadyForPlayer). Stand still and retry -- moving on
        // a bogus route is what produced the "jumps around uselessly" symptom.
        if (mAwaitingNavMesh)
        {
            mNavMeshWaitTime += dt;
            if (navMeshReadyForPlayer())
            {
                mAwaitingNavMesh = false;
                mNavMeshWaitTime = 0.0f;
                if (!rebuildPath(/*initial=*/true))
                {
                    MWGui::A11y::say(routeFailure(mTargetName));
                    cancel();
                }
                return;
            }
            if (mNavMeshWaitTime >= kNavMeshWaitTimeout)
            {
                // Timed out. Do NOT refuse the walk: this gate is an optimisation
                // to avoid a known-bad bee-line, and it must never leave the
                // player worse off than before it existed. Fall through to the
                // ordinary route-building and let the normal fallbacks (pathgrid,
                // straight line) and stuck detection do their job, exactly as
                // they did previously.
                mAwaitingNavMesh = false;
                mNavMeshWaitTime = 0.0f;
                if (!rebuildPath(/*initial=*/true))
                {
                    MWGui::A11y::say(routeFailure(mTargetName));
                    cancel();
                }
            }
            return;
        }

        osg::Vec3f targetPos = targetPosition();

        // Regain solid ground before resuming the route to a land target.
        if (recoverShore(player, playerPos, dt))
            return;

        const auto refreshRoute = [this]() {
            if (rebuildPath() || !mUnreachable)
                return mPartialWait <= 0.f;
            MWGui::A11y::say(routeFailure(mTargetName));
            cancel();
            return false;
        };

        // If we're phasing through a blocking NPC, restore its collision as soon
        // as we've moved clear of where phasing began (we're past the body now),
        // or if the actor went invalid. This is the normal end of a phase; the
        // cancel() path is the safety net for every other exit.
        if (!mPhasingActor.isEmpty())
        {
            const float dx = playerPos.x() - mPhaseStartPos.x();
            const float dy = playerPos.y() - mPhaseStartPos.y();
            const bool movedClear = std::sqrt(dx * dx + dy * dy) >= kPhaseClearDistance;
            if (movedClear || mPhasingActor.getCellRef().getCount() <= 0)
                restorePhasing();
        }

        // A projected waypoint can be near the player horizontally and
        // still be on another floor. Use it to steer and measure progress.
        // Object arrival also requires an interaction from the player's feet.
        auto horizDistTo = [&playerPos](const osg::Vec3f& p) {
            const float dx = p.x() - playerPos.x();
            const float dy = p.y() - playerPos.y();
            return std::sqrt(dx * dx + dy * dy);
        };
        // Total remaining distance ALONG the planned route: from the player to
        // the first (current) waypoint, then summed waypoint-to-waypoint to the
        // end. This is the honest "how much walking is left" measure used for
        // no-progress detection -- unlike straight-line distance to the goal it
        // shrinks monotonically as we follow a route that legitimately winds
        // away from the target (stairs, galleries, switchbacks). Measured in 3D:
        // stair waypoints carry a large vertical component, and ignoring z would
        // understate progress while climbing/descending.
        auto remainingPathLength = [&playerPos, this]() {
            const auto& path = mPathFinder.getPath();
            if (path.empty())
                return 0.0f;
            float total = (path.front() - playerPos).length();
            for (std::size_t i = 1; i < path.size(); ++i)
                total += (path[i] - path[i - 1]).length();
            return total;
        };
        // When the target is another actor (an NPC/creature), we can never
        // reach its CENTRE: its collision capsule plus the player's keep us a
        // body-width apart, so the player wedges ~60-90 units away and the tight
        // 48-unit arrival never fires -- the walk then "sticks" right next to
        // someone we're plainly standing beside. Widen the arrival threshold by
        // both collision radii (plus a small margin) so "arrived" means "as
        // close as two bodies can stand". For non-actor targets (doors, items,
        // waypoints) keep the tight threshold.
        float arrivalDist = kArrivalDistance;
        if (mHasPtrTarget && !mTarget.isEmpty() && mTarget.getClass().isActor())
        {
            const osg::Vec3f playerHalf = world->getHalfExtents(player);
            const osg::Vec3f targetHalf = world->getHalfExtents(mTarget);
            // Horizontal radius = the larger of the capsule's x/y half-extents.
            const float playerR = std::max(playerHalf.x(), playerHalf.y());
            const float targetR = std::max(targetHalf.x(), targetHalf.y());
            constexpr float kBodyMargin = 16.0f; // a little slack on top of the radii
            arrivalDist = std::max(kArrivalDistance, playerR + targetR + kBodyMargin);
        }

        const bool targetIsActor = mHasPtrTarget && !mTarget.isEmpty() && mTarget.getClass().isActor();

        const bool exact = mWaypointKind == WaypointKind::Exact;
        const auto& approach = (mProgressive || !mPathFinder.isPathConstructed()) ? targetPos : mEffectiveTarget;
        bool arrived;
        if (mHasPtrTarget)
        {
            // A nearby proxy can still be separated from an NPC by a solid
            // wall or floor. Always confirm interaction from the actual feet.
            const auto closeTo = [&](const osg::Vec3f& p) {
                return horizDistTo(p) <= arrivalDist
                    && (!targetIsActor || std::abs(p.z() - playerPos.z()) <= kVerticalGapNotable);
            };
            arrived = (closeTo(targetPos) || closeTo(approach) || mTimeSinceMove >= 0.75f * kStuckTimeout)
                && Scanner::isWithinActivationReach(mTarget);
        }
        else
            arrived = reachedWalkPoint(mWaypointKind, playerPos, targetPos, approach, arrivalDist);

        const bool charging = mStepChargePhase == StepCharge::Align || mStepChargePhase == StepCharge::Takeoff
            || mStepChargePhase == StepCharge::Flight;
        if (arrived && !charging)
        {
            // Latch BEFORE cancel(): the flag is how a chaining caller (road
            // following) tells a finished leg from a walk the player stopped.
            mArrivedCleanly = true;
            if (!mSilentArrival)
                speakQueued("Arrived at " + mTargetName + ".");
            cancel();
            return;
        }
        // Distance remaining. For exact targets measure to the TRUE
        // spot only: taking the min with the snapped rim would report ~0 while
        // the player still has the last stretch onto the shaft axis to walk,
        // which both understates progress and would let no-progress detection
        // mistake "standing at the rim" for "as close as we can get".
        const float horizDist = (mProgressive || exact)
            ? horizDistTo(targetPos)
            : std::min(horizDistTo(targetPos), horizDistTo(mEffectiveTarget));

        // Periodic progress callout on a long progressive walk: every so often,
        // if we've actually closed distance since the last callout, announce
        // how far remains so the user can judge progress (and cancel if it's
        // heading the wrong way). Suppressed when not progressing, so it never
        // spams while stuck.
        if (mProgressive)
        {
            mTimeSinceCallout += dt;
            if (mTimeSinceCallout >= kCalloutInterval)
            {
                mTimeSinceCallout = 0.0f;
                if (mLastCalloutDist - horizDist >= kCalloutMinProgress)
                {
                    const float metres = horizDist / 69.99f;
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "%.0f metres to %s.", metres, mTargetName.c_str());
                    speakQueued(buf);
                    mLastCalloutDist = horizDist;
                }
            }
        }

        // --- Fall-arrest -----------------------------------------------------
        // React to (don't predict) walking off a fatal drop. Track recent firmly
        // grounded positions; if we pitch into a real plunge, teleport back to the
        // safe crest, kill the fall, and stop honestly. Skipped while levitating/
        // flying (a controlled descent is fine) and during a recovery wiggle (its
        // hop briefly leaves the ground by design -- a hop is not a plunge, and its
        // small drop never reaches kPlungeVel anyway). Derives vertical velocity
        // from the height delta since last frame because the actor's fall speed
        // isn't handed to us here.
        {
            const bool onGround = world->isOnGround(player);
            const bool flying = world->isFlying(player);
            float vertVel = 0.0f;
            if (mHasPrevZ && dt > 0.0f)
                vertVel = (playerPos.z() - mPrevZ) / dt;
            mPrevZ = playerPos.z();
            mHasPrevZ = true;

            // Several render frames may share one physics position.
            if (!onGround && !flying && (vertVel < 0.f || (vertVel == 0.f && mFallTime > 0.f)))
                mFallTime += dt;
            else
                mFallTime = 0.0f;

            if (!onGround && mFallArrestEnabled && !flying && !mSafeTrail.empty() && mRecoveryTimer <= 0.0f
                && vertVel <= -kPlungeVel && mFallTime >= kMinFallTime)
            {
                // A steep downward velocity is NECESSARY but not SUFFICIENT: running
                // DOWN A WALKABLE SLOPE descends just as fast as a free-fall (observed:
                // -1100+ u/s sustained for over a second on a Caldera hillside) yet
                // does NO damage, because the engine keeps re-grounding you the whole
                // way. A straight-down raycast can't tell the two apart -- a slope has
                // just as much "ground far below" as a cliff -- which is exactly what
                // made the old distance-based test false-catch survivable hillsides.
                //
                // The authoritative discriminator is the engine's OWN accumulated fall
                // height (CreatureStats::getFallHeight): it grows ONLY while genuinely
                // airborne and descending, and is reset to zero every grounded frame
                // (see mtphysics addToFallHeight / land). It is precisely the value the
                // engine will feed to getFallDamage on landing. On a walkable slope it
                // stays ~0 (no damage); in a real plunge it climbs to the true drop. We
                // feed it through the same acrobatics-aware formula and arrest only when
                // the fall SO FAR would already cost a dangerous fraction of THIS
                // character's current health -- which, for a tall cliff, crosses the
                // threshold mid-air (before impact) so the snap-back still saves us,
                // while a slope never crosses it at all.
                const float fallHeight = player.getClass().getCreatureStats(player).getFallHeight();
                const float predictedDamage = predictFallDamage(player, fallHeight);
                const float currentHealth
                    = player.getClass().getCreatureStats(player).getHealth().getCurrent();
                const float dangerThreshold = kFallDangerHealthFraction * std::max(1.0f, currentHealth);
                if (predictedDamage < dangerThreshold)
                {
                    // Either we're on a walkable slope (engine fall height stays ~0) or
                    // the fall accumulated so far isn't dangerous yet -- let it ride. If
                    // it IS a real plunge, fall height keeps climbing and a later frame
                    // will cross the threshold and arrest while still airborne.
                    if (kLogStairDiag)
                        Log(Debug::Warning) << "[a11y] autowalk fall-arrest: IGNORED survivable drop vertVel="
                                            << vertVel << " engineFallHeight=" << fallHeight
                                            << " predictedDamage=" << predictedDamage << " health=" << currentHealth
                                            << " (threshold=" << dangerThreshold << ") at pos=(" << playerPos.x()
                                            << "," << playerPos.y() << "," << playerPos.z() << ")";
                }
                else
                {
                // Pitched into a real plunge while auto-walking. Snap back to the
                // HIGHEST recent grounded point (the safe crest before the descent),
                // zero the fall, stop, and report honestly.
                osg::Vec3f snap = mSafeTrail.front().second;
                for (const auto& entry : mSafeTrail)
                    if (entry.second.z() > snap.z())
                        snap = entry.second;
                // Always-on (not diag-gated): a fall-arrest catch is rare and
                // user-visible, and false positives -- catching a step-down or a
                // gentle slope that wasn't actually fatal -- are the main risk. Log
                // enough to tell a real plunge from a false catch without a special
                // build: the trip velocity, where we caught it, where we snapped to,
                // how far back/up that snap reached, and the trail depth.
                const float snapBackHoriz = std::sqrt((snap.x() - playerPos.x()) * (snap.x() - playerPos.x())
                    + (snap.y() - playerPos.y()) * (snap.y() - playerPos.y()));
                Log(Debug::Warning) << "[a11y] autowalk fall-arrest: caught plunge vertVel=" << vertVel
                                    << " (kPlungeVel=" << kPlungeVel << ") fallTime=" << mFallTime
                                    << " fallHeight=" << fallHeight << " predictedDamage=" << predictedDamage
                                    << " health=" << currentHealth << " (threshold=" << dangerThreshold
                                    << ") at pos=(" << playerPos.x() << "," << playerPos.y() << "," << playerPos.z()
                                    << ") snapped to (" << snap.x() << "," << snap.y() << "," << snap.z()
                                    << ") snapBackHoriz=" << snapBackHoriz << " snapUpZ=" << (snap.z() - playerPos.z())
                                    << " trail=" << mSafeTrail.size();
                world->moveObject(player, snap, /*movePhysics=*/true);
                if (auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player))
                {
                    controls->mMovement = 0.0f;
                    controls->mSideMovement = 0.0f;
                    controls->mYawChange = 0.0f;
                    controls->mPitchChange = 0.0f;
                    controls->mJump = false;
                    controls->mRun = false;
                    controls->mChanged = true;
                }
                world->queueMovement(player, osg::Vec3f(0.0f, 0.0f, 0.0f)); // kill fall velocity
                // Clear any accumulated fall height so the snap-back can't trigger
                // fall damage on the next grounded frame (land() resets it).
                player.getClass().getCreatureStats(player).land(/*isPlayer=*/true);
                speakQueued("Path drops off. Cannot reach " + mTargetName + " safely.");
                cancel();
                return;
                }
            }
        }

        // Keep the checked jump independent of replans, doors and normal
        // steering. Environmental and fall protection still run above.
        if (charging && updateStepCharge(player, playerPos, dt))
            return;

        // --- Moving-target (wandering NPC) detection -------------------------
        //
        // If the target is an actor that has wandered meaningfully from where it
        // stood when the walk began, flag it moving. This suppresses the
        // no-progress backstop below (which would otherwise falsely give up once
        // the NPC strolls away after we'd gotten close -- the Balmora Temple
        // failure). We still rely on the physical-wedge check to abort if we're
        // genuinely stuck. Announce the moving state once so the player knows
        // why the walk is taking a while. Latched true: once an NPC has moved we
        // treat the rest of the chase as a moving-target chase even if it pauses.
        if (mHasPtrTarget && !mTarget.isEmpty() && mTarget.getClass().isActor())
        {
            const float targetDrift = (targetPos - mTargetStartPos).length();
            if (!mTargetMoving && targetDrift >= kTargetMovedThreshold)
                mTargetMoving = true;
        }
        if (mTargetMoving && !mAnnouncedTargetMoving)
        {
            mAnnouncedTargetMoving = true;
            speakQueued(mTargetName + " is moving.");
        }

        // Moving-target suppression is only legitimate while we're actually near
        // the NPC. If the NPC is unreachable (e.g. wandering across a vertical gap
        // the route can't bridge) the flag would otherwise suppress BOTH give-up
        // backstops forever and auto-walk chases in place until the user cancels.
        // Guard against that: while the flag is latched, accrue time whenever we're
        // FAR from the NPC; reset the instant we close within kMovingTargetFarDist.
        // Persisting far for kMovingTargetStuckTimeout means we can't reach it --
        // give up honestly (announce + offer the teleport escape hatch). A genuine,
        // reachable chase keeps closing to within the far radius and never trips.
        if (mTargetMoving)
        {
            const float distToTarget = (targetPos - playerPos).length();
            if (distToTarget <= kMovingTargetFarDist)
                mMovingTargetStuckTime = 0.0f;
            else
                mMovingTargetStuckTime += dt;
            if (mMovingTargetStuckTime >= kMovingTargetStuckTimeout)
            {
                MWGui::A11y::say(routeFailure(mTargetName));
                cancel();
                return;
            }
        }
        else
            mMovingTargetStuckTime = 0.0f;

        const auto doorStillOpening = [&] {
            return !mLastOpenedDoor.isEmpty() && mLastOpenedDoor.getClass().isDoor()
                && mLastOpenedDoor.getClass().getDoorState(mLastOpenedDoor) == MWWorld::DoorState::Opening;
        };
        if (mDoorWait > 0.f || mPartialWait > 0.f)
        {
            mLastPos = playerPos;
            if (auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player))
            {
                controls->mMovement = controls->mSideMovement = 0.f;
                controls->mJump = false;
                controls->mChanged = true;
            }
            if (mDoorWait > 0.f)
            {
                if ((mDoorWait -= dt) <= 0.f && mLandRoute && mRecoveryAttempts == 0 && mBypass.empty()
                    && doorStillOpening() && world->isOnGround(player))
                {
                    mBypass = clearDoorSwing(*world, player, mLastOpenedDoor, playerPos);
                    if (!mBypass.empty())
                    {
                        mRecoveryOrigin = playerPos;
                        ++mRecoveryAttempts;
                        mBypassTime = 3.f;
                        Log(Debug::Info) << "[a11y] autowalk clearing door swing";
                    }
                }
            }
            else if ((mPartialWait -= dt) <= 0.f)
            {
                mTimeSinceRepath = 0.f;
                refreshRoute();
            }
            return;
        }

        // --- Door back-off ---------------------------------------------------
        // We just opened a door we were wedged against. The engine won't swing a
        // door into our body, so step backward briefly to clear its arc, then let
        // normal steering resume and walk us through. Runs before stuck detection
        // so the deliberate non-progress here never trips a give-up. Update mLastPos
        // so the first post-backoff frame doesn't see a huge displacement spike.
        if (mDoorBackoffTimer > 0.0f)
        {
            mDoorBackoffTimer -= dt;
            mLastPos = playerPos;
            auto* controls
                = MWBase::Environment::get().getLuaManager()->getActorControls(player);
            if (!controls)
            {
                cancel();
                return;
            }
            const float yaw = player.getRefData().getPosition().rot[2];
            const bool supported = !mLandRoute
                || walkSurface(*world, player)
                       .step(playerPos, playerPos - osg::Vec3f(std::sin(yaw), std::cos(yaw), 0) * 32.f, false)
                       .has_value();
            controls->mMovement = supported ? -1.f : 0.f;
            controls->mSideMovement = 0.0f;
            controls->mYawChange = 0.0f;
            controls->mPitchChange = 0.0f;
            controls->mJump = false;
            controls->mRun = false; // a gentle step back, not a sprint
            controls->mChanged = true;
            return;
        }

        // --- Proactive door opening ------------------------------------------
        // Open a closed door BEFORE we walk into it. Door handling used to be
        // purely reactive: the probes lived inside the stall handlers, so the
        // only way to open a door was to first fail against it -- wedge or stop
        // progressing -- and those thresholds are 1 s (wedge), 6 s (oscillation)
        // and 10 s (no-progress). In practice the recovery wiggle kept the body
        // moving enough to hold the wedge timer down, so a shut door typically
        // cost several seconds of sidestepping ("circling the door") before
        // anything tried the handle, and often the facing-aligned probe missed
        // the door entirely and we just wiggled again.
        //
        // Probing on approach removes the failure from the common path
        // altogether: by the time we reach the doorway the door is already
        // swinging. The reactive probes below stay as the safety net for doors
        // this misses (opened from an odd angle, or revealed mid-recovery).
        //
        // Throttled, and skipped while backing off or recovering (those drive
        // deliberate motion; re-probing there would fight them).
        if (mDoorScanCooldown > 0.0f)
            mDoorScanCooldown -= dt;
        if (mLastOpenedDoorTimer > 0.0f)
            mLastOpenedDoorTimer -= dt;
        if (mDoorScanCooldown <= 0.0f && mRecoveryTimer <= 0.0f && !mAwaitingNavMesh && !mJumpStarted)
        {
            mDoorScanCooldown = kDoorScanInterval;
            const float scanYaw = pathBearingOrFacing(player, playerPos);
            // The walk to a planned jump can itself go through a swinging
            // door. Keep checking panels until the actual run-up starts.
            if (mLandRoute && world->isOnGround(player) && mBypass.empty() && mRecoveryAttempts == 0
                && !mPathFinder.getPath().empty() && (mPathFinder.getPath().front() - playerPos).length() < 400.f)
            {
                const auto surface = walkSurface(*world, player);
                const auto half = surface.mHalf;
                const float radius = std::max(half.x(), half.y());
                const auto up = osg::Vec3f(0, 0, half.z());
                const auto delta = mPathFinder.getPath().front() - playerPos;
                const auto panel = surface.mPhysics.castSphere(
                    playerPos + up, playerPos + up + delta, radius + 4.f, MWPhysics::CollisionType_Door);
                if (panel.mHit && !panel.mHitObject.isEmpty() && panel.mHitObject.getClass().isDoor()
                    && panel.mHitObject != mTarget && !panel.mHitObject.getCellRef().getTeleport()
                    && !isClosedWalkDoor(panel.mHitObject)
                    && panel.mHitObject.getClass().getDoorState(panel.mHitObject) == MWWorld::DoorState::Idle)
                {
                    const auto goal = mPathFinder.getPath().front();
                    auto bypass = surface.detour(
                        playerPos, goal, [&](const osg::Vec3f& p) { return (goal - p).length() < radius; });
                    if (!bypass.empty())
                    {
                        mRecoveryOrigin = playerPos;
                        ++mRecoveryAttempts;
                        mBypass = std::move(bypass);
                        mBypassTime = 5.f;
                        mStablePath = true;
                        Log(Debug::Info) << "[a11y] autowalk open panel bypass " << mBypass.size();
                    }
                }
            }
            if (!mApproachingJump && world->getRayCasting() && !mPathFinder.getPath().empty())
            {
                const auto up = osg::Vec3f(0, 0, 64);
                auto delta = mPathFinder.getPath().front() - playerPos;
                const auto distance = delta.normalize();
                const auto hit = world->getRayCasting()->castRay(playerPos + up,
                    playerPos + up + delta * std::min(distance, 120.f), MWPhysics::CollisionType_World);
                const auto& gate = hit.mHitObject;
                if (hit.mHit && !gate.isEmpty() && gate != mTarget
                    && (gate != mLastOpenedDoor || mLastOpenedDoorTimer <= 0.f)
                    && Scanner::scriptedDoorState(gate) == Scanner::ScriptedDoorState::Closed
                    && !gate.getCellRef().isLocked() && gate.getCellRef().getTrap().empty()
                    && Scanner::isWithinActivationReach(gate))
                {
                    MWBase::Environment::get().getLuaManager()->objectActivated(gate, player);
                    mLastOpenedDoor = gate;
                    mLastOpenedDoorTimer = kDoorReopenGuard;
                    mDoorWait = 1.5f;
                    return;
                }
            }
            // Sweep a fan centred on the route bearing rather than trusting a
            // single ray (see kDoorFanRays). Stop at the first ray that
            // resolves: Opened means we're done, Blocked means locked/trapped
            // and the walk must stop. Rays are ordered centre-outwards so the
            // door most likely to be ours -- the one straight ahead -- wins
            // when several are in the fan.
            DoorProbe approachDoor = DoorProbe::None;
            for (int i = 0; i < kDoorFanRays && approachDoor == DoorProbe::None; ++i)
            {
                // 0, +1, -1, +2, -2, ... in units of the ray spacing.
                const int step = (i + 1) / 2 * ((i % 2 == 0) ? 1 : -1);
                const float spacingDeg = (kDoorFanRays > 1)
                    ? (2.0f * kDoorFanHalfWidthDeg / static_cast<float>(kDoorFanRays - 1))
                    : 0.0f;
                const float offsetRad = static_cast<float>(step) * spacingDeg * kDoorFanDeg2Rad;
                // Silent for routine doors: this is the path where nothing has
                // gone wrong, so there is nothing the player needs told.
                // Locked/trapped doors still announce from inside the probe.
                approachDoor = tryOpenBlockingDoor(player, playerPos, scanYaw + offsetRad,
                    kDoorApproachProbeLen, /*announce=*/false, /*blockOnUnopenable=*/false);
            }
            if (approachDoor == DoorProbe::Blocked)
            {
                cancel(); // locked / trapped: already announced
                return;
            }
            if (approachDoor == DoorProbe::Opened)
            {
                // Let the panel clear the approach before moving into its arc.
                mDoorWait = 1.25f;
                mTimeInOscBubble = 0.f;
                mTimeSinceMove = 0.0f;
                mTimeSinceProgress = 0.0f;
                mBestDistToGoal = std::numeric_limits<float>::max();
                mBestPathRemaining = std::numeric_limits<float>::max();
                return;
            }
        }

        if (!mBypass.empty())
        {
            if ((mBypassTime -= dt) <= 0.f)
                mBypass.clear();
            else if (horizDistTo(mBypass.front()) < 6.f
                && std::abs(mBypass.front().z() - playerPos.z()) <= Constants::sStepSizeUp)
                mBypass.pop_front();
            if (!mBypass.empty())
            {
                if (auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player))
                {
                    const auto delta = mBypass.front() - playerPos;
                    const float turn = std::remainder(std::atan2(delta.x(), delta.y())
                        - player.getRefData().getPosition().rot[2], 2 * std::numbers::pi_v<float>);
                    controls->mYawChange = std::clamp(turn, -6.f * dt, 6.f * dt);
                    const float stride = player.getClass().getRunSpeed(player) * std::max(dt, 1.f / 60.f);
                    const float distance = std::hypot(delta.x(), delta.y());
                    const bool aligned = std::abs(turn) < 0.15f;
                    // A moving door or actor can invalidate the detour. Count a
                    // physical wedge here too, excluding time spent turning.
                    // A player sliding in place can move on every frame.
                    // Measure displacement from the last real advance.
                    if (aligned && horizDistTo(mLastPos) < 4.f)
                        mTimeSinceMove += dt;
                    else
                    {
                        mLastPos = playerPos;
                        mTimeSinceMove = 0.f;
                    }
                    if (mTimeSinceMove >= kStuckTimeout)
                        mBypass.clear();
                    controls->mMovement
                        = aligned && !mBypass.empty() ? std::min(1.f, distance / std::max(stride, 1.f)) : 0.f;
                    controls->mSideMovement = 0.f;
                    controls->mJump = false;
                    controls->mChanged = true;
                }
                return;
            }
            mTimeSinceMove = 0.f;
            mLastPos = playerPos;
            if (mLastOpenedDoorTimer > 0.f && doorStillOpening())
            {
                mDoorWait = 1.f;
                return;
            }
        }
        if (mApproachingJump && updatePassageJump(player, dt))
            return;

        // --- Step-charge maneuver --------------------------------------------
        // Mount a step the physics stepper won't auto-climb by backing off for a
        // run-up, then charging (see header StepCharge). Runs before stuck
        // detection so the deliberate reverse never trips a give-up, and only on
        // foot (the flying branch has its own vertical-first climb). Keep mLastPos
        // fresh each frame so the post-maneuver frame sees no false displacement.
        if (!world->isFlying(player) && !world->isSwimming(player))
        {
            const float curYaw = player.getRefData().getPosition().rot[2];

            if (mStepChargePhase == StepCharge::None && mRecoveryTimer <= 0.0f
                && mStepChargeAttempts < kStepChargeMaxAttempts && !mPathFinder.getPath().empty())
            {
                const osg::Vec3f wp = mPathFinder.getPath().front();
                const float wpDz = wp.z() - playerPos.z();
                const float frameMove = horizDistTo(mLastPos); // this frame's displacement
                const float frameSpeed = (dt > 0.0f) ? frameMove / dt : 0.0f;
                // A rounded body can slide back and forth along a riser without
                // ever standing still for half a second. Net progress can trigger
                // a checked standing hop. A run-up still requires a physical stop.
                const osg::Vec3f facing(std::sin(curYaw), std::cos(curYaw), 0);
                const bool slow = frameSpeed < kStepChargeMaxSpeed;
                const bool wedged = slow && mTimeSinceMove >= kStepChargeWedgeTime;
                const bool stalled
                    = slow && mTimeSinceProgress >= kStepChargeWedgeTime && mTimeInOscBubble >= kStepChargeWedgeTime;
                if ((wedged || stalled) && mLandRoute && mStepChargeAttempts == 0 && world->isOnGround(player)
                    && !world->isSlowFalling(player)
                    && walkSurface(*world, player)
                           .canHopOntoStep(playerPos, wp, facing, player.getClass().getJump(player)))
                {
                    mStepChargePhase = StepCharge::Hop;
                    mStepChargeTimer = 0.f;
                    mStepChargeAnchor = playerPos;
                    ++mStepChargeAttempts;
                    Log(Debug::Info) << "[a11y] autowalk recovery step hop " << wpDz;
                }
                else if (wedged && wpDz > kStepChargeWpAbove && wpDz < kStepChargeWpAboveMax
                    && detectClimbableStep(player, playerPos, curYaw) && world->isOnGround(player)
                    && world->getRayCasting()
                    && walkSurface(*world, player)
                           .connects(playerPos,
                               playerPos - osg::Vec3f(std::sin(curYaw), std::cos(curYaw), 0) * kStepChargeBackDist))
                {
                    mStepChargePhase = StepCharge::BackOff;
                    mStepChargeTimer = 0.0f;
                    mStepChargeAnchor = playerPos;
                    // Count the attempt at ENGAGEMENT, so every run-up costs budget
                    // whether or not it briefly gains height. This is what stops the
                    // endless loop on a slope: charging partway up and sliding back
                    // repeatedly used to reset the counter (via the old "mounted"
                    // reset) and never gave up. Now only genuine GOAL progress
                    // refills the budget -- so a true flight (which advances between
                    // steps) keeps going, but a spot we never actually get past
                    // exhausts the cap and defers to stuck/teleport handling.
                    ++mStepChargeAttempts;
                    // No announcement: a flight of steps triggers this once per
                    // step, so speaking it spams the player. Log it instead so we
                    // can still tell (from openmw.log) when/where it engaged if it
                    // ever misfires somewhere else.
                    Log(Debug::Warning)
                        << "[a11y] autowalk step-charge engaged: pos=(" << playerPos.x() << ","
                        << playerPos.y() << "," << playerPos.z() << ") wpDz=" << wpDz
                        << " attempt=" << mStepChargeAttempts;
                }
            }

            if (mStepChargePhase != StepCharge::None)
            {
                mStepChargeTimer += dt;
                mLastPos = playerPos; // suppress false move/wedge accounting
                auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player);
                if (!controls)
                {
                    cancel();
                    return;
                }

                if (mStepChargePhase == StepCharge::Hop)
                {
                    // Take off vertically to avoid adding horizontal inertia.
                    // Stop applying air control as soon as we are over the lip.
                    if (mPathFinder.getPath().empty() || (mStepChargeTimer > 0.15f && world->isOnGround(player))
                        || mStepChargeTimer > 2.f)
                    {
                        mStepChargePhase = StepCharge::None;
                        mTimeSinceMove = 0.f;
                    }
                    else
                    {
                        const auto& goal = mPathFinder.getPath().front();
                        const bool above = playerPos.z() > goal.z() - Constants::sStepSizeUp;
                        // At high speed a single frame can pass the landing.
                        // Stop pushing once the tread is behind us.
                        const osg::Vec3f forward(std::sin(curYaw), std::cos(curYaw), 0);
                        const float remaining = (goal - playerPos) * forward;
                        controls->mMovement = above && remaining > 12.f ? 1.f : 0.f;
                        controls->mSideMovement = controls->mYawChange = controls->mPitchChange = 0.f;
                        controls->mJump = mStepChargeTimer <= dt;
                        controls->mChanged = true;
                        return;
                    }
                }
                if (mStepChargePhase == StepCharge::BackOff)
                {
                    const float backed = horizDistTo(mStepChargeAnchor);
                    if (backed >= kStepChargeBackDist || mStepChargeTimer >= kStepChargeBackTimeout)
                    {
                        mStepChargePhase = StepCharge::Align;
                        mStepChargeTimer = 0.f;
                    }
                    controls->mMovement = mStepChargePhase == StepCharge::BackOff ? -1.f : 0.f;
                    controls->mSideMovement = controls->mYawChange = controls->mPitchChange = 0.f;
                    controls->mJump = false;
                    controls->mRun = true;
                    controls->mChanged = true;
                    return;
                }
            }
        }

        // --- Stuck detection -------------------------------------------------
        //
        // Two independent signals (see the header for the full rationale):
        //
        // (a) PHYSICAL movement drives the recovery wiggle. We measure how far
        //     the body actually moved horizontally this frame. While we're
        //     commanding forward motion (i.e. not mid-wiggle) yet the body is
        //     barely moving, we're wedged against geometry -- THAT is when a
        //     jump/strafe is warranted. A normal navmesh detour around a wall
        //     still moves the body at full speed, so it never trips this, which
        //     is what kills the spurious jumping on clean ground.
        //
        // (b) GOAL progress resets the recovery-attempt counter when we get
        //     genuinely closer, and acts as a long backstop to abort if we're
        //     moving but never nearing the target.
        const float moved = horizDistTo(mLastPos); // horizontal displacement this frame
        mLastPos = playerPos;
        const float speed = (dt > 0.0f) ? moved / dt : 0.0f;
        // Only count "not moving" while we're actually trying to walk forward
        // (not during a recovery wiggle, which drives its own movement).
        if (mRecoveryTimer <= 0.0f && speed < kMinMoveSpeed)
            mTimeSinceMove += dt;
        else
            mTimeSinceMove = 0.0f;

        constexpr float kProgressEpsilon = 8.0f; // units of improvement that "counts"
        // No-progress detection counts as progress if EITHER of two independent
        // measures improves -- because each covers the other's blind spot:
        //
        //  - REMAINING PATH LENGTH. Following a correct route up a spiralling
        //    stair increases straight-line goal-distance for many seconds while
        //    we are in fact advancing, so the route remainder is the honest
        //    signal there ("we are consuming the planned path").
        //
        //  - STRAIGHT-LINE DISTANCE TO THE TRUE TARGET. On a long OUTDOOR walk
        //    only a cell or two of navmesh is loaded ahead, so the planned route
        //    is PARTIAL and its far end RECEDES as new terrain streams in (in
        //    progressive mode the "carrot" does this explicitly; in normal mode
        //    the partial-path end does it implicitly). The route remainder then
        //    plateaus -- we run at full speed but the route end runs away just as
        //    fast -- so path-length alone never improves and the 10 s backstop
        //    fired a false "stuck"/"stopped short" even though we were plainly
        //    closing on the target. Goal-distance is the honest signal there.
        //
        // Requiring only ONE to improve cannot weaken genuine-stuck detection:
        // a truly wedged body stops moving (caught by the physical-wedge timer)
        // or loops in place (caught by the oscillation check); this backstop only
        // fires when we are neither consuming the route NOR nearing the goal.
        // CRUCIAL: each "best" is snapped down to the current value ONLY when the
        // current value beats it by a full kProgressEpsilon -- i.e. on a discrete
        // progress EVENT -- never every frame. If we instead ratcheted the best
        // to the current value every frame, the best would always sit within one
        // frame's travel of the current value, so "current < best - epsilon"
        // could never become true while moving smoothly: at running speed (~250
        // u/s) a 60 fps frame advances only ~4 units, under the 8-unit epsilon,
        // so the timer would climb to the give-up threshold even as we bee-line
        // at full speed toward the goal (the false-stuck-at-a-fixed-distance bug).
        // Holding the best still between events lets that 8-unit margin actually
        // accumulate over a couple of frames, firing a reset roughly continuously.
        const float pathRemaining = remainingPathLength();
        bool madeProgress = false;
        if (pathRemaining < mBestPathRemaining - kProgressEpsilon)
        {
            mBestPathRemaining = pathRemaining;
            madeProgress = true;
        }
        if (horizDist < mBestDistToGoal - kProgressEpsilon)
        {
            mBestDistToGoal = horizDist;
            madeProgress = true;
        }
        if (madeProgress)
        {
            mTimeSinceProgress = 0.0f;
            // Shorter replans and a few sideways steps are not evidence that
            // we got past this obstacle. Reset the budget only after leaving it.
            if ((playerPos - mRecoveryOrigin).length2() > kOscBubbleRadius * kOscBubbleRadius
                || std::abs(playerPos.z() - mRecoveryOrigin.z()) > Constants::sStepSizeUp)
                mRecoveryAttempts = 0;
            mStepChargeAttempts = 0; // and a fresh run-up budget for the next real step
        }
        else
        {
            mTimeSinceProgress += dt;
        }

        // OSCILLATION ("limit cycle") DETECTION. The two checks above can both be
        // defeated at once by a route that makes us move fast in a LOOP: the
        // body never stops (so the physical-wedge timer stays at 0) and each lap
        // can jitter the remaining-path length by just over kProgressEpsilon (so
        // the no-progress timer keeps resetting) -- the player then circles
        // forever and the walk never honestly ends. This check is independent of
        // both: it watches our straight-line displacement from an anchor point.
        // While we stay within a small bubble of the anchor we accrue time; the
        // instant we travel clear of it we re-anchor and reset. Staying confined
        // for kOscTimeout while commanding movement means we're going in circles,
        // not progressing -- so we force the same honest recovery-then-give-up
        // path the wedge check uses. Suppressed for a moving target (chasing a
        // wandering NPC around a pillar is legitimate "confinement"). Skipped
        // during a recovery wiggle, which drives its own deliberate motion.
        if (mRecoveryTimer <= 0.0f)
        {
            if ((playerPos - mOscAnchor).length2() > kOscBubbleRadius * kOscBubbleRadius)
            {
                mOscAnchor = playerPos; // broke out of the bubble: genuine travel
                mTimeInOscBubble = 0.0f;
            }
            else
            {
                mTimeInOscBubble += dt;
            }
        }
        // Count actual reversals only while neither distance measure improves.
        // A switchback consumes waypoints and therefore starts a new window.
        if (madeProgress)
            mReversals = 0;
        if (mRecoveryTimer <= 0.f && !mPathFinder.getPath().empty())
        {
            auto heading = mPathFinder.getPath().front() - playerPos;
            heading.z() = 0;
            if (heading.normalize() > kWaypointTolerance)
            {
                if (heading * mLastHeading < -0.75f && !madeProgress)
                    ++mReversals;
                mLastHeading = heading;
            }
        }
        // A stall and repeated reversals need the same clearance checks. A
        // moving target can legitimately lead us back and forth, but it can
        // still leave us wedged against an obstacle.
        const bool reversing = !mTargetMoving && (mTimeInOscBubble >= kOscTimeout || mReversals >= 3);
        const bool timedOut = !mTargetMoving && mTimeSinceProgress >= kNoProgressTimeout;
        // On steep ground collision resolution can move the body a little
        // each frame without advancing either measure of route progress.
        const bool pinned = mLandRoute && !mTargetMoving && mTimeSinceProgress >= 1.5f && mTimeInOscBubble >= 1.5f;
        if ((reversing || timedOut || pinned || mTimeSinceMove >= kStuckTimeout) && mRecoveryTimer <= 0.f)
        {
            mReversals = 0;
            mTimeInOscBubble = 0.f;
            mOscAnchor = playerPos;
            const auto door = tryOpenBlockingDoor(player, playerPos, pathBearingOrFacing(player, playerPos),
                kDoorProbeLen, /*announce=*/true, /*blockOnUnopenable=*/true);
            if (door == DoorProbe::Blocked)
            {
                cancel();
                return;
            }
            if (door == DoorProbe::Opened)
            {
                mTimeSinceMove = mTimeSinceProgress = 0.f;
                mBestDistToGoal = mBestPathRemaining = std::numeric_limits<float>::max();
                mRecoveryAttempts = 0;
                mDoorBackoffTimer = kDoorBackoffDuration;
                return;
            }
            if (timedOut || mRecoveryAttempts >= kMaxRecoveryAttempts || (reversing && mRecoveryAttempts >= 2))
            {
                if (mLandRoute && mRecoveryAttempts > 0)
                    mBlockage.mType = WalkBlockage::Type::Obstacle;
                if (handleGiveUp(player, playerPos, targetPos))
                    cancel();
                else
                    mBlockage = {};
                return;
            }
            if (mRecoveryAttempts == 0)
            {
                mRecoveryOrigin = playerPos;
                mRecoveryDir = 0.f;
            }
            ++mRecoveryAttempts;
            mTimeSinceMove = 0.f;
            if (mRecoveryAttempts == 1 && tryBypass(player, playerPos))
            {
                Log(Debug::Info) << "[a11y] autowalk recovery " << (reversing ? "reversal" : "stall") << " bypass";
                return;
            }
            if (!beginRecovery(player, playerPos, reversing) || !mBypass.empty() || !refreshRoute())
                return;
        }

        // Pulse the jump once. The movement direction must match the one
        // checked at takeoff, including the small forward component.
        if (mRecoveryTimer > 0.0f)
        {
            mRecoveryTimer -= dt;
            auto* controls
                = MWBase::Environment::get().getLuaManager()->getActorControls(player);
            if (!controls)
            {
                cancel();
                return;
            }
            // Bias HARD sideways toward the open side picked by the probe, with
            // only a little forward, so we slide around a body/edge instead of
            // grinding into it. (Old code rammed forward 0.5 + strafe; that
            // tended to keep us pinned against an NPC in a doorway.)
            controls->mMovement = 0.2f; // minimal forward; the sidestep does the work
            controls->mSideMovement = mRecoveryDir * kRecoverySideStrength;
            controls->mYawChange = 0.0f;
            controls->mPitchChange = 0.0f;
            controls->mJump = mRecoveryJump && world->isOnGround(player);
            // Keep the takeoff stance used by getJump. Forcing a run here
            // can increase the jump impulse after the landing was checked.
            if (!mRecoveryJump)
                controls->mRun = true;
            mRecoveryJump = false;
            controls->mChanged = true;
            return;
        }

        // Periodic re-path so we keep up with moving NPCs and recover
        // from getting nudged off course by physics. Skipped during the final
        // straight-line approach: rebuildPath() would replace our deliberate
        // straight line with another short navmesh path and we'd never close
        // the gap. Keep stable routes through stairs and detours in order.
        // Periodic replans can put a passed turn back in front of the player.
        // A moving target, an exhausted path or a recovery still triggers a rebuild.
        if (!mFinalApproach)
        {
            mTimeSinceRepath += dt;
            const bool periodicDue = mTimeSinceRepath >= kRepathInterval;
            const bool pathGone = !mPathFinder.isPathConstructed();
            // A swinging door temporarily changes the nearest connected polygon.
            // Keep approaching the original opening until the player clears it.
            const bool suppressPeriodic = (mStablePath || mLastOpenedDoorTimer > 0.f) && !mTargetMoving;
            // A new physical obstacle can invalidate a previously clear segment.
            // Seek a fresh route before escalating to a recovery jump.
            bool obstructed = false;
            if (mLandRoute && !pathGone && mTimeSinceMove > 0.15f && mTimeSinceRepath > 0.55f
                && world->isOnGround(player) && mLastOpenedDoorTimer <= 0.f && !mStablePath)
            {
                const auto up = osg::Vec3f(0, 0, 48);
                auto heading = mPathFinder.getPath().front() - playerPos;
                heading.z() = 0.f;
                const auto length = heading.normalize();
                const auto hit = world->getRayCasting()->castRay(
                    playerPos + up, playerPos + up + heading * std::min(length, 80.f), MWPhysics::CollisionType_World);
                obstructed = hit.mHit && (mTarget.isEmpty() || hit.mHitObject != mTarget);
                if (obstructed)
                    Log(Debug::Info) << "[a11y] autowalk recovery replan at " << playerPos.x() << "," << playerPos.y();
            }
            if (pathGone || obstructed || (periodicDue && !suppressPeriodic))
            {
                mTimeSinceRepath = 0.0f;
                if (!refreshRoute())
                    return;
                // Give this new route a chance to clear the obstacle. Repeated
                // projections from the contact point can reverse the first leg.
                if (obstructed)
                    mStablePath = true;
            }
        }

        DetourNavigator::AgentBounds bounds = world->getPathfindingAgentBounds(player);
        const auto flags = playerNavigatorFlags(mLandRoute);
        MWMechanics::PathFinder::UpdateFlags updateFlags
            = MWMechanics::PathFinder::UpdateFlag_RemoveLoops
            | MWMechanics::PathFinder::UpdateFlag_ShortenIfAlmostStraight;
        // The last waypoint can already be offset from the requested point.
        // Applying the full arrival tolerance again can discard a safe final
        // segment before the player reaches the target or can interact with it.
        // The actual arrival check above still stops us as soon as we are close enough.
        constexpr float approachTolerance = 8.f;
        const bool closeApproach = mConversationApproach || (mHasPtrTarget && mTarget.getClass().isDoor())
            || (mLandRoute && exact && !mProgressive);
        const auto& nodes = mPathFinder.getPath();
        const bool climbing = nodes.size() > 1 && std::abs(nodes[1].z() - playerPos.z()) > 48.f;
        // Projected shortcuts can cut a ramp crest or skip a turn of a spiral.
        if (climbing || mStablePath)
            updateFlags = 0;
        const bool deliberateSwim = !mLandRoute && world->isSwimming(player) && !world->isFlying(player);
        if (deliberateSwim)
            updateFlags |= MWMechanics::PathFinder::UpdateFlag_CanMoveByZ;
        constexpr float turnTolerance = 10.f;
        float tolerance = climbing ? turnTolerance : kWaypointTolerance;
        if (mLandRoute && !climbing && nodes.size() > 1 && mTimeSinceMove < 0.25f
            && horizDistTo(nodes.front()) < tolerance && world->isOnGround(player))
        {
            // PathFinder can consume several nearby points at once. Before
            // cutting a corner, check the approach to the first point it
            // would keep. An overhang can catch the player during the turn.
            std::size_t next = 1;
            while (next + 1 < nodes.size() && horizDistTo(nodes[next]) < tolerance)
                ++next;
            const auto surface = walkSurface(*world, player);
            const float width = 2 * std::max(surface.mHalf.x(), surface.mHalf.y());
            auto direction = nodes[next] - playerPos;
            const float distance = direction.normalize();
            const auto ahead = playerPos + direction * std::min(distance, width);
            if (!surface.connects(playerPos, ahead))
            {
                tolerance = turnTolerance;
                updateFlags = 0;
            }
        }
        // A step can stop the centre a fraction of a body width short of
        // the turn. Advance to the climb only on the correct tread.
        if (climbing && mLandRoute && mTimeSinceMove > 0.25f
            && std::abs(nodes.front().z() - playerPos.z()) < Constants::sStepSizeUp)
        {
            const auto surface = walkSurface(*world, player);
            const float reach = std::max(surface.mHalf.x(), surface.mHalf.y()) * 0.75f;
            if (horizDistTo(nodes.front()) < reach && surface.step(playerPos, nodes.front(), false))
                tolerance = reach;
        }
        mPathFinder.update(
            playerPos, tolerance, closeApproach ? approachTolerance : kArrivalDistance, updateFlags, bounds, flags);

        // A path may end at a projected or partial destination. Verify
        // interaction from the player's actual position before announcing arrival.
        if (mPathFinder.checkPathCompleted())
        {
            // Progressive mode: completing the path just means we reached the
            // current carrot, not the goal. Push the carrot further (a re-path
            // will raycast again from our new position, and by now more cells
            // have streamed in). If the target has finally come within reach,
            // rebuildPath() will drop out of progressive mode on its own and the
            // arrival checks above will fire next frame. Only give up if even a
            // fresh path can't be built at all.
            if (mProgressive)
            {
                mTimeSinceRepath = 0.0f;
                if (!rebuildPath())
                {
                    announceStoppedShort(player, targetPos, horizDistTo(targetPos));
                    cancel();
                    return;
                }
                return;
            }

            const float reachDist = world->getMaxActivationDistance();
            const float trueDist = horizDistTo(targetPos);
            // Waypoints use distance alone. For objects and actors check the
            // actual interaction from here, including walls and floor separation.
            const bool reachOk = mHasPtrTarget
                ? Scanner::isWithinActivationReach(mTarget)
                : reachedWalkPoint(mWaypointKind, playerPos, targetPos, mEffectiveTarget, arrivalDist, reachDist);
            if (reachOk)
            {
                // The SECOND arrival site (the route ran short but we are close
                // enough anyway). It must latch and honour silent arrival exactly
                // like the primary one, or a chained road leg that finishes here
                // would both announce itself and silently end the whole route.
                mArrivedCleanly = true;
                if (!mSilentArrival)
                    speakQueued("Arrived at " + mTargetName + ".");
                cancel();
                return;
            }

            // Some targets sit just beyond the mesh edge on a walkable floor.
            // Try the final segment once, checking support and clearance.
            // Aim at mEffectiveTarget (the destination SNAPPED to the nearest
            // walkable navmesh point), NOT the raw target origin. This matters
            // for objects whose reference origin is buried inside geometry -- an
            // Ashlander yurt's load door pivots at the CENTRE of the tent dome,
            // several metres up inside the shell, with a perfectly walkable spot
            // right in front of the flap that snapping finds. Bee-lining at the
            // buried origin marched the player into the tent wall and wedged them
            // ~4 m out (orbiting in stuck-recovery forever); bee-lining at the
            // snapped spot walks them onto the reachable flap, from where the door
            // is within activation range and arrival fires. When snapping found
            // nothing (mEffectiveTarget == rawEnd) this is identical to before.
            constexpr float kMaxFinalApproach = 700.0f; // ~10 m
            if (retryPartialWalk(player.isInCell() && player.getCell()->isExterior(), mFinalApproach, trueDist,
                    mPartialRetries))
            {
                // A streaming tile boundary can temporarily end a valid route.
                ++mPartialRetries;
                mPartialWait = 2.f;
                mTimeSinceMove = mTimeSinceProgress = mTimeInOscBubble = 0.f;
                return;
            }
            const auto& finalPoint = exact ? targetPos : mEffectiveTarget;
            if (!mFinalApproach && trueDist <= kMaxFinalApproach
                && (!mLandRoute || walkSurface(*world, player).connects(playerPos, finalPoint)))
            {
                mFinalApproach = true;
                mPathFinder.clearPath();
                // For an exact target the snapped spot is the shaft's
                // RIM, which is where we already are -- bee-lining at it would
                // travel nowhere and immediately wedge. The last stretch onto
                // the axis is a short walk across open floor, so aim at the
                // true target instead.
                mPathFinder.buildStraightPath(finalPoint);
                // Fresh progress budget for the straight-line leg.
                mBestDistToGoal = std::numeric_limits<float>::max();
                mBestPathRemaining = std::numeric_limits<float>::max();
                mTimeSinceProgress = 0.0f;
                mTimeSinceMove = 0.0f;
                mRecoveryAttempts = 0;
                // Fall through to steering this frame.
            }
            else
            {
                announceStoppedShort(player, targetPos, trueDist);
                // The navmesh route completed but the target is out of reach --
                // classically because it sits in a vertical gap the mesh can't
                // model (a lever/hatch several metres above or below the walkable
                // floor, e.g. a modded hidden dungeon entrance). This is exactly
                // the case the teleport escape hatch (Ctrl+Shift+Enter) exists
                // for; announceStoppedShort has just told the player how far off
                // it is, so they can decide to blink the gap.
                cancel();
                return;
            }
        }

        if (!mPathFinder.isPathConstructed())
        {
            // Path exhausted but we did not hit the arrival threshold;
            // try one more rebuild before declaring failure.
            if (!rebuildPath())
            {
                MWGui::A11y::say(routeFailure(mTargetName));
                cancel();
                return;
            }
        }

        // Steer toward the next waypoint. Yaw is fed in as a delta to
        // mYawChange because controls.mYawChange is what the player-input
        // Lua script applies each frame; writing to MovementSettings
        // directly would be clobbered when that script next runs.
        if (mPathFinder.getPath().empty())
            return;
        float desiredYaw
            = mPathFinder.getZAngleToNext(playerPos.x(), playerPos.y());
        float currentYaw = player.getRefData().getPosition().rot[2];
        float yawDelta = desiredYaw - currentYaw;
        // Wrap to [-PI, PI].
        constexpr float kPi = 3.14159265358979323846f;
        while (yawDelta > kPi)
            yawDelta -= 2.0f * kPi;
        while (yawDelta < -kPi)
            yawDelta += 2.0f * kPi;

        const float yawErr = yawDelta; // [a11y] temporary: true steer error pre-clamp

        // Apply only a fraction per frame so we don't snap.
        const float kTurnSpeed = 6.0f; // rad/s
        float maxTurn = kTurnSpeed * dt;
        if (yawDelta > maxTurn)
            yawDelta = maxTurn;
        else if (yawDelta < -maxTurn)
            yawDelta = -maxTurn;

        // [a11y] STAIR-FOLLOW DIAGNOSTIC (debug-gated via kLogStairDiag, OFF by
        // default; throttled ~5x/sec when on). The repath log shows position over
        // time but not WHY the steer fails on stairs; this logs, per frame: the
        // actual move speed (sliding vs truly stuck), the next waypoint and its
        // height delta (steering UP the stairs or ACROSS them?), the steer angle,
        // goal/route progress, recovery state, and the stable-path / oscillation
        // state. Kept (gated) rather than removed so steering regressions can be
        // re-diagnosed instantly -- flip kLogStairDiag to true and rebuild.
        if (kLogStairDiag)
            mStairDiagTimer += dt;
        if (kLogStairDiag && mStairDiagTimer >= 0.2f)
        {
            mStairDiagTimer = 0.0f;
            osg::Vec3f wp = targetPos;
            if (!mPathFinder.getPath().empty())
                wp = mPathFinder.getPath().front();
            constexpr float kRad2Deg = 57.2957795f;

            // Forward geometry probe (temporary): cast horizontal rays straight
            // AHEAD (along the current facing) at several heights above the feet,
            // to measure the shape of whatever the walker is wedged against. A low
            // hit that clears higher up = a step/riser (its height ~ the lowest
            // clear band); hits at every height = a full wall. This distinguishes
            // "tall single step we might hop" from "unjumpable wall" for an
            // elevated-door approach. fwd = unit heading vector (yaw 0 = +Y, +X at
            // 90deg). Each value = distance to first hit in units, or -1 if clear.
            const float cy = player.getRefData().getPosition().rot[2];
            const osg::Vec3f fwd(std::sin(cy), std::cos(cy), 0.0f);
            float hitAtFeet = -1.0f, hitAtKnee = -1.0f, hitAtWaist = -1.0f, hitAtHead = -1.0f;
            if (const auto* rc = world->getRayCasting())
            {
                const float heights[4] = { 8.0f, 40.0f, 80.0f, 120.0f };
                float* outs[4] = { &hitAtFeet, &hitAtKnee, &hitAtWaist, &hitAtHead };
                for (int i = 0; i < 4; ++i)
                {
                    const osg::Vec3f from = playerPos + osg::Vec3f(0.0f, 0.0f, heights[i]);
                    const osg::Vec3f to = from + fwd * 80.0f;
                    const auto r = rc->castRay(from, to, { player }, {},
                        MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
                            | MWPhysics::CollisionType_Door);
                    if (r.mHit)
                        *outs[i] = (r.mHitPos - from).length();
                }
            }

            Log(Debug::Warning) << "[a11y] autowalk stairdiag: pos=(" << playerPos.x() << "," << playerPos.y() << ","
                                << playerPos.z() << ") speed=" << speed << " horizDist=" << horizDist
                                << " bestDist=" << mBestDistToGoal << " pathRem=" << pathRemaining
                                << " bestPathRem=" << mBestPathRemaining << " wp=(" << wp.x() << "," << wp.y() << ","
                                << wp.z() << ") wpDz=" << (wp.z() - playerPos.z()) << " pathSize="
                                << mPathFinder.getPathSize() << " yawErrDeg=" << (yawErr * kRad2Deg)
                                << " fwdFeet=" << hitAtFeet << " fwdKnee=" << hitAtKnee
                                << " fwdWaist=" << hitAtWaist << " fwdHead=" << hitAtHead
                                << " tSinceMove=" << mTimeSinceMove << " tSinceProg=" << mTimeSinceProgress
                                << " recovTimer=" << mRecoveryTimer << " recovAtt=" << mRecoveryAttempts
                                << " final=" << mFinalApproach << " prog=" << mProgressive
                                << " stable=" << mStablePath << " oscT=" << mTimeInOscBubble;
        }

        auto* controls
            = MWBase::Environment::get().getLuaManager()->getActorControls(player);
        if (!controls)
        {
            cancel();
            return;
        }

        // --- Flying: follow the navmesh route in 3D, with a VERTICAL-FIRST climb
        // for targets high overhead --------------------------------------------
        //
        // While airborne (Levitation, a flying creature form), the plain ground
        // walker fails: it only steers yaw, so it flies dead-level into arches and
        // never climbs to a raised target. The base behaviour reuses the navmesh
        // pathfinder wholesale -- it already solves 3D mazes like the Vivec Puzzle
        // Canal, where you must route AROUND walls, not climb over them -- and only
        // changes HOW we follow it: aim the player's absolute orientation (yaw AND
        // pitch, via rotateObject as lock-on uses) at the next waypoint and push
        // forward. The engine's flight velocity = orientation * forward then
        // carries us up/down along the route's elevation profile.
        //
        // But the navmesh only covers the GROUND, so for a target sitting high on a
        // raised dais (Divayth Fyr atop his tower core, a shrine on a ledge) every
        // waypoint is at floor level: following them skims the player along the
        // ground to the base of the structure, then the route runs out and a
        // bee-line aims up at the target -- from DIRECTLY UNDER the dais lip, where
        // solid geometry overhead blocks any rise and the player just wedges. The
        // fix is to gain altitude EARLY, out in the open where there's headroom,
        // then cruise in level above the lip: when the target is well above us and
        // a straight-up raycast shows real clearance overhead, override pitch to
        // climb steeply instead of tracking the ground waypoints. The climb angle
        // eases as we near the target's height (proportional, so we settle at the
        // right altitude instead of overshooting), and once we're level with or
        // above the target the override releases and normal waypoint-following
        // flies us in. If we're boxed in with no headroom (genuinely under an
        // overhang) the override never engages, the route runs out, and stuck
        // detection arms the teleport escape hatch -- the honest fallback.
        //
        // All the maze-solving, stuck-detection, recovery, door-opening, repath and
        // arrival logic above is shared with walking.
        if (world->isFlying(player))
        {
            const float flyYaw = mPathFinder.getZAngleToNext(playerPos.x(), playerPos.y());
            const float flyPitch = mPathFinder.getXAngleToNext(playerPos.x(), playerPos.y(), playerPos.z());

            // Headroom: distance to the first ceiling straight above the head, or a
            // large sentinel if clear to the probe end. One cheap raycast/frame.
            float headClear = 1.0e9f;
            if (const auto* rc = world->getRayCasting())
            {
                const osg::Vec3f head = playerPos + osg::Vec3f(0.0f, 0.0f, kFlyHeadProbeStart);
                const osg::Vec3f up = head + osg::Vec3f(0.0f, 0.0f, kFlyHeadProbeLen);
                const auto r = rc->castRay(head, up, { player }, {},
                    MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
                        | MWPhysics::CollisionType_Door);
                if (r.mHit)
                    headClear = (r.mHitPos - head).length();
            }

            // Vertical-first climb: engage when the target is meaningfully above us
            // AND there is room to rise into. Climb angle is proportional to the
            // remaining height gap so it steepens when far below and eases toward
            // level as we approach target height -- this prevents overshoot and
            // hands back to waypoint-following smoothly once we're level.
            const float vGap = targetPos.z() - playerPos.z();
            const bool verticalClimb = (vGap > kFlyClimbGap && headClear > kFlyMinHeadClear);
            float useFlyPitch = flyPitch;
            float useFlyYaw = flyYaw;
            if (verticalClimb)
            {
                // Map the height gap onto a climb angle: kFlyClimbGap -> gentle,
                // kFlyClimbFullGap and beyond -> near-straight-up (capped so we keep
                // a little forward bias and never stall exactly vertical). Negative
                // pitch aims up.
                const float t = std::clamp((vGap - kFlyClimbGap) / (kFlyClimbFullGap - kFlyClimbGap), 0.0f, 1.0f);
                useFlyPitch = -(kFlyClimbMinPitch + t * (kFlyClimbMaxPitch - kFlyClimbMinPitch));
            }
            else if (-vGap > kFlyDescendGap)
            {
                // --- SHAFT-SEEKING DESCENT (mirror of the climb) ---------------
                // Target is well BELOW us. If the floor right here is already open
                // (we're over the shaft / off a ledge) just pitch down and ride it.
                // Otherwise hunt for the nearest opening on the target's side and
                // steer at it; once we're over it, the open-floor test below takes
                // over and we drop through. If no opening exists we leave pitch
                // alone: normal waypoint-following continues (stairs/ramps may still
                // get us there) and, failing that, stuck detection reports honestly
                // rather than us silently grinding into the floor.
                const float dropHere = probeDropClearance(player, playerPos);
                if (dropHere >= kFlyMinDropClear)
                {
                    mSeekingShaft = false;
                    const float t
                        = std::clamp((-vGap - kFlyDescendGap) / (kFlyDescendFullGap - kFlyDescendGap), 0.0f, 1.0f);
                    useFlyPitch = kFlyDescendMinPitch + t * (kFlyDescendMaxPitch - kFlyDescendMinPitch);
                }
                else
                {
                    // Standing on solid floor above the target: find/steer to a hole.
                    mShaftSearchTimer -= dt;
                    if (!mSeekingShaft && mShaftSearchTimer <= 0.0f)
                    {
                        mShaftSearchTimer = kFlyShaftSearchInterval;
                        // PREFER THE BUILDING'S OWN SHAFT. The ring probe below only
                        // reaches kFlyShaftRadius3 (330 units), but a tower's shaft
                        // is routinely further than that from where you stand -- in
                        // Tel Uvirith's throne room it measures ~406 units, so the
                        // probe was groping just short of it and the descent failed
                        // every time from up there. The architecture tells us the
                        // axis outright, at any distance, so try it first and keep
                        // the blind probe as the fallback for buildings whose shaft
                        // we don't recognise (it also handles plain ledges/voids,
                        // which aren't shafts at all).
                        bool haveSpot = false;
                        const VerticalShaft* shaft
                            = kUseArchitectureShaft ? shaftForJourney(player, playerPos, targetPos) : nullptr;
                        if (kLogShaftDiag)
                        {
                            Log(Debug::Warning)
                                << "[a11y] shaftdiag: archShaft=" << (kUseArchitectureShaft ? 1 : 0)
                                << " cellShafts=" << mShaftCache.size() << " pos=(" << playerPos.x() << ","
                                << playerPos.y() << "," << playerPos.z() << ")"
                                << " targetZ=" << targetPos.z() << " vGap=" << vGap << " dropHere=" << dropHere
                                << " picked=" << (shaft ? 1 : 0);
                            if (shaft)
                                Log(Debug::Warning)
                                    << "[a11y] shaftdiag: shaftAxis=(" << shaft->mX << "," << shaft->mY << ")"
                                    << " bottom=" << shaft->mBottom << " top=" << shaft->mTop
                                    << " pieces=" << shaft->mPieceCount << " openings=" << shaft->mOpenings.size()
                                    << " horizDistToAxis="
                                    << std::sqrt((shaft->mX - playerPos.x()) * (shaft->mX - playerPos.x())
                                        + (shaft->mY - playerPos.y()) * (shaft->mY - playerPos.y()));
                        }
                        if (shaft)
                        {
                            // A Telvanni shaft is not always open: the stronghold kit
                            // runs a rideable elevator platform up the same column, and
                            // a platform parked on another floor seals it. Grinding into
                            // its underside gives a speech-only player nothing at all to
                            // go on, so check before committing and say so instead.
                            const ShaftObstruction blockage
                                = probeShaftObstruction(player, *shaft, playerPos.z(), targetPos.z());
                            if (kLogShaftDiag)
                                Log(Debug::Warning)
                                    << "[a11y] shaftdiag: blockHit=" << (blockage.mZ != 0.f ? 1 : 0)
                                    << " blocked=" << (blockage.mBlocked ? 1 : 0) << " blockZ=" << blockage.mZ
                                    << " playerZ=" << playerPos.z() << " targetZ=" << targetPos.z();
                            if (blockage.mBlocked)
                            {
                                if (!mReportedShaftBlocked)
                                {
                                    mReportedShaftBlocked = true;
                                    announceShaftBlocked(playerPos.z(), blockage.mZ);
                                }
                                // Don't steer into it. Leave pitch alone so ordinary
                                // waypoint following still gets a chance, and stuck
                                // detection can report honestly if it doesn't.
                            }
                            else
                            {
                                mShaftSpot = osg::Vec3f(shaft->mX, shaft->mY, playerPos.z());
                                haveSpot = true;
                            }
                        }
                        osg::Vec3f spot;
                        const bool probeFound
                            = !haveSpot && findDescentOpening(player, playerPos, targetPos, spot);
                        if (probeFound)
                        {
                            mShaftSpot = spot;
                            haveSpot = true;
                        }
                        if (haveSpot)
                            mSeekingShaft = true;
                        if (kLogShaftDiag)
                            Log(Debug::Warning)
                                << "[a11y] shaftdiag: chose=" << (!haveSpot ? "nothing" : (shaft ? "arch" : "probe"))
                                << " probeFound=" << (probeFound ? 1 : 0) << " spot=(" << mShaftSpot.x() << ","
                                << mShaftSpot.y() << ")"
                                << " spotDist="
                                << std::sqrt((mShaftSpot.x() - playerPos.x()) * (mShaftSpot.x() - playerPos.x())
                                    + (mShaftSpot.y() - playerPos.y()) * (mShaftSpot.y() - playerPos.y()));
                    }
                    if (mSeekingShaft)
                    {
                        const osg::Vec3f toShaft = mShaftSpot - playerPos;
                        const float shaftDist = std::sqrt(toShaft.x() * toShaft.x() + toShaft.y() * toShaft.y());
                        if (shaftDist <= kFlyShaftArriveDist)
                        {
                            // Over the opening: stop steering, start dropping. Next
                            // frame the open-floor branch above takes it from here.
                            mSeekingShaft = false;
                            useFlyPitch = kFlyDescendMinPitch;
                        }
                        else
                        {
                            // Fly level toward the opening (no pitch) so we clear the
                            // platform we're standing on instead of nosing into it.
                            useFlyYaw = std::atan2(toShaft.x(), toShaft.y());
                            useFlyPitch = 0.0f;
                        }
                    }
                }
            }
            else
            {
                mSeekingShaft = false;
            }

            if (kLogStairDiag)
            {
                mStairDiagTimer += dt;
                if (mStairDiagTimer >= 0.2f)
                {
                    mStairDiagTimer = 0.0f;
                    osg::Vec3f wp = targetPos;
                    if (!mPathFinder.getPath().empty())
                        wp = mPathFinder.getPath().front();
                    constexpr float kRad2Deg = 57.2957795f;
                    Log(Debug::Warning)
                        << "[a11y] autowalk flydiag: pos=(" << playerPos.x() << "," << playerPos.y() << ","
                        << playerPos.z() << ") vertGap=" << vGap << " horizDist=" << horizDist
                        << " flyPitchDeg=" << (flyPitch * kRad2Deg) << " useFlyPitchDeg=" << (useFlyPitch * kRad2Deg)
                        << " climb=" << verticalClimb << " onGround=" << world->isOnGround(player)
                        << " headClear=" << headClear << " speed=" << speed
                        << " seekShaft=" << mSeekingShaft
                        << " shaftSpot=(" << mShaftSpot.x() << "," << mShaftSpot.y() << ")"
                        << " knownShafts=" << mShaftCache.size()
                        << " dropHere=" << probeDropClearance(player, playerPos);
                }
            }

            world->rotateObject(player, osg::Vec3f(useFlyPitch, 0.0f, useFlyYaw), MWBase::RotationFlag_none);

            controls->mMovement = 1.0f; // full forward, along the new facing
            controls->mSideMovement = 0.0f;
            controls->mYawChange = 0.0f; // orientation set absolutely above
            controls->mPitchChange = 0.0f;
            controls->mJump = false;
            controls->mRun = true;
            controls->mChanged = true;
            return;
        }

        // Moving at full speed during a hairpin can cross the edge before the
        // player has turned, particularly on narrow ramps and with speed effects.
        if (deliberateSwim)
        {
            const auto delta = mPathFinder.getPath().front() - playerPos;
            const float pitch = -std::atan2(delta.z(), std::hypot(delta.x(), delta.y()));
            world->rotateObject(player, osg::Vec3f(pitch, 0.f, currentYaw), MWBase::RotationFlag_none);
        }
        controls->mMovement = std::abs(yawErr) < 0.3f ? 1.f : 0.f;
        // Turning in place is deliberate. Counting it as a stall can drop
        // the clearance check at a doorway before the first forward step.
        if (mLandRoute && controls->mMovement == 0.f)
            mTimeSinceMove = 0.f;
        controls->mSideMovement = 0.0f;
        controls->mYawChange = yawDelta;
        controls->mPitchChange = 0.0f;
        controls->mJump = false;
        // DELIBERATELY NOT SET: leave mRun exactly as the player's own controls
        // left it, so auto-walk travels at whatever speed manual movement would.
        //
        // omw/input/playercontrols.lua computes
        //     run = (Run action held) ~= alwaysRun
        // and writes it to these same controls every frame from its onFrame.
        // Lua's synchronizedUpdate runs BEFORE Scanner::onFrame (see engine.cpp),
        // so by the time we get here the correct value is already in place and
        // the honest thing to do is not clobber it. mwmechanics/actors.cpp only
        // copies the engine's own run flag back into mRun for NON-player actors,
        // so nothing else overwrites it for us.
        //
        // Writing `true` here (as this did until 2026-09-14) forced running and
        // silently overrode both the Run key and the "always run" setting.
        //
        // The stuck/recovery manoeuvres below and the step run-up DO still force
        // running on purpose: they are physics escapes tuned by hand at run speed,
        // where momentum is the point. The stall detectors are safe at walk speed
        // because they are distance- and event-based, not rate-based
        // (kMinMoveSpeed is 30 u/s against a 100-200 u/s walk, and progress is
        // measured in 8-unit events rather than per-frame travel).
        controls->mChanged = true;
    }
}
