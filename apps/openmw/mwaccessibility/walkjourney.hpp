#ifndef OPENMW_MWACCESSIBILITY_WALKJOURNEY_H
#define OPENMW_MWACCESSIBILITY_WALKJOURNEY_H

#include "walkcrossing.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace MWAccessibility
{
    struct DiveSearch;

    // One directed edge between checked positions. A crossing holds the
    // takeoff and landing or the path over a damaging surface. Ordinary
    // walking and swimming steps need no payload.
    struct JourneyStep
    {
        osg::Vec3f mPoint;
        bool mSwimming = false;
        std::unique_ptr<CrossingPlan> mCrossing;
    };

    struct JourneyStats
    {
        unsigned mBlockedDrops = 0;
        unsigned mExpanded = 0;
        unsigned mExpandedWater = 0;
        unsigned mFineSteps = 0;
        unsigned mRisers = 0;
        unsigned mSeams = 0;
        unsigned mApproachNodes = 0;
        unsigned mApproachBlocked = 0;
        unsigned mGuided = 0;
        unsigned mChannels = 0;
        struct Corridor
        {
            osg::Vec3f mFrom, mEnd, mLast, mNext;
            const char* mResult;
        };
        std::vector<Corridor> mCorridors;
        unsigned mTakeoffs = 0;
        unsigned mLandings = 0;
        unsigned mWaterLandings = 0;
        unsigned mMissedApproaches = 0;
        unsigned mDeflectedApproaches = 0;
        bool mProbedWalkEnd = false;
        unsigned mDepartures = 0;
        unsigned mWaterDepartures = 0;
        unsigned mRejected = 0;
        float mClosest = std::numeric_limits<float>::max();
        osg::Vec3f mNearest;
        bool mNearestSwimming = false;
        unsigned mBlocked = 0;
        unsigned mNoSupport = 0;
        unsigned mTooSteep = 0;
        unsigned mWaterBlocked = 0;
        unsigned mClearance = 0;
        unsigned mLaunches = 0;
        unsigned mFields = 0;
        unsigned mEntries = 0;
        unsigned mBankProbes = 0;
        unsigned mBankAdjustments = 0;
        unsigned mBankSteps = 0;
        unsigned mExits = 0;
        unsigned mHazards = 0;
        unsigned mHazardChecks = 0;
        unsigned mDiveBlocked = 0;
        unsigned mDiveOutOfReach = 0;
        unsigned mDiveOrigins = 0;
        unsigned mDiveExpanded = 0;
        unsigned mDiveObstacles = 0;
        float mDiveClosest = 0.f;
        bool mDiveLimited = false;
        bool mLimited = false;
        bool mRefresh = false;

        WalkBlockage::Type failure(
            const osg::Vec3f& start, const osg::Vec3f& goal, float height, bool swimming, bool submerged) const;
    };

    struct JourneyGraph
    {
        const WalkSurface& mLand;
        const WalkSurface& mChannel;
        // A wet leg runs through shallows until the first firm bank.
        WalkReach mOnBank;
        WalkReach mHazard;
        std::function<bool(const osg::Vec3f&, bool swimming)> mReached;
        // A later launch needs the distance already travelled for the
        // spell forecast. Damage affects route cost, never eligibility.
        std::function<std::unique_ptr<CrossingPlan>(const osg::Vec3f& from, const osg::Vec3f& lip,
            const osg::Vec3f& direction, float distance, bool obstructed)>
            mLaunch;
        WalkGuides mGuides{};
        // A new mesh island may have a useful corridor beyond the first
        // barrier. It is only a guide. Every step still needs support.
        std::function<std::deque<osg::Vec3f>(const osg::Vec3f&)> mCorridor{};
        std::function<std::unique_ptr<CrossingPlan>(
            const osg::Vec3f& from, const osg::Vec3f& first, const osg::Vec3f& direction)>
            mField{};
        // A checked swim can reach a bank where a direct walk breaks down.
        // Reuse its turns as a guide for finding a different continuation.
        std::span<const std::deque<osg::Vec3f>> mChannels{};
        // Only supplied for a submerged destination. A dry search never dives.
        DiveSearch* mDive = nullptr;
        // A series of checked dry descents to a water entry. Each
        // landing is a separate node and a separate player decision.
        std::span<const CrossingPlan> mTerraces{};
    };

    using Journey = std::vector<JourneyStep>;

    struct WalkLeg
    {
        bool mProgressive;
        bool mStable;

        // Periodic mesh refreshes keep the same best distance. A
        // progressive route does not yet have a fixed endpoint.
        bool shouldRemeasure(const WalkLeg& previous) const
        {
            return !mProgressive && (previous.mProgressive || previous.mStable || mStable);
        }
    };

    // A long outdoor detour can expose the player to attacks far
    // from a seemingly nearby destination.
    bool longWalkDetour(float direct, float alongRoute);

    // Stay on a slow climb that is still making progress. Sliding back
    // and forth at an obstruction can keep resetting the movement timer.
    inline constexpr float sWalkWedgeTime = 0.5f;
    bool pinnedOnWalk(float stationary, float withoutProgress, float nearby);

    float remainingWalkDistance(const osg::Vec3f& position, const std::deque<osg::Vec3f>& path);
    float remainingWalkDistance(
        const osg::Vec3f& position, const std::deque<osg::Vec3f>& bypass, const std::deque<osg::Vec3f>& path);

    float takeoffInput(const osg::Vec3f& position, const std::deque<osg::Vec3f>& path, float radius, float stride);

    // Recheck the dry approach and channel, with or without a descent.
    // A different bank requires its own proposal.
    bool retraceCrossing(const JourneyGraph& graph, const CrossingPlan& offered, CrossingPlan& fresh);

    bool retraceWalk(const JourneyGraph& graph, const CrossingPlan& offered, const osg::Vec3f& landing);

    // A long walk can exceed the mesh search budget in only one
    // direction. A complete forward mesh path is still required.
    std::vector<osg::Vec3f> walkCheckpoints(
        const std::deque<osg::Vec3f>& fromStart, const std::deque<osg::Vec3f>& fromGoal, float radius);

    // Alternatives on a dry shelf cannot stand in for access to water,
    // even if the two landings are next to one another.
    bool canAddDeparture(std::span<const CrossingPlan> departures, const osg::Vec3f& landing, bool wet, float radius);

    // Search in 3D. A dry search never acquires the ability to cross water
    // or launch. The mixed search can join any number of checked legs.
    Journey findJourney(const JourneyGraph& graph, const osg::Vec3f& start, const osg::Vec3f& goal, bool dry,
        unsigned budget, JourneyStats& stats, std::span<const CrossingPlan> departures = {});

    struct WalkOccupant
    {
        osg::Vec3f mFeet;
        osg::Vec3f mHalf;
    };

    // Remember this stall and return the number of earlier visits to the same footprint.
    unsigned recordStall(std::deque<osg::Vec3f>& recent, const osg::Vec3f& pos, float radius, unsigned attempts);

    // Has a failed correction moved to a different footprint on the same level?
    bool shiftedStall(const std::deque<osg::Vec3f>& recent, float radius);

    // On a repeat, the turn itself may be inside the obstruction.
    // Keep the first point beyond it as the required end of the detour.
    std::size_t stallRejoin(
        const std::deque<osg::Vec3f>& path, const osg::Vec3f& pos, const osg::Vec3f& half, float yaw);

    // Route around an observed obstruction on foot. The caller must
    // also check damaging terrain before handing these points to movement.
    std::deque<osg::Vec3f> stallDetour(const WalkSurface& surface, const osg::Vec3f& pos, const osg::Vec3f& goal,
        float yaw, const WalkOccupant* actor = nullptr);

    using WalkTrail = std::deque<std::pair<float, osg::Vec3f>>;

    // After a failed local correction, try a wider turn with the whole
    // footprint supported. Replace points only after checking a full rejoin.
    std::deque<osg::Vec3f> detourPastTurn(const WalkSurface& surface, const osg::Vec3f& pos,
        const std::deque<osg::Vec3f>& path, float yaw, std::size_t& rejoin, const WalkTrail& trail = {});

    // A close turn may need steps shorter than the main search stride.
    // On a repeat, leave room to turn clear of the stalled approach.
    std::deque<osg::Vec3f> cornerDetour(const WalkSurface& surface, const osg::Vec3f& pos, const osg::Vec3f& goal,
        bool skipCorner, std::optional<float> stalledYaw);

    // Adjust only the dry part of an approach. Rejoin before the
    // bank and keep the launch, landing and any timed risks intact.
    std::deque<osg::Vec3f> approachDetour(const WalkSurface& surface, const Crossing& crossing, const osg::Vec3f& pos,
        float yaw, const WalkOccupant* actor = nullptr);

    // With feet on the ground, allow a dry way around an obstacle
    // to the very same bank. Never change the swim or start a dive.
    std::deque<osg::Vec3f> bankDetour(
        const WalkSurface& surface, const Crossing& crossing, const osg::Vec3f& pos, float yaw);

    // Keep only the first decision. Return the unapproved part of the
    // journey for estimates. Replan from the actual landing on arrival.
    std::span<const JourneyStep> firstLeg(const Journey& journey, CrossingPlan& plan);

    // Time on the way to a later dive, starting at the first landing.
    float onwardSeconds(std::span<const JourneyStep> steps, osg::Vec3f from, float walking, float swimming);
}

#endif
