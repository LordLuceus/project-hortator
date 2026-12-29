#ifndef OPENMW_MWACCESSIBILITY_WALKCROSSING_H
#define OPENMW_MWACCESSIBILITY_WALKCROSSING_H

#include "walkmesh.hpp"
#include "walkreachability.hpp"

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <osg/BoundingBox>

#include <components/esm3/refnum.hpp>

namespace MWAccessibility
{
    inline constexpr std::string_view sCrossingPauseTag = "a11y_crossing";

    struct CrossingEffect
    {
        float mMagnitude = 0.f;
        float mSeconds = std::numeric_limits<float>::infinity();

        bool active() const { return mMagnitude > 0.f; }
        bool covers(float seconds) const { return active() && mSeconds > seconds; }
    };

    struct CrossingEffects
    {
        CrossingEffect mSlowFall, mLevitate, mWaterWalking, mWaterBreathing, mJump;
        bool hasTimedEffect() const;
        bool lostProtection(const CrossingEffects& now, float seconds, float descent, float remaining,
            float toLanding) const;
        bool matches(const CrossingEffects& other, float seconds, float elapsed = 0.f, float descent = 0.f) const;
    };

    // The player makes the return swim. Budget for reversing the swept path,
    // without assuming that finding air or retracing it will be possible.
    struct DiveEstimate
    {
        float mToDive = 0.f;
        float mUnderwater = 0.f;
        float mSurface = 0.f;
        float mBreath = 0.f;
        float mCoverage = 0.f;
        float mDamage = 0.f;
        float mRoundTripDamage = 0.f;

        bool shortOfAir() const { return mUnderwater > 0.f && mBreath + mCoverage <= mUnderwater + mSurface + 2.f; }
        bool worsened(const DiveEstimate& before) const;
    };

    DiveEstimate estimateDive(float toDive, float underwater, float breath, const CrossingEffect& breathing,
        float damagePerSecond, float ascent = 0.f);

    // One uninterrupted stretch of hazardous ground or water. The approach is
    // ordinary supported walking. No permission is carried past the last point.
    struct CrossingPlan
    {
        std::deque<osg::Vec3f> mApproach;
        std::deque<osg::Vec3f> mPath;
        // Flight raises the surface points and may add two turns above
        // a drop. Keep the surveyed landing and swim depth for expiry.
        std::vector<osg::Vec3f> mSurfacePath;
        // The original swim mesh guide. Only the physically checked approach
        // and path above are ever used to move the player.
        std::deque<osg::Vec3f> mWaterGuide;
        // The original path through a field, or a dry continuation after
        // a descent. Only for rechecking the proposal. Plan again from
        // the actual stopping point on arrival.
        std::deque<osg::Vec3f> mOnwardGuide;
        osg::Vec3f mStart;
        osg::Vec3f mGoal;
        osg::Vec3f mLip;
        osg::Vec3f mDirection;
        const MWWorld::CellStore* mCell = nullptr;
        CrossingEffects mEffects;
        float mSeconds = 0.f;
        float mDescentSeconds = 0.f;
        float mDrop = 0.f;
        float mTakeoffRise = 0.f;
        std::optional<osg::Vec3f> mSlopeLanding;
        float mSill = 0.f;
        float mGap = 0.f;
        float mWater = 0.f;
        float mSpan = 0.f;
        float mDepth = 0.f;
        // A normal dive is the last leg. An angled swim through an
        // opening can have intermediate turns before the final approach.
        std::size_t mDiveTurns = 0;
        // The passage search can find a clear diagonal with no turns.
        // Confirm that full sweep even when there is just one endpoint.
        bool mPassage = false;
        // For a fresh request underwater, include the swim back here
        // and then up to the surface in the air estimate.
        bool mSubmergedStart = false;
        float mDamage = 0.f;
        DiveEstimate mDive;
        float mHealth = 0.f;
        // The fall estimate uses the full height. Actual impact damage
        // also depends on fatigue at landing, which can still change.
        float mFallFactor = 1.f;
        bool mLowFatigue = false;
        bool mInCombat = false;
        // All damage sources on one continuous field. A dry stopping
        // place ends this decision even if the next field looks the same.
        std::vector<std::string> mTerrain;
        // A script can pass a variable to HurtStandingActor. No numeric
        // estimate is available for that contact, even on a known tile.
        bool mUnknownRate = false;
        bool mStartsOnHazard = false;
        std::vector<ESM::RefNum> mTerrainObjects;
        // A one-way walk, jump or drop can finish on damaging ground.
        // Its continuing cost depends on when the player moves away.
        std::optional<float> mStopDamagePerSecond;
        bool crossesField() const { return !mTerrain.empty() && mDrop <= 0.f && mGap <= 0.f; }
        bool mSlope = false;
        bool mSlopeStart = false;
        bool mBankStep = false;
        // The driver must align inside the range used to check
        // alternative takeoff positions on a sloping rim.
        static constexpr float sEdgeTolerance = 1.5f;
        static constexpr float sApproachTolerance = 10.f;
        std::optional<osg::Vec3f> mDescentAim;
        bool mRim = false;
        RemainingDescents mFurther;
        // The time between landings does not shrink while approaching
        // the first edge. Retain both estimates for a timed Jump spell.
        struct LaterFall
        {
            float mAfterLanding;
            float mDamage;
            float mJumpDamage;
        };
        std::vector<LaterFall> mLaterFalls;
        void refreshLaterFalls();
        std::shared_ptr<const DescentGuide> mDescentGuide;
        bool mDropsToWater = false;
        bool mIndirect = false;
        bool mResume = false;
        bool mFromSearch = false;
        // A single, explicitly requested crossing can end before the target.
        bool mOneWay = false;
        bool mWalkAround = false;

        // A resumed one-way landing can already be at its final point,
        // with no horizontal distance left to swim.
        bool endsInWater() const { return mOneWay && (mWater > 0.f || mResume); }
        std::size_t divePoints() const { return mDepth > 0.f ? mDiveTurns + 1 : 0; }
        float diveDistance() const;
        void endFlight();
        enum class Risk
        {
            None,
            MayDie,
            FatalReturn,
            FatalDive,
            FatalSeries,
            FatalContact,
            FatalCrossing,
        };
        Risk risk() const;
        std::string_view riskName() const;
        bool riskIncreased(const CrossingPlan& before) const;

        bool atStart(const MWWorld::CellStore* cell, const osg::Vec3f& pos) const;
        bool sameLaunch(const osg::Vec3f& lip, const osg::Vec3f& direction) const;
        float edgeTolerance(float stalled) const;
        bool sameSill(float height, const osg::Vec3f& offset) const;
        WalkBlockage::Type confirmationFailure(const CrossingPlan& other) const;
        bool sameCrossing(const CrossingPlan& other) const
        {
            return confirmationFailure(other) == WalkBlockage::Type::None;
        }
    };

    struct SillJump
    {
        float mHeight;
        float mApex;
        float mTravelTime;
        float mPhysicsStep;
        float mDelay = 0.f;
        float mMeanDelay = 0.f;
        float mPreviousDelay = 0.f;
        unsigned mFrames = 0;

        // Only the input delay changes once we have left the ground.
        float updateAdvanceHeight(float frameStep);
    };

    struct Crossing
    {
        CrossingPlan mPlan;
        osg::Vec3f mTarget;
        bool mAnnounced = false;
        bool mConfirmed = false;
        bool mCommitted = false;
        bool mLaunched = false;
        bool mSettling = false;
        bool mReplanApproach = false;
        bool mRevised = false;
        bool mAtTakeoff = false;
        bool mDiving = false;
        float mTestDelay = 0.f;
        bool mConserveFatigue = false;
        float mDetouredAt = std::numeric_limits<float>::max();
        std::size_t mSwimDetourPoints = 0;
        bool mCanChangeSwimSide = false;
        bool mAdjustedBank = false;
        float mLastDiveStroke = std::numeric_limits<float>::max();
        bool mLeftBank = false;
        float mAdjustedAt = std::numeric_limits<float>::max();
        bool mAirborne = false;
        bool mLanded = false;
        float mElapsed = 0.f;
        float mDamageTaken = 0.f;
        osg::Vec3f mTakeoff;
        std::optional<SillJump> mSillJump;
        float mBest = std::numeric_limits<float>::max();
        float mStall = 0.f;
        float mRestTime = 0.f;

        void useSwimDetour(const osg::Vec3f& position, std::deque<osg::Vec3f> around, bool wading);

        // Cover a knockout at the surface as well as running out of
        // breath on a dive. Incidental immersion on land is separate.
        bool committedToWater() const { return mCommitted && (mPlan.mWater > 0.f || mPlan.mDepth > 0.f); }

        // The last surface turn is still part of the confirmed swim.
        // Begin a dive a little before it only after checking the actual
        // position and sweeping the remaining segment again.
        bool atDiveTurn() const
        {
            return mCommitted && mPlan.mDepth > 0.f && (mPlan.mPassage || mPlan.mBankStep) && mPlan.mDrop == 0.f
                && mPlan.mPath.size() == mPlan.divePoints() + 1;
        }

        WalkBlockage::Type stallReason() const;
        void replanFrom(const MWWorld::CellStore* cell, const osg::Vec3f& position);
        bool settled(const osg::Vec3f& moved, float dt);
        bool withinDescent(const osg::Vec3f& position, float radius) const;
    };

    // A clear water surface does not rule out a shelf high above it.
    std::optional<osg::Vec3f> takeoffFooting(const WalkSurface& surface, const osg::Vec3f& edge, const osg::Vec3f& lip);

    float takeoffRise(const WalkSurface& surface, const osg::Vec3f& edge);

    bool clearWaterLanding(const WalkSurface& surface, const osg::Vec3f& lip, const osg::Vec3f& entry);

    using WalkReach = std::function<bool(const osg::Vec3f&)>;
    using SwimClearance = std::function<bool(const osg::Vec3f&, const osg::Vec3f&)>;

    std::optional<float> waterLevelAt(const MWWorld::Ptr& player, const osg::Vec3f& p);
    WalkSurface walkSurface(MWBase::World& world, const MWWorld::Ptr& player, float depthMargin = 10.f);
    float predictFallDamage(const MWWorld::Ptr& player, float fallHeight, bool includeJump = true);

    enum class TerrainRoute
    {
        Clear,
        Detour,
        Offer,
        Unsafe
    };

    float fieldExposure(const osg::Vec3f& start, const std::deque<osg::Vec3f>& path, const WalkReach& contact);
    TerrainRoute checkTerrain(const MWWorld::Ptr& player, const std::deque<osg::Vec3f>& path, CrossingPlan& plan);
    std::optional<CrossingPlan> recheckField(const MWWorld::Ptr& player, const CrossingPlan& offered);
    // Conservative bounds for the footprint rays used in a single search.
    // Unknown shapes require the full contact test at every candidate.
    struct WalkHazardBounds
    {
        std::vector<osg::BoundingBox> mAreas;
        bool mIncomplete = false;

        void include(osg::BoundingBox bounds, const osg::Vec3f& half);
        bool mayTouch(const osg::Vec3f& point) const;
    };

    struct WalkContact
    {
        osg::Vec3f mPoint;
        bool mWater;
    };

    // The true movement line can diverge from the original mesh at a turn.
    std::optional<WalkContact> hazardAhead(const WalkSurface& surface, const osg::Vec3f& start,
        const osg::Vec3f& direction, float distance, const WalkReach& contact = {});

    // The projected swim plane is also used to check a route across
    // the surface with Water Walking. The two need different headroom.
    struct ChannelClearance
    {
        float mDepth;
        float mExtra;
        bool mBox;
        bool mStanding;

        bool blocked(const WalkSurface& land, const osg::Vec3f& feet, float level) const;
    };

    struct GapLanding
    {
        float mWidth;
        osg::Vec3f mRunout;
    };

    std::optional<GapLanding> gapLanding(const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& dir,
        float jump, float airSpeed, const WalkReach& checkLanding = {});
    bool updateDiveEstimate(const MWWorld::Ptr& player, CrossingPlan& plan, float toDive);
    void updateCrossingRisk(const MWWorld::Ptr& player, CrossingPlan& plan);
    float freeFallSeconds(float height);
    float sillReach(float jump);
    float rimJumpReach(float jump, float physicsStep);
    SillJump measureSillJump(const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& dir, float sill,
        float jump, float airSpeed, float physicsStep);
    float jumpAirSpeed(const MWWorld::Ptr& player);
    CrossingEffects crossingEffects(const MWWorld::Ptr& player);
    std::string describeCrossing(const Crossing& crossing, bool details);
    WalkBlockage::Type reassessTakeoff(const MWWorld::Ptr& player, CrossingPlan& plan, bool& revised);
    // A projected endpoint can leave the character just outside activation
    // range. Any final adjustment must end on supported ground within reach.
    std::optional<osg::Vec3f> interactionStep(
        const WalkSurface& surface, const osg::Vec3f& position, const osg::Vec3f& goal, const WalkReach& reachable);
    // A nonzero fallback is for a confirmed stall close to a turn.
    // On a crossing approach only a measured obstruction warrants a correction.
    std::optional<osg::Vec3f> approachSideStep(
        const WalkSurface& surface, const osg::Vec3f& position, const osg::Vec3f& next, float fallbackSide = 0.f);
    bool supportedOnLanding(const WalkSurface& surface, const MWWorld::Ptr& player, const osg::Vec3f& position,
        const osg::Vec3f& landing, const osg::Vec3f& direction);
    bool canWalkToBank(const WalkSurface& surface, const osg::Vec3f& position, const osg::Vec3f& bank);
    bool atWalkableBank(const WalkSurface& surface, const osg::Vec3f& position, const osg::Vec3f& bank,
        const osg::Vec3f* next = nullptr);
    // The channel checks the underwater floor, clearance and hazards at each step.
    bool canWadePastTurn(const Crossing& crossing, const WalkSurface& channel, const osg::Vec3f& position);
    bool canRoundCrossingTurn(const MWWorld::Ptr& player, const Crossing& crossing);
    bool adjustDiveFinish(Crossing& crossing, const osg::Vec3f& position, float radius, const SwimClearance& clear,
        const WalkReach& reachable);
    // Correct a stalled surface swim without changing the bank, leaving
    // the channel or skipping the start of a planned dive.
    std::deque<osg::Vec3f> swimDetour(
        const Crossing& crossing, const osg::Vec3f& pos, float radius, const SwimClearance& clear, bool wading = false);
    std::deque<osg::Vec3f> swimDetour(const MWWorld::Ptr& player, const Crossing& crossing);
    std::optional<osg::Vec3f> channelOrigin(const WalkSurface& channel, const osg::Vec3f& position, bool wading);
    std::optional<CrossingPlan> remainingWaterCrossing(const MWWorld::Ptr& player, const CrossingPlan& old);
    std::optional<CrossingPlan> directCrossing(const MWWorld::Ptr& player, const osg::Vec3f& goal);

    // Borrowed only for one synchronous search. Neither source can
    // authorize a jump, door operation or change of floor.
    struct WalkGuides
    {
        const std::deque<osg::Vec3f>* mMesh = nullptr;
        const std::deque<osg::Vec3f>* mPathgrid = nullptr;
        // Only the first unconfirmed search can yield to newer tiles.
        std::function<bool()> mRefresh{};
        // A bounded ground search cannot establish a physical obstruction.
        bool mGroundLimited = false;
        const WalkMesh* mGround = nullptr;
        GroundRoute mRoute{};
    };

    // A connected walk uses only mApproach. Otherwise the result ends at
    // the first hazard's landing, even when reaching the goal needs more.
    std::optional<CrossingPlan> planJourney(const MWWorld::Ptr& player, const osg::Vec3f& goal, bool submerged,
        const WalkReach& reachable, const CrossingPlan* offered, WalkBlockage::Type& failure, WalkGuides guides = {},
        const osg::BoundingBox& bounds = {});
}

#endif
