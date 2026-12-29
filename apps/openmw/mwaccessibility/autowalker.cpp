#include "autowalker.hpp"
#include "spokenformat.hpp"
#include "walkcrossing.hpp"
#include "walkjourney.hpp"
#include "walkmesh.hpp"
#include "walkreachability.hpp"
#include "walktarget.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <components/accessibility/accessibilitymanager.hpp>
#include <components/debug/debuglog.hpp>
#include <components/detournavigator/agentbounds.hpp>
#include <components/detournavigator/areatype.hpp>
#include <components/detournavigator/flags.hpp>
#include <components/detournavigator/makenavmesh.hpp>
#include <components/detournavigator/navigatorutils.hpp>
#include <components/detournavigator/settingsutils.hpp>
#include <components/detournavigator/stats.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadmgef.hpp>
#include <components/esm3/loadskil.hpp>
#include <components/l10n/manager.hpp>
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
#include "../mwphysics/constants.hpp"
#include "../mwphysics/raycasting.hpp"

#include <components/esm3/loadpgrd.hpp>

#include "../mwworld/cellref.hpp"
#include "../mwworld/cellstore.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/datetimemanager.hpp"
#include "../mwworld/doorstate.hpp"
#include "../mwworld/esmstore.hpp"
#include "../mwworld/manualref.hpp"
#include "../mwworld/player.hpp"
#include "../mwworld/ptr.hpp"
#include "../mwworld/refdata.hpp"
#include "../mwworld/worldmodel.hpp"

#include "scanner.hpp"

namespace
{
    // Background map work can be unrelated to this walk. After the
    // initial player tile is ready, do not spend a timed spell or stand
    // still under attack waiting for additional tiles.
    bool mayWaitForTiles(const MWWorld::Ptr& player)
    {
        return !MWAccessibility::crossingEffects(player).hasTimedEffect()
            && MWBase::Environment::get().getMechanicsManager()->getActorsFighting(player).empty();
    }

    bool hasPendingTiles(const DetourNavigator::Navigator& navigator)
    {
        const auto stats = navigator.getStats();
        return stats.mUpdater.mJobs || stats.mUpdater.mProcessing || stats.mUpdater.mPushed;
    }

    // A route may have both endpoints loaded while the turn around a
    // hillside is still missing. Ignore completed empty tiles and anything
    // the navigator cannot load at the current position.
    unsigned missingDetourTiles(const DetourNavigator::NavMeshCacheItem& mesh,
        const DetourNavigator::Settings& settings, const osg::Vec3f& start, const osg::Vec3f& goal,
        const osg::Vec3f& edge, int minimumRange = 1)
    {
        const auto tile = [&](const auto& p) {
            return DetourNavigator::getTilePosition(
                settings.mRecast, DetourNavigator::toNavMeshCoordinates(settings.mRecast, p));
        };
        const auto origin = tile(start);
        // Long approaches can go well beyond the goal. Allow half
        // the route's span to either side, with a bounded lookup.
        const auto dest = tile(goal);
        const int range = std::max(
            minimumRange, std::min(static_cast<int>(std::ceil(DetourNavigator::getDistance(origin, dest) / 2)), 5));
        std::set<DetourNavigator::TilePosition> missing;
        for (const auto& centre : { dest, tile(edge) })
            for (int x = -range; x <= range; ++x)
                for (int y = -range; y <= range; ++y)
                {
                    const auto neighbour = centre + DetourNavigator::TilePosition(x, y);
                    if (DetourNavigator::shouldAddTile(neighbour, origin, settings.mMaxTilesNumber)
                        && !DetourNavigator::getTile(mesh.getImpl(), neighbour) && !mesh.isEmptyTile(neighbour))
                        missing.insert(neighbour);
                }
        return static_cast<unsigned>(missing.size());
    }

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

    using MWAccessibility::walkSurface;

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
        MWMechanics::PathFinder& route, bool& stable, int& waterBudget)
    {
        const auto tooDeep = [&](const osg::Vec3f& p) { return surface.mDeepWater(p - osg::Vec3f(0, 0, 20)); };
        const auto& path = route.getPath();
        auto from = start;
        MWMechanics::PathFinder corrected;
        for (std::size_t i = 0; i < path.size(); ++i)
        {
            // The mesh can join two shallow points over a submerged
            // hollow. Inspect the floor between them, including the last
            // segment. Keep other failures for the normal route checks.
            if (tooDeep(path[i])
                || surface.blockedStep(from, path[i], false) == MWAccessibility::WalkSurface::StepFailure::Water)
            {
                while (i < path.size() && tooDeep(path[i]))
                    ++i;
                if (i == path.size() || surface.mDeepWater(from) || waterBudget == 0)
                    return false;
                const auto bypass = surface.detour(
                    from, path[i],
                    [&](const osg::Vec3f& p) { return (p - path[i]).length() < 45.f && surface.connects(p, path[i]); },
                    &waterBudget);
                if (bypass.empty())
                {
                    Log(Debug::Info) << std::dec << "[a11y] autowalk rejected deep water from=" << from.x() << ","
                                     << from.y() << " to=" << path[i].x() << "," << path[i].y()
                                     << " limited=" << (waterBudget == 0);
                    return false;
                }
                Log(Debug::Info) << std::dec << "[a11y] autowalk walking around deep water from=" << from.x() << ","
                                 << from.y() << " to=" << path[i].x() << "," << path[i].y()
                                 << " turns=" << bypass.size();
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
                Log(Debug::Info) << std::dec << "[a11y] autowalk rejected unsupported link " << i << " of "
                                 << points.size() << " jump=" << jump << " from " << from.x() << "," << from.y() << ","
                                 << from.z() << " to " << point.x() << "," << point.y() << "," << point.z();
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

    void logWalkStop(std::string_view reason, const osg::Vec3f& pos)
    {
        Log(Debug::Info) << "[a11y] autowalk stopped short reason=" << reason << " position=" << pos.x() << ","
                         << pos.y() << "," << pos.z();
    }

    void speakQueued(const std::string& text)
    {
        Accessibility::AccessibilityManager::instance().speak(
            text, /*interrupt=*/false);
    }

    // Release only the inputs driven by auto-walk. The player's run and
    // sneak settings are also used to estimate jumps and must be preserved.
    MWBase::LuaManager::ActorControls* clearWalkControls(const MWWorld::Ptr& player)
    {
        if (player.isEmpty())
            return nullptr;
        auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player);
        if (controls)
        {
            controls->mMovement = controls->mSideMovement = 0.f;
            controls->mYawChange = controls->mPitchChange = 0.f;
            controls->mJump = false;
            controls->mChanged = true;
        }
        return controls;
    }
}

namespace MWAccessibility
{
    AutoWalker::AutoWalker() = default;
    AutoWalker::~AutoWalker() = default;

    static std::string blockingDoorMessage(const MWWorld::Ptr& door)
    {
        auto& env = MWBase::Environment::get();
        const auto player = env.getWorld()->getPlayerPtr();
        const auto l10n = env.getL10nManager()->getContext("Interface");
        const auto& ref = door.getCellRef();
        const auto bounds = Scanner::activationQuery(door).mBounds;
        // A door's origin is often a hinge halfway up the frame.
        auto location = door.getRefData().getPosition().asVec3();
        if (bounds.valid())
            location = osg::Vec3f(bounds.center().x(), bounds.center().y(), bounds.zMin());
        const auto delta = location - player.getRefData().getPosition().asVec3();
        auto elevation = formatElevation(delta.z());
        if (elevation.empty())
            elevation = l10n->formatMessage("AutoWalkSameLevel", {});
        std::string name(door.getClass().getName(door));
        if (name.empty())
            name = l10n->formatMessage("AutoWalkUnnamedDoor", {});
        auto text = l10n->formatMessage("AutoWalkBlockingDoor", { "name", "distance", "direction", "height" },
            { L10n::toUnicode(name), L10n::toUnicode(formatDistance(std::hypot(delta.x(), delta.y()))),
                L10n::toUnicode(compassLabel(std::atan2(delta.x(), delta.y()))), L10n::toUnicode(elevation) });
        if (!ref.getTrap().empty())
            text += " " + l10n->formatMessage("AutoWalkTrap", {});
        if (ref.isLocked())
            text += " " + l10n->formatMessage("AutoWalkLockLevel", { "level" }, { ref.getLockLevel() });
        const auto& key = ref.getKey();
        const bool held = hasDoorKey(player, door);
        if (key.empty() && ref.isLocked())
            text += " " + l10n->formatMessage("AutoWalkNoDoorKey", {});
        else if (!key.empty() && (ref.isLocked() || held))
        {
            std::string keyName;
            if (env.getESMStore()->find(key))
            {
                const MWWorld::ManualRef item(*env.getESMStore(), key);
                keyName = item.getPtr().getClass().getName(item.getPtr());
            }
            if (keyName.empty())
                keyName = key.toString();
            const auto message = !held ? "AutoWalkNeedKey"
                : !ref.getTrap().empty() ? "AutoWalkTrapKey"
                                         : "AutoWalkHaveKey";
            text += " " + l10n->formatMessage(message, { "key" }, { L10n::toUnicode(keyName) });
        }
        if (Scanner::instance().selectBlockingDoor(door))
            text += " " + l10n->formatMessage("AutoWalkDoorSelected", {});
        Log(Debug::Info) << "[a11y] autowalk blocking door " << ref.getRefNum().toString() << " " << text;
        return text;
    }

    std::string AutoWalker::routeFailure(const std::string& name) const
    {
        if (mBlockage.mDoor.isSet() && (mBlockage.mType == WalkBlockage::Type::Locked
                || mBlockage.mType == WalkBlockage::Type::Trapped))
        {
            const auto door = MWBase::Environment::get().getWorldModel()->getPtr(mBlockage.mDoor);
            if (!door.isEmpty())
                return blockingDoorMessage(door);
        }
        auto reason = name + ". #{Interface:" + walkFailureKey(mBlockage.mType) + "}";
        if (mBlockage.mMapLoading && isIncompleteRoute(mBlockage.mType))
            reason += " #{Interface:AutoWalkMapLoading}";
        return reason;
    }

    // A rotating collision box may fit the last riser at an angle even
    // when the character slides back off the straight approach. Try a
    // short grounded step with the same shape and speed used in play.
    static std::optional<float> finishTurn(const MWWorld::Ptr& player, const osg::Vec3f& start,
        const osg::Vec3f& target, float speed, const WalkReach& reached)
    {
        const auto delta = target - start;
        if (speed <= 0.f)
            return {};
        const auto surface = walkSurface(*MWBase::Environment::get().getWorld(), player);
        const float radius = std::min(surface.mHalf.x(), surface.mHalf.y());
        const float heading = std::atan2(delta.x(), delta.y());
        for (int i : { 0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6, -6 })
        {
            const float yaw = heading + i * (kPi / 12);
            const osg::Vec3f direction(std::sin(yaw), std::cos(yaw), 0);
            std::array<MWPhysics::WalkSample, 12> steps;
            if (!surface.mPhysics.previewWalk(player, start, direction * speed, { steps }))
                return {};
            std::deque<osg::Vec3f> path;
            for (const auto& step : steps)
            {
                const auto offset = step.mFeet - start;
                if (!step.mGrounded || offset.z() < -Constants::sStepSizeUp || offset.z() > 2 * Constants::sStepSizeUp
                    || std::hypot(offset.x(), offset.y()) > 2 * radius || surface.mDeepWater(step.mFeet))
                    break;
                path.push_back(step.mFeet);
                if (step.mSteep || offset.z() < 1.f || !reached(step.mFeet))
                    continue;
                CrossingPlan terrain;
                if (checkTerrain(player, path, terrain) == TerrainRoute::Clear)
                {
                    Log(Debug::Info) << std::dec << "[a11y] autowalk last riser yaw=" << yaw << " steps=" << path.size()
                                     << " rise=" << offset.z() << " speed=" << speed;
                    return yaw;
                }
                break;
            }
        }
        return {};
    }

    bool AutoWalker::requestCrossing()
    {
        const auto player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        if (auto plan = directCrossing(player, targetPosition()))
        {
            mLandRoute = true;
            offerCrossing(std::move(*plan));
            return true;
        }
        mBlockage.mType = WalkBlockage::Type::NoCrossing;
        mUnreachable = true;
        cancel();
        return false;
    }

    bool AutoWalker::start(const MWWorld::Ptr& target, bool direct)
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
        mStartedSwimming = false;
        mUnreachable = false;
        mStoppedOnCrossing = false;
        mBlockage = {};
        mSilentArrival = false;
        mTargetName = std::string(target.getClass().getName(target));
        mActive = true;
        resetProgress();
        // Capture where the target stood at walk start, so onFrame can tell if
        // it's a wandering actor that has since moved (see mTargetMoving).
        mTargetStartPos = targetPosition();
        beginTrace();
        if (direct)
            return requestCrossing();
        // An item inside furniture may have no walkable point at its
        // position. Prefer the current spot if we can already interact.
        if (!target.getClass().isActor() && !target.getClass().isDoor() && Scanner::isWithinActivationReach(target))
        {
            arrive();
            return true;
        }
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

    bool AutoWalker::start(const osg::Vec3f& target, const std::string& name, WaypointKind kind, bool direct)
    {
        mTarget = MWWorld::Ptr();
        mTargetPos = target;
        mHasPtrTarget = false;
        mWaypointKind = kind;
        // See the Ptr overload: cleared at start, not in resetProgress().
        mArrivedCleanly = false;
        mShoreAttempts = 0;
        mStartedSwimming = false;
        mUnreachable = false;
        mStoppedOnCrossing = false;
        mBlockage = {};
        mSilentArrival = false;
        mTargetName = name;
        mActive = true;
        resetProgress();
        // A fixed waypoint never moves; record it anyway for symmetry.
        mTargetStartPos = target;
        beginTrace();
        if (direct)
            return requestCrossing();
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
        faceTarget(player, targetPos);
        const auto pos = player.getRefData().getPosition().asVec3();
        const float vertGap = targetPos.z() - pos.z();
        const bool blocked = mHasPtrTarget && Scanner::activationReach(mTarget) == Scanner::ActivationReach::Blocked;
        const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Interface");
        const auto name = L10n::toUnicode(mTargetName);
        const auto distance = L10n::toUnicode(formatDistance(trueDist));
        auto message = std::abs(vertGap) > kVerticalGapNotable
            ? l10n->formatMessage(vertGap > 0.f ? "AutoWalkShortAbove" : "AutoWalkShortBelow",
                { "name", "distance", "height" },
                { name, distance, L10n::toUnicode(formatDistance(std::abs(vertGap))) })
            : l10n->formatMessage("AutoWalkOutOfReach", { "name", "distance" }, { name, distance });
        if (blocked)
            message += " #{Interface:InteractionBlocked}";
        Log(Debug::Info) << "[a11y] autowalk stopped short reason="
                         << (blocked ? "InteractionBlocked" : "AutoWalkOutOfReach") << " position=" << pos.x() << ","
                         << pos.y() << "," << pos.z() << " goal=" << targetPos.x() << "," << targetPos.y() << ","
                         << targetPos.z() << " horizontal=" << trueDist << " vertical=" << vertGap
                         << " final=" << mFinalApproach << " progressive=" << mProgressive;
        MWGui::A11y::say(message);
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
            // Only count bodies which still collide with the player.
            const auto hit = rayCasting->castRay(
                chest + offset, to + offset, { player }, {}, mask, MWPhysics::CollisionType_Actor);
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
        const auto& ref = door.getCellRef();
        if (ref.getTeleport())
            return DoorProbe::None;

        // A wide approach probe can see a door we are walking past. Only
        // diagnose an obstruction on contact. Never spring a trap automatically.
        const auto blockage = walkDoorBlockage(ref, ref.isLocked() && hasDoorKey(player, door));
        if (blockage != WalkBlockage::Type::None)
        {
            if (!blockOnUnopenable)
                return DoorProbe::None;
            logWalkStop(walkFailureKey(blockage), playerPos);
            MWGui::A11y::say(blockingDoorMessage(door));
            return DoorProbe::Blocked;
        }
        if (ref.isLocked() && !Scanner::isWithinActivationReach(door))
        {
            if (!blockOnUnopenable)
                return DoorProbe::None;
            logWalkStop("AutoWalkDoorOutOfReach", playerPos);
            MWGui::A11y::say(blockingDoorMessage(door));
            return DoorProbe::Blocked;
        }
        const std::string doorName(door.getClass().getName(door));
        mCheckingKeyDoor = ref.isLocked();
        // Closed, idle, in-cell, untrapped, with any required key. Open it via the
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
        if (announce && !mCheckingKeyDoor)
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
            Log(Debug::Info) << "[a11y] autowalk recovery stall moving past actor at " << playerPos.x() << ","
                             << playerPos.y() << "," << playerPos.z();
            const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Interface");
            MWGui::A11y::say(blockerName.empty()
                    ? std::string("#{Interface:AutoWalkMovingPast}")
                    : l10n->formatMessage("AutoWalkMovingPastNamed", { "name" }, { L10n::toUnicode(blockerName) }));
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
            logWalkStop("AutoWalkActorAhead", playerPos);
            const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Interface");
            MWGui::A11y::say(blockerName.empty() ? mTargetName + ". #{Interface:AutoWalkActorAhead}"
                                                 : l10n->formatMessage("AutoWalkActorAheadNamed", { "name", "target" },
                                                     { L10n::toUnicode(blockerName), L10n::toUnicode(mTargetName) }));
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
            logWalkStop(walkFailureKey(mBlockage.mType), playerPos);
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

    std::unique_ptr<Crossing> AutoWalker::dismissCrossing()
    {
        if (awaitingCrossing())
            MWBase::Environment::get().getWorld()->getTimeManager()->unpause(sCrossingPauseTag);
        return std::move(mCrossing);
    }

    void AutoWalker::arrive()
    {
        // A caller chaining road legs needs to distinguish a completed walk
        // from cancellation, including at the end of a confirmed crossing.
        mArrivedCleanly = true;
        if (!mSilentArrival)
            speakQueued("Arrived at " + mTargetName + ".");
        cancel();
    }

    void AutoWalker::pauseForRoute(bool pause)
    {
        if (pause == mLoadingRoute)
            return;
        auto* time = MWBase::Environment::get().getWorld()->getTimeManager();
        if (pause)
        {
            time->pause(sRoutePauseTag);
            MWGui::A11y::say(mTargetName + ". #{Interface:AutoWalkLoadingPaused}");
        }
        else
            time->unpause(sRoutePauseTag);
        mLoadingRoute = pause;
        Log(Debug::Info) << std::dec << "[a11y] autowalk map pause=" << pause << " retries=" << mPartialRetries;
    }

    void AutoWalker::describeDetour(const MWWorld::Ptr& player)
    {
        const auto start = player.getRefData().getPosition().asVec3();
        const float direct = (targetPosition() - start).length();
        const float length = remainingWalkDistance(start, mPathFinder.getPath());
        if (!longWalkDetour(direct, length))
            return;
        mLongDetour = true;
        Log(Debug::Info) << "[a11y] autowalk long detour direct=" << direct << " length=" << length;
        const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Interface");
        MWGui::A11y::say(l10n->formatMessage("AutoWalkLongDetour", { "name", "distance" },
            { L10n::toUnicode(mTargetName), L10n::toUnicode(formatDistance(length)) }));
    }

    void AutoWalker::endDetourPause()
    {
        if (!mHurtAt)
            return;
        mHurtAt.reset();
        mAttackAnnounced = false;
        MWBase::Environment::get().getWorld()->getTimeManager()->unpause(sRoutePauseTag);
    }

    void AutoWalker::repeatDecision()
    {
        // Home cannot turn a pending pause into an early offer.
        if (!decisionAnnounced())
            return;
        if (!mHurtAt)
            return repeatCrossing();
        const float left = remainingWalkDistance(*mHurtAt, mBypass, mPathFinder.getPath());
        Log(Debug::Info) << "[a11y] autowalk detour details remaining=" << left << " health=" << mPrevHealth;
        const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Interface");
        MWGui::A11y::say(l10n->formatMessage("AutoWalkAttackDetails", { "name", "health", "distance" },
                             { L10n::toUnicode(mTargetName), static_cast<int>(std::ceil(mPrevHealth)),
                                 L10n::toUnicode(formatDistance(left)) }),
            true);
    }

    void AutoWalker::confirmDecision()
    {
        if (!mHurtAt)
            return confirmCrossing();
        if (!mAttackAnnounced)
            return;
        auto& world = *MWBase::Environment::get().getWorld();
        const auto player = world.getPlayerPtr();
        if (player.isEmpty() || (player.getRefData().getPosition().asVec3() - *mHurtAt).length2() > 1.f
            || !world.getTimeManager()->getPausedTags().contains(sRoutePauseTag)
            || player.getClass().getCreatureStats(player).getHealth().getCurrent() != mPrevHealth || mTarget.isEmpty()
            || mTarget.getCellRef().getCount() <= 0 || !mTarget.getRefData().isEnabled()
            || (targetPosition() - mTargetStartPos).length2() > 1.f)
        {
            Log(Debug::Info) << "[a11y] autowalk detour changed during pause";
            MWGui::A11y::say("#{Interface:CrossingChanged}", true);
            return cancel();
        }
        mContinuedAfterHit = true;
        endDetourPause();
        Log(Debug::Info) << "[a11y] autowalk detour continued health=" << mPrevHealth;
        MWGui::A11y::say("#{Interface:AutoWalkContinuing}", true);
    }

    void AutoWalker::resetLeg()
    {
        pauseForRoute(false);
        endDetourPause();
        mLongDetour = false;
        dismissCrossing();
        mFinalApproach = false;
        mTimeSinceRepath = 0.0f;
        mPartialWait = mDoorWait = 0.f;
        mBypass.clear();
        mBypassReplacesTurn = false;
        mRecentStalls.clear();
        mPartialRetries = 0;
        mDetourWait = {};
        mRecheckedMesh = false;
        mHazardRecheck.reset();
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
        mContinuedAfterHit = false;
        mSafeTrail.clear();
        mWalkClock = 0.0f;
        mHasPrevHealth = false;
        mHazardDamage = 0.0f;
        mHazardGrace = 0.0f;
    }

    void AutoWalker::beginTrace()
    {
        mTrace = {};
        const auto player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        if (player.isEmpty())
            return;
        mTrace.mStart = player.getRefData().getPosition().asVec3();
        if (player.isInCell())
            mTrace.mCell = player.getCell()->getCell()->getId().toDebugString();
        mTrace.mTarget = mHasPtrTarget ? mTarget.getCellRef().getRefId().toDebugString() : "waypoint";
        sampleTrace(player, 0.f);
    }

    void AutoWalker::sampleTrace(const MWWorld::Ptr& player, float dt, bool force)
    {
        if (!player.isInCell())
            return;
        const auto& stats = player.getClass().getNpcStats(player);
        const float health = stats.getHealth().getCurrent();
        auto& env = MWBase::Environment::get();
        const auto* controls = env.getLuaManager()->getActorControls(player);
        const bool jump = controls && controls->mJump;
        const bool takeoff = !std::exchange(mTrace.mJump, jump) && jump;
        if (!mTrace.advance(dt, health) && !force && !takeoff)
            return;
        const auto world = env.getWorld();
        const auto& pos = player.getRefData().getPosition();
        const auto& path = mPathFinder.getPath();
        auto next = path.empty() ? mTargetStartPos : path.front();
        const char* phase = mAwaitingNavMesh ? "waiting" : "walk";
        if (mCrossing)
        {
            const auto& plan = mCrossing->mPlan;
            const auto& points = mCrossing->mCommitted ? plan.mPath : plan.mApproach;
            next = points.empty() ? plan.mLip : points.front();
            phase = !mCrossing->mConfirmed ? "offer" : mCrossing->mCommitted ? "cross" : "approach";
        }
        else if (!mBypass.empty())
        {
            phase = "detour";
            next = mBypass.front();
        }
        else if (mShore)
        {
            phase = "shore";
            next = *mShore;
        }
        const auto slow = crossingEffects(player).mSlowFall;
        mTrace.record({ mTrace.mElapsed, pos.asVec3(), next, pos.rot[2], controls ? controls->mMovement : 0.f,
            controls ? controls->mSideMovement : 0.f, health, stats.getFatigue().getCurrent(),
            stats.getTimeToStartDrowning(), slow.active() ? slow.mSeconds : 0.f, phase, jump,
            controls && controls->mRun, world->isOnGround(player), world->isSwimming(player),
            world->isSubmerged(player), world->isFlying(player) });
        if (mTrace.reportDue())
            reportTrace("damage");
    }

    void AutoWalker::reportTrace(const char* event)
    {
        const auto& start = mTrace.mStart;
        const auto& goal = mTargetStartPos;
        Log(Debug::Info) << std::dec << "[a11y] walk trace event=" << event << " cell=" << mTrace.mCell
                         << " target=" << mTrace.mTarget << " start=" << start.x() << "," << start.y() << ","
                         << start.z() << " goal=" << goal.x() << "," << goal.y() << "," << goal.z()
                         << " seconds=" << mTrace.mElapsed << " loss=" << mTrace.mLoss << " fall=" << mTrace.mFall
                         << " terrain=" << mTrace.mTerrain << " drowning=" << mTrace.mDrowning
                         << " samples=" << mTrace.mSamples.size();
        for (const auto& s : mTrace.mSamples)
        {
            std::ostringstream line;
            line.precision(9);
            line << "[a11y] walk sample t=" << s.mTime << " phase=" << s.mPhase << " pos=" << s.mPosition.x() << ","
                 << s.mPosition.y() << "," << s.mPosition.z() << " next=" << s.mNext.x() << "," << s.mNext.y() << ","
                 << s.mNext.z() << " yaw=" << s.mYaw << " forward=" << s.mForward << " side=" << s.mSide
                 << " jump=" << s.mJump << " run=" << s.mRun << " ground=" << s.mGround << " swim=" << s.mSwimming
                 << " submerged=" << s.mSubmerged << " flying=" << s.mFlying << " health=" << s.mHealth
                 << " fatigue=" << s.mFatigue << " breath=" << s.mBreath << " slowfallSeconds=" << s.mSlowFall;
            Log(Debug::Info) << line.str();
        }
        mTrace.reported();
    }

    void AutoWalker::cancel()
    {
        if (mActive)
        {
            const auto player = MWBase::Environment::get().getWorld()->getPlayerPtr();
            if (!player.isEmpty())
            {
                sampleTrace(player, 0.f, true);
                if (mCrossing)
                {
                    const char* reason = "cancelled";
                    if (player.getClass().getCreatureStats(player).isDead())
                        reason = "death";
                    else if (mArrivedCleanly)
                        reason = "arrived";
                    else if (mBlockage.mType != WalkBlockage::Type::None)
                        reason = walkFailureKey(mBlockage.mType);
                    else if (mCrossing->mPlan.mOneWay && mCrossing->mCommitted && mCrossing->mPlan.mPath.empty())
                        reason = "one-way-complete";
                    Log(Debug::Info) << "[a11y] autowalk crossing ended reason=" << reason
                                     << " confirmed=" << mCrossing->mConfirmed << " committed=" << mCrossing->mCommitted
                                     << " acceptedLoss=" << mCrossing->mDamageTaken;
                }
            }
            if (!mArrivedCleanly || mTrace.mHurt)
                reportTrace(mArrivedCleanly ? "arrived" : mUnreachable ? "refused" : "stopped");
            clearWalkControls(player);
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
        mCheckingKeyDoor = false;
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
        if (!hasPendingTiles(*navigator))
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

    bool AutoWalker::rebuildPath(bool initial, const CrossingPlan* offered)
    {
        mBlockage.mMapLoading = false;
        const WalkLeg previous{ mProgressive, mStablePath };
        if (!buildRoute(initial, offered))
        {
            Log(Debug::Info) << std::dec << "[a11y] autowalk route failed reason=" << walkFailureKey(mBlockage.mType)
                             << " initial=" << initial << " recheck=" << bool(offered)
                             << " mesh-retries=" << mPartialRetries;
            return false;
        }
        if (!mLandRoute || mCrossing || mApproachingJump || !mPathFinder.isPathConstructed())
            return true;
        const auto player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            CrossingPlan plan;
            switch (checkTerrain(player, mPathFinder.getPath(), plan))
            {
                case TerrainRoute::Clear:
                {
                    if (offered && offered->crossesField() && !mProgressive)
                    {
                        if (auto through = recheckField(player, *offered))
                        {
                            offerCrossing(std::move(*through));
                            return true;
                        }
                    }
                    // A refreshed mesh can replace a short, blocked detour
                    // with a much longer walk. Use the new length without
                    // counting the replan as movement or resetting the timer.
                    if (initial && !offered && !mProgressive && !mLongDetour && mHasPtrTarget
                        && !mTarget.getClass().isActor() && player.getCell()->isExterior())
                        describeDetour(player);
                    const WalkLeg current{ mProgressive, mStablePath };
                    if (current.shouldRemeasure(previous))
                    {
                        const float remaining
                            = remainingWalkDistance(player.getRefData().getPosition().asVec3(), mPathFinder.getPath());
                        if (previous.mStable && !mStablePath)
                            Log(Debug::Info) << "[a11y] autowalk replaced detour best=" << mBestPathRemaining
                                             << " remaining=" << remaining << " elapsed=" << mTimeSinceProgress;
                        mBestPathRemaining = remaining;
                    }
                    return true;
                }
                case TerrainRoute::Offer:
                    plan.mOnwardGuide = mPathFinder.getPath();
                    offerCrossing(std::move(plan));
                    return true;
                case TerrainRoute::Detour:
                    Log(Debug::Info) << std::dec
                                     << "[a11y] autowalk terrain detour objects=" << plan.mTerrainObjects.size()
                                     << " span=" << plan.mSpan << " waypoints=" << plan.mApproach.size();
                    mPathFinder.clearPath();
                    for (const auto& p : plan.mApproach)
                        mPathFinder.addPointToPath(p);
                    mStablePath = true;
                    continue;
                case TerrainRoute::Unsafe:
                    // The requested destination may itself be on a damage
                    // field. Offer only the checked approach and exposure.
                    if (initial && !offered)
                    {
                        auto local = directCrossing(player, targetPosition());
                        if (local && local->crossesField() && local->mStopDamagePerSecond)
                        {
                            offerCrossing(std::move(*local));
                            return true;
                        }
                    }
                    break;
            }
            break;
        }
        mPathFinder.clearPath();
        mBlockage.mType = WalkBlockage::Type::UnsafeTerrain;
        mUnreachable = true;
        return false;
    }

    bool AutoWalker::buildRoute(bool initial, const CrossingPlan* offered)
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
        const bool submerged = !map && !road && world->getRayCasting() && player.isInCell()
            && walkSurface(*world, player).mDeepWater(rawEnd);
        // Being able to swim at the destination does not make the route
        // from the player's feet to the water safe.
        const bool atSurface = world->getRayCasting() && player.isInCell()
            && (!world->isFlying(player) || submerged
                || (rawEnd.z() <= start.z() + Constants::sStepSizeUp
                    && walkSurface(*world, player).step(start, start, false)));
        mLandRoute = atSurface && (!submerged || !world->isSwimming(player));
        const auto flags = playerNavigatorFlags(mLandRoute);
        // Several interaction points and a reverse guide often lead
        // through the same shallows. Give those candidates one shared
        // detour budget before trying the mixed route search.
        int waterBudget = WalkSurface::sDetourBudget;
        if (mLandRoute && world->isSwimming(player))
        {
            mStartedSwimming = initial && mShoreAttempts == 0;
            mPathFinder.clearPath();
            return true;
        }
        std::optional<CrossingPlan> directDive;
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
                // A direct descent can be shorter than a surface search, but
                // low air is still a decision. Prefer a closer dive turn if
                // available and retain the clear diagonal as a fallback.
                bool prompt = false;
                if (submerged && (world->isSubmerged(player) || rawEnd.z() < start.z()))
                {
                    CrossingPlan dive;
                    dive.mGoal = rawEnd;
                    dive.mSubmergedStart = world->isSubmerged(player);
                    dive.mPassage = dive.mSubmergedStart;
                    dive.mDepth = waterLevelAt(player, rawEnd).value_or(start.z()) - rawEnd.z();
                    dive.mPath.push_back(rawEnd);
                    directDive = remainingWaterCrossing(player, dive);
                    if (directDive)
                        updateCrossingRisk(player, *directDive);
                    prompt = !directDive || directDive->mDive.shortOfAir() || directDive->mLowFatigue
                        || directDive->mInCombat;
                }
                if (!prompt)
                {
                    mStablePath = true;
                    mEffectiveTarget = rawEnd;
                    mPathFinder.buildStraightPath(rawEnd);
                    return true;
                }
            }
        }
        DetourNavigator::AreaCosts costs = defaultAreaCosts();
        DetourNavigator::Navigator* navigator = world->getNavigator();
        // PathFinder can synthesize a straight route for an unregistered agent.
        const auto routeMesh = navigator ? navigator->getNavMesh(bounds) : nullptr;
        const auto previousVersion = mRouteVersion;
        mRouteVersion = routeMesh ? routeMesh->lock()->getVersion() : DetourNavigator::Version{};
        if (navigator && !routeMesh && !world->isFlying(player) && !world->isSwimming(player))
        {
            mPathFinder.clearPath();
            mBlockage.mType = WalkBlockage::Type::NoNavigation;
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
                            || !avoidDeepWater(
                                walkSurface(*world, player), start, mPathFinder, mStablePath, waterBudget)))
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
        const auto projectGoal = [&]() -> std::optional<osg::Vec3f> {
            if (!navigator)
                return std::nullopt;
            // Project a two-dimensional map pin in a narrow vertical column
            // first. The player's Z can be far above or below the destination.
            const float vertical = map ? Constants::CellSizeInUnits : kNavMeshSnapRadius;
            const auto project = [&](float radius) {
                return DetourNavigator::findNearestNavMeshPosition(
                    *navigator, bounds, rawEnd, { radius, radius, vertical }, flags);
            };
            if (map)
                if (auto pin = project(kArrivalDistance))
                    return pin;
            return project(kNavMeshSnapRadius);
        };
        const auto snapped = projectGoal();
        const bool snappedOk = snapped.has_value();
        osg::Vec3f end = snapped.value_or(rawEnd);
        mEffectiveTarget = end;

        mPathFinder.clearPath();
        // A missing path is different from a direct path. Keep the two separate
        // until we can test the actual support between the endpoints.
        mPathFinder.buildPathByNavMesh(
            player, start, end, bounds, flags, costs, kArrivalDistance, MWMechanics::PathType::Partial);
        const bool waitingForTiles
            = mLandRoute && player.getCell()->isExterior() && (!snappedOk || !mPathFinder.isPathConstructed());
        std::optional<std::deque<osg::Vec3f>> partialMesh;
        if (mLandRoute && !avoidDeepWater(walkSurface(*world, player), start, mPathFinder, mStablePath, waterBudget))
        {
            partialMesh = mPathFinder.getPath();
            mPathFinder.clearPath();
        }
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

        const auto activation = mHasPtrTarget ? Scanner::activationQuery(mTarget) : Scanner::ActivationQuery{};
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
            const float reach = world->getMaxActivationDistance();
            const auto& box = activation.mBounds;
            const bool door = mLandRoute && !submerged && box.valid() && mTarget.getClass().isDoor();
            const auto surface = walkSurface(*world, player);
            for (int index = 0; index < (door ? 2 * samples : samples); ++index)
            {
                const bool perimeter = index >= samples;
                const int i = index % samples;
                const int step = i % 2 ? (i + 1) / 2 : -i / 2;
                const float angle = heading + step * (2.f * std::numbers::pi_v<float> / samples);
                const osg::Vec3f dir(std::cos(angle), std::sin(angle), 0.f);
                const auto probe = perimeter ? doorApproachProbe(box, dir, reach) : rawEnd + dir * (0.8f * reach);
                const float height = perimeter ? box.zMax() - probe.z() + reach : kArrivalDistance;
                const osg::Vec3f extent(kArrivalDistance, kArrivalDistance, height);
                const auto spot = DetourNavigator::findNearestNavMeshPosition(*navigator, bounds, probe, extent, walk);
                if (!spot || activation.at(*spot) != Scanner::ActivationReach::Clear)
                    continue;
                if (perimeter)
                {
                    // A projection may be on a different level. The player
                    // must be able to stand and interact there in the world.
                    const auto floor = surface.step(*spot, *spot, true);
                    if (!floor || activation.at(*floor) != Scanner::ActivationReach::Clear)
                        continue;
                }
                MWMechanics::PathFinder approach;
                approach.buildPathByNavMesh(
                    player, start, *spot, bounds, walk, costs, 0.f, MWMechanics::PathType::Full);
                const auto& path = approach.getPath();
                if (path.empty() || (path.back() - *spot).length() > 1.f
                    || !avoidDeepWater(surface, start, approach, mStablePath, waterBudget))
                    continue;
                if (perimeter)
                    Log(Debug::Info) << "[a11y] autowalk door approach at " << spot->x() << "," << spot->y() << ","
                                     << spot->z();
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
                return activation.at(feet) == Scanner::ActivationReach::Clear;
            if (!reachedWalkPoint(
                    mWaypointKind, feet, rawEnd, end, kArrivalDistance, world->getMaxActivationDistance()))
                return false;
            // Accept a nearby endpoint only on walkable ground. The route
            // must still connect to it, including any direct pathgrid link.
            return !mLandRoute || mWaypointKind == WaypointKind::Exact
                || walkSurface(*world, player).step(feet, feet, true).has_value();
        };
        // A fresh request in water still needs a checked channel, including
        // a second target selected during a dive with little air remaining.
        if (submerged && world->isSwimming(player) && !world->isFlying(player))
        {
            auto plan = planJourney(player, rawEnd, true, reachable, offered, mBlockage.mType,
                { &mPathFinder.getPath() }, activation.mBounds);
            mPathFinder.clearPath();
            if (!plan && directDive)
                plan = std::move(directDive);
            if (!plan)
            {
                mUnreachable = true;
                return false;
            }
            offerCrossing(std::move(*plan));
            return true;
        }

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
        // A missing destination tile at startup can make the edge of a
        // partial path look like an obstacle. Give the mesh a bounded chance
        // to finish before committing to a long detour or a crossing.
        unsigned missingTiles = 0;
        bool wideSearch = false;
        bool distantDetour = false;
        const unsigned startupRetries = waitingForTiles ? 8u : 4u;
        const auto waitForTiles = [&]() {
            if (offered || !navigator || (!missingTiles && mPartialRetries >= startupRetries))
                return false;
            if (!hasPendingTiles(*navigator))
                return false;
            // The navigator builds its tiles independently of game time.
            // Only a new request on dry ground can hold the world still.
            // A replan in motion must never pause combat or a crossing.
            const bool canPause = initial && mLandRoute && !mTargetMoving && player.getCell()->isExterior()
                && world->isOnGround(player) && !world->isSwimming(player) && !mCrossing;
            if (!canPause && !mayWaitForTiles(player))
            {
                Log(Debug::Info) << std::dec << "[a11y] autowalk skipped detour wait missing=" << missingTiles
                                 << " timed=" << crossingEffects(player).hasTimedEffect() << " fighting="
                                 << MWBase::Environment::get().getMechanicsManager()->getActorsFighting(player).size();
                return false;
            }
            if (missingTiles)
            {
                const bool first = mDetourWait.mMissing == 0;
                if (mRecheckedMesh || mTargetMoving
                    || !mDetourWait.advance(missingTiles, mPartialRetries, wideSearch, distantDetour))
                    return false;
                if (first && !canPause)
                    MWGui::A11y::say("#{Interface:AutoWalkLoadingDetour}");
                Log(Debug::Info) << std::dec << "[a11y] autowalk waiting for detour tiles missing=" << missingTiles
                                 << " retries=" << mPartialRetries;
            }
            if (canPause)
                pauseForRoute(true);
            mPathFinder.clearPath();
            ++mPartialRetries;
            mPartialWait = waitingForTiles || missingTiles ? 1.25f : 1.f;
            return true;
        };
        if (waitingForTiles && !connected && navPathOk && navShortfall > 2 * approachRange && waitForTiles())
            return true;
        // A wall or hillside can put most of a long detour behind the
        // destination. Try the mesh from the other end, then ask for a
        // complete walk in the actual direction through those checkpoints.
        // A partial guide can reveal a turn. Only a complete forward
        // path using walk polygons can replace the original route.
        const auto acceptWalk = [&](MWMechanics::PathFinder& candidate) {
            const auto& path = candidate.getPath();
            if (!path.empty() && reachable(path.back())
                && avoidDeepWater(walkSurface(*world, player), start, candidate, mStablePath, waterBudget))
            {
                mEffectiveTarget = candidate.getPath().back();
                mPathFinder = std::move(candidate);
                mStablePath = true;
                connected = true;
                mConversationApproach = mHasPtrTarget;
            }
        };
        const auto connectFromGoal = [&] {
            constexpr auto walk = DetourNavigator::Flag_walk;
            MWMechanics::PathFinder guide;
            guide.buildPathByNavMesh(player, end, start, bounds, walk, costs, 0.f, MWMechanics::PathType::Partial);
            const auto& reverse = guide.getPath();
            std::size_t count = 0;
            if (reverse.size() > 2 && reachable(reverse.front()))
            {
                const auto checkpoints = walkCheckpoints(
                    mPathFinder.getPath(), reverse, std::max(bounds.mHalfExtents.x(), bounds.mHalfExtents.y()));
                count = checkpoints.size();
                MWMechanics::PathFinder candidate;
                candidate.buildPathByNavMesh(
                    player, start, reverse.front(), bounds, walk, costs, 0.f, MWMechanics::PathType::Full, checkpoints);
                acceptWalk(candidate);
            }
            // A missing turn can leave only a point or two on the far
            // side, or none at all. Count unchecked tiles there even when
            // the reverse guide was too short to supply a checkpoint.
            const auto& edge = reverse.empty() ? end : reverse.back();
            if (!connected && !offered && navShortfall > 2 * approachRange && player.getCell()->isExterior()
                && routeMesh && mRouteVersion != previousVersion && mPartialRetries >= 4)
            {
                missingTiles = missingDetourTiles(*routeMesh->lockConst(), navigator->getSettings(), start, end, edge);
            }
            Log(Debug::Info) << std::dec << "[a11y] autowalk mesh from goal points=" << reverse.size()
                             << " gap=" << (edge - start).length() << " checkpoints=" << count
                             << " connected=" << connected << " missing=" << missingTiles
                             << " revision=" << mRouteVersion.mRevision << " forward=" << navPathOk;
        };
        // At the water's edge the first land path may be absent or fail
        // the support checks. The far bank can still be loading. Give it
        // the same bounded check after the ordinary startup retries.
        const bool checkFarSide = routeMesh && !offered && player.getCell()->isExterior()
            && mPartialRetries >= startupRetries && horizToTarget > 2 * approachRange;
        if (mLandRoute && !submerged && !connected && (navPathOk || checkFarSide))
            connectFromGoal();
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
                        Log(Debug::Info) << std::dec << "[a11y] autowalk recovery detour from partial route, "
                                         << link.size() << " waypoints";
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
        std::optional<std::deque<osg::Vec3f>> partialGrid;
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
                    {
                        auto checked = checkedPathgrid(walkSurface(*world, player), start, candidate.getPath(),
                            reachable, world->isSlowFalling(player) ? 0.f : player.getClass().getJump(player));
                        if (!checked.isPathConstructed() && candidate.getPath().size() > 1)
                            partialGrid = candidate.getPath();
                        candidate = std::move(checked);
                    }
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

        if (mLandRoute && connected && offered && !offered->crossesField() && !usedPathgrid)
        {
            // New tiles may connect an ordinary walk while the player is
            // listening. Keep the original jump or swim if it still checks out.
            CrossingPlan terrain;
            if (checkTerrain(player, mPathFinder.getPath(), terrain) == TerrainRoute::Clear)
            {
                auto failure = WalkBlockage::Type::None;
                auto same = planJourney(player, rawEnd, submerged, reachable, offered, failure, {}, activation.mBounds);
                if (same && !same->mPath.empty() && offered->sameCrossing(*same))
                {
                    same->mWalkAround = true;
                    offerCrossing(std::move(*same));
                    return true;
                }
            }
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
                const bool searchGround = (!offered || offered->mDescentAim) && routeMesh && !mTargetMoving && !map
                    && !road && (player.getCell()->isExterior() || submerged);
                WalkMesh ground;
                GroundRoute corridor;
                if ((!searchGround || submerged) && waitForTiles())
                    return true;
                bool groundLimited = false;
                // The direct query may have stopped under a ledge even
                // though a distant ramp reaches the far side of the target.
                if (searchGround)
                {
                    const auto began = std::chrono::steady_clock::now();
                    const auto& half = bounds.mHalfExtents;
                    const float radius = std::max(half.x(), half.y());
                    const auto& settings = navigator->getSettings();
                    const auto& recast = settings.mRecast;
                    ground = collectWalkMesh(routeMesh->lock()->getQuery(), recast, half, start, rawEnd,
                        std::max(3 * approachRange, 20 * radius));
                    corridor
                        = [&](const osg::Vec3f& from, const osg::Vec3f& to, std::span<const osg::Vec3f> via) {
                              std::deque<osg::Vec3f> path;
                              const auto status = DetourNavigator::findPath(*navigator, bounds, from, to,
                                  DetourNavigator::Flag_walk, costs, 0.f, via, std::back_inserter(path));
                              if (status != DetourNavigator::Status::Success)
                                  path.clear();
                              return path;
                          };
                    const auto wait = [&] {
                        // Count the same neighbourhood throughout the wait.
                        // Comparing the last few tiles beside the door to an
                        // entire hillside would hide real loading progress.
                        if (mRecheckedMesh || !hasPendingTiles(*navigator))
                            return false;
                        const bool growing = ground.canGrow(radius);
                        wideSearch = mDetourWait.mWide || growing;
                        distantDetour = wideSearch && ground.mNearest > 20 * radius && world->isOnGround(player)
                            && !world->isSwimming(player);
                        if (!wideSearch)
                            return waitForTiles();
                        const float tileSize
                            = DetourNavigator::fromNavMeshCoordinates(recast, DetourNavigator::getTileSize(recast));
                        const int range = static_cast<int>(std::ceil(Constants::CellSizeInUnits / tileSize));
                        missingTiles = std::max(missingTiles,
                            missingDetourTiles(*routeMesh->lockConst(), settings, start, rawEnd, start, range));
                        return waitForTiles();
                    };
                    // Try a short, physically checked connection before
                    // waiting for an entire cell. If that path does not
                    // survive the normal safety checks, keep the wait.
                    const bool local = initial && !offered && !submerged && !mRecheckedMesh && !ground.mAreas.empty()
                        && !ground.mAreas.front().mNearGoal.empty() && hasPendingTiles(*navigator)
                        && !missingDetourTiles(*routeMesh->lockConst(), settings, start, rawEnd, start)
                        && mDetourWait.tryLocalConnection(ground.mNearest, radius);
                    WalkMeshStats stats;
                    // A submerged endpoint needs a route to the bank, never
                    // a projected ground path straight to the target.
                    const auto path = submerged ? std::deque<osg::Vec3f>{}
                                                : findGroundRoute(
                                                    ground, walkSurface(*world, player), start, rawEnd, reachable,
                                                    corridor, [&] { return !local && wait(); }, stats);
                    if (!path.empty())
                    {
                        MWMechanics::PathFinder candidate;
                        for (const auto& point : path)
                            candidate.addPointToPath(point);
                        acceptWalk(candidate);
                    }
                    if (local && !connected)
                        stats.mWaiting = wait();
                    Log(Debug::Info) << std::dec << "[a11y] autowalk ground search polygons=" << ground.mParents.size()
                                     << " areas=" << ground.mAreas.size() << " nearest=" << ground.mNearest
                                     << " closest=" << ground.mClosest.x() << "," << ground.mClosest.y() << ","
                                     << ground.mClosest.z() << " pairs=" << stats.mPairs
                                     << " startLinks=" << stats.mInitialLinks << " startChecks=" << stats.mInitialChecks
                                     << " unsupported=" << stats.mNoSupport << " steep=" << stats.mTooSteep
                                     << " blocked=" << stats.mBlocked << " water=" << stats.mWater << " local=" << local
                                     << " waiting=" << stats.mWaiting << " approaches=" << stats.mApproaches
                                     << " targets=" << stats.mTargets << " edges=" << stats.mEdges
                                     << " checked=" << stats.mChecked << " joined=" << stats.mJoined
                                     << " paths=" << stats.mPaths << " steps=" << stats.mSteps
                                     << " limited=" << stats.mLimited << " connected=" << connected << " ms="
                                     << std::chrono::duration_cast<std::chrono::milliseconds>(
                                            std::chrono::steady_clock::now() - began)
                                            .count();
                    groundLimited = stats.mLimited;
                    if (stats.mWaiting)
                        return true;
                    if (connected)
                    {
                        mFallArrestEnabled = true;
                        mBlockage = {};
                        return true;
                    }
                }
                const auto mesh = navigator ? navigator->getNavMesh(bounds) : nullptr;
                const auto version = mesh ? mesh->lock()->getVersion() : DetourNavigator::Version{};
                WalkGuides guides{ partialMesh ? &*partialMesh : &mPathFinder.getPath(),
                    partialGrid ? &*partialGrid : nullptr };
                guides.mGroundLimited = groundLimited;
                if (searchGround)
                {
                    guides.mGround = &ground;
                    guides.mRoute = std::move(corridor);
                }
                if (!offered && !mRecheckedMesh && mesh)
                    guides.mRefresh = [&] { return mesh->lock()->getVersion() != version; };
                const bool finalMeshCheck = !offered && mesh
                    && (missingTiles || (mRecheckedMesh && !mTargetMoving && player.getCell()->isExterior()));
                const auto nearGoal = [&] {
                    return missingDetourTiles(*mesh->lockConst(), navigator->getSettings(), start, rawEnd, rawEnd);
                };
                const unsigned before = finalMeshCheck ? nearGoal() : 0;
                auto plan = planJourney(
                    player, rawEnd, submerged, reachable, offered, mBlockage.mType, guides, activation.mBounds);
                // Tiles can finish while the geometry search is running.
                // Give a newly connected walk priority before offering a hazard
                // or reporting an incomplete search. Never delay a confirmation.
                const bool retry = plan ? !plan->mPath.empty() : isIncompleteRoute(mBlockage.mType);
                if (mBlockage.mType == WalkBlockage::Type::NavigationChanged
                    || (retry && guides.mRefresh && guides.mRefresh()))
                {
                    Log(Debug::Info) << "[a11y] autowalk rechecking after navigation update";
                    mRecheckedMesh = true;
                    mBlockage = {};
                    mPathFinder.clearPath();
                    mPartialWait = 0.1f;
                    return true;
                }
                // During the final search the missing turn may have
                // finished loading. Check just the mesh in this frame
                // without waiting or starting another geometry search.
                if (retry && finalMeshCheck)
                {
                    mRouteVersion = mesh->lockConst()->getVersion();
                    if (mRouteVersion != version)
                    {
                        // The original projection can be on a different
                        // island when the target tile was still missing.
                        // Reproject before trying the reverse guide again.
                        missingTiles = 0;
                        end = projectGoal().value_or(rawEnd);
                        MWMechanics::PathFinder fresh;
                        fresh.buildPathByNavMesh(player, start, end, bounds, DetourNavigator::Flag_walk, costs,
                            kArrivalDistance, MWMechanics::PathType::Partial);
                        acceptWalk(fresh);
                        if (!connected)
                            connectFromGoal();
                        else
                            Log(Debug::Info) << "[a11y] autowalk found walk after projecting the updated destination";
                        if (connected)
                        {
                            mBlockage = {};
                            return true;
                        }
                        if (!plan && before)
                            mBlockage.noteMapProgress(before, nearGoal(), hasPendingTiles(*navigator));
                    }
                }
                mPathFinder.clearPath();
                if (plan)
                {
                    if (plan->mPath.empty())
                    {
                        // A physically connected walk can leave the mesh and
                        // rejoin it on the far side. Keep all land safeguards.
                        for (const auto& p : plan->mApproach)
                            mPathFinder.addPointToPath(p);
                        mStablePath = mFallArrestEnabled = true;
                        mEffectiveTarget = plan->mApproach.back();
                        mConversationApproach = mHasPtrTarget;
                    }
                    else
                        offerCrossing(std::move(*plan));
                    return true;
                }
                Log(Debug::Info) << "[a11y] autowalk rejected disconnected route, navShortfall=" << navShortfall
                                 << " pgShortfall=" << pgShortfall << " height=" << rawEnd.z() - start.z();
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
            Log(Debug::Warning) << std::dec << "[a11y] autowalk repath: agentHalfExtents=(" << bounds.mHalfExtents.x()
                                << "," << bounds.mHalfExtents.y() << "," << bounds.mHalfExtents.z()
                                << ") shapeType=" << static_cast<int>(bounds.mShapeType) << " start=(" << start.x()
                                << "," << start.y() << "," << start.z() << ")"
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
            if (mCrossing)
                return true;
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

    bool AutoWalker::walkAroundStall(const MWWorld::Ptr& player, const osg::Vec3f& pos, const MWWorld::Ptr& actor)
    {
        // A ray to the waypoint can still succeed while the actor is
        // wedged. Avoid the spot immediately in front on this attempt.
        // A repeated stall can obstruct the turn itself. Only replace
        // those points with a checked walk to the first point beyond
        // contact. Keep the original route when passing a moving actor.
        const auto& path = mPathFinder.getPath();
        if (!mLandRoute || path.empty() || mApproachingJump)
            return false;
        auto& world = *MWBase::Environment::get().getWorld();
        const auto surface = walkSurface(world, player);
        const float yaw = player.getRefData().getPosition().rot[2];
        std::optional<WalkOccupant> occupant;
        if (!actor.isEmpty())
        {
            occupant = WalkOccupant{ actor.getRefData().getPosition().asVec3(), world.getHalfExtents(actor) };
            const auto& feet = occupant->mFeet;
            const auto& half = occupant->mHalf;
            Log(Debug::Info) << "[a11y] autowalk recovery stall actor at " << feet.x() << "," << feet.y() << ","
                             << feet.z() << " half=" << half.x() << "," << half.y() << "," << half.z();
        }
        std::size_t rejoin = occupant ? 0 : stallRejoin(path, pos, surface.mHalf, yaw);
        const bool wider = !occupant && !mTargetMoving && player.getCell()->isExterior();
        std::deque<osg::Vec3f> around;
        if (!wider || mRecoveryAttempts <= 2)
            around = stallDetour(surface, pos, path[rejoin], yaw, occupant ? &*occupant : nullptr);
        if (wider && around.empty())
            around = detourPastTurn(surface, pos, path, yaw, rejoin, mSafeTrail);
        const auto goal = path[rejoin];
        if (around.empty())
            return false;
        float length = 0.f;
        auto last = pos;
        for (const auto& point : around)
        {
            length += (point - last).length();
            last = point;
        }
        CrossingPlan check;
        if (checkTerrain(player, around, check) != TerrainRoute::Clear)
            return false;
        for (std::size_t i = 0; i < rejoin; ++i)
            mPathFinder.popFrontPoint();
        mStablePath = true;
        mBypass = std::move(around);
        mBypassReplacesTurn = rejoin != 0;
        mBypassTime = 3.f + 2 * length / std::max(1.f, player.getClass().getWalkSpeed(player));
        mTimeSinceMove = 0.f;
        mLastPos = pos;
        clearWalkControls(player);
        const auto& next = mBypass.size() > 1 ? mBypass[1] : goal;
        Log(Debug::Info) << std::dec << "[a11y] autowalk recovery stall detour " << mBypass.size()
                         << (occupant ? " around actor" : " around stalled approach") << " replaced=" << rejoin
                         << " goal=" << goal.x() << "," << goal.y() << "," << goal.z()
                         << " first=" << mBypass.front().x() << "," << mBypass.front().y() << "," << mBypass.front().z()
                         << " next=" << next.x() << "," << next.y() << "," << next.z();
        return true;
    }

    bool AutoWalker::beginRecovery(const MWWorld::Ptr& player, const osg::Vec3f& pos, bool oscillating)
    {
        if (mTrace.mElapsed >= mTrace.mNextReport)
            reportTrace(oscillating ? "reversal" : "stall");
        auto& world = *MWBase::Environment::get().getWorld();
        const float yaw = player.getRefData().getPosition().rot[2];
        // The bypass has already been tried. Repeating a static-geometry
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
            // Only a measured step or a planned jump can request takeoff.
            // Repeated stalls are never evidence of a jumpable obstacle.
            // A failed correction can leave us at a different contact
            // on the slope. Use the next existing attempt to look around
            // that contact instead of repeating a step into the slope.
            if (mLandRoute && !mTargetMoving && player.getCell()->isExterior()
                && (mRecoveryAttempts == 3 || (mRecoveryAttempts == 4 && shiftedStall(mRecentStalls, radius)))
                && walkAroundStall(player, pos))
                return true;
            if (mLandRoute && mRecoveryAttempts <= 2 && !mPathFinder.getPath().empty())
            {
                // A new obstruction can cover the corner itself. Rejoin the
                // following leg only if we can physically walk the replacement.
                const auto& nodes = mPathFinder.getPath();
                const bool skipCorner = nodes.size() > 1 && (nodes.front() - pos).length() < 3 * radius
                    && (nodes[1] - pos).length() < 512.f;
                const auto goal = nodes[skipCorner ? 1 : 0];
                const bool retry = mRecoveryAttempts == 2;
                if (retry && walkAroundStall(player, pos))
                    return true;
                auto path = cornerDetour(surface, pos, goal, skipCorner, retry ? std::optional(yaw) : std::nullopt);
                CrossingPlan terrain;
                if (!path.empty() && checkTerrain(player, path, terrain) == TerrainRoute::Clear)
                {
                    if (skipCorner)
                        mPathFinder.popFrontPoint();
                    mStablePath = true;
                    mBypass = std::move(path);
                    mBypassReplacesTurn = skipCorner;
                    mBypassTime = 5.f;
                    mTimeSinceMove = 0.f;
                    const auto& turn = mBypass.front();
                    Log(Debug::Info) << std::dec << "[a11y] autowalk recovery " << trigger << " detour "
                                     << mBypass.size() << " retry=" << retry << " first=" << turn.x() << "," << turn.y()
                                     << "," << turn.z();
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
                CrossingPlan terrain;
                const auto end = pos + dir * (distance + radius);
                if (!surface.connects(pos, end) || checkTerrain(player, { end }, terrain) != TerrainRoute::Clear)
                    continue;
                mRecoveryOrigin = pos;
                mRecoveryDir = side;
                mRecoveryTimer = distance / speed;
                Log(Debug::Info) << "[a11y] autowalk recovery " << trigger << " step"
                                 << " direction=" << dir.x() << "," << dir.y() << " from=" << pos.x() << "," << pos.y()
                                 << "," << pos.z();
                return true;
            }
            // If neither a short correction nor a safe sidestep was
            // possible, there may never be a second attempt at this turn.
            if (mLandRoute && mRecoveryAttempts == 1 && !mTargetMoving && player.getCell()->isExterior()
                && walkAroundStall(player, pos))
                return true;
            // A stable detour may have been built while tiles were missing.
            // If it has pinned the player and no ordinary sidestep fits,
            // let the caller rebuild from here once on the updated mesh.
            // This goes through the normal route, hazard and consent checks.
            if (mLandRoute && mStablePath && !mFinalApproach && !mApproachingJump && !mRecheckedMesh
                && mLastOpenedDoorTimer <= 0.f && !oscillating && mRecoveryAttempts == 1)
            {
                const auto* navigator = world.getNavigator();
                const auto mesh = navigator ? navigator->getNavMesh(world.getPathfindingAgentBounds(player)) : nullptr;
                if (mesh && mesh->lock()->getVersion() != mRouteVersion)
                {
                    mRecheckedMesh = true;
                    mTimeSinceRepath = 0.f;
                    Log(Debug::Info) << "[a11y] autowalk recovery stall checking updated navigation at " << pos.x()
                                     << "," << pos.y() << "," << pos.z();
                    return true;
                }
            }
            // There may be room for a shorter, accurately steered step
            // when neither running sidestep fits. Rejoin the same corner
            // on foot. No shortcut, takeoff or change of level is allowed.
            const auto& path = mPathFinder.getPath();
            // The very last tread can be within a footprint, yet still
            // below activation height. Rejoin it from a different angle
            // only if the target is actually usable from that tread.
            const bool finalStep = path.size() == 1 && mHasPtrTarget && !mTargetMoving && player.getCell()->isExterior()
                && Scanner::activationQuery(mTarget).at(path.front()) == Scanner::ActivationReach::Clear;
            if (mLandRoute && !oscillating && !mApproachingJump && (path.size() > 1 || finalStep)
                && !surface.mDeepWater(pos))
            {
                if (const auto shift = approachSideStep(surface, pos, path.front(), preferred))
                {
                    // Return to ordinary steering only after taking the
                    // corrective step. Including the original waypoint
                    // here can make the turn look passed before we move.
                    mBypass = { *shift };
                    mBypassTime = 3.f + 8 * radius / std::max(1.f, cls.getWalkSpeed(player));
                    mTimeSinceMove = 0.f;
                    mLastPos = pos;
                    mStablePath = true;
                    clearWalkControls(player);
                    Log(Debug::Info) << std::dec << "[a11y] autowalk recovery stall short step at " << pos.x() << ","
                                     << pos.y() << "," << pos.z() << " attempt=" << mRecoveryAttempts;
                    return true;
                }
            }
        }
        Log(Debug::Info) << "[a11y] autowalk recovery " << trigger << " no safe landing";
        if (!mPathFinder.getPath().empty())
        {
            const auto& next = mPathFinder.getPath().front();
            Log(Debug::Info) << std::dec << "[a11y] autowalk stopped at " << pos.x() << "," << pos.y() << "," << pos.z()
                             << " next " << next.x() << "," << next.y() << "," << next.z()
                             << " distance=" << (next - pos).length() << " remaining=" << mPathFinder.getPathSize()
                             << " grounded=" << world.isOnGround(player) << " attempt=" << mRecoveryAttempts;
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

        const auto stop = [&](const char* reason, WalkBlockage::Type type = WalkBlockage::Type::Obstacle) {
            Log(Debug::Info) << "[a11y] autowalk step-charge stopped: " << reason << " reason=" << walkFailureKey(type)
                             << " at=" << pos.x() << "," << pos.y() << "," << pos.z();
            controls->mJump = controls->mRun = false;
            controls->mPitchChange = 0.f;
            mBlockage.mType = type;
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
                return stop("no safe landing", WalkBlockage::Type::StepJump);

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

    void AutoWalker::accountCrossingDamage(float amount, const MWWorld::ConstPtr& terrain)
    {
        if (mActive && amount > 0.f)
            (terrain.isEmpty() ? mTrace.mFall : mTrace.mTerrain) += amount;
        if (!mHasPrevHealth || !mCrossing || !mCrossing->mCommitted || amount <= 0.f)
            return;
        const auto& plan = mCrossing->mPlan;
        if (terrain.isEmpty())
        {
            if (plan.mDrop <= 0.f)
                return;
        }
        else if (std::find(plan.mTerrainObjects.begin(), plan.mTerrainObjects.end(), terrain.getCellRef().getRefNum())
            == plan.mTerrainObjects.end())
            return;

        // Only subtract a known, accepted source from the monitor's baseline.
        // The estimate isn't a cap on consent. Unrelated damage, even
        // on the same frame, still counts towards the normal arrest.
        mCrossing->mDamageTaken += amount;
        mPrevHealth -= amount;
    }

    void AutoWalker::accountDrowningDamage(float amount)
    {
        if (!mActive || amount <= 0.f)
            return;
        mTrace.mDrowning += amount;
        if (!mHasPrevHealth || !mCrossing || !mCrossing->committedToWater())
            return;
        mCrossing->mDamageTaken += amount;
        mPrevHealth -= amount;
    }

    bool AutoWalker::checkHazard(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt)
    {
        auto& env = MWBase::Environment::get();
        auto& world = *env.getWorld();
        const auto& stats = player.getClass().getCreatureStats(player);
        if (stats.isDead())
        {
            cancel();
            return true;
        }
        const float health = stats.getHealth().getCurrent();
        const bool hurt = mHasPrevHealth && health < mPrevHealth;
        const bool fighting = hurt && !env.getMechanicsManager()->getActorsFighting(player).empty();
        // An attack on the approach invalidates the decision to enter danger.
        // Leave the player where they are. Never snap back for combat damage
        // or interrupt a committed jump or swim to report a hit.
        if (fighting && awaitingCrossing() && !mCrossing->mAnnounced)
            Log(Debug::Info) << "[a11y] autowalk hit before offer loss=" << mPrevHealth - health
                             << " health=" << health;
        if (fighting && mCrossing && mCrossing->mConfirmed && !mCrossing->mCommitted && !mCrossing->mPlan.mInCombat)
        {
            // A new attacker changes the choice. Hold at the current
            // position and let the next paused frame include the hit.
            clearWalkControls(player);
            mCrossing->replanFrom(player.getCell(), pos);
            Log(Debug::Info) << "[a11y] autowalk approach hit health=" << health;
        }
        if (hurt && !fighting)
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

        // An attacker can pin the player before the first recovery turn.
        // Catch a standstill or a hit while sliding without local progress.
        // Never interrupt a crossing or a jump.
        const bool blocked = (!mBypass.empty() && mRecoveryAttempts > 0)
            || pinnedOnWalk(mTimeSinceMove, mTimeSinceProgress, mTimeInOscBubble);
        const bool trapped = fighting && blocked && !mProgressive && mHasPtrTarget && !mTarget.getClass().isActor()
            && player.getCell()->isExterior();
        if (fighting && (mLongDetour || trapped) && !mContinuedAfterHit && !mCrossing && !mApproachingJump
            && mStepChargePhase == StepCharge::None && !mLeavingWater && world.isOnGround(player)
            && !world.isSwimming(player) && !world.isWalkingOnWater(player) && !world.isFlying(player)
            && stats.getHealth().getRatio() <= 0.5f)
        {
            clearWalkControls(player);
            mHurtAt = pos;
            world.getTimeManager()->pause(sRoutePauseTag);
            // The last movement may still be queued. Snapshot the
            // position and announce the choice on the first paused frame.
            return true;
        }

        // Retain the last safe crest throughout a swim or a burst of damage.
        // Fall protection uses this same trail when descending a steep slope.
        mWalkClock += dt;
        if (!mLeavingWater && (!mCrossing || !mCrossing->mCommitted) && mHazardGrace <= 0.f && world.isOnGround(player)
            && !world.isFlying(player) && !world.isSwimming(player) && !world.isWalkingOnWater(player))
        {
            mSafeTrail.emplace_back(mWalkClock, pos);
            while (mWalkClock - mSafeTrail.front().first > kSafeTrailWindow)
                mSafeTrail.pop_front();
        }
        return false;
    }

    bool AutoWalker::seekSwimRoute(const MWWorld::Ptr& player, const osg::Vec3f& pos)
    {
        auto& world = *MWBase::Environment::get().getWorld();
        const bool initial = !mShoreWait.waiting();
        if (!initial)
        {
            if (!mayWaitForTiles(player))
                return false;
            if (mSwimTime < mShoreWait.mNextCheck)
                return true;
        }

        auto goal = targetPosition();
        if (mHasPtrTarget && !mTarget.getClass().isActor())
            goal = Scanner::nearestBoundsPoint(walkBoundsProbe(pos, goal, mTarget.getClass().isDoor()), mTarget);
        const auto activation = mHasPtrTarget ? Scanner::activationQuery(mTarget) : Scanner::ActivationQuery{};
        const auto reachable = [&](const osg::Vec3f& feet) {
            if (mHasPtrTarget)
                return activation.at(feet) == Scanner::ActivationReach::Clear;
            return reachedWalkPoint(
                mWaypointKind, feet, goal, goal, kArrivalDistance, world.getMaxActivationDistance());
        };
        const auto search = [&]() {
            mBlockage.mMapLoading = false;
            if (auto plan
                = planJourney(player, goal, false, reachable, nullptr, mBlockage.mType, {}, activation.mBounds))
            {
                mStartedSwimming = false;
                mLeavingWater = false;
                offerCrossing(std::move(*plan));
                return true;
            }
            return false;
        };

        // A bank can lie outside the ready part of the map on the
        // first frame. Try immediately, then keep the controls clear
        // while missing local tiles finish. No wait on a known hazard.
        const auto* navigator = world.getNavigator();
        const auto mesh = navigator ? navigator->getNavMesh(world.getPathfindingAgentBounds(player)) : nullptr;
        const auto missing = [&]() {
            // The nearest landing can be far to one side even when the
            // destination is directly overhead. Include the surrounding
            // cell, bounded for custom navigation settings.
            const auto& settings = navigator->getSettings();
            const auto width = DetourNavigator::getRealTileSize(settings.mRecast);
            const int range = static_cast<int>(std::clamp(std::ceil(Constants::CellSizeInUnits / width), 1.f, 12.f));
            return missingDetourTiles(*mesh->lockConst(), settings, pos, targetPosition(), pos, range);
        };
        if (initial)
        {
            if (mesh && player.getCell()->isExterior() && !mTargetMoving)
                mShoreWait.mMissing = missing();
            if (search())
                return true;
        }
        if (!mesh || !mShoreWait.mMissing || !isIncompleteRoute(mBlockage.mType))
            return false;
        const bool safe = !initial || mayWaitForTiles(player);
        const bool pending = hasPendingTiles(*navigator);
        const unsigned remaining = missing();
        if (initial)
            Log(Debug::Info) << std::dec << "[a11y] autowalk shore tiles missing=" << mShoreWait.mMissing
                             << " remaining=" << remaining << " pending=" << pending << " safe=" << safe;
        // The exit may be ready long before the queue is empty. A
        // mesh probe can end the wait, but only the complete search
        // below may offer a crossing.
        bool connected = false;
        if (safe && pending && remaining && remaining < mShoreWait.mMissing)
        {
            MWMechanics::PathFinder guide;
            guide.buildPathByNavMesh(player, pos, goal, world.getPathfindingAgentBounds(player),
                DetourNavigator::Flag_walk | DetourNavigator::Flag_swim, DetourNavigator::AreaCosts{}, 0.f,
                MWMechanics::PathType::Partial);
            connected = !guide.getPath().empty() && reachable(guide.getPath().back());
        }
        const unsigned before = mShoreWait.mMissing;
        const auto action = mShoreWait.advance(remaining, mSwimTime, pending && !connected, safe);
        if (action == ShoreTileWait::Action::Wait)
        {
            if (initial)
            {
                MWGui::A11y::say("#{Interface:AutoWalkLoadingDetour}");
                Log(Debug::Info) << std::dec << "[a11y] autowalk waiting for shore tiles missing=" << remaining;
            }
            return true;
        }
        if (action == ShoreTileWait::Action::Retry)
        {
            Log(Debug::Info) << std::dec
                             << "[a11y] autowalk rechecking swim after navigation update missing=" << remaining
                             << " elapsed=" << mSwimTime << " connected=" << connected;
            if (search())
                return true;
            mBlockage.noteMapProgress(before, missing(), hasPendingTiles(*navigator));
        }
        else
            mBlockage.noteMapProgress(before, remaining, pending);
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
            // The uphill edge of the body can be on the ramp while the
            // floor under its centre still fails the land planner's depth
            // margin. Finish the checked exit before asking for a new walk.
            CrossingPlan terrain;
            if (mShore && walkSurface(world, player).blockedStep(pos, pos, false) == WalkSurface::StepFailure::Water
                && walkSurface(world, player, 0.f)
                       .canFinishWading(pos, *mShore, player.getRefData().getPosition().rot[2])
                && checkTerrain(player, { *mShore }, terrain) == TerrainRoute::Clear)
            {
                Log(Debug::Info) << "[a11y] autowalk wading onto bank from=" << pos.x() << "," << pos.y() << ","
                                 << pos.z() << " bank=" << mShore->x() << "," << mShore->y() << "," << mShore->z();
            }
            else
            {
                mStartedSwimming = false;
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
        }
        const auto stop = [&]() {
            if (mBlockage.mType == WalkBlockage::Type::None)
                mBlockage.mType = WalkBlockage::Type::Shore;
            Log(Debug::Info) << "[a11y] autowalk no safe shore after " << mSwimTime << " seconds"
                             << " reason=" << walkFailureKey(mBlockage.mType) << " position=" << pos.x() << ","
                             << pos.y() << "," << pos.z();
            mUnreachable = true;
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
            mShoreWait = {};
            Log(Debug::Info) << "[a11y] autowalk surfacing";
        }
        mSwimTime += dt;
        const float yaw = player.getRefData().getPosition().rot[2];
        const float depth = player.getCell()->getWaterLevel() - pos.z();
        const float surfaceDepth = 2 * world.getHalfExtents(player, true).z()
            * world.getStore().get<ESM::GameSetting>().find("fSwimHeightScale")->mValue.getFloat();
        const bool submerged = world.isSubmerged(player) || depth > surfaceDepth + 4.f;
        if (mSwimTime > 15.f)
            return stop();
        float distance = depth;
        if (!submerged && !mShore)
        {
            if (!mShoreWait.waiting())
                mShore = walkSurface(world, player).shore(pos, targetPosition());
            if (!mShore)
            {
                // Local recovery is deliberately short. A fresh request from
                // open water can also offer a checked swim to the target bank.
                if (mStartedSwimming && mShoreAttempts == 1 && swimming && seekSwimRoute(player, pos))
                    return true;
                return stop();
            }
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

    void AutoWalker::offerCrossing(CrossingPlan plan)
    {
        // A replan can find a hazard partway through a normal walk. Drop
        // the old command now, before the next physics step or announcement.
        clearWalkControls(MWBase::Environment::get().getWorld()->getPlayerPtr());
        restorePhasing();
        mPathFinder.clearPath();
        mBlockage = {};
        mFallArrestEnabled = true;
        mCrossing = std::make_unique<Crossing>();
        updateCrossingRisk(MWBase::Environment::get().getWorld()->getPlayerPtr(), plan);
        mCrossing->mPlan = std::move(plan);
        mCrossing->mTarget = targetPosition();
    }

    bool AutoWalker::awaitingCrossing() const
    {
        return mCrossing && !mCrossing->mConfirmed;
    }

    bool AutoWalker::decisionAnnounced() const
    {
        return mAttackAnnounced || (awaitingCrossing() && mCrossing->mAnnounced);
    }

    void AutoWalker::repeatCrossing()
    {
        if (!awaitingCrossing())
            return;
        auto& env = MWBase::Environment::get();
        auto& world = *env.getWorld();
        const auto player = world.getPlayerPtr();
        if (player.isEmpty())
            return cancel();
        const bool details = mCrossing->mAnnounced;
        const auto& stats = player.getClass().getCreatureStats(player);
        if (!details)
        {
            // Pause takes effect on the next frame. Process any hit
            // on the last running frame before presenting the choice.
            // Otherwise a hit that preceded the offer can appear to
            // have happened on the approach just after confirmation.
            auto* time = world.getTimeManager();
            time->pause(sCrossingPauseTag);
            if (!time->isPaused())
                return;
            if ((!mHasPrevHealth || mPrevHealth != stats.getHealth().getCurrent())
                && checkHazard(player, player.getRefData().getPosition().asVec3(), 0.f))
                return;
            auto& plan = mCrossing->mPlan;
            // A submerged player can spend the last breath between the
            // route search and the first actually paused frame.
            if (plan.mSubmergedStart)
            {
                plan.mEffects.mWaterBreathing = crossingEffects(player).mWaterBreathing;
                if (!updateDiveEstimate(player, plan, 0.f))
                {
                    mBlockage.mType = WalkBlockage::Type::DiveStalled;
                    MWGui::A11y::say(routeFailure(mTargetName), true);
                    return cancel();
                }
            }
            updateCrossingRisk(player, plan);
        }
        mCrossing->mAnnounced = true;
        const auto& plan = mCrossing->mPlan;
        if (!details && plan.mDive.mUnderwater > 0.f)
        {
            const auto& dive = plan.mDive;
            const auto& breathing = plan.mEffects.mWaterBreathing;
            Log(Debug::Info) << "[a11y] autowalk dive estimate toDive=" << dive.mToDive
                             << " underwater=" << dive.mUnderwater << " surface=" << dive.mSurface
                             << " breath=" << dive.mBreath
                             << " breathing=" << (breathing.active() ? breathing.mSeconds : 0.f)
                             << " coverage=" << dive.mCoverage << " damage=" << dive.mDamage
                             << " roundTripDamage=" << dive.mRoundTripDamage << " shortOfAir=" << dive.shortOfAir();
        }
        const auto text = describeCrossing(*mCrossing, details);
        Log(Debug::Info) << (details ? "[a11y] autowalk crossing details " : "[a11y] autowalk crossing offered ")
                         << text;
        MWGui::A11y::say(mTargetName + ". " + text, true);
    }

    void AutoWalker::confirmCrossing()
    {
        if (!awaitingCrossing() || !mCrossing->mAnnounced)
            return;
        // Rebuild from current geometry, effects and activation reach, including
        // the search for a safe route. Never start a replacement on a stale key.
        const auto before = dismissCrossing();
        const auto player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        bool alternate = false;
        if (player.isEmpty() || !before->mPlan.atStart(player.getCell(), player.getRefData().getPosition().asVec3()))
            mBlockage.mType = WalkBlockage::Type::PositionChanged;
        else if ((mHasPtrTarget
                     && (mTarget.isEmpty() || mTarget.getCellRef().getCount() <= 0
                         || !mTarget.getRefData().isEnabled()))
            || (targetPosition() - before->mTarget).length2() > 1.f)
            mBlockage.mType = WalkBlockage::Type::TargetChanged;
        else
        {
            if (before->mAtTakeoff)
            {
                auto plan = before->mPlan;
                bool revised = false;
                mBlockage.mType = reassessTakeoff(player, plan, revised);
                if (mBlockage.mType == WalkBlockage::Type::None)
                {
                    offerCrossing(std::move(plan));
                    mCrossing->mAtTakeoff = true;
                }
            }
            // A one-way descent can now be a swim. Recheck the remaining
            // channel to its agreed endpoint, never launch a new descent.
            else if (before->mPlan.mResume)
            {
                if (auto remaining = remainingWaterCrossing(player, before->mPlan))
                    offerCrossing(std::move(*remaining));
            }
            else if (before->mPlan.mOneWay)
            {
                if (auto plan = directCrossing(player, before->mPlan.mGoal))
                    offerCrossing(std::move(*plan));
                else
                    mBlockage.mType = WalkBlockage::Type::NoCrossing;
            }
            else
                alternate = rebuildPath(true, &before->mPlan) && !mCrossing && mPathFinder.isPathConstructed();
        }
        using Reason = WalkBlockage::Type;
        const auto& original = before->mPlan;
        const auto failure = mCrossing ? original.confirmationFailure(mCrossing->mPlan) : mBlockage.mType;
        if (!mCrossing || failure != Reason::None)
        {
            // The navigation mesh may have connected a normal walk while
            // the player listened. Approval never transfers to another route.
            const char* reason = "CrossingChanged";
            if (alternate)
                reason = "CrossingAlternateRoute";
            else if (failure != Reason::None)
                reason = walkFailureKey(failure);
            else if (original.mResume)
                reason = "CrossingChannelChanged";
            Log(Debug::Info) << "[a11y] autowalk crossing changed reason=" << reason
                             << " new proposal=" << static_cast<bool>(mCrossing)
                             << " previous distance over water=" << original.mWater
                             << " current=" << (mCrossing ? mCrossing->mPlan.mWater : 0.f)
                             << " previousDamage=" << original.mDamage
                             << " currentDamage=" << (mCrossing ? mCrossing->mPlan.mDamage : 0.f)
                             << " previousSeconds=" << original.mSeconds
                             << " currentSeconds=" << (mCrossing ? mCrossing->mPlan.mSeconds : 0.f);
            if (mCrossing
                && (failure == Reason::RiskChanged || failure == Reason::EffectChanged
                    || failure == Reason::TerrainChanged))
            {
                mCrossing->mRevised = true;
                repeatCrossing();
                return;
            }
            MWGui::A11y::say(std::string("#{Interface:") + reason + "}", true);
            cancel();
            return;
        }
        if (!original.mWalkAround && mCrossing->mPlan.mWalkAround)
        {
            // Announce a newly available walk once. Escape keeps the player
            // here. Another confirmation takes exactly the same crossing.
            Log(Debug::Info) << "[a11y] autowalk crossing alternative walk available";
            return repeatCrossing();
        }
        mCrossing->mConfirmed = true;
        mCrossing->mCommitted = mCrossing->mPlan.mResume;
        mLastPos = mCrossing->mPlan.mStart;
        const auto& plan = mCrossing->mPlan;
        Log(Debug::Info) << std::dec << "[a11y] autowalk crossing confirmed damage=" << plan.mDamage
                         << " drop=" << plan.mDrop << " gap=" << plan.mGap << " swim=" << plan.mWater
                         << " dive=" << plan.mDepth << " field=" << plan.mSpan << " seconds=" << plan.mSeconds
                         << " dryDescent=" << (plan.mDescentAim && plan.mWater == 0.f)
                         << " waterDescent=" << (plan.mDescentAim && plan.mWater > 0.f)
                         << " bankStep=" << plan.mBankStep << " diveTurns=" << plan.mDiveTurns
                         << " approach=" << remainingWalkDistance(plan.mStart, plan.mApproach)
                         << " resume=" << plan.mResume << " oneWay=" << plan.mOneWay << " health=" << plan.mHealth
                         << " unknownRate=" << plan.mUnknownRate
                         << " stopDamagePerSecond=" << plan.mStopDamagePerSecond.value_or(0.f)
                         << " combat=" << plan.mInCombat << " exhausted=" << plan.mLowFatigue
                         << " shortOfAir=" << plan.mDive.shortOfAir() << " drowning=" << plan.mDive.mDamage
                         << " returnDrowning=" << plan.mDive.mRoundTripDamage << " risk=" << plan.riskName()
                         << " cumulative=" << plan.mDamage + plan.mFurther.mDamage << " walkSeconds=" << mWalkClock;
        if (plan.mDescentAim)
        {
            const auto& lip = plan.mLip;
            const auto& end = plan.mPath.front();
            const auto& aim = *plan.mDescentAim;
            // Keep the precision of walk samples. Rounding world
            // coordinates can hide a change at the edge of a launch.
            std::ostringstream line;
            line.precision(std::numeric_limits<float>::max_digits10);
            line << "[a11y] autowalk descent lip=" << lip.x() << "," << lip.y() << "," << lip.z()
                 << " heading=" << plan.mDirection.x() << "," << plan.mDirection.y() << " landing=" << end.x() << ","
                 << end.y() << "," << end.z() << " furtherDescent=" << (plan.mFurther.mCount > 0)
                 << " onwardDamage=" << plan.mFurther.mDamage << " furtherDrops=" << plan.mFurther.mCount
                 << " dropsToWater=" << (plan.mDropsToWater ? plan.mFurther.mCount : 0) << " rim=" << plan.mRim
                 << " sill=" << plan.mSill << " rise=" << plan.mTakeoffRise << " aim=" << aim.x() << "," << aim.y()
                 << "," << aim.z();
            Log(Debug::Info) << line.str();
        }
        if (plan.mPassage)
        {
            const auto size = plan.mPath.size();
            for (auto i = size - std::min(size, plan.divePoints() + 1); i < size; ++i)
            {
                const auto& p = plan.mPath[i];
                Log(Debug::Info) << std::dec << "[a11y] autowalk dive remaining=" << plan.mPath.size() - i - 1
                                 << " at=" << p.x() << "," << p.y() << "," << p.z();
            }
        }
        MWGui::A11y::say("#{Interface:CrossingConfirmed}", true);
    }

    void AutoWalker::followCrossing(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt)
    {
        auto& world = *MWBase::Environment::get().getWorld();
        auto* controls = clearWalkControls(player);
        if (!controls)
        {
            cancel();
            return;
        }

        auto& state = *mCrossing;
        auto& plan = state.mPlan;
        if (!state.mConfirmed)
        {
            if (state.mAnnounced)
                return;
            // A replan can find a field during a normal stride. The last
            // input can still be in flight, including after a hit or while
            // surfacing. Freeze before taking the snapshot the player hears.
            auto* time = world.getTimeManager();
            time->pause(sCrossingPauseTag);
            if (!time->isPaused())
                return;
            const float drift = (plan.mStart - pos).length();
            if (plan.mCell != player.getCell() || drift > world.getHalfExtents(player).x())
            {
                Log(Debug::Info) << "[a11y] autowalk crossing changed reason=CrossingPositionChanged settling=1";
                MWGui::A11y::say("#{Interface:CrossingPositionChanged}", true);
                return cancel();
            }
            const bool movedBeforePause = !plan.atStart(player.getCell(), pos);
            if (state.mAtTakeoff && movedBeforePause)
            {
                // Stay with the checked launch at the edge, including
                // when the risk changed on the last walking frame.
                bool revised = false;
                mBlockage.mType = reassessTakeoff(player, plan, revised);
                if (mBlockage.mType != WalkBlockage::Type::None)
                {
                    MWGui::A11y::say(routeFailure(mTargetName), true);
                    return cancel();
                }
            }
            else if (state.mReplanApproach || (!plan.mResume && movedBeforePause))
            {
                Log(Debug::Info) << "[a11y] autowalk rechecking before announcement drift=" << drift
                                 << " replan=" << state.mReplanApproach;
                const auto before = dismissCrossing();
                const auto name = mTargetName;
                if (!(before->mPlan.mOneWay ? requestCrossing() : rebuildPath(true)))
                {
                    MWGui::A11y::say(routeFailure(name), true);
                    return cancel();
                }
                if (!mCrossing)
                {
                    MWGui::A11y::say("#{Interface:CrossingAlternateRoute}", true);
                    return cancel();
                }
                mCrossing->mRevised = before->mReplanApproach || before->mRevised;
            }
            else if (movedBeforePause)
            {
                const auto rest = remainingWaterCrossing(player, plan);
                if (!rest)
                {
                    Log(Debug::Info) << "[a11y] autowalk crossing changed reason=CrossingChannelChanged settling=1";
                    MWGui::A11y::say("#{Interface:CrossingChannelChanged}", true);
                    return cancel();
                }
                Log(Debug::Info) << "[a11y] autowalk checked swim before announcement drift=" << drift;
                plan = *rest;
            }
            repeatCrossing();
            return;
        }
        using Reason = WalkBlockage::Type;
        const auto stop = [&](const char* detail, Reason reason) {
            Log(Debug::Info) << "[a11y] autowalk crossing stopped at " << pos.x() << "," << pos.y() << "," << pos.z()
                             << " reason=" << walkFailureKey(reason) << " check=" << detail
                             << " committed=" << state.mCommitted << " elapsed=" << state.mElapsed;
            mBlockage.mType = reason;
            mStoppedOnCrossing = true;
            MWGui::A11y::say(routeFailure(mTargetName), true);
            cancel();
        };
        const auto& cls = player.getClass();
        const auto& stats = cls.getNpcStats(player);
        const auto moved = pos - mLastPos;
        const float allowance = world.getHalfExtents(player).length() + 2 * cls.getRunSpeed(player) * dt;
        if ((targetPosition() - state.mTarget).length2() > 1.f || (mHasPtrTarget && !mTarget.getRefData().isEnabled()))
            return stop("target", Reason::TargetChanged);
        if (std::hypot(moved.x(), moved.y()) > allowance || (!state.mCommitted && std::abs(moved.z()) > allowance))
            return stop("position", Reason::PositionChanged);
        mLastPos = pos;
        const bool swimming = world.isSwimming(player);
        const bool flying = world.isFlying(player);
        const bool ground = world.isOnGround(player);
        state.mElapsed += dt;
        if (state.mTestDelay > 0.f)
        {
            state.mTestDelay -= dt;
            return;
        }
        const auto effects = crossingEffects(player);
        const auto complete = [&] {
            Log(Debug::Info) << "[a11y] autowalk crossing completed at " << pos.x() << "," << pos.y() << "," << pos.z()
                             << " acceptedLoss=" << state.mDamageTaken << " health=" << stats.getHealth().getCurrent()
                             << " walkSeconds=" << mWalkClock;
            world.rotateObject(player, { 0, 0, player.getRefData().getPosition().rot[2] }, MWBase::RotationFlag_none);
            // A later hazard must not rewind the player across this
            // completed drop, field or channel to the previous bank.
            if (ground && !swimming)
            {
                mSafeTrail.clear();
                mSafeTrail.emplace_back(mWalkClock, pos);
            }
            if (plan.mOneWay)
            {
                MWGui::A11y::say(!plan.mStopDamagePerSecond ? "#{Interface:CrossingOneWayDone}"
                        : plan.mGap > 0.f                   ? "#{Interface:CrossingGapStop}"
                                                            : "#{Interface:CrossingHazardStop}",
                    true);
                return cancel();
            }
            if (plan.mDepth > 0.f)
                return arrive();
            resetLeg();
            if (!rebuildPath(true))
            {
                MWGui::A11y::say(routeFailure(mTargetName));
                cancel();
            }
        };
        // Countdown and expiry do not change the route. Reassess Slowfall
        // at the lip and Water Breathing at the actual dive turn. Only a
        // change in movement mode can invalidate the checked geometry.
        const bool lostFlight = plan.mEffects.mLevitate.active() && !flying;
        const bool waterChanged = plan.mEffects.mWaterWalking.active() != effects.mWaterWalking.active();
        if (flying && !plan.mEffects.mLevitate.active())
            return stop("new-flight", Reason::EffectChanged);
        if (waterChanged && effects.mWaterWalking.active() && plan.mDepth > 0.f)
            return stop("water-walking", Reason::CannotDive);
        if (lostFlight && !plan.mSurfacePath.empty())
        {
            plan.endFlight();
            state.mBest = std::numeric_limits<float>::max();
            state.mStall = 0.f;
            Log(Debug::Info) << "[a11y] autowalk flight ended committed=" << state.mCommitted;
            // Do not turn a fall into a jump. The checked landing is
            // still the end of the descent, including over deep water.
            if (state.mCommitted)
                plan.mSill = 0.f;
        }
        // On land we still have the ordinary check at takeoff. In the
        // air continue towards the surveyed landing, then check the
        // remaining channel from the swimmer's actual position.
        const bool changingChannel = state.mCommitted && plan.mWater > 0.f && !state.mDiving
            && (plan.mDrop <= 0.f || swimming || (ground && world.isWalkingOnWater(player)));
        if (state.mSettling || (changingChannel && (lostFlight || waterChanged)))
        {
            if (!state.mSettling)
            {
                // A spell may put the actor on the surface or remove that
                // support. Let physics settle before recording a new position.
                state.mSettling = true;
                state.mElapsed = state.mStall = 0.f;
                MWGui::A11y::say("#{Interface:CrossingRecheck}", true);
            }
            // Buoyancy can move the player back across a cell boundary
            // even after ground contact. Require a sustained stop before
            // taking the next snapshot, and give up if the drift continues.
            if (state.mElapsed > 2.f)
                return stop("drift", Reason::PositionChanged);
            state.mStall = (ground || swimming) && moved.length2() < 0.0001f ? state.mStall + dt : 0.f;
            if (state.mElapsed < 0.4f || state.mStall < 0.2f)
                return;
            // Water Walking can end on a shoal or at the far bank. If
            // every step to the approved exit is now walkable, end water
            // consent here and let ordinary navigation take over. A shoal
            // separated by more deep water still needs a fresh decision.
            if (ground && !swimming && !world.isWalkingOnWater(player) && plan.mDepth <= 0.f && !plan.mPath.empty()
                && canWalkToBank(walkSurface(world, player), pos, plan.mPath.back()))
            {
                Log(Debug::Info) << "[a11y] autowalk walkable exit after effect change";
                return complete();
            }
            if (auto rest = remainingWaterCrossing(player, plan))
            {
                updateCrossingRisk(player, *rest);
                const bool expected = (!lostFlight || !plan.mEffects.mLevitate.covers(plan.mSeconds))
                    && (!waterChanged
                        || (plan.mEffects.mWaterWalking.active()
                            && !plan.mEffects.mWaterWalking.covers(plan.mSeconds)));
                if (expected && !rest->riskIncreased(plan))
                {
                    Log(Debug::Info) << "[a11y] autowalk continuing checked swim after expected expiry";
                    plan = std::move(*rest);
                    state.mSettling = false;
                    state.mBest = std::numeric_limits<float>::max();
                    state.mElapsed = state.mStall = 0.f;
                    return;
                }
                offerCrossing(std::move(*rest));
                mCrossing->mRevised = true;
                return;
            }
            return stop("remaining-channel", Reason::ChannelChanged);
        }
        // This driver only follows the checked points. There is no generic
        // recovery, shortcut, door activation or automatic jump here.
        while (true)
        {
            auto& points = state.mCommitted ? plan.mPath : plan.mApproach;
            if (points.empty())
            {
                if (!state.mCommitted)
                {
                    const bool launch = plan.mGap > 0.f
                        || (plan.mDrop > 0.f && (plan.mWater <= 0.f || plan.mEffects.hasTimedEffect()));
                    const bool align = (plan.mSill > 0.f || plan.mDescentAim) && !flying;
                    if (align)
                    {
                        const auto& dir = plan.mDirection;
                        world.rotateObject(player, { 0, 0, std::atan2(dir.x(), dir.y()) }, MWBase::RotationFlag_none);
                    }
                    // Drain queued approach input before a forecast or a
                    // revised offer. Both need a stable takeoff position.
                    const bool approachingField = plan.crossesField() && !plan.atStart(player.getCell(), pos);
                    if ((align || launch || approachingField) && !state.settled(moved, dt))
                    {
                        if (state.mRestTime > 2.f)
                            return stop("takeoff-drift", Reason::TakeoffChanged);
                        return;
                    }
                    if (!ground && !flying)
                        return stop("footing", Reason::NoFooting);
                    bool revised = false;
                    const auto reason = reassessTakeoff(player, plan, revised);
                    if (reason == Reason::TerrainChanged && plan.crossesField())
                    {
                        // A script may have changed the field or the way
                        // off it. Check the full path again before offering it.
                        Log(Debug::Info) << "[a11y] autowalk crossing changed reason=" << walkFailureKey(reason);
                        state.replanFrom(player.getCell(), pos);
                        return;
                    }
                    if (reason != Reason::None)
                        return stop("before-commit", reason);
                    if (revised)
                    {
                        // Keep this exact launch. A new search from the
                        // very edge may no longer find the original approach.
                        Log(Debug::Info) << "[a11y] autowalk crossing changed reason=CrossingRiskRevised";
                        state.mConfirmed = state.mAnnounced = false;
                        state.mRevised = state.mAtTakeoff = true;
                        plan.mCell = player.getCell();
                        return;
                    }
                    state.mElapsed = 0.f;
                    state.mCommitted = true;
                    state.mDetouredAt = std::numeric_limits<float>::max();
                    state.mTakeoff = pos;
                    Log(Debug::Info) << "[a11y] autowalk crossing entered at " << pos.x() << "," << pos.y() << ","
                                     << pos.z();
                    continue;
                }
                // A frame of queued movement may still carry us past the
                // landing. Come to rest before taking the next risk snapshot.
                if (plan.mDepth <= 0.f && !state.settled(moved, dt))
                {
                    if (state.mRestTime > 2.f)
                        return stop("landing-drift", Reason::LandingChanged);
                    return;
                }
                return complete();
            }
            const auto delta = points.front() - pos;
            const float distance = std::hypot(delta.x(), delta.y());
            const bool final = state.mCommitted && points.size() == 1;
            const bool dive = state.mCommitted && points.size() <= plan.divePoints();
            if (dive && !state.mDiving)
            {
                auto now = plan;
                now.mStart = pos;
                now.mEffects = effects;
                if (!updateDiveEstimate(player, now, 0.f))
                    return stop("dive-speed", Reason::DiveStalled);
                now.mDamage = 0.f;
                now.mFurther = {};
                updateCrossingRisk(player, now);
                if (now.riskIncreased(plan) && !world.isSubmerged(player))
                {
                    if (auto rest = remainingWaterCrossing(player, plan))
                    {
                        offerCrossing(std::move(*rest));
                        mCrossing->mRevised = true;
                        return;
                    }
                    return stop("dive", Reason::ChannelChanged);
                }
                state.mDiving = true;
                Log(Debug::Info) << "[a11y] autowalk diving elapsed=" << state.mElapsed
                                 << " breath=" << now.mDive.mBreath << " coverage=" << now.mDive.mCoverage
                                 << " underwater=" << now.mDive.mUnderwater << " return=" << now.mDive.mSurface
                                 << " walkSeconds=" << mWalkClock;
            }
            const bool landing = state.mCommitted && plan.mDrop > 0.f && !flying;
            const bool supported = ((landing && plan.mWater > 0.f) || (final && plan.endsInWater()))
                ? swimming || world.isWalkingOnWater(player)
                : !final || (ground && !swimming && std::abs(delta.z()) < MWPhysics::sStepSizeDown);
            // The top of a sill or rim can slope across the player's
            // width. Even a small offset can change the landing.
            const bool alignEdge
                = !state.mCommitted && points.size() == 1 && (plan.mSill > 0.f || plan.mDescentAim) && !flying;
            const bool runout = landing && plan.mDescentAim.has_value();
            // Touching a rock later in the swim must not steer the
            // character back onto the heading of the original bank.
            state.mLeftBank |= state.mCommitted && swimming;
            const bool entering = state.mCommitted && plan.mBankStep && plan.mDepth > 0.f && !state.mLeftBank && !flying
                && points.size() == plan.divePoints() + 1;
            // On a slope the leading foot can touch the lip of a ledge
            // while the centre of the body is still over the steep face.
            const auto landed = [&] {
                const float radius = world.getHalfExtents(player).x();
                if (plan.mWater > 0.f)
                    return swimming && distance < radius;
                if (!supported || distance > 4 * radius)
                    return false;
                const auto surface = walkSurface(world, player);
                if (distance < radius)
                {
                    WalkSurface::StepFailure reason;
                    if (surface.step(pos, pos, true, &reason))
                        return true;
                    // Check once at rest after passing the landing. Never
                    // reverse on a narrow ledge to centre the character.
                    if (reason != WalkSurface::StepFailure::TooSteep || state.mStall >= 0.3f || state.mStall + dt < 0.3f
                        || moved.length2() >= 0.0001f
                        || !supportedOnLanding(surface, player, pos, points.front(), plan.mDirection))
                        return false;
                    Log(Debug::Info) << "[a11y] autowalk supported at landing offset=" << distance
                                     << " height=" << -delta.z();
                    return true;
                }
                // Contact can deflect the player sideways. Finish only on the
                // same supported floor, after reaching the end of the run.
                return delta * plan.mDirection <= 0.f && canWalkToBank(surface, pos, points.front());
            };
            // The last dive point may already be offset from the target.
            // Applying arrival tolerance to that point again would stop a
            // second tolerance short and could ask for another dive.
            const auto atDiveTarget = [&] {
                if (!final)
                    return delta.length2() < 100.f;
                if (mHasPtrTarget)
                    return Scanner::isWithinActivationReach(mTarget);
                return reachedWalkPoint(mWaypointKind, pos, targetPosition(), points.front(), kArrivalDistance);
            };
            const bool reached = runout ? landed()
                : entering              ? false
                : dive                  ? atDiveTarget()
                       : distance < (alignEdge ? plan.edgeTolerance(state.mStall) : CrossingPlan::sApproachTolerance)
                    && (flying ? std::abs(delta.z()) < 16.f : supported);
            // A bank can keep the swimmer from centring on a turn. Check
            // the next leg once if progress pauses, before the stall timeout.
            const bool checkTurn = state.mStall < 0.3f && state.mStall + dt >= 0.3f;
            // Correct a caught foot only on the dry approach. Keep the
            // takeoff and the final run-up intact. Recheck spell time there.
            if (checkTurn && !reached && !state.mCommitted && ground && !swimming && !flying && points.size() > 1
                && !effects.mWaterWalking.active())
            {
                const auto surface = walkSurface(world, player);
                // One correction per obstruction. A second low step may
                // catch a corner later, even on the same long segment.
                const float remaining = remainingWalkDistance(pos, points);
                const float clearance = 4 * std::max(surface.mHalf.x(), surface.mHalf.y());
                const auto toEntry = points.back() - pos;
                const bool canAdjust = (plan.mWater > 0.f && plan.mDrop == 0.f)
                    || (points.size() > 2 && std::hypot(toEntry.x(), toEntry.y()) > clearance);
                if (canAdjust && remaining + clearance < state.mAdjustedAt)
                {
                    if (const auto side = approachSideStep(surface, pos, points.front()))
                    {
                        points.push_front(*side);
                        state.mAdjustedAt = remaining;
                        state.mStall = 0.f;
                        state.mBest = std::numeric_limits<float>::max();
                        Log(Debug::Info) << "[a11y] autowalk crossing aligned on dry approach remaining=" << remaining;
                        continue;
                    }
                }
            }
            const bool settledTurn = state.mStall < 1.f && state.mStall + dt >= 1.f;
            // Against a submerged wall the swimmer can alternate between
            // floating and touching the bottom. Check the last few units
            // while afloat instead of waiting for one particular frame.
            const bool atDive = state.atDiveTurn() && (swimming || (state.mLeftBank && ground))
                && distance < world.getHalfExtents(player).x() * 0.5f;
            if (reached || ((checkTurn || atDive) && !flying && canRoundCrossingTurn(player, state)))
            {
                // The character controller posts landing damage one update
                // after physics first reports ground contact.
                if (landing && !std::exchange(state.mLanded, true))
                    return;
                if (landing || (state.mCommitted && flying && points.size() == plan.mSurfacePath.size()))
                    plan.mDrop = 0.f;
                points.pop_front();
                state.mBest = std::numeric_limits<float>::max();
                state.mStall = 0.f;
                continue;
            }
            if ((checkTurn || settledTurn) && dive && final && mHasPtrTarget && swimming && world.isSubmerged(player))
            {
                const auto query = Scanner::activationQuery(mTarget);
                const auto surface = walkSurface(world, player);
                const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
                unsigned checked = 0;
                const auto clear = [&](const osg::Vec3f& from, const osg::Vec3f& to) {
                    ++checked;
                    return surface.mDeepWater(to) && surface.mPhysics.isActorPathClear(player, from, to);
                };
                if (adjustDiveFinish(state, pos, radius, clear,
                        [&](const auto& point) { return query.at(point) == Scanner::ActivationReach::Clear; }))
                {
                    const auto stroke = points.front() - pos;
                    Log(Debug::Info) << "[a11y] autowalk adjusted final dive stroke from=" << delta.length()
                                     << " to=" << remainingWalkDistance(pos, points) << " checked=" << checked
                                     << " points=" << points.size() << " aim=" << stroke.x() << "," << stroke.y() << ","
                                     << stroke.z();
                    state.mStall = 0.f;
                    state.mBest = std::numeric_limits<float>::max();
                    continue;
                }
                Log(Debug::Info) << "[a11y] autowalk final dive obstructed horizontal=" << distance
                                 << " vertical=" << delta.z() << " radius=" << radius << " checked=" << checked
                                 << " clear=" << surface.mPhysics.isActorPathClear(player, pos, points.front());
            }
            // The approved hazard has not started yet. If a sidestep
            // could not free a caught foot, try a checked dry detour.
            // The first check can happen while slipping sideways. Once
            // the foot settles, try again from that support. A successful
            // detour still requires measurable progress before another.
            if ((checkTurn || settledTurn) && !state.mCommitted && ground && !swimming && !flying)
            {
                const auto surface = walkSurface(world, player);
                const auto yaw = player.getRefData().getPosition().rot[2];
                const auto actor = detectBlockingActor(player, pos, yaw);
                std::optional<WalkOccupant> occupant;
                if (!actor.isEmpty())
                    occupant = WalkOccupant{ actor.getRefData().getPosition().asVec3(), world.getHalfExtents(actor) };
                const auto around = approachDetour(surface, state, pos, yaw, occupant ? &*occupant : nullptr);
                if (occupant)
                    Log(Debug::Info) << "[a11y] autowalk crossing approach occupied at " << occupant->mFeet.x() << ","
                                     << occupant->mFeet.y() << "," << occupant->mFeet.z() << " detour=" << around.size()
                                     << " turns=" << points.size() << " nextDistance=" << distance
                                     << " radius=" << surface.mHalf.x()
                                     << " actorRadius=" << std::max(occupant->mHalf.x(), occupant->mHalf.y());
                CrossingPlan check;
                if (!around.empty() && checkTerrain(player, around, check) == TerrainRoute::Clear)
                {
                    // Dropping a corner (including a failed sidestep)
                    // only shortens the existing approach. Keep the one
                    // actual detour available for the blocking slope.
                    const bool skipped = around.size() == 1 && points.size() > 1 && around.back() == points[1];
                    const float remaining = remainingWalkDistance(pos, points);
                    if (!skipped)
                        state.mDetouredAt = remaining;
                    points.pop_front();
                    if (!points.empty() && around.back() == points.front())
                        points.pop_front();
                    points.insert(points.begin(), around.begin(), around.end());
                    state.mStall = 0.f;
                    state.mBest = std::numeric_limits<float>::max();
                    Log(Debug::Info) << std::dec
                                     << "[a11y] autowalk crossing detour on dry approach points=" << around.size()
                                     << " remaining=" << remaining << " skipped=" << skipped;
                    continue;
                }
            }
            const bool shoal = ground && !swimming && plan.mDepth > 0.f && points.size() > plan.divePoints() + 1
                && (state.mLeftBank || (!plan.mBankStep && distance <= world.getHalfExtents(player).x()));
            if ((checkTurn || settledTurn) && state.mCommitted && (swimming || shoal) && !dive && !flying && !landing)
            {
                const auto actor = detectBlockingActor(player, pos, std::atan2(delta.x(), delta.y()));
                auto around = swimDetour(player, state);
                Log(Debug::Info) << std::dec << "[a11y] autowalk surface obstruction at " << pos.x() << "," << pos.y()
                                 << "," << pos.z() << " actor=" << !actor.isEmpty() << " detour=" << around.size()
                                 << " wading=" << shoal << " changeSide=" << (!shoal && around.size() == points.size());
                if (!around.empty())
                {
                    state.useSwimDetour(pos, std::move(around), shoal);
                    continue;
                }
            }
            // The body can hit a steep part of the bank while wading.
            // Keep the original exit and require a supported route to it
            // without any jump, new swim or exposure to damaging terrain.
            if (checkTurn && state.mCommitted && plan.mWater > 0.f && !state.mAdjustedBank && ground && !swimming
                && !flying && !world.isWalkingOnWater(player))
            {
                const auto surface = walkSurface(world, player);
                const auto yaw = player.getRefData().getPosition().rot[2];
                auto around = bankDetour(surface, state, pos, yaw);
                CrossingPlan check;
                const bool clear = !around.empty() && checkTerrain(player, around, check) == TerrainRoute::Clear;
                Log(Debug::Info) << std::dec << "[a11y] autowalk wading exit detour clear=" << clear
                                 << " points=" << around.size() << " remaining=" << remainingWalkDistance(pos, points)
                                 << " deep=" << surface.mDeepWater(pos);
                if (clear)
                {
                    points = std::move(around);
                    state.mAdjustedBank = true;
                    state.mStall = 0.f;
                    state.mBest = std::numeric_limits<float>::max();
                    continue;
                }
            }
            // Use one metric on both sides of takeoff. Switching to 3D only
            // in the air makes a large descent look like backwards motion.
            const float remaining
                = dive || flying || (state.mCommitted && plan.mDrop > 0.f) ? delta.length() : distance;
            if (remaining < state.mBest - 2.f)
            {
                state.mStall = 0.f;
                state.mBest = remaining;
            }
            else if ((state.mStall += dt) > 1.5f)
            {
                const auto& next = points.size() > 1 ? points[1] : points.front();
                Log(Debug::Info) << std::dec << "[a11y] autowalk crossing stalled heading to " << points.front().x()
                                 << "," << points.front().y() << "," << points.front().z() << " next=" << next.x()
                                 << "," << next.y() << "," << next.z() << " points=" << points.size()
                                 << " distance=" << remaining << " ground=" << ground << " swimming=" << swimming;
                // Slowfall can keep the player just off the ground long
                // after a jump failed on the near side of the lip.
                if (state.mSillJump && landing && !swimming && (ground || moved.z() <= 0.f)
                    && (plan.mLip - pos) * plan.mDirection > 0.f
                    && std::abs(pos.z() - state.mTakeoff.z()) < Constants::sStepSizeUp)
                    return stop("ledge-jump", Reason::MissedLedge);
                if (!state.mCommitted && ground && distance >= kBlockerProbeLen
                    && !detectBlockingActor(player, pos, std::atan2(delta.x(), delta.y())).isEmpty())
                    return stop("actor-ahead", Reason::ActorAhead);
                return stop("progress", state.stallReason());
            }
            // Once over the landing, let gravity finish the descent without
            // reversing direction in midair or steering towards the next bank.
            if (landing && plan.mSlopeLanding && !swimming && !ground && pos.z() > plan.mSlopeLanding->z()
                && (pos - *plan.mSlopeLanding) * plan.mDirection >= 0.f)
                return;
            if (runout)
            {
                // Use the heading that was checked at takeoff. Steering
                // back towards the landing can pull us off a narrow shelf.
                const float along = delta * plan.mDirection;
                if (swimming || along < -world.getHalfExtents(player).x())
                    return stop("runout", Reason::LandingChanged);
                if (along <= 0.f)
                    return;
            }
            else if (landing && distance < 10.f && !ground && !swimming)
                return;
            // Stay facing off the bank until the rear foot clears it
            // and the swimmer settles. Turning towards a nearly vertical
            // dive too early can rotate a corner back onto the shelf.
            const bool atEntry = entering && distance < world.getHalfExtents(player).x();
            if (atEntry && delta * plan.mDirection <= 0.f)
                return;
            const auto& heading = runout || atEntry ? plan.mDirection : delta;
            const float yaw = std::atan2(heading.x(), heading.y());
            if (state.mLaunched && plan.mGap > 0.f && !state.mAirborne)
            {
                if (ground)
                {
                    if ((pos - state.mTakeoff).length() > 12.f || state.mStall > 0.2f)
                        return stop("launch", Reason::TakeoffChanged);
                    return;
                }
                state.mAirborne = true;
            }
            if (state.mCommitted && plan.mGap > 0.f && !state.mLaunched)
            {
                // reassessTakeoff checked the entire runout on this frame.
                if (!ground || controls->mSneak)
                    return stop("gap", Reason::TakeoffChanged);
                world.rotateObject(player, { 0, 0, yaw }, MWBase::RotationFlag_none);
                controls->mJump = true;
                state.mLaunched = true;
            }
            // Ease off Always Run on long approaches and surface swims.
            // Separate thresholds avoid switching speed every frame. Leave
            // launches, underwater movement and the player's run setting alone.
            if (plan.mWater > 0.f && !dive && !flying && !effects.mWaterWalking.active()
                && ((!state.mCommitted && ground && plan.mDrop == 0.f) || (swimming && !world.isSubmerged(player))))
            {
                const auto& fatigue = stats.getFatigue();
                const float reserve = std::max(10.f, fatigue.getBase() * 0.25f);
                if (fatigue.getCurrent() < reserve)
                    state.mConserveFatigue = true;
                else if (fatigue.getCurrent() >= 2.f * reserve)
                    state.mConserveFatigue = false;
                if (state.mConserveFatigue)
                    controls->mRun = false;
            }
            // Preserve the fatigue needed for a near-limit standing jump.
            if (plan.mSill > 0.f && !flying && plan.mSill + Constants::sStepSizeUp / 2 > sillReach(cls.getJump(player)))
                controls->mRun = false;
            if (state.mCommitted && plan.mSill > 0.f && !flying)
            {
                if (!state.mLaunched)
                {
                    const float jump = player.getClass().getJump(player);
                    if (!ground || controls->mSneak || sillReach(jump) < plan.mSill)
                        return stop("sill", Reason::TakeoffChanged);
                    world.rotateObject(player, { 0, 0, yaw }, MWBase::RotationFlag_none);
                    const float speed = jumpAirSpeed(player);
                    const float physicsStep = world.getPhysicsFrameRateDt();
                    state.mSillJump = measureSillJump(
                        walkSurface(world, player), pos, plan.mDirection, plan.mSill, jump, speed, physicsStep);
                    const float advance = state.mSillJump->updateAdvanceHeight(dt);
                    Log(Debug::Info) << std::dec << "[a11y] autowalk sill rise=" << plan.mSill << " jump=" << jump
                                     << " advance=" << advance << " airSpeed=" << speed
                                     << " physicsStep=" << physicsStep << " frameStep=" << dt;
                    controls->mJump = true;
                    state.mLaunched = true;
                    return;
                }
                if (!state.mSillJump)
                    return stop("sill", Reason::TakeoffChanged);
                const float advance = state.mSillJump->updateAdvanceHeight(dt);
                if (ground || pos.z() < state.mTakeoff.z() + advance)
                    return;
                Log(Debug::Info) << "[a11y] autowalk advancing over sill threshold=" << advance
                                 << " height=" << pos.z() - state.mTakeoff.z() << " delay=" << state.mSillJump->mDelay;
                plan.mSill = 0.f;
            }
            const float pitch = flying || dive ? -std::atan2(delta.z(), distance) : swimming ? -0.15f : 0.f;
            world.rotateObject(player, { pitch, 0, yaw }, MWBase::RotationFlag_none);
            controls->mMovement = 1.f;
            if (!state.mCommitted && ground && !flying && (plan.mDrop > 0.f || plan.mGap > 0.f || plan.crossesField()))
            {
                const float stride = cls.getMaxSpeed(player) * std::max(dt, world.getPhysicsFrameRateDt());
                const auto half = world.getHalfExtents(player);
                controls->mMovement = takeoffInput(pos, points, std::max(half.x(), half.y()), stride);
            }
            return;
        }
    }

    void AutoWalker::onFrame(float dt)
    {
        if (!mActive)
            return;

        auto world = MWBase::Environment::get().getWorld();
        const bool paused = world->getTimeManager()->isPaused();
        updateMovement(dt);
        // The input system clears controls before each update. Sample the
        // commands we actually issued. cancel() captures the final frame.
        if (mActive && !paused)
            sampleTrace(world->getPlayerPtr(), dt);
    }

    void AutoWalker::updateMovement(float dt)
    {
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
            logWalkStop("AutoWalkLostTarget", player.getRefData().getPosition().asVec3());
            MWGui::A11y::say("#{Interface:AutoWalkLostTarget}");
            cancel();
            return;
        }

        if (mLoadingRoute)
        {
            // The HUD may own an independent pause. Never release its
            // hold or run movement timers while waiting for the map.
            const auto& tags = world->getTimeManager()->getPausedTags();
            if (tags.size() > tags.count(sRoutePauseTag))
                return;
            if ((mPartialWait -= dt) <= 0.f)
            {
                if (!rebuildPath(/*initial=*/true))
                {
                    MWGui::A11y::say(routeFailure(mTargetName));
                    cancel();
                }
                else if (mPartialWait <= 0.f)
                {
                    if (awaitingCrossing() && !mCrossing->mAnnounced)
                        repeatCrossing();
                    pauseForRoute(false);
                    if (mActive && !mCrossing && !mLongDetour)
                        MWGui::A11y::say(mTargetName + ". #{Interface:AutoWalkRouteReady}");
                }
            }
            return;
        }

        if (mHurtAt)
        {
            if (!mAttackAnnounced && world->getTimeManager()->isPaused())
            {
                const auto pos = player.getRefData().getPosition().asVec3();
                const auto& stats = player.getClass().getCreatureStats(player);
                if (stats.isDead() || (pos - *mHurtAt).length() > world->getHalfExtents(player).x())
                {
                    MWGui::A11y::say("#{Interface:CrossingChanged}", true);
                    return cancel();
                }
                mHurtAt = pos;
                mPrevHealth = stats.getHealth().getCurrent();
                mAttackAnnounced = true;
                Log(Debug::Info) << "[a11y] autowalk detour paused health=" << mPrevHealth
                                 << " remaining=" << remainingWalkDistance(pos, mBypass, mPathFinder.getPath())
                                 << " long=" << mLongDetour << " bypass=" << mBypass.size()
                                 << " stationary=" << mTimeSinceMove << " noProgress=" << mTimeSinceProgress
                                 << " nearby=" << mTimeInOscBubble;
                const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Interface");
                MWGui::A11y::say(l10n->formatMessage(
                                     "AutoWalkUnderAttack", { "health" }, { static_cast<int>(std::ceil(mPrevHealth)) }),
                    true);
            }
            return;
        }

        // The HUD freezes physics but the scanner still receives frames.
        // Keep pending choices available without advancing any movement timers.
        if (world->getTimeManager()->isPaused() && !awaitingCrossing())
            return;

        // Monitor the whole trip, including holds, surfacing and the first
        // grounded frame after swimming, before any recovery can return early.
        const osg::Vec3f playerPos = player.getRefData().getPosition().asVec3();
        // A paused frame has no new motion to add to the safe trail.
        if (!world->getTimeManager()->isPaused() && checkHazard(player, playerPos, dt))
            return;
        if (awaitingCrossing())
        {
            followCrossing(player, playerPos, dt);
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

        osg::Vec3f targetPos = targetPosition();

        // Regain solid ground before resuming the route to a land target.
        // Permission for a gap, a dry descent or a field never includes
        // going into the water. Discard it on an unexpected immersion.
        const bool inChannel = mCrossing && mCrossing->committedToWater();
        if (!inChannel && mCrossing && world->isSwimming(player))
        {
            Log(Debug::Info) << "[a11y] autowalk unexpected water entry committed=" << mCrossing->mCommitted;
            dismissCrossing();
            mLandRoute = true;
        }
        if (!inChannel && recoverShore(player, playerPos, dt))
            return;

        const auto refreshRoute = [this]() {
            if (rebuildPath() || !mUnreachable)
                return !mCrossing && mPartialWait <= 0.f;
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
        const bool fixedActorApproach = targetIsActor && mLandRoute && !mProgressive && !mTargetMoving;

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
            // The final point of a partial corridor can already put
            // the target in reach, well short of its projected position.
            // Check while passing it. Waiting until the point is consumed
            // can turn the character back out of reach on a slope.
            const auto& path = mPathFinder.getPath();
            const bool nearTarget = closeTo(targetPos) || closeTo(approach);
            const bool fixedApproach = !nearTarget && mLandRoute && !mProgressive && !mTargetMoving;
            const bool lastStep = fixedApproach && path.size() == 1 && closeTo(path.front())
                && std::abs(path.front().z() - playerPos.z()) <= Constants::sStepSizeUp && world->isOnGround(player);
            // The mapped approach can be on a rock above a usable door.
            // Sliding along its foot can reset the standstill timer on
            // every frame. Try the same interaction before trying to climb.
            const bool blocked = fixedApproach && !targetIsActor && !lastStep && !mCrossing && !mApproachingJump
                && mStepChargePhase == StepCharge::None
                && pinnedOnWalk(mTimeSinceMove, mTimeSinceProgress, mTimeInOscBubble) && world->isOnGround(player);
            arrived = (nearTarget || lastStep || blocked || mTimeSinceMove >= 0.75f * kStuckTimeout)
                && Scanner::isWithinActivationReach(mTarget);
            if (arrived && blocked)
                Log(Debug::Info) << "[a11y] autowalk within reach while blocked projected=" << horizDistTo(approach)
                                 << " stationary=" << mTimeSinceMove << " noProgress=" << mTimeSinceProgress
                                 << " nearby=" << mTimeInOscBubble;
            if (arrived && lastStep)
                Log(Debug::Info) << "[a11y] autowalk within reach at final step remaining=" << horizDistTo(path.front())
                                 << " projected=" << horizDistTo(approach)
                                 << " rise=" << path.front().z() - playerPos.z();
        }
        else
            arrived = reachedWalkPoint(mWaypointKind, playerPos, targetPos, approach, arrivalDist);

        const bool charging = mStepChargePhase == StepCharge::Align || mStepChargePhase == StepCharge::Takeoff
            || mStepChargePhase == StepCharge::Flight;
        if (arrived && !charging && !mCrossing)
        {
            return arrive();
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
        if (mProgressive && !mCrossing)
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

            // Only the measured descent is intentional. Keep the fall
            // arrest on for the approach, a missed jump and all runouts.
            const bool descending = mCrossing && mCrossing->withinDescent(playerPos, world->getHalfExtents(player).x());
            if (!descending && !onGround && mFallArrestEnabled && !flying && !mSafeTrail.empty()
                && mRecoveryTimer <= 0.0f && vertVel <= -kPlungeVel && mFallTime >= kMinFallTime)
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
                logWalkStop("AutoWalkFallArrest", playerPos);
                MWGui::A11y::say(mTargetName + ". #{Interface:AutoWalkFallArrest}");
                cancel();
                return;
                }
            }
        }

        if (mCrossing)
        {
            followCrossing(player, playerPos, dt);
            return;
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
                logWalkStop("AutoWalkMovingTarget", playerPos);
                MWGui::A11y::say(mTargetName + ". #{Interface:AutoWalkMovingTarget}");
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
                mDoorWait -= dt;
                if (mDoorWait <= 0.f && std::exchange(mCheckingKeyDoor, false)
                    && isClosedWalkDoor(mLastOpenedDoor))
                {
                    // Activation is asynchronous. A script may leave the panel
                    // shut even after the engine has used the key.
                    logWalkStop("AutoWalkDoorStayedClosed", playerPos);
                    MWGui::A11y::say(blockingDoorMessage(mLastOpenedDoor));
                    cancel();
                    return;
                }
                if (mDoorWait <= 0.f && mLandRoute && mRecoveryAttempts == 0 && mBypass.empty()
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
                mRecentStalls.clear();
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
            const auto abandon = [&] {
                const auto remaining = mBypass.size();
                const auto turn = mBypass.front();
                mBypass.clear();
                if (!mBypassReplacesTurn)
                    return false;
                // The next waypoint was reachable through the detour.
                // Never steer straight at it after a failed turn.
                mBypassReplacesTurn = false;
                clearWalkControls(player);
                // After a long detour, the original destination can be
                // outside the loaded mesh. Rejoin the existing walk at
                // the next turn if a fresh, dry connector reaches it.
                // Keep both the attempt count and the progress deadline.
                const auto& route = mPathFinder.getPath();
                if (mLandRoute && !mTargetMoving && !mApproachingJump && route.size() > 1
                    && player.getCell()->isExterior() && world->isOnGround(player) && !world->isSwimming(player)
                    && (route.front() - playerPos).length() < Constants::CellSizeInUnits / 2)
                {
                    const auto surface = walkSurface(*world, player);
                    // A slide can carry us across the bend while the first
                    // two corrective steps still point uphill. If we are
                    // already beside the original route, check the last
                    // step from our feet. Keep the existing time limit.
                    CrossingPlan check;
                    if (remaining > 1 && mBypassTime > 0.f && !world->isWalkingOnWater(player)
                        && !world->isFlying(player) && (route.front() - playerPos).length() < 3 * surface.mHalf.x()
                        && surface.passedDetourCorner(playerPos, turn, route.front())
                        && checkTerrain(player, { route.front() }, check) == TerrainRoute::Clear)
                    {
                        mBypass.push_back(route.front());
                        mBypassReplacesTurn = true;
                        mTimeSinceMove = 0.f;
                        mLastPos = playerPos;
                        Log(Debug::Info) << std::dec << "[a11y] autowalk rejoining route after blocked detour"
                                         << " points=1 remaining=" << route.size() << " attempts=" << mRecoveryAttempts
                                         << " slipped=1";
                        return true;
                    }
                    if (const auto* navigator = world->getNavigator())
                    {
                        std::deque<osg::Vec3f> path;
                        const auto result
                            = DetourNavigator::findPath(*navigator, world->getPathfindingAgentBounds(player), playerPos,
                                route.front(), DetourNavigator::Flag_walk, defaultAreaCosts(), 0.f,
                                std::span<const osg::Vec3f>{}, std::back_inserter(path));
                        if (result == DetourNavigator::Status::Success && !path.empty()
                            && (path.front() - playerPos).length() < 2 * surface.mHalf.x()
                            && (path.back() - route.front()).length() < surface.mHalf.x()
                            && surface.connects(playerPos, path.front()) && surface.connects(path.back(), route.front())
                            && checkTerrain(player, path, check) == TerrainRoute::Clear)
                        {
                            MWMechanics::PathFinder repair;
                            for (const auto& point : path)
                                repair.addPointToPath(point);
                            int budget = 0;
                            if (avoidDeepWater(surface, playerPos, repair, mStablePath, budget))
                            {
                                Log(Debug::Info) << std::dec << "[a11y] autowalk rejoining route after blocked detour"
                                                 << " points=" << path.size() << " remaining=" << route.size()
                                                 << " attempts=" << mRecoveryAttempts;
                                // The connector normally ends at the first
                                // original turn. Counting that turn twice
                                // shortens the search past a blocked corner.
                                for (const auto& point : route)
                                    if (repair.getPath().empty() || (repair.getPath().back() - point).length2() >= 1.f)
                                        repair.addPointToPath(point);
                                mPathFinder = std::move(repair);
                                mTimeSinceMove = 0.f;
                                mLastPos = playerPos;
                                return true;
                            }
                        }
                    }
                }
                // The old movement timer describes the failed detour.
                // Let the new path steer before declaring it stuck. Keep
                // the attempt count and the overall progress deadline.
                mTimeSinceMove = 0.f;
                mPartialWait = 1.f / 60.f;
                Log(Debug::Info) << std::dec << "[a11y] autowalk rechecking route after blocked detour at "
                                 << playerPos.x() << "," << playerPos.y() << "," << playerPos.z()
                                 << " attempt=" << mRecoveryAttempts << " noProgress=" << mTimeSinceProgress
                                 << " remaining=" << remaining << " turn=" << turn.x() << "," << turn.y() << ","
                                 << turn.z();
                return true;
            };
            if ((mBypassTime -= dt) <= 0.f)
            {
                if (abandon())
                    return;
            }
            else if (walkSurface(*world, player).matchStep(playerPos, mBypass.front(), 6.f)
                == WalkSurface::StepMatch::OnStep)
            {
                const float rise = playerPos.z() - mBypass.front().z();
                if (rise > Constants::sStepSizeUp)
                    Log(Debug::Info) << "[a11y] autowalk reached detour tread remaining=" << mBypass.size() - 1
                                     << " rise=" << rise;
                mBypass.pop_front();
            }
            else if (mBypass.size() > 1 && mLandRoute && world->isOnGround(player)
                && walkSurface(*world, player).passedDetourCorner(playerPos, mBypass[0], mBypass[1]))
            {
                CrossingPlan terrain;
                if (checkTerrain(player, { mBypass[1] }, terrain) == TerrainRoute::Clear)
                {
                    Log(Debug::Info) << "[a11y] autowalk passed detour corner remaining=" << mBypass.size() - 1
                                     << " distance=" << horizDistTo(mBypass[0])
                                     << " rise=" << playerPos.z() - mBypass[0].z();
                    mBypass.pop_front();
                }
            }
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
                    if (mTimeSinceMove >= kStuckTimeout && abandon())
                        return;
                    controls->mMovement
                        = aligned && !mBypass.empty() ? std::min(1.f, distance / std::max(stride, 1.f)) : 0.f;
                    controls->mSideMovement = 0.f;
                    controls->mJump = false;
                    controls->mChanged = true;
                }
                return;
            }
            mBypassReplacesTurn = false;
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
                const bool wedged = slow && mTimeSinceMove >= sWalkWedgeTime;
                const bool stalled = slow && pinnedOnWalk(mTimeSinceMove, mTimeSinceProgress, mTimeInOscBubble);
                if (stalled && mLandRoute && mHasPtrTarget && !targetIsActor && mRecoveryAttempts == 0
                    && world->isOnGround(player) && (targetPos - playerPos).length() < 700.f)
                {
                    // Mesh edges in the shallows can aim directly up a rock.
                    // Look for a supported wading approach before any step jump.
                    const auto level = waterLevelAt(player, playerPos);
                    if (level && playerPos.z() < *level)
                    {
                        const auto surface = walkSurface(*world, player);
                        auto path = surface.detour(playerPos, targetPos, [&](const osg::Vec3f& p) {
                            return Scanner::activationReach(mTarget, p) == Scanner::ActivationReach::Clear;
                        });
                        CrossingPlan terrain;
                        if (!path.empty() && checkTerrain(player, path, terrain) == TerrainRoute::Clear)
                        {
                            mBypass = std::move(path);
                            mRecoveryOrigin = playerPos;
                            ++mRecoveryAttempts;
                            mBypassTime = 6.f;
                            mTimeSinceMove = 0.f;
                            const auto& turn = mBypass.front();
                            Log(Debug::Info) << "[a11y] autowalk wading approach " << mBypass.size()
                                             << " first=" << turn.x() << "," << turn.y() << "," << turn.z();
                            return;
                        }
                    }
                }
                // A hillside can look like a high tread. Prefer a
                // supported walk around it to a hop or a running start.
                // Keep the same attempt limit for both manoeuvres.
                const auto walkAroundStep = [&] {
                    const bool firstOutside
                        = mRecoveryAttempts == 0 && !mTargetMoving && player.getCell()->isExterior();
                    if ((!firstOutside && mRecoveryAttempts != 1)
                        || !detectBlockingActor(player, playerPos, curYaw).isEmpty()
                        || !walkAroundStall(player, playerPos))
                        return false;
                    if (firstOutside)
                        mRecoveryOrigin = playerPos;
                    ++mRecoveryAttempts;
                    return true;
                };
                if (stalled && mLandRoute && mStepChargeAttempts == 0 && world->isOnGround(player)
                    && !world->isSlowFalling(player)
                    && walkSurface(*world, player)
                           .canHopOntoStep(playerPos, wp, facing, player.getClass().getJump(player)))
                {
                    if (walkAroundStep())
                        return;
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
                    if (walkAroundStep())
                        return;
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
        const float pathRemaining = remainingWalkDistance(playerPos, mPathFinder.getPath());
        bool madeProgress = false;
        if (!mPathFinder.getPath().empty() && pathRemaining < mBestPathRemaining - kProgressEpsilon)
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
                mRecentStalls.clear();
                if (mCheckingKeyDoor)
                    mDoorWait = 1.25f;
                mDoorBackoffTimer = kDoorBackoffDuration;
                return;
            }
            unsigned previousStalls = 0;
            if (mLandRoute && !mTargetMoving)
            {
                const auto half = world->getHalfExtents(player);
                previousStalls
                    = recordStall(mRecentStalls, playerPos, std::max(half.x(), half.y()), kMaxRecoveryAttempts);
            }
            const bool repeated = previousStalls >= kMaxRecoveryAttempts;
            if (repeated || timedOut || mRecoveryAttempts >= kMaxRecoveryAttempts
                || (reversing && mRecoveryAttempts >= 2))
            {
                if (repeated)
                    mBlockage.mType = WalkBlockage::Type::RepeatedStall;
                else if (mLandRoute && (timedOut || mRecoveryAttempts > 0))
                    mBlockage.mType = timedOut ? WalkBlockage::Type::NoProgress : WalkBlockage::Type::Obstacle;
                Log(Debug::Info) << std::dec << "[a11y] autowalk progress check elapsed=" << mTimeSinceProgress
                                 << " remaining=" << pathRemaining << " best=" << mBestPathRemaining
                                 << " horizontal=" << horizDist << " closest=" << mBestDistToGoal
                                 << " stable=" << mStablePath << " progressive=" << mProgressive
                                 << " reversing=" << reversing << " attempts=" << mRecoveryAttempts
                                 << " repeated=" << repeated << " at=" << playerPos.x() << "," << playerPos.y() << ","
                                 << playerPos.z();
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
            // Sliding downhill can look like progress, resetting the consecutive
            // attempt count. Returning to the same place after two corrections
            // still calls for a wider turn. Keep the original overall limit.
            if (previousStalls >= 2 && player.getCell()->isExterior())
                mRecoveryAttempts = std::max(mRecoveryAttempts, 2);
            ++mRecoveryAttempts;
            mTimeSinceMove = 0.f;
            if (mRecoveryAttempts == 1)
            {
                if (mLandRoute && world->isOnGround(player) && !mApproachingJump)
                {
                    const auto actor = detectBlockingActor(player, playerPos, player.getRefData().getPosition().rot[2]);
                    if (!actor.isEmpty() && walkAroundStall(player, playerPos, actor))
                        return;
                }
                if (tryBypass(player, playerPos))
                {
                    Log(Debug::Info) << "[a11y] autowalk recovery " << (reversing ? "reversal" : "stall") << " bypass";
                    return;
                }
            }
            if (!beginRecovery(player, playerPos, reversing) || !mBypass.empty()
                || (mRecoveryTimer <= 0.f && !refreshRoute()))
                return;
        }

        // Match the checked sidestep, including the small forward component.
        if (mRecoveryTimer > 0.0f)
        {
            const float stride = std::min(1.f, mRecoveryTimer / std::max(dt, 0.001f));
            mRecoveryTimer -= dt;
            // Rebuilding from the obstruction puts a waypoint back at
            // the start of the sidestep. Let physics apply the last input
            // and rebuild from the actual footing on the following tick.
            if (mRecoveryTimer <= 0.f)
                mPartialWait = 1.f / 60.f;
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
            controls->mMovement = 0.2f * stride;
            controls->mSideMovement = mRecoveryDir * kRecoverySideStrength * stride;
            controls->mYawChange = 0.0f;
            controls->mPitchChange = 0.0f;
            controls->mJump = false;
            controls->mRun = true;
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
            // Seek a fresh route before retrying the blocked approach.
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
        // A partial path can end within speaking range without a separate
        // conversation approach. Keep walking to that point until reach succeeds.
        const bool closeApproach = fixedActorApproach || mConversationApproach
            || (mHasPtrTarget && mTarget.getClass().isDoor()) || (mLandRoute && exact && !mProgressive);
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
        // The last real point can differ from the projection used to build
        // the path. Remember it before update consumes the final waypoint.
        const auto endpoint = mLandRoute && !nodes.empty() ? std::optional(nodes.back()) : std::nullopt;
        // The last few units can put a door in reach on sloping ground.
        // Finish the checked step at reduced speed before discarding it.
        // Keep the normal tolerance on stalls or a different floor.
        const bool finishingStep = closeApproach && mHasPtrTarget && !mTargetMoving && endpoint && nodes.size() == 1
            && mTimeSinceMove < 0.25f && horizDistTo(*endpoint) < approachTolerance && world->isOnGround(player)
            && std::abs(endpoint->z() - playerPos.z()) <= Constants::sStepSizeUp
            && Scanner::activationQuery(mTarget).at(*endpoint) == Scanner::ActivationReach::Clear;
        // The reach boundary can cut through the last unit of the
        // checked approach. Keep the point while we are still moving.
        const float finishTolerance = finishingStep ? 0.5f : approachTolerance;
        mPathFinder.update(
            playerPos, tolerance, closeApproach ? finishTolerance : kArrivalDistance, updateFlags, bounds, flags);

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
                return arrive();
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
            if (retryPartialWalk(
                    player.isInCell() && player.getCell()->isExterior(), mFinalApproach, trueDist, mPartialRetries)
                && mayWaitForTiles(player))
            {
                // A streaming tile boundary can temporarily end a valid route.
                ++mPartialRetries;
                mPartialWait = 2.f;
                mTimeSinceMove = mTimeSinceProgress = mTimeInOscBubble = 0.f;
                return;
            }
            auto finalPoint = exact ? targetPos : mEffectiveTarget;
            using StepMatch = WalkSurface::StepMatch;
            const auto match = endpoint ? walkSurface(*world, player).matchStep(playerPos, *endpoint, approachTolerance)
                                        : StepMatch::TooFar;
            Log(Debug::Info) << "[a11y] autowalk interaction approach final=" << mFinalApproach
                             << " endpoint=" << (match == StepMatch::OnStep) << " ground=" << world->isOnGround(player)
                             << " feet=" << playerPos.x() << "," << playerPos.y() << "," << playerPos.z()
                             << " remaining=" << horizDistTo(finalPoint) << " rise=" << finalPoint.z() - playerPos.z();
            const bool canAdjust = !mFinalApproach && mLandRoute && mHasPtrTarget && !mTargetMoving
                && world->isOnGround(player) && trueDist <= kMaxFinalApproach;
            if (canAdjust && match == StepMatch::OnStep)
            {
                // A waypoint can be consumed a few units short of the
                // activation boundary. Repeating it would immediately stop
                // again. Check actual reach from a point one short step on.
                const auto query = Scanner::activationQuery(mTarget);
                if (const auto step = interactionStep(walkSurface(*world, player), playerPos, targetPos,
                        [&](const auto& p) { return query.at(p) == Scanner::ActivationReach::Clear; }))
                {
                    finalPoint = *step;
                    Log(Debug::Info) << "[a11y] autowalk final interaction step distance=" << horizDistTo(finalPoint);
                }
            }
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
                if (canAdjust && mConversationApproach && match == StepMatch::DifferentHeight)
                {
                    // The body can ride above the projected approach on a
                    // slope. If there is no walk back to it, ask the normal
                    // planner once from here, including all hazard checks.
                    Log(Debug::Info) << "[a11y] autowalk rechecking approach from actual footing";
                    mFinalApproach = true;
                    refreshRoute();
                    return;
                }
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
        std::optional<float> riser;
        if (mLandRoute && mStablePath && !mCrossing && !mApproachingJump && !mTargetMoving && mHasPtrTarget
            && !targetIsActor && mPathFinder.getPath().size() == 1 && world->isOnGround(player)
            && targetPos.z() - playerPos.z() > Constants::sStepSizeUp)
        {
            const auto& finish = mPathFinder.getPath().back();
            const auto half = world->getHalfExtents(player);
            if (horizDistTo(finish) <= 2 * std::min(half.x(), half.y())
                && std::abs(finish.z() - playerPos.z()) <= Constants::sStepSizeUp)
            {
                const auto& cls = player.getClass();
                const auto& stats = cls.getCreatureStats(player);
                const float stepSpeed = stats.getStance(MWMechanics::CreatureStats::Stance_Run)
                    ? cls.getRunSpeed(player)
                    : cls.getWalkSpeed(player);
                const auto reach = Scanner::activationQuery(mTarget);
                riser = finishTurn(player, playerPos, targetPos, stepSpeed,
                    [&](const osg::Vec3f& p) { return reach.at(p) == Scanner::ActivationReach::Clear; });
                if (riser)
                    desiredYaw = *riser;
            }
        }
        float currentYaw = player.getRefData().getPosition().rot[2];
        float yawDelta = desiredYaw - currentYaw;
        // Wrap to [-PI, PI].
        while (yawDelta > kPi)
            yawDelta -= 2.0f * kPi;
        while (yawDelta < -kPi)
            yawDelta += 2.0f * kPi;

        const float yawErr = yawDelta; // [a11y] temporary: true steer error pre-clamp

        // Apply only a fraction per frame so we don't snap.
        const float kTurnSpeed = 6.0f; // rad/s
        float maxTurn = riser ? kPi : kTurnSpeed * dt;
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
        controls->mMovement = riser || std::abs(yawErr) < 0.3f ? 1.f : 0.f;
        if (!riser && finishingStep && controls->mMovement && mPathFinder.getPath().front() == *endpoint)
        {
            const float stride = player.getClass().getRunSpeed(player) * std::max(dt, 1.f / 60.f);
            controls->mMovement = std::min(1.f, horizDistTo(*endpoint) / std::max(stride, 1.f));
        }
        if (controls->mMovement && mLandRoute && !mCrossing && world->isOnGround(player))
        {
            // Path simplification, curved steering and the actual shape of
            // the actor can bring a foot onto a surface beside the guide.
            // Planning leaves extra depth for rounding a turn. Brake on
            // approach to actual swimming depth, not the outer edge of
            // that margin, or we can repeatedly reject a dry detour.
            const auto surface = walkSurface(*world, player, 0.f);
            const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
            const float heading = currentYaw + yawDelta;
            const osg::Vec3f ahead(std::sin(heading), std::cos(heading), 0);
            const float range = std::min(horizDistTo(mPathFinder.getPath().front()), 3 * radius);
            if (const auto hazard = hazardAhead(surface, playerPos, ahead, range))
            {
                clearWalkControls(player);
                const auto& contact = hazard->mPoint;
                // Turn in place before judging the intended line.
                if (yawDelta != yawErr)
                {
                    controls->mYawChange = yawDelta;
                    return;
                }
                if (!hazard->mWater)
                {
                    // Require a supported path around the entire field.
                    // This check can never approve a crossing.
                    auto path = mPathFinder.getPath();
                    path.push_front(contact);
                    CrossingPlan detour;
                    if (checkTerrain(player, path, detour) == TerrainRoute::Detour && !detour.mApproach.empty())
                    {
                        auto first = detour.mApproach.front() - playerPos;
                        first.z() = 0.f;
                        const float length = first.normalize();
                        if (length > 1.f && !hazardAhead(surface, playerPos, first, std::min(length, 3 * radius)))
                        {
                            Log(Debug::Info) << "[a11y] autowalk avoided terrain on turn at " << contact.x() << ","
                                             << contact.y() << "," << contact.z();
                            mPathFinder.clearPath();
                            for (const auto& wp : detour.mApproach)
                                mPathFinder.addPointToPath(wp);
                            mStablePath = true;
                            return;
                        }
                    }
                }
                // A shortcut can cut inside a checked bank, or a damaging
                // surface can appear after planning. Ask for a walk or a
                // fresh decision from here. Never retry at the same spot
                // or replace the run-up of a checked recovery jump.
                if (!mApproachingJump && (!mHazardRecheck || (playerPos - *mHazardRecheck).length() > radius))
                {
                    mHazardRecheck = playerPos;
                    Log(Debug::Info) << "[a11y] autowalk rechecking before "
                                     << (hazard->mWater ? "deep water" : "damaging ground") << " from=" << playerPos.x()
                                     << "," << playerPos.y() << "," << playerPos.z() << " contact=" << contact.x()
                                     << "," << contact.y();
                    if (refreshRoute())
                        mStablePath = true;
                    return;
                }
                mBlockage.mType = hazard->mWater ? WalkBlockage::Type::DeepWater : WalkBlockage::Type::UnsafeTerrain;
                mUnreachable = true;
                Log(Debug::Info) << std::dec
                                 << "[a11y] autowalk route failed reason=" << walkFailureKey(mBlockage.mType)
                                 << " check=turn position=" << playerPos.x() << "," << playerPos.y() << ","
                                 << playerPos.z() << " contact=" << contact.x() << "," << contact.y() << ","
                                 << contact.z();
                MWGui::A11y::say(routeFailure(mTargetName), true);
                cancel();
                return;
            }
        }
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
