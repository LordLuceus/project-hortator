#ifndef GAME_MWACCESSIBILITY_AUTOWALKER_H
#define GAME_MWACCESSIBILITY_AUTOWALKER_H

#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include <osg/Vec3f>

#include <components/detournavigator/version.hpp>

#include "../mwmechanics/pathfinding.hpp"
#include "../mwworld/ptr.hpp"
#include "verticalshaft.hpp"
#include "walkreachability.hpp"
#include "walktarget.hpp"
#include "walktrace.hpp"

namespace MWWorld
{
    class CellStore;
}

namespace MWAccessibility
{
    inline constexpr std::string_view sRoutePauseTag = "a11y_walk_route";

    struct Crossing;
    struct CrossingPlan;

    /// Drives the player toward a chosen world object via the engine's
    /// detour navmesh pathfinder. Construction is cheap; activation
    /// happens via start(). Cancellation is automatic on user input
    /// (movement keys), on arrival, or on target loss.
    class AutoWalker
    {
    public:
        AutoWalker();
        ~AutoWalker();

        /// Begin walking toward \p target. Returns false if a path could
        /// not be built (in which case nothing changes and the caller
        /// should announce the failure).
        bool start(const MWWorld::Ptr& target);

        /// Begin walking toward a coordinate. The caller specifies whether
        /// height is known, the destination is a road tile or the precise
        /// position must be reached. Object targets use the overload above.
        bool start(const osg::Vec3f& target, const std::string& name, WaypointKind kind = WaypointKind::Nearby);

        /// Stops auto-walk and zeroes the player's forward-movement
        /// setting. Safe to call when not active.
        void cancel();

        bool isActive() const { return mActive; }
        bool loadingRoute() const { return mLoadingRoute; }
        bool longDetour() const { return mLongDetour; }
        bool awaitingDecision() const { return awaitingCrossing() || mHurtAt.has_value(); }
        bool decisionAnnounced() const;
        void confirmDecision();
        void repeatDecision();
        bool awaitingCrossing() const;
        void confirmCrossing();
        void repeatCrossing();
        /// Report actual player health loss from a landing or scripted terrain.
        void accountCrossingDamage(float amount, const MWWorld::ConstPtr& terrain = {});
        bool targets(const MWWorld::Ptr& target) const { return mHasPtrTarget && mTarget == target; }
        bool targets(const osg::Vec3f& point, WaypointKind kind) const
        {
            return !mHasPtrTarget && mWaypointKind == kind && mTargetPos == point;
        }

        /// Per-frame: re-aims the player toward the next waypoint and
        /// drives forward movement. Calls cancel() automatically when
        /// arrived or the target is gone.
        void onFrame(float dt);

        /// The name the AutoWalker is currently chasing, for diagnostic
        /// messages.
        const std::string& targetName() const { return mTargetName; }

        /// Whether the walk that just ended ended by ARRIVING, as opposed to
        /// being cancelled or given up on.
        ///
        /// Both outcomes leave isActive() false, so a caller chaining several
        /// walks together (road following) cannot otherwise tell "this leg is
        /// done, start the next" from "the player pressed a movement key" or
        /// "we got stuck". Latched on arrival and cleared by the next start().
        bool arrived() const { return mArrivedCleanly; }
        /// A route check failed, either at startup or during a replan.
        bool unreachable() const { return mUnreachable; }
        /// Recovery ended because no safe movement was available.
        bool stoppedForSafety() const
        {
            return !mActive
                && (mBlockage.mType == WalkBlockage::Type::NoProgress || mBlockage.mType == WalkBlockage::Type::Obstacle
                    || mBlockage.mType == WalkBlockage::Type::RepeatedStall
                    || mBlockage.mType == WalkBlockage::Type::StepJump || mBlockage.mType == WalkBlockage::Type::Shore
                    || mBlockage.mType == WalkBlockage::Type::Hazard || mBlockage.mType == WalkBlockage::Type::Changed
                    || mBlockage.mType == WalkBlockage::Type::ApproachHit || mStoppedOnCrossing
                    || (!mUnreachable
                        && (mBlockage.mType == WalkBlockage::Type::Breath
                            || mBlockage.mType == WalkBlockage::Type::Fatigue
                            || mBlockage.mType == WalkBlockage::Type::LethalDrop
                            || mBlockage.mType == WalkBlockage::Type::UnsafeTerrain)));
        }
        std::string routeFailure(const std::string& name) const;

        /// Suppress the spoken "Arrived at X." for the current walk.
        ///
        /// For a chained walk each leg's arrival is an internal detail: a road
        /// followed for a kilometre passes a road tile every seven metres, and
        /// announcing each one would bury everything else the mod has to say.
        /// The caller speaks its own progress instead.
        void setSilentArrival(bool silent) { mSilentArrival = silent; }

    private:
        // Outcome of probing for a closed door across the path (tryOpenBlockingDoor).
        enum class DoorProbe
        {
            None, // no closed door ahead -- caller continues its normal escalation
            Opened, // opened a safe, closed, in-cell, unlocked, untrapped door -- keep walking
            Blocked, // a door is ahead we must NOT open (locked / trapped / teleport) -- stop the walk
        };

        bool rebuildPath(bool initial = false, const CrossingPlan* offered = nullptr);
        bool buildRoute(bool initial, const CrossingPlan* offered);
        WalkTrace mTrace;
        void updateMovement(float dt);
        void beginTrace();
        void sampleTrace(const MWWorld::Ptr& player, float dt, bool force = false);
        void reportTrace(const char* event);
        friend class AutoWalkTest;
        std::unique_ptr<Crossing> mCrossing;
        void offerCrossing(CrossingPlan plan);
        std::unique_ptr<Crossing> dismissCrossing();
        void followCrossing(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt);
        // Is the navmesh usable for routing from the player's CURRENT position?
        //
        // The navmesh is built ASYNCHRONOUSLY on worker threads. On entering a
        // cell the engine only blocks for tiles within "wait until min distance
        // to player" (default 5) of the player, so the mesh can still be
        // incomplete -- or, right after a door transition, not yet cover the
        // player's own tile at all. Pathing then produces no route and we fall
        // through to the straight-line last resort, which bee-lines into walls
        // and reads to the player as auto-walk "jumping around uselessly" until
        // it reports stuck. Saving and reloading appears to fix it only because
        // the extra seconds let the background jobs finish.
        //
        // Probing whether the navmesh can locate the player is the honest test:
        // it asks the same structure the pathfinder will use, rather than
        // guessing from a timer or a job count (jobs may be queued for distant
        // tiles we don't care about, and zero jobs doesn't prove OUR tile is in).
        bool navMeshReadyForPlayer() const;
        // Reset all progress / stuck / recovery state for a fresh walk.
        void resetProgress();
        // A new leg of the same walk must retain health history and safe ground.
        void resetLeg();
        void arrive();
        bool checkHazard(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt);
        // Scan the freshly-built path for hazards (deep water crossings and
        // steep drops) and, if any are found, speak a single up-front warning so
        // the player can prepare (Levitation / Water Walking) or cancel. Called
        // once per fresh walk from start(), not on periodic re-paths, so the
        // warning isn't repeated every second. Purely advisory: auto-walk still
        // proceeds (the user chose warn-and-continue).
        void warnRouteHazards();
        // Rotate \p player to face \p targetPos horizontally, so the target is
        // lined up dead ahead. Used when auto-walk stops short of an
        // unreachable target so the player can close the last gap manually.
        void faceTarget(const MWWorld::Ptr& player, const osg::Vec3f& targetPos);
        // Face the target and announce that we stopped short of it (with the
        // remaining distance), suggesting the audio beacon to find the route.
        void announceStoppedShort(const MWWorld::Ptr& player, const osg::Vec3f& targetPos, float trueDist);
        // Pick which way to sidestep during a recovery wiggle by probing both
        // sides with a short raycast and choosing the more open one. This is how
        // we squeeze around an NPC standing in a narrow doorway/aisle (actors
        // aren't baked into the navmesh, so the route runs straight through
        // them): blindly alternating left/right often picks the blocked side.
        // Returns +1 (step right) or -1 (step left). \p yaw is the player's
        // current facing. Falls back to \p fallbackDir if both sides look equal
        // or raycasting is unavailable.
        float chooseRecoverySide(const MWWorld::Ptr& player, const osg::Vec3f& playerPos, float yaw,
            float fallbackDir) const;
        // Probe straight ahead for an actor (NPC/creature) physically blocking
        // the path. Used when recovery has failed: actors aren't baked into the
        // navmesh, so a stationary NPC in a doorway plugs the route solid and no
        // amount of wiggling gets past. Returns the blocking actor's Ptr, or an
        // empty Ptr if what's ahead is static geometry (or nothing). \p yaw is
        // the player's current facing.
        MWWorld::Ptr detectBlockingActor(const MWWorld::Ptr& player, const osg::Vec3f& playerPos, float yaw) const;
        // Probe straight ahead for a CLOSED door blocking the path and, if found,
        // open it and keep walking. The navmesh routes THROUGH doors (the player
        // agent has Flag_openDoor), assuming they'll be opened -- but nothing in
        // auto-walk actuated them, so the player just wedged against a shut door.
        // We only ever OPEN a door that is closed, in-cell (non-teleport),
        // unlocked, and UNTRAPPED. The other cases are reported and stop the walk
        // rather than being forced:
        //   - teleport door: walking the player through would yank them into a
        //     cell they didn't choose to enter;
        //   - locked door: we can't pick it mid-walk, and grinding against it just
        //     spun the recovery wiggle pointlessly;
        //   - TRAPPED door: actuating it would spring the trap on the player --
        //     potentially lethal -- so we must never auto-open it.
        // Returns DoorProbe::Opened (door opened; caller refreshes budgets and
        // keeps walking), DoorProbe::Blocked (a door we must not open is in the
        // way; caller announces via the give-up path and stops), or
        // DoorProbe::None (no closed door ahead; caller continues as before).
        //
        // \p yaw is the heading to probe along -- but note that NO single heading
        // is reliable on its own. The facing skims past the door once a recovery
        // wiggle starts sliding the body sideways, and the path bearing fails the
        // same way whenever the route itself is what has gone wrong (measured
        // 2026-08-21: the walk orbited a waypoint, so the bearing tracked the
        // orbit centre while the door sat outside the circle). The approach caller
        // therefore sweeps a FAN of headings; see kDoorFanRays.
        //
        // \p probeLen lets the approach check reach further ahead than the contact
        // check. \p announce is false for a routine door opened cleanly on
        // approach; the unsafe cases still speak when they stop the walk.
        //
        // \p blockOnUnopenable decides what a LOCKED or TRAPPED door means. Such a
        // door is never auto-opened either way -- this only chooses whether to
        // also stop the walk. True for the contact probes, which fire only when we
        // are already wedged (so the door really is in our way, and naming it
        // beats a generic "Stuck"). False for the approach fan, which deliberately
        // looks wide and far and so also sees doors we are merely walking past --
        // cancelling for those stopped the walk at every locked house in a town.
        DoorProbe tryOpenBlockingDoor(const MWWorld::Ptr& player, const osg::Vec3f& playerPos, float yaw,
            float probeLen, bool announce, bool blockOnUnopenable);

        /// Heading to probe along: the current path bearing when we have a route,
        /// else the player's facing. See tryOpenBlockingDoor's \p yaw note.
        float pathBearingOrFacing(const MWWorld::Ptr& player, const osg::Vec3f& playerPos) const;
        // Handle a give-up condition. Probes ahead for a blocking NPC: if one is
        // found and we're not already phasing, disables that NPC's collision so
        // the player slips past, announces "X is blocking the way. Moving past.",
        // refreshes the progress budget, and returns FALSE (keep walking). If
        // there's no person blocking (genuine geometry / unreachable) or we
        // already phased and are still stuck, it speaks the appropriate report
        // ("X is blocking the way to Y" / stopped-short beacon hint / "Stuck.
        // Cannot reach Y") and returns TRUE (cancel the walk). Shared by both
        // give-up paths (no-progress backstop AND exhausted-recovery wedge) so
        // the behavior is identical regardless of which trips first.
        bool handleGiveUp(const MWWorld::Ptr& player, const osg::Vec3f& playerPos, const osg::Vec3f& targetPos);
        // Detect a surmountable step directly ahead that the physics stepper won't
        // auto-climb (a riser taller than sStepSizeUp): casts a forward ray at the
        // feet and at knee height and returns true when the low one is blocked but
        // the higher one is clear -- the signature of a step whose top sits between
        // the two probe heights, right in front of us. \\p yaw is current facing.
        bool detectClimbableStep(const MWWorld::Ptr& player, const osg::Vec3f& playerPos, float yaw) const;

        /// How far straight down it is clear from \p from before hitting floor.
        /// Returns the full probe length when nothing is hit (i.e. "open as far as
        /// we can see"), so callers can just compare against a threshold.
        float probeDropClearance(const MWWorld::Ptr& player, const osg::Vec3f& from) const;

        /// Ring-probe around the player for a nearby opening with a genuine drop
        /// (a levitation shaft, stairwell void, balcony edge), preferring one on
        /// the target's side. Read-only; on success writes the spot to \p outSpot.
        bool findDescentOpening(const MWWorld::Ptr& player, const osg::Vec3f& playerPos,
            const osg::Vec3f& targetPos, osg::Vec3f& outSpot) const;

        bool mActive = false;
        // Latched true when a walk ends by arriving; cleared on the next start().
        // Lets a chaining caller distinguish "leg finished" from "stopped".
        bool mArrivedCleanly = false;
        bool mUnreachable = false;
        bool mStoppedOnCrossing = false;
        WalkBlockage mBlockage;
        bool mApproachingJump = false;
        bool mJumpStarted = false;
        float mJumpTime = 0.f;
        bool updatePassageJump(const MWWorld::Ptr& player, float dt);
        // Suppresses the spoken arrival for the current walk (see
        // setSilentArrival). Cleared on the next start() so it can never leak
        // into an ordinary walk the player asked for.
        bool mSilentArrival = false;
        // A target is either a world object (mTarget) or, for scanner
        // waypoints, a fixed position (mTargetPos with mHasPtrTarget == false).
        // mTarget is empty in the position case.
        MWWorld::Ptr mTarget;
        osg::Vec3f mTargetPos;
        bool mHasPtrTarget = true;
        WaypointKind mWaypointKind = WaypointKind::Nearby;
        // The destination actually fed to the pathfinder: the requested target
        // position snapped to the nearest walkable navmesh point (see
        // kNavMeshSnapRadius). Refreshed every rebuildPath(). Falls back to the
        // raw target position when no navmesh point is found nearby. Arrival is
        // accepted at either this point or the true target, whichever the
        // player reaches first, so we still "arrive" when standing in front of
        // a door embedded in a wall.
        osg::Vec3f mEffectiveTarget;
        std::string mTargetName;
        MWMechanics::PathFinder mPathFinder;
        float mTimeSinceRepath = 0.0f;

        // DEFERRED START: the navmesh wasn't ready when the walk was requested,
        // so we're holding the intent and retrying each frame instead of setting
        // off on a straight-line bee-line we know is wrong. Cleared as soon as a
        // real route is built (or when we give up after kNavMeshWaitTimeout).
        //
        // Waiting is the right call rather than refusing outright: the mesh is
        // usually only a fraction of a second away, and the player asked to go
        // somewhere -- silently doing nothing, or bouncing off walls, are both
        // worse than a brief pause followed by a correct route.
        bool mAwaitingNavMesh = false;
        float mNavMeshWaitTime = 0.0f;
        void pauseForRoute(bool pause);
        void describeDetour(const MWWorld::Ptr& player);
        void endDetourPause();
        bool mLongDetour = false;
        bool mContinuedAfterHit = false;
        std::optional<osg::Vec3f> mHurtAt;
        bool mAttackAnnounced = false;
        bool mLoadingRoute = false;
        float mPartialWait = 0.f;
        unsigned mPartialRetries = 0;
        WalkTileWait mDetourWait;
        bool mRecheckedMesh = false;
        DetourNavigator::Version mRouteVersion;

        // Preserve the sequence of turns on multi-level routes, validated
        // pathgrid links and local detours until movement stops or the target moves.
        bool mStablePath = false;
        bool mLandRoute = false;
        bool seekSwimRoute(const MWWorld::Ptr& player, const osg::Vec3f& pos);
        bool recoverShore(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt);
        bool mLeavingWater = false;
        int mShoreAttempts = 0;
        bool mStartedSwimming = false;
        ShoreTileWait mShoreWait;
        std::optional<osg::Vec3f> mShore;
        std::optional<osg::Vec3f> mWaterRecheck;
        float mBestShoreDistance = 0.f;
        float mSwimTime = 0.f;
        float mSwimStall = 0.f;
        // Re-evaluate the conversation spot if a moving NPC forces a new path.
        bool mConversationApproach = false;

        // Whether FALL-ARREST should be active for the CURRENT route. A clean
        // navmesh route can't contain a lethal drop: Recast bakes slope and
        // ledge constraints into the mesh, so its polygons never span a fatal
        // fall, and following one can't walk us off a cliff. Fall-arrest only
        // earns its keep -- and only risks false positives -- on the COARSE
        // route types that ignore those constraints: the hand-authored pathgrid
        // fallback (nodes can bridge gaps), the progressive cross-cell carrot/
        // bee-line across not-yet-loaded terrain, and the last-resort straight
        // line. So we arm fall-arrest only for those and leave it OFF for a
        // normal navmesh route, where it was the sole source of false catches.
        // Recomputed every rebuildPath.
        bool mFallArrestEnabled = false;

        // [a11y] TEMPORARY: throttle for the per-frame stair-follow diagnostic so
        // we log ~5x/sec instead of every frame. Remove with the diagnostic.
        float mStairDiagTimer = 0.0f;

        // Resolve the current target's world position, whether it's a Ptr or a
        // fixed point. Returns false (via the out-param being left untouched is
        // avoided) only conceptually; callers check mActive/emptiness first.
        osg::Vec3f targetPosition() const;

        // Stuck detection: if the player's horizontal position hasn't
        // moved meaningfully within mStuckWindow seconds, declare we
        // have arrived (or are unreachable, depending on distance to
        // target).
        // Stuck-detection is split into two independent signals:
        //
        // 1. PHYSICAL movement (mLastPos / mTimeSinceMove): are we actually
        //    moving through the world, or wedged against geometry? This drives
        //    the recovery wiggle. We deliberately do NOT use distance-to-goal
        //    for this: a legitimate navmesh detour around a wall moves the
        //    player tangentially to -- or briefly away from -- the goal for a
        //    second or two, and a goal-distance check mis-reads that as "stuck"
        //    and fires a jump/strafe on otherwise clean terrain (the spurious-
        //    jumping bug). Physical motion is the honest "am I wedged?" signal.
        //    mLastPos is the previous frame's position; mTimeSinceMove counts
        //    how long we've been commanding forward motion without the body
        //    actually moving.
        // 2. ROUTE progress (mBestPathRemaining / mTimeSinceProgress): the
        //    shortest remaining-path-length along the planned route we've
        //    achieved, and how long we've failed to beat it. This resets the
        //    recovery-attempt counter on genuine progress and acts as a
        //    long-timeout backstop that gives up if we're moving but never
        //    advancing along the route (e.g. truly circling) -- a case the
        //    physical check alone would miss. Consuming a detour counts even
        //    while heading away from the destination. A replacement walk can
        //    have a different length. Getting nearer to the goal also counts
        //    when the route grows as more of the map loads.
        osg::Vec3f mLastPos;
        float mTimeSinceMove = 0.0f;
        float mBestDistToGoal = std::numeric_limits<float>::max();
        float mBestPathRemaining = std::numeric_limits<float>::max();
        float mTimeSinceProgress = 0.0f;

        // FALL-ARREST state. We keep a short TRAIL of recent grounded positions
        // (each tagged with a walk-clock time) rather than just the last one,
        // because walking DOWN a steep slope toward a pit reads as "on ground"
        // every frame -- so the most recent grounded point is ON the killer slope
        // and snapping to it just drops the player back onto the cliff. On a catch
        // we instead snap to the HIGHEST point in the trail within the last
        // kSafeTrailWindow seconds -- the crest the player crossed safely before the
        // descent. mWalkClock accumulates dt; mPrevZ/mHasPrevZ derive vertical
        // velocity. Preserve this ground through a swim and any damage burst
        // so the hazard check can still use it on the first frame back ashore.
        std::deque<std::pair<float, osg::Vec3f>> mSafeTrail;
        float mWalkClock = 0.0f;
        float mPrevZ = 0.0f;
        bool mHasPrevZ = false;
        // Seconds the body has been continuously airborne AND descending. Reset to
        // 0 whenever grounded or rising. A real fall sustains this; a single-frame
        // step/ledge jitter (which can spike the per-frame velocity to plunge levels
        // at high framerates) never accumulates enough to arm the catch.
        float mFallTime = 0.0f;

        // HAZARD-ARREST state. Auto-walk can march the player into a damaging
        // surface (lava, a fire field, damaging water). We can't detect the
        // hazard by type -- OpenMW has no lava concept; it's script-applied
        // damage on a water surface -- so we watch health instead. mPrevHealth
        // is last frame's current health; mHazardDamage accumulates health lost
        // while NOT in combat; mHazardGrace counts down since the last such loss
        // and resets the accumulator when it expires (so isolated ticks never
        // arm, but continuous lava damage does). All reset in resetProgress.
        float mPrevHealth = 0.0f;
        bool mHasPrevHealth = false;
        float mHazardDamage = 0.0f;
        float mHazardGrace = 0.0f;

        // Oscillation detection. The physical-wedge check (mTimeSinceMove) only
        // catches us when the BODY stops moving; it misses a "limit cycle" where
        // we move at full speed but in a loop -- e.g. a coarse stair route whose
        // next waypoint flips back and forth across us, so we climb a few steps,
        // get told to go back down, slide down, get told to climb, forever. To
        // catch that we anchor a reference position and watch how long we stay
        // within a small radius of it while still commanding movement: if we
        // never escape that bubble for long enough, we're circling, not
        // progressing, and must recover then honestly give up (a speech-only UI
        // must never leave the player silently walking in a ring). mOscAnchor is
        // re-seeded whenever we travel clear of it.
        osg::Vec3f mOscAnchor;
        float mTimeInOscBubble = 0.0f;

        // A recovery budget belongs to one obstacle. Small back-and-forth
        // movements and path length changes must not grant fresh attempts.
        bool walkAroundStall(const MWWorld::Ptr& player, const osg::Vec3f& pos, const MWWorld::Ptr& actor = {});
        bool beginRecovery(const MWWorld::Ptr& player, const osg::Vec3f& pos, bool oscillating);
        osg::Vec3f mRecoveryOrigin;
        osg::Vec3f mLastHeading;
        int mReversals = 0;
        float mRecoveryTimer = 0.0f;
        int mRecoveryAttempts = 0;
        std::deque<osg::Vec3f> mRecentStalls;
        float mRecoveryDir = 0.f; // Last sidestep at this obstacle, or zero before the first try.
        bool tryBypass(const MWWorld::Ptr& player, const osg::Vec3f& position);
        std::deque<osg::Vec3f> mBypass;
        float mBypassTime = 0.f;
        bool mBypassReplacesTurn = false;

        // A short, elevated tread can be reached with a standing hop.
        // Taller flights may need room to back up and charge the first lip.
        enum class StepCharge
        {
            None,
            BackOff,
            Align,
            Takeoff,
            Flight,
            Hop,
        };
        StepCharge mStepChargePhase = StepCharge::None;
        float mStepChargeTimer = 0.0f; // time in the current phase
        osg::Vec3f mStepChargeAnchor; // position at phase start (measures distance/rise)
        int mStepChargeAttempts = 0; // back-off+charge cycles since last progress
        // Steering may resume only after the checked runout and touchdown.
        float mStepChargeYaw = 0.f;
        float mStepChargeSpeed = 0.f;
        float mStepChargeJump = 0.f;
        float mStepChargeDuration = 0.f;
        bool updateStepCharge(const MWWorld::Ptr& player, const osg::Vec3f& pos, float dt);

        // --- Flying shaft-seeking descent -------------------------------------
        // Mirror of the vertical-first climb, for targets BELOW us while
        // levitating. Descending isn't symmetric with climbing: we're normally
        // standing on the very floor that separates us from the target, so there's
        // nothing to sink into straight down -- the ground route just circles the
        // upper platform, runs out, and we report "target is N metres below". A
        // sighted player instead finds the opening (a Telvanni tower's levitation
        // shaft, a stairwell void, a balcony edge) and drops through it. So we ring
        // -probe for a clear drop, remember the best one, steer to it, then pitch
        // down through it. mSeekingShaft is true while steering at mShaftSpot;
        // mShaftSearchTimer throttles the ring search (kFlyShaftSearchInterval).
        bool mSeekingShaft = false;
        osg::Vec3f mShaftSpot;
        float mShaftSearchTimer = 0.0f;

        // Latched once we've told the player the shaft is blocked, so a re-search
        // twice a second doesn't repeat it. Reset per journey in start().
        bool mReportedShaftBlocked = false;

        /// Say that the shaft is obstructed, and where. Called once per journey.
        void announceShaftBlocked(float playerZ, float blockageZ) const;

        /// The levitation shaft (if any) that spans a journey from \p playerPos to
        /// \p targetPos, read from the cell's architecture. Preferred over the blind
        /// ring probe in findDescentOpening because it knows the shaft's axis at any
        /// distance, whereas the probe only reaches a few hundred units. Returns
        /// nullptr when this cell has no recognised shaft covering the journey, in
        /// which case the probe still applies. Result points into mShaftCache.
        const VerticalShaft* shaftForJourney(
            const MWWorld::Ptr& player, const osg::Vec3f& playerPos, const osg::Vec3f& targetPos);

        /// Shafts detected in mShaftCacheCell. Cached per cell: detection walks
        /// every ref in the cell, far too costly to repeat on the search interval,
        /// and a cell's architecture doesn't change while we're in it.
        std::vector<VerticalShaft> mShaftCache;
        const MWWorld::CellStore* mShaftCacheCell = nullptr;

        // Door back-off state. When auto-walk opens a closed door it is usually
        // wedged flush against it, and the engine REFUSES to swing a door into an
        // actor's body (rotateDoor undoes the rotation every frame it would hit
        // us) -- so the door we just told to open never actually moves. Like a
        // sighted player, we step back to give it room: mDoorBackoffTimer counts
        // down a brief reverse-walk after opening, during which we drive movement
        // backward and suppress stuck/recovery logic (we are deliberately not
        // progressing). 0 == not backing off.
        float mDoorBackoffTimer = 0.0f;
        float mDoorWait = 0.f;
        // Throttle for the proactive on-approach door probe (a raycast every
        // frame is wasteful, and re-activating a door that is already swinging
        // would toggle it shut again). Counts down; the probe runs at 0.
        float mDoorScanCooldown = 0.0f;
        // The door we most recently auto-opened, and how long it stays exempt
        // from re-activation. Guards against toggling a door shut again while it
        // is still swinging: getDoorState only reports motion once the engine
        // starts moving it, which is not the same frame we request it, so an
        // immediate second probe could slam it closed. The guard EXPIRES rather
        // than lasting the whole walk, so a door that genuinely failed to open
        // (an NPC stood in its arc, say) is retried instead of being written off.
        MWWorld::Ptr mLastOpenedDoor;
        float mLastOpenedDoorTimer = 0.0f;

        // One final approach per leg, either a checked straight line or
        // a fresh route when the player reached a different height. Keep
        // periodic route updates from replacing the final approach.
        bool mFinalApproach = false;

        // PROGRESSIVE (cross-cell) mode. When the requested target lies beyond
        // the loaded navmesh (only a 3x3 cell grid is ever loaded around the
        // player), we can't path to it directly. Instead we steer toward a
        // "carrot": the farthest walkable navmesh point along the straight line
        // toward the target (DetourNavigator::raycast). As the player advances
        // and new cells stream in, each re-path pushes the carrot further, so
        // we cross open same-worldspace terrain cell by cell until the true
        // target finally comes within the loaded mesh and normal pathing/arrival
        // takes over. In this mode mEffectiveTarget is the (transient) carrot,
        // NOT an arrival proxy, so arrival is judged only against the true
        // target. If the carrot can't advance (a wall/mountain truly blocks the
        // straight bearing), the no-progress backstop stops us with an honest
        // "stopped short" report. Set/cleared each rebuildPath().
        bool mProgressive = false;

        // Periodic progress callouts on long walks. mTimeSinceCallout counts up
        // to kCalloutInterval; mLastCalloutDist is the true-target distance at
        // the previous callout, so we only speak when we've actually gotten
        // closer (never spam a distance while stuck).
        float mTimeSinceCallout = 0.0f;
        float mLastCalloutDist = std::numeric_limits<float>::max();

        // Moving-target (wandering NPC) handling. The no-progress backstop
        // measures our ALL-TIME-closest approach to the goal; against a
        // wandering NPC that's a false-failure trap: we get close once, the NPC
        // strolls off, and now we can never beat that best again, so after
        // kNoProgressTimeout the backstop wrongly reports "Stuck. Cannot reach"
        // while we are in fact correctly chasing. (Confirmed in the Balmora
        // Temple log: both failed walks were wandering NPCs whose distance shot
        // back up after a close approach.) FIX: when the target is an actor that
        // has actually moved from where it stood when the walk began, mark it
        // moving, suppress the no-progress backstop (the physical-wedge check
        // still aborts if we genuinely can't move), and announce once that the
        // target is moving so the player knows why it's taking a while.
        // mTargetStartPos is captured at walk start (set in start(), NOT in
        // resetProgress(), which also runs from cancel() when the target is
        // already cleared).
        osg::Vec3f mTargetStartPos;
        bool mTargetMoving = false;
        bool mAnnouncedTargetMoving = false;
        // How long we've been FAR from a moving target while making no progress.
        // Accrues only while mTargetMoving is latched and we're beyond
        // kMovingTargetFarDist of the NPC; resets whenever we get near it or make
        // headway. Once it passes kMovingTargetStuckTimeout we give up honestly,
        // so an unreachable wandering NPC no longer makes auto-walk chase in place
        // forever (the moving flag otherwise suppresses both give-up backstops).
        float mMovingTargetStuckTime = 0.0f;

        // Route-hazard warning state (deep water / steep drops). warnRouteHazards()
        // runs on every rebuildPath() so hazards that only come into view as new
        // cells stream in (long progressive walks) are still caught -- but it
        // only SPEAKS on a rising edge (a hazard type newly appearing in the
        // upcoming path), so a route that stays watery doesn't re-warn every
        // second. The flags clear when that hazard leaves the path, so a later,
        // separate hazard of the same type warns again. Seeded true-less on a
        // fresh walk by resetProgress().
        bool mPathHadWater = false;
        bool mPathHadDrop = false;

        // Phase-through-blocker handling. A stationary NPC plugging a doorway
        // can't be wiggled past (actors aren't in the navmesh and physics won't
        // let two bodies share space), so when recovery is exhausted and a forward
        // probe finds a person in the way, we temporarily disable JUST that NPC's
        // collision body so the player slips through, then RESTORE it the instant
        // we're clear. mPhasingActor holds the actor whose collision we disabled
        // (empty when none). CRITICAL SAFETY INVARIANT: this must never persist --
        // restorePhasing() is called on clear-through, on every walk end (cancel),
        // and if the actor/cell goes invalid, so we never leave an NPC permanently
        // non-solid. mPhaseStartPos is where the player stood when phasing began;
        // we restore collision once we've moved kPhaseClearDistance past it.
        MWWorld::Ptr mPhasingActor;
        osg::Vec3f mPhaseStartPos;

        // Begin phasing through the given blocking actor (disable its collision).
        // No-op if already phasing through someone.
        void beginPhasing(const MWWorld::Ptr& blocker, const osg::Vec3f& playerPos);
        // Restore the phased actor's collision and clear the phasing state. Safe
        // to call when not phasing. MUST be invoked on every walk-exit path.
        void restorePhasing();
    };
}

#endif
