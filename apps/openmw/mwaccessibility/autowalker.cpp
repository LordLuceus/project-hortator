#include "autowalker.hpp"
#include "walkreachability.hpp"
#include "walktarget.hpp"

#include <cmath>
#include <cstdio>
#include <deque>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include <components/accessibility/accessibilitymanager.hpp>
#include <components/debug/debuglog.hpp>
#include <components/detournavigator/agentbounds.hpp>
#include <components/detournavigator/flags.hpp>
#include <components/detournavigator/areatype.hpp>
#include <components/detournavigator/navigatorutils.hpp>
#include <components/detournavigator/stats.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadmgef.hpp>
#include <components/esm3/loadskil.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/luamanager.hpp"
#include "../mwbase/mechanicsmanager.hpp"
#include "../mwbase/world.hpp"
#include "../mwgui/accessibility/speech.hpp"

#include "../mwmechanics/creaturestats.hpp"
#include "../mwmechanics/movement.hpp"
#include "../mwmechanics/pathfinding.hpp"
#include "../mwmechanics/pathgrid.hpp"

#include "../mwphysics/collisiontype.hpp"
#include "../mwphysics/raycasting.hpp"

#include <components/esm3/loadpgrd.hpp>

#include "../mwworld/cellref.hpp"
#include "../mwworld/cellstore.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/esmstore.hpp"
#include "../mwworld/player.hpp"
#include "../mwworld/ptr.hpp"
#include "../mwworld/refdata.hpp"
#include "../mwworld/worldmodel.hpp"

#include "scanner.hpp"

namespace
{
    // Arrival is measured as horizontal distance to the target. The
    // engine's iMaxActivateDist is ~192 units (within which the player
    // can activate an object), but for "auto-walk arrived" we want to
    // be obviously close -- about an arm's reach. 48 units (~ half a
    // metre in MW scale) means the player is essentially standing on
    // top of the target.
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
    // kPathgridFallbackShortfall: how far short (horizontally) the navmesh route
    // must end before we bother consulting the pathgrid. Comfortably above the
    // arrival distance and normal off-mesh snap gaps so we DON'T disturb the many
    // legit partial routes (e.g. a door up on a raised terrace we can reach the
    // foot of) that the navmesh handles fine -- those keep their navmesh route.
    constexpr float kPathgridFallbackShortfall = 160.0f;
    // kPathgridFallbackImprovement: only ADOPT the pathgrid route if it ends at
    // least this much closer to the target than the navmesh route did. Protects
    // against swapping a decent navmesh stub for an equally-short (or worse)
    // pathgrid one in cells where the pathgrid also can't reach.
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

    // Stuck-recovery tuning. Rather than abort the moment we detect we're
    // wedged, we try a few short "wiggle" manoeuvres first: jump while
    // sidestepping (alternating left/right each attempt), which frees the
    // collision capsule from the small lips, door frames, and stair edges that
    // cause most snags. Only after kMaxRecoveryAttempts fail do we give up.
    constexpr float kRecoveryDuration = 0.6f; // seconds per wiggle
    // Raised from 3: a single NPC blocking a narrow doorway often takes several
    // sidesteps to get around (and the NPC may itself be shuffling), so we give
    // the stronger, direction-aware wiggle more chances before declaring defeat.
    constexpr int kMaxRecoveryAttempts = 6;

    // Step-charge tuning. The navmesh (Recast) treats a step as walkable if it's
    // within its climb hack, but the physics stepper only auto-lifts the actor
    // over risers up to sStepSizeUp (34 units). A step between ~34 and a mountable
    // height therefore routes fine yet physically stops the walker dead from a
    // standstill: heading is dead-on, thrust is full, but z never rises (seen at a
    // raised Wolverine Hall door, wpDz ~137 up a short flight, wedged at the base).
    // Neither the sideways recovery wiggle (slides ALONG the step) NOR a jump in
    // place (pogos -- clearing a step needs horizontal MOMENTUM, not just height)
    // fixes it. What works, proven by hand, is a running start: back off a few
    // metres, then charge. We detect the signature with a forward raycast probe (a
    // hit near the feet that CLEARS at knee height = a surmountable step ahead)
    // plus near-zero speed and an above-us waypoint, then run the back-off/charge
    // maneuver below. It fires BEFORE the stuck-timeout so a flight of steps is
    // taken with a run-up rather than after a wedge.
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
    // Charge: sprint forward until we've climbed clear of the step (z gain) or the
    // timeout trips (then we re-evaluate: still wedged => another attempt).
    constexpr float kStepChargeRiseDone = 45.0f; // z gain that counts as "mounted"
    constexpr float kStepChargeTimeout = 2.0f; // seconds max charging
    constexpr float kStepHopCooldown = 0.4f; // min seconds between contact-hops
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

    DetourNavigator::Flags playerNavigatorFlags()
    {
        // The player is treated as a walker that can swim and open
        // doors. Including Flag_usePathgrid lets the pathfinder fall
        // back to ESM3 pathgrid nodes in interiors where navmesh
        // coverage may be incomplete (which is exactly the Census
        // Office / Seyda Neen prison ship case).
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
        mExactArrival = false; // object targets always accept the snapped proxy
        // Clear the arrival latch and any silent-arrival request from the
        // previous walk. Done at START, deliberately NOT in resetProgress():
        // cancel() calls resetProgress(), and arrival calls cancel(), so
        // clearing it there wiped the very flag arrival had just set -- a
        // chained road walk then saw "did not arrive" and stopped after one leg.
        mArrivedCleanly = false;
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

    bool AutoWalker::start(const osg::Vec3f& target, const std::string& name, bool exactArrival)
    {
        mTarget = MWWorld::Ptr();
        mTargetPos = target;
        mHasPtrTarget = false;
        mExactArrival = exactArrival;
        // See the Ptr overload: cleared at start, not in resetProgress().
        mArrivedCleanly = false;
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

        // Hit-test ONLY actors here: we specifically want to know whether a
        // person is the blocker (vs a wall we genuinely can't pass), since only
        // then is "ask them to move" the right message.
        const std::vector<MWWorld::ConstPtr> ignore{ player };
        const MWPhysics::RayCastingResult res
            = rayCasting->castRay(chest, to, ignore, {}, MWPhysics::CollisionType_Actor);
        if (res.mHit && !res.mHitObject.isEmpty() && res.mHitObject.getClass().isActor())
            return res.mHitObject;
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

    void AutoWalker::resetProgress()
    {
        mFinalApproach = false;
        mTimeSinceRepath = 0.0f;
        mPartialWait = mDoorWait = 0.f;
        mBypass.clear();
        mPartialRetries = 0;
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
        mTimeInOscBubble = 0.0f;
        mTimeSinceMove = 0.0f;
        mRecoveryTimer = 0.0f;
        mRecoveryAttempts = 0;
        mRecoveryDir = 1.0f;
        mDoorBackoffTimer = 0.0f;
        mStepChargePhase = StepCharge::None;
        mStepChargeTimer = 0.0f;
        mStepChargeAttempts = 0;
        mStepHopCooldown = 0.0f;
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
        mSafeTrail.clear();
        mWalkClock = 0.0f;
        mHasPrevZ = false;
        mFallTime = 0.0f;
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
        mExactArrival = false;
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
        DetourNavigator::Flags flags = playerNavigatorFlags();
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
        if (navigator && horizToTarget > kProgressiveDistance)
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
                    mPathFinder.buildPath(player, start, *carrot, MWMechanics::PathgridGraph::sEmpty, bounds, flags,
                        costs, /*endTolerance=*/kArrivalDistance, MWMechanics::PathType::Partial);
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
            const osg::Vec3f searchHalfExtents(kNavMeshSnapRadius, kNavMeshSnapRadius, kNavMeshSnapRadius);
            const std::optional<osg::Vec3f> snapped = DetourNavigator::findNearestNavMeshPosition(
                *navigator, bounds, rawEnd, searchHalfExtents, flags);
            if (snapped.has_value())
            {
                end = *snapped;
                snappedOk = true;
            }
        }
        mEffectiveTarget = end;

        mPathFinder.clearPath();
        // Build the navmesh path with PathType::Partial. This is crucial for
        // targets that aren't fully reachable -- e.g. a door up on a raised
        // terrace, where Detour can route you up the stairs to the building but
        // not onto the door's exact (often off-mesh, elevated) position. With
        // PathType::Full the engine DISCARDS such a partial route entirely and
        // we fall back to a straight line that just walks the player into the
        // wall below the target. Partial accepts the route as far as the
        // navmesh reaches; we then close the final gap via the arrival /
        // vertical-gap checks in onFrame. buildPath still falls back to the
        // pathgrid, then to a straight line, if no navmesh path exists at all.
        mPathFinder.buildPath(player, start, end,
            MWMechanics::PathgridGraph::sEmpty, bounds, flags, costs,
            /*endTolerance=*/kArrivalDistance,
            MWMechanics::PathType::Partial);

        const bool navPathOk = mPathFinder.isPathConstructed();
        if (navPathOk && player.isInCell() && !player.getCell()->isExterior()
            && std::abs(start.z() - end.z()) > kVerticalGapNotable)
            mStablePath = true;

        // How far short of the true target does the navmesh route end? A large
        // value means the route stopped well before the goal -- typically the lip
        // of a navmesh island in a multi-level interior (steep Dwemer stairs that
        // Recast won't connect), where a hand-authored pathgrid does cross.
        auto horizShortfall = [&](const osg::Vec3f& pathEnd) {
            return std::sqrt((rawEnd.x() - pathEnd.x()) * (rawEnd.x() - pathEnd.x())
                + (rawEnd.y() - pathEnd.y()) * (rawEnd.y() - pathEnd.y()));
        };
        const float navShortfall = navPathOk && !mPathFinder.getPath().empty()
            ? horizShortfall(mPathFinder.getPath().back())
            : std::numeric_limits<float>::max();

        // A complete path can still depend on a door we cannot open or an
        // authored connection too narrow for the player. Preserve existing
        // fallbacks for partial paths and targets far off the navigation mesh.
        const bool npc = mHasPtrTarget && mTarget.getClass().isNpc();
        if ((initial || mConversationApproach) && snappedOk && !mPathFinder.getPath().empty() && player.isInCell()
            && player.getCell()->getCell() && !player.getCell()->getCell()->isExterior()
            && !world->isFlying(player) && !world->isSwimming(player)
            && (mPathFinder.getPath().back() - end).length() < 1.f
            && (rawEnd - end).length() < kVerticalGapNotable
            && (npc || (start - rawEnd).length() > kArrivalDistance)
            && (isWalkRouteBlocked(*world, player, mTarget, bounds, flags, mPathFinder.getPath(), mBlockage)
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
                    const auto spot
                        = DetourNavigator::findNearestNavMeshPosition(*navigator, bounds, probe, extent, walk);
                    if (!spot)
                        continue;
                    MWMechanics::PathFinder approach;
                    approach.buildPathByNavMesh(
                        player, start, *spot, bounds, walk, costs, 0.f, MWMechanics::PathType::Full);
                    const auto& path = approach.getPath();
                    if (path.empty() || (path.back() - *spot).length() > 1.f
                        || Scanner::activationReach(mTarget, path.back()) != Scanner::ActivationReach::Clear)
                        continue;
                    mEffectiveTarget = path.back();
                    mPathFinder = std::move(approach);
                    mBlockage = {};
                    mStablePath = true;
                    warnRouteHazards();
                    return true;
                }
                if (mBlockage.mType == WalkBlockage::Type::None)
                {
                    mConversationApproach = false;
                    return true;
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
        mConversationApproach = false;

        // PATHGRID FALLBACK: when the navmesh route falls well short, try to reach
        // the target via the cell's hand-authored pathgrid instead. Built with
        // PathType::Full so a partial navmesh result is discarded and PathFinder's
        // built-in pathgrid fallback (which only runs when the navmesh path is
        // empty) actually fires. We adopt it only if it ends meaningfully closer,
        // so legit partial navmesh routes (e.g. the foot of a terrace door we can
        // reach) are left untouched.
        bool usedPathgrid = false;
        float pgShortfall = -1.0f;
        if (navShortfall > kPathgridFallbackShortfall)
        {
            MWBase::World* w = MWBase::Environment::get().getWorld();
            const ESM::Pathgrid* pathgrid = w && player.getCell() && player.getCell()->getCell()
                ? w->getStore().get<ESM::Pathgrid>().search(*player.getCell()->getCell())
                : nullptr;
            if (pathgrid && !pathgrid->mPoints.empty())
            {
                const MWMechanics::PathgridGraph graph(*pathgrid);
                MWMechanics::PathFinder pg;
                pg.buildPath(player, start, end, graph, bounds, flags, costs,
                    /*endTolerance=*/kArrivalDistance, MWMechanics::PathType::Full);
                if (pg.isPathConstructed() && !pg.getPath().empty())
                {
                    pgShortfall = horizShortfall(pg.getPath().back());
                    if (pgShortfall < navShortfall - kPathgridFallbackImprovement)
                    {
                        // A pathgrid turn can sit on the very edge of a ramp.
                        // Extend only over supported ground with room to pass.
                        const auto& points = pg.getPath();
                        const auto* physics = world->getRayCasting();
                        const auto half = world->getHalfExtents(player);
                        const float radius = std::max(half.x(), half.y());
                        const int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_Door;
                        mPathFinder.clearPath();
                        for (std::size_t i = 0; i < points.size(); ++i)
                        {
                            auto point = points[i];
                            if (physics && i > 0 && i + 1 < points.size())
                            {
                                const auto offset = uphillTurnOffset(points[i - 1], point, points[i + 1], radius);
                                if (offset.length2() > 0.f)
                                {
                                    const auto ahead = point + offset;
                                    const osg::Vec3f up(0, 0, half.z() + radius);
                                    const auto floor = physics->castRay(ahead + up, ahead - osg::Vec3f(0, 0, 12), mask);
                                    if (floor.mHit && floor.mHitNormal.z() > 0.65f
                                        && floor.mHitPos.z() < points[i + 1].z()
                                        && !physics->castSphere(point + up, ahead + up, radius, mask).mHit)
                                        point = floor.mHitPos;
                                }
                            }
                            mPathFinder.addPointToPath(point);
                        }
                        usedPathgrid = true;
                        // Coarse hand-authored nodes can bridge gaps the navmesh
                        // would refuse, so arm fall-arrest for a pathgrid route.
                        mFallArrestEnabled = true;
                        // Coarse hand-authored route: follow it as-is. Rebuilding
                        // it every second re-inserts nodes we just passed and, on
                        // steep stairs, flips the "next" waypoint back across us
                        // into a backstep oscillation -- so freeze periodic
                        // re-pathing while we ride this route.
                        mStablePath = true;
                    }
                }
            }
        }

        // Last resort: a straight-line path. Won't avoid obstacles but
        // gives the user *something* to aim at -- they'll hear "Cannot
        // reach" only when even straight-line fails.
        if (!mPathFinder.isPathConstructed())
        {
            if (mPartialRetries > 0)
                return false;
            mPathFinder.buildStraightPath(end);
            // A blind bee-line ignores all geometry and can run straight off a
            // ledge, so arm fall-arrest for this route.
            mFallArrestEnabled = true;
        }

        // Skip a coarse pathgrid point just behind us on a staircase without
        // dropping the turns of a route that doubles back on itself.
        while (mPathFinder.getPath().size() > 1)
        {
            const auto& path = mPathFinder.getPath();
            if (!passedWalkWaypoint(start, path[0], path[1], 2 * kWaypointTolerance))
                break;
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

        // Water surface height at a world point. Interiors use the player's
        // current cell (a route on the loaded mesh won't leave it); exteriors
        // resolve the cell the point falls in, since a long route crosses
        // several cells with different water levels (the sea vs an inland pool).
        // nullopt when that cell has no water at all.
        auto waterLevelAt = [&](const osg::Vec3f& p) -> std::optional<float> {
            if (!exterior)
            {
                if (!playerCell->hasWater())
                    return std::nullopt;
                return player.getCell()->getWaterLevel();
            }
            const ESM::ExteriorCellLocation loc
                = ESM::positionToExteriorCellLocation(p.x(), p.y(), worldspace);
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
        };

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
                if (const std::optional<float> level = waterLevelAt(sample))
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

    // An open leaf can still cover the approach to a corner. Find the nearest
    // parallel lane with room for the body, keeping the original route beyond it.
    bool AutoWalker::tryBypass(const MWWorld::Ptr& player, const osg::Vec3f& position)
    {
        if (mPathFinder.getPath().empty() || !player.isInCell() || player.getCell()->isExterior())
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
        const int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_Door;
        const osg::Vec3f up(0, 0, 40);
        const auto step = forward * std::min(distance, radius * 3);
        const auto clear = [&](const osg::Vec3f& from, const osg::Vec3f& delta) {
            return !physics->castSphere(from + up, from + up + delta, radius * 0.9f, mask).mHit;
        };
        const auto supported = [&](const osg::Vec3f& p) {
            const auto floor = physics->castRay(p + up, p - up, MWPhysics::CollisionType_World);
            return floor.mHit && floor.mHitNormal.z() > 0.7f && std::abs(floor.mHitPos.z() - p.z()) < 24.f;
        };
        // A sphere misses a box corner grazing the edge of a doorway.
        const auto laneClear = [&](const osg::Vec3f& p) {
            if (!clear(p, step))
                return false;
            for (float offset : { -radius, radius })
            {
                const auto edge = p + up + side * offset;
                if (physics->castRay(edge, edge + step, { player }, {}, mask | MWPhysics::CollisionType_Actor).mHit)
                    return false;
            }
            return true;
        };
        if (laneClear(position))
            return false;
        for (float scale : { 0.75f, -0.75f, 1.5f, -1.5f, 2.5f, -2.5f, 3.5f, -3.5f })
        {
            const auto shift = side * (scale * radius);
            const auto corner = position + shift;
            if (!supported(corner) || !supported(corner + step) || !clear(position, shift)
                || !laneClear(corner))
                continue;
            mBypass = { corner, corner + step };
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
                MWGui::A11y::say("#{Interface:AutoWalkJump}");
            }
        }
        if (mJumpStarted && remaining < -70.f && world->isOnGround(player)
            && std::abs(pos.z() - mBlockage.mCentre.z()) < 16.f)
        {
            resetProgress();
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

        osg::Vec3f playerPos = player.getRefData().getPosition().asVec3();
        osg::Vec3f targetPos = targetPosition();

        // A wandering NPC may leave the last accessible conversation spot.
        const auto refreshRoute = [this]() {
            if (rebuildPath() || !mUnreachable)
                return true;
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

        // Arrival check on horizontal distance (Z is allowed to differ
        // since players can't fly up to a ceiling hatch -- we treat
        // "directly below it" as arrived). We accept arrival at EITHER the true
        // target or the snapped navmesh goal (mEffectiveTarget), whichever the
        // player reaches first: when a door is embedded in a wall the true
        // position is unreachable, so "arrived" really means "standing on the
        // walkable spot in front of it".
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

        // Decide arrival for a candidate point. Horizontal proximity is always
        // required. For ACTOR targets we ALSO require vertical proximity: an NPC
        // on a balcony or upper floor sits almost directly above the spot below,
        // so the snapped navmesh proxy (mEffectiveTarget) lands on her level a
        // few metres up -- horizontally ~on top of us, which the old horizontal-
        // only test mistook for "arrived" while we stood 3-4 m below her, out of
        // interaction reach (the false-arrival bug). Non-actor targets keep the
        // horizontal-only rule on purpose: you legitimately "arrive" standing
        // directly below a ceiling hatch or a door embedded in a wall that you
        // can never share a position with.
        auto arrivedAt = [&](const osg::Vec3f& p) {
            if (horizDistTo(p) > arrivalDist)
                return false;
            if (targetIsActor && std::abs(p.z() - playerPos.z()) > kVerticalGapNotable)
                return false;
            return true;
        };

        // In progressive (cross-cell) mode mEffectiveTarget is a transient
        // carrot, not the goal, so arrival must be judged against the true
        // target only -- otherwise reaching the carrot would falsely announce
        // "arrived". In normal mode we accept arrival at either the true target
        // or its snapped navmesh proxy (a door embedded in a wall).
        // mExactArrival targets (levitation shafts) must reach the TRUE spot.
        // Their interior is an open hole, so it is never on the navmesh and
        // mEffectiveTarget is the shaft's rim -- accepting it would announce
        // "arrived" while the player stands beside the shaft, and levitating
        // from there just presses them into the ceiling. We still PATH to the
        // snapped rim (that part is correct: it's the walkable way in); we just
        // refuse to call the rim "arrived".
        bool arrived = arrivedAt(targetPos) || (!mProgressive && !mExactArrival && arrivedAt(mEffectiveTarget));

        // A nearby proxy can still be separated from an NPC by a solid wall.
        // Confirm reach from the actual player position before announcing arrival.
        if (arrived && mHasPtrTarget && !mTarget.isEmpty())
            arrived = Scanner::isWithinActivationReach(mTarget);

        if (arrived)
        {
            // Latch BEFORE cancel(): the flag is how a chaining caller (road
            // following) tells a finished leg from a walk the player stopped.
            mArrivedCleanly = true;
            if (!mSilentArrival)
                speakQueued("Arrived at " + mTargetName + ".");
            cancel();
            return;
        }
        // Distance remaining. For mExactArrival targets measure to the TRUE
        // spot only: taking the min with the snapped rim would report ~0 while
        // the player still has the last stretch onto the shaft axis to walk,
        // which both understates progress and would let no-progress detection
        // mistake "standing at the rim" for "as close as we can get".
        const float horizDist = (mProgressive || mExactArrival)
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
            mWalkClock += dt;

            // Several render frames may share one physics position.
            if (!onGround && !flying && (vertVel < 0.f || (vertVel == 0.f && mFallTime > 0.f)))
                mFallTime += dt;
            else
                mFallTime = 0.0f;

            if (onGround && !flying)
            {
                // Record this grounded position in the trail and drop entries older
                // than the window. We snap to the HIGHEST trail point on a catch, so
                // walking down the killer slope (every frame "grounded", but lower
                // each time) can't poison the snap target -- the crest stays the max.
                mSafeTrail.emplace_back(mWalkClock, playerPos);
                while (!mSafeTrail.empty() && mWalkClock - mSafeTrail.front().first > kSafeTrailWindow)
                    mSafeTrail.pop_front();
            }
            else if (mFallArrestEnabled && !flying && !mSafeTrail.empty() && mRecoveryTimer <= 0.0f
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

        // --- Hazard-arrest: don't auto-walk the player into a damage field ---
        //
        // Fall-arrest stops us walking off a fatal drop; this stops us walking
        // INTO a damaging surface -- lava above all (e.g. Shushishi's walk-in
        // lava pit guarding a levitation-only treasure room). OpenMW has no lava
        // type to test, so we watch HEALTH: sustained damage taken while NOT in
        // combat is an environmental hazard. On a catch we snap back to the same
        // safe crest fall-arrest uses (highest recent grounded point -- the edge
        // we stepped from, not the spot inside the hazard) and stop honestly.
        {
            const float health = player.getClass().getCreatureStats(player).getHealth().getCurrent();
            const bool inCombat
                = !MWBase::Environment::get().getMechanicsManager()->getActorsFighting(player).empty();

            if (mHasPrevHealth && !inCombat && health < mPrevHealth)
            {
                // Lost health this frame and nobody is fighting us -> environmental.
                mHazardDamage += (mPrevHealth - health);
                mHazardGrace = kHazardGraceTime;
            }
            else if (mHazardGrace > 0.0f)
            {
                // Count down the grace window; if it lapses with no further
                // damage, the burst is over -- forget it (isolated ticks never arm).
                mHazardGrace -= dt;
                if (mHazardGrace <= 0.0f)
                    mHazardDamage = 0.0f;
            }
            mPrevHealth = health;
            mHasPrevHealth = true;

            if (mHazardDamage >= kHazardDmgArm && !mSafeTrail.empty() && mRecoveryTimer <= 0.0f)
            {
                osg::Vec3f snap = mSafeTrail.front().second;
                for (const auto& entry : mSafeTrail)
                    if (entry.second.z() > snap.z())
                        snap = entry.second;
                const float snapBackHoriz = std::sqrt((snap.x() - playerPos.x()) * (snap.x() - playerPos.x())
                    + (snap.y() - playerPos.y()) * (snap.y() - playerPos.y()));
                // Always-on (like fall-arrest): rare and user-visible. Log the
                // accumulated damage, where we caught it, and the snap target so a
                // false catch (e.g. a hazard we should have tolerated) is diagnosable.
                Log(Debug::Warning) << "[a11y] autowalk hazard-arrest: caught damage field hazardDamage="
                                    << mHazardDamage << " (arm=" << kHazardDmgArm << ") at pos=(" << playerPos.x()
                                    << "," << playerPos.y() << "," << playerPos.z() << ") snapped to (" << snap.x()
                                    << "," << snap.y() << "," << snap.z() << ") snapBackHoriz=" << snapBackHoriz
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
                speakQueued("Path crosses a hazard. Cannot reach " + mTargetName + " safely.");
                cancel();
                return;
            }
        }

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
                mDoorWait -= dt;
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
            controls->mMovement = -1.0f; // walk straight back, away from the door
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
            else if ((mBypass.front() - playerPos).length() < 10.f)
                mBypass.pop_front();
            if (!mBypass.empty())
            {
                if (auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player))
                {
                    const auto delta = mBypass.front() - playerPos;
                    const float turn = std::remainder(std::atan2(delta.x(), delta.y())
                        - player.getRefData().getPosition().rot[2], 2 * std::numbers::pi_v<float>);
                    controls->mYawChange = std::clamp(turn, -6.f * dt, 6.f * dt);
                    controls->mMovement = std::abs(turn) < 0.15f ? 1.f : 0.f;
                    controls->mSideMovement = 0.f;
                    controls->mJump = false;
                    controls->mChanged = true;
                }
                return;
            }
            mTimeSinceMove = 0.f;
            mLastPos = playerPos;
        }
        if (mApproachingJump && updatePassageJump(player, dt))
            return;

        // --- Step-charge maneuver --------------------------------------------
        // Mount a step the physics stepper won't auto-climb by backing off for a
        // run-up, then charging (see header StepCharge). Runs before stuck
        // detection so the deliberate reverse never trips a give-up, and only on
        // foot (the flying branch has its own vertical-first climb). Keep mLastPos
        // fresh each frame so the post-maneuver frame sees no false displacement.
        if (!world->isFlying(player))
        {
            const float curYaw = player.getRefData().getPosition().rot[2];

            // TRIGGER: not already maneuvering, nearly wedged, route wants us
            // meaningfully higher, and a climbable step is right ahead. (We reuse
            // the same 'speed' the stuck logic computes just below by recomputing
            // the cheap displacement here; the shared 'speed' var is set later, so
            // use the wedge signal we already have: near-zero this-frame move.)
            if (mStepChargePhase == StepCharge::None && mRecoveryTimer <= 0.0f
                && mStepChargeAttempts < kStepChargeMaxAttempts && !mPathFinder.getPath().empty())
            {
                const osg::Vec3f wp = mPathFinder.getPath().front();
                const float wpDz = wp.z() - playerPos.z();
                const float frameMove = horizDistTo(mLastPos); // this frame's displacement
                const float frameSpeed = (dt > 0.0f) ? frameMove / dt : 0.0f;
                // Engage only on a genuine step: nearly-stopped AND wedged for a
                // sustained moment (not one slow frame on a slope we are still
                // creeping up), the next waypoint above us but within step height
                // (not a long hillside), a climbable step probed right ahead, and
                // we have not already spent our attempt budget on this snag.
                if (frameSpeed < kStepChargeMaxSpeed && mTimeSinceMove >= kStepChargeWedgeTime
                    && wpDz > kStepChargeWpAbove && wpDz < kStepChargeWpAboveMax
                    && detectClimbableStep(player, playerPos, curYaw))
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

                if (mStepChargePhase == StepCharge::BackOff)
                {
                    // Reverse (facing unchanged, so we back straight down the route
                    // we arrived on -- safe by construction) until we've opened
                    // enough runway or the timeout trips.
                    const float backed = horizDistTo(mStepChargeAnchor);
                    if (backed >= kStepChargeBackDist || mStepChargeTimer >= kStepChargeBackTimeout)
                    {
                        mStepChargePhase = StepCharge::Charge;
                        mStepChargeTimer = 0.0f;
                        mStepChargeAnchor = playerPos; // measure rise from here
                    }
                    else
                    {
                        controls->mMovement = -1.0f; // straight back
                        controls->mSideMovement = 0.0f;
                        controls->mYawChange = 0.0f; // hold facing at the step
                        controls->mPitchChange = 0.0f;
                        controls->mJump = false;
                        controls->mRun = true; // back off briskly
                        controls->mChanged = true;
                        return;
                    }
                }

                if (mStepChargePhase == StepCharge::Charge)
                {
                    const float rise = playerPos.z() - mStepChargeAnchor.z();
                    if (rise >= kStepChargeRiseDone)
                    {
                        // Climbed clear of this step: end the maneuver and let normal
                        // steering (and the arrival checks) resume. Do NOT reset the
                        // attempt counter here -- a transient z-gain also happens when
                        // charging partway up a SLOPE before sliding back, so resetting
                        // on rise alone let the run-up re-arm forever (observed looping
                        // endlessly on a hillside). The counter is reset only on genuine
                        // GOAL progress (see the madeProgress block below), so a real
                        // step -- after which we actually advance toward the target --
                        // clears it, while a slope that never nets progress exhausts the
                        // budget and defers to stuck/teleport handling.
                        mStepChargePhase = StepCharge::None;
                        mTimeSinceMove = 0.0f;
                        mTimeSinceProgress = 0.0f;
                    }
                    else if (mStepChargeTimer >= kStepChargeTimeout)
                    {
                        // Charge ran out without climbing clear. The attempt was
                        // already counted at engagement; end the phase. If we have
                        // now spent the whole budget without netting goal progress
                        // (which would have reset it), hand off to normal stuck
                        // handling -- give the wedge timer a head start so its honest
                        // teleport/announce takes over now instead of us re-arming.
                        // Otherwise fall through: the trigger will fire another run-up
                        // next frame (still within budget) for a genuine flight.
                        mStepChargePhase = StepCharge::None;
                        if (mStepChargeAttempts >= kStepChargeMaxAttempts)
                            mTimeSinceMove = kStuckTimeout;
                    }
                    else
                    {
                        // Steer at the waypoint while sprinting, hopping at contact
                        // (pulsed so the jump re-fires only once grounded). Compute
                        // the yaw delta locally (the shared one is set later in the
                        // frame): turn toward the next waypoint, clamped per frame.
                        float wantYaw = mPathFinder.getZAngleToNext(playerPos.x(), playerPos.y());
                        float dYaw = wantYaw - curYaw;
                        constexpr float kPiC = 3.14159265358979323846f;
                        while (dYaw > kPiC)
                            dYaw -= 2.0f * kPiC;
                        while (dYaw < -kPiC)
                            dYaw += 2.0f * kPiC;
                        const float maxTurnC = 6.0f * dt;
                        dYaw = std::clamp(dYaw, -maxTurnC, maxTurnC);

                        if (mStepHopCooldown > 0.0f)
                            mStepHopCooldown -= dt;
                        const bool hop = mStepHopCooldown <= 0.0f;
                        if (hop)
                            mStepHopCooldown = kStepHopCooldown;
                        controls->mMovement = 1.0f; // full charge forward
                        controls->mSideMovement = 0.0f;
                        controls->mYawChange = dYaw; // stay aimed at the waypoint
                        controls->mPitchChange = 0.0f;
                        controls->mJump = hop;
                        controls->mRun = true;
                        controls->mChanged = true;
                        return;
                    }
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
            mRecoveryAttempts = 0; // genuine progress: fresh set of wiggles next snag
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
        if (!mTargetMoving && mTimeInOscBubble >= kOscTimeout && mRecoveryTimer <= 0.0f)
        {
            // Confined too long while trying to move: treat exactly like a
            // physical wedge -- try the door/blocker/recovery escalation, and if
            // that's exhausted, give up honestly rather than circle in silence.
            const float oscYaw = pathBearingOrFacing(player, playerPos);
            const DoorProbe oscDoor = tryOpenBlockingDoor(
            player, playerPos, oscYaw, kDoorProbeLen, /*announce=*/true, /*blockOnUnopenable=*/true);
            if (oscDoor == DoorProbe::Blocked)
            {
                // Locked / trapped / teleport door across the path: it already
                // announced why. Stop here rather than circle against it.
                cancel();
                return;
            }
            if (oscDoor == DoorProbe::Opened)
            {
                mTimeSinceMove = 0.0f;
                mTimeSinceProgress = 0.0f;
                mBestDistToGoal = std::numeric_limits<float>::max();
                mBestPathRemaining = std::numeric_limits<float>::max();
                mRecoveryAttempts = 0;
                mTimeInOscBubble = 0.0f;
                mOscAnchor = playerPos;
                mDoorBackoffTimer = kDoorBackoffDuration;
                return;
            }
            if (mRecoveryAttempts >= kMaxRecoveryAttempts)
            {
                if (handleGiveUp(player, playerPos, targetPos))
                {
                    cancel();
                    return;
                }
                // Phased through a blocker: reset the bubble and keep walking.
                mTimeInOscBubble = 0.0f;
                mOscAnchor = playerPos;
                return;
            }
            // Kick off a recovery wiggle (and a re-path) to try to break the
            // loop; reset the bubble so we give the wiggle a fair chance.
            ++mRecoveryAttempts;
            if (mRecoveryAttempts == 1 && tryBypass(player, playerPos))
                return;
            mRecoveryTimer = kRecoveryDuration;
            mRecoveryDir = chooseRecoverySide(player, playerPos, oscYaw, -mRecoveryDir);
            mTimeInOscBubble = 0.0f;
            mOscAnchor = playerPos;
            mTimeSinceMove = 0.0f;
            refreshRoute();
            return;
        }

        // Backstop: moving but never getting closer for a long time -> give up.
        // SUPPRESSED for a moving target: a wandering NPC routinely pushes our
        // distance back up after a close approach, which is not a failure to
        // pathfind -- it's the NPC walking away. We keep chasing (the physical-
        // wedge check still aborts if we genuinely can't move), and only the
        // user cancelling or actually reaching the NPC ends the walk.
        if (!mTargetMoving && mTimeSinceProgress >= kNoProgressTimeout)
        {
            // A blocked doorway routinely trips THIS no-progress path rather than
            // the wedge path below (the stronger wiggle jostles us enough to keep
            // the no-move timer reset), so the blocker handling must live here
            // too -- check for a closed door FIRST. The navmesh routes through
            // doors assuming they open, but auto-walk never actuated them, so a
            // shut door stalls progress just like a wall. If we open one, refresh
            // the budgets and let normal steering carry us through.
            const float doorYaw = pathBearingOrFacing(player, playerPos);
            const DoorProbe progressDoor = tryOpenBlockingDoor(
            player, playerPos, doorYaw, kDoorProbeLen, /*announce=*/true, /*blockOnUnopenable=*/true);
            if (progressDoor == DoorProbe::Blocked)
            {
                cancel(); // locked / trapped / teleport: already announced, stop
                return;
            }
            if (progressDoor == DoorProbe::Opened)
            {
                mTimeSinceMove = 0.0f;
                mTimeSinceProgress = 0.0f;
                mBestDistToGoal = std::numeric_limits<float>::max();
                mBestPathRemaining = std::numeric_limits<float>::max();
                mRecoveryAttempts = 0;
                mDoorBackoffTimer = kDoorBackoffDuration; // step back so it can swing
                return;
            }

            // handleGiveUp phases through a blocking NPC and keeps walking
            // (returns false); only cancel if it says the walk is truly over.
            if (handleGiveUp(player, playerPos, targetPos))
            {
                cancel();
                return;
            }
        }

        // Physically wedged for long enough: try a recovery wiggle, then (after
        // a capped number of failed wiggles) give up. Don't start a new wiggle
        // while one is already running.
        if (mTimeSinceMove >= kStuckTimeout && mRecoveryTimer <= 0.0f)
        {
            // First, check whether a closed (in-cell, unlocked) door is what
            // we're wedged against. The navmesh routes THROUGH doors assuming
            // they'll be opened, but auto-walk never actuated them, so a shut
            // door looks exactly like a wall to the wiggle. If we open one, give
            // the walk a fresh budget and let normal steering carry us through
            // the now-swinging doorway -- no wiggle needed.
            const float doorYaw = pathBearingOrFacing(player, playerPos);
            const DoorProbe wedgeDoor = tryOpenBlockingDoor(
            player, playerPos, doorYaw, kDoorProbeLen, /*announce=*/true, /*blockOnUnopenable=*/true);
            if (wedgeDoor == DoorProbe::Blocked)
            {
                cancel(); // locked / trapped / teleport: already announced, stop
                return;
            }
            if (wedgeDoor == DoorProbe::Opened)
            {
                mTimeSinceMove = 0.0f;
                mTimeSinceProgress = 0.0f;
                mBestDistToGoal = std::numeric_limits<float>::max();
                mBestPathRemaining = std::numeric_limits<float>::max();
                mRecoveryAttempts = 0;
                mDoorBackoffTimer = kDoorBackoffDuration; // step back so it can swing
                return;
            }

            if (mRecoveryAttempts >= kMaxRecoveryAttempts)
            {
                // handleGiveUp phases through a blocking NPC and keeps walking
                // (returns false); only cancel if the walk is truly over.
                if (handleGiveUp(player, playerPos, targetPos))
                {
                    cancel();
                    return;
                }
                // Phased through a blocker: skip the rest of recovery this frame
                // and let normal steering carry us through the now-open gap.
                return;
            }
            ++mRecoveryAttempts;
            if (mRecoveryAttempts == 1 && tryBypass(player, playerPos))
                return;
            mRecoveryTimer = kRecoveryDuration;
            // Choose the sidestep direction by probing both sides for open
            // space rather than blindly alternating: this is what lets us
            // squeeze around an NPC standing in a chokepoint (actors aren't in
            // the navmesh, so the route runs straight through them). We pass the
            // alternating value as the fallback so that when both sides look
            // equally (un)blocked we still explore left then right over attempts.
            const float playerYaw = player.getRefData().getPosition().rot[2];
            mRecoveryDir = chooseRecoverySide(player, playerPos, playerYaw, -mRecoveryDir);
            mTimeSinceMove = 0.0f; // give the wiggle a chance before re-counting
            // Re-path too: the snag may have shifted us enough that a new
            // route opens up.
            if (!refreshRoute())
                return;
        }

        // Recovery wiggle in progress: jump while sidestepping to pop the
        // collision capsule free of whatever it's caught on, still creeping
        // forward toward the goal. We drive the controls here and return early
        // so the normal steering below doesn't overwrite them. NOTE: the
        // progress timer keeps running during the wiggle, so a wiggle that
        // doesn't actually get us closer still counts toward the next attempt /
        // eventual give-up -- this is what prevents the infinite hop loop.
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
            controls->mJump = true; // hop over the lip / step
            controls->mRun = true;
            controls->mChanged = true;
            return;
        }

        // Periodic re-path so we keep up with moving NPCs and recover
        // from getting nudged off course by physics. Skipped during the final
        // straight-line approach: rebuildPath() would replace our deliberate
        // straight line with another short navmesh path and we'd never close
        // the gap. Also throttled on a stable pathgrid route (mStablePath): that
        // coarse route is correct as built, and re-running it every second
        // re-inserts the node we just passed -- on steep stairs that flips the
        // next waypoint back across us and drives a backstep oscillation. We
        // STILL rebuild the moment the route is consumed (isPathConstructed()
        // false) or for a moving target (so we keep chasing a wandering NPC);
        // recovery and arrival logic rebuild on their own when actually needed.
        if (!mFinalApproach)
        {
            mTimeSinceRepath += dt;
            const bool periodicDue = mTimeSinceRepath >= kRepathInterval;
            const bool pathGone = !mPathFinder.isPathConstructed();
            // A swinging door temporarily changes the nearest connected polygon.
            // Keep approaching the original opening until the player clears it.
            const bool suppressPeriodic = (mStablePath || mLastOpenedDoorTimer > 0.f) && !mTargetMoving;
            if (pathGone || (periodicDue && !suppressPeriodic))
            {
                mTimeSinceRepath = 0.0f;
                if (!refreshRoute())
                    return;
            }
        }

        DetourNavigator::AgentBounds bounds = world->getPathfindingAgentBounds(player);
        DetourNavigator::Flags flags = playerNavigatorFlags();
        MWMechanics::PathFinder::UpdateFlags updateFlags
            = MWMechanics::PathFinder::UpdateFlag_RemoveLoops
            | MWMechanics::PathFinder::UpdateFlag_ShortenIfAlmostStraight;
        // A conversation spot was checked from its actual position. On stairs
        // the usual 48-unit tolerance can end the path before we can see the
        // NPC. The reach check above still lets us stop as soon as we can talk.
        constexpr float conversationTolerance = 8.f;
        const auto& nodes = mPathFinder.getPath();
        const bool climbing = nodes.size() > 1 && nodes[1].z() - playerPos.z() > 48.f;
        // Projected shortcuts can cut a ramp crest or skip a turn of a spiral.
        if (climbing || mStablePath)
            updateFlags = 0;
        mPathFinder.update(playerPos, climbing ? 10.f : kWaypointTolerance,
            mConversationApproach ? conversationTolerance : kArrivalDistance, updateFlags, bounds, flags);

        // The pathfinder reports the path is complete but the tight arrival
        // check above did not fire. This happens in two distinct cases:
        //   1. The remaining gap is essentially vertical (an overhead hatch or
        //      a ledge we can't climb) -- we're horizontally on top of it, so
        //      that's a genuine arrival.
        //   2. We followed a PARTIAL path that simply ran out at the navmesh
        //      boundary, several metres short of the target (e.g. a door up on
        //      a terrace the navmesh doesn't quite reach). Announcing "arrived"
        //      here would be a lie -- the player then can't interact because
        //      the door is still out of activation range.
        // Distinguish them by the true horizontal distance to the target: if
        // we're within interaction range it's a real arrival; otherwise we've
        // gotten as close as the navmesh allows, so face the target and report
        // the honest remaining distance instead of a false arrival.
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
                    // Arm the teleport escape hatch: a progressive walk that can
                    cancel();
                    return;
                }
                return;
            }

            const float reachDist = world->getMaxActivationDistance();
            const float trueDist = horizDistTo(targetPos);
            // Waypoints use distance alone. For objects and actors check the
            // actual interaction from here, including walls and floor separation.
            bool reachOk = mExactArrival ? (trueDist <= arrivalDist) : (trueDist <= reachDist);
            if (mHasPtrTarget && !mTarget.isEmpty() && (reachOk || mConversationApproach))
                reachOk = Scanner::isWithinActivationReach(mTarget);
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

            // The navmesh route ran out short of the target. Before giving up,
            // try a FINAL STRAIGHT-LINE APPROACH: many targets sit just off the
            // navmesh on an otherwise walkable floor (doors flush in a wall,
            // items on the ground past the mesh edge), and a short straight walk
            // closes that gap. If the target is genuinely unreachable (e.g. up on
            // a level the navmesh doesn't model), this approach will wedge and
            // stuck-detection will trigger the honest "couldn't reach" handling
            // below. We only enter final approach once per walk (mFinalApproach
            // guards re-entry) and only when the gap is small enough to be
            // plausibly walkable.
            //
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
            if (!mFinalApproach && trueDist <= kMaxFinalApproach)
            {
                mFinalApproach = true;
                mPathFinder.clearPath();
                // For an mExactArrival target the snapped spot is the shaft's
                // RIM, which is where we already are -- bee-lining at it would
                // travel nowhere and immediately wedge. The last stretch onto
                // the axis is a short walk across open floor, so aim at the
                // true target instead.
                mPathFinder.buildStraightPath(mExactArrival ? targetPos : mEffectiveTarget);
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

        controls->mMovement = 1.0f; // full forward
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
