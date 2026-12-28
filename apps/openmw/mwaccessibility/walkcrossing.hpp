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

    // One uninterrupted stretch of hazardous ground or water. The approach is
    // ordinary supported walking. No permission is carried past the last point.
    struct CrossingPlan
    {
        std::deque<osg::Vec3f> mApproach;
        std::deque<osg::Vec3f> mPath;
        // The original swim mesh guide. Only the physically checked approach
        // and path above are ever used to move the player.
        std::deque<osg::Vec3f> mWaterGuide;
        // A dry continuation used only to recheck the original proposal.
        // On arrival, plan again from the actual landing or bank.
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
        float mDamage = 0.f;
        std::string mTerrain;
        std::vector<ESM::RefNum> mTerrainObjects;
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
        std::shared_ptr<const DescentGuide> mDescentGuide;
        bool mDropsToWater = false;
        bool mIndirect = false;
        bool mResume = false;
        bool mFromSearch = false;

        std::size_t divePoints() const { return mDepth > 0.f ? mDiveTurns + 1 : 0; }
        float diveDistance() const;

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
        bool mRevised = false;
        float mTestDelay = 0.f;
        bool mConserveFatigue = false;
        float mDetouredAt = std::numeric_limits<float>::max();
        bool mAdjustedBank = false;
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

        // The last surface turn is still part of the confirmed swim.
        // Begin a dive a little before it only after checking the actual
        // position and sweeping the remaining segment again.
        bool atDiveTurn() const
        {
            return mCommitted && mPlan.mDepth > 0.f && (mPlan.mPassage || mPlan.mBankStep) && mPlan.mDrop == 0.f
                && mPlan.mPath.size() == mPlan.divePoints() + 1;
        }

        WalkBlockage::Type stallReason() const;
        bool settled(const osg::Vec3f& moved, float dt);
        bool withinDescent(const osg::Vec3f& position, float radius) const;
    };

    // A clear water surface does not rule out a shelf high above it.
    std::optional<osg::Vec3f> takeoffFooting(const WalkSurface& surface, const osg::Vec3f& edge, const osg::Vec3f& lip);

    float takeoffRise(const WalkSurface& surface, const osg::Vec3f& edge);

    bool clearWaterLanding(const WalkSurface& surface, const osg::Vec3f& lip, const osg::Vec3f& entry);

    using WalkReach = std::function<bool(const osg::Vec3f&)>;

    std::optional<float> waterLevelAt(const MWWorld::Ptr& player, const osg::Vec3f& p);
    WalkSurface walkSurface(MWBase::World& world, const MWWorld::Ptr& player, float depthMargin = 10.f);
    float predictFallDamage(const MWWorld::Ptr& player, float fallHeight);

    enum class TerrainRoute
    {
        Clear,
        Detour,
        Offer,
        Unsafe
    };

    TerrainRoute checkTerrain(const MWWorld::Ptr& player, const std::deque<osg::Vec3f>& path, CrossingPlan& plan);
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

    std::optional<GapLanding> gapLanding(
        const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& dir, float jump, float airSpeed);
    std::optional<GapLanding> playerGap(
        const MWWorld::Ptr& player, const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& dir);
    bool hasDiveReserve(
        float distance, float speed, float breath, const CrossingEffect& breathing, float toTarget = 0.f);
    float sillReach(float jump);
    float rimJumpReach(float jump, float physicsStep);
    SillJump measureSillJump(const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& dir, float sill,
        float jump, float airSpeed, float physicsStep);
    float jumpAirSpeed(const MWWorld::Ptr& player);
    CrossingEffects crossingEffects(const MWWorld::Ptr& player);
    std::string describeCrossing(const CrossingPlan& plan, bool details, float health);
    WalkBlockage::Type reassessTakeoff(const MWWorld::Ptr& player, CrossingPlan& plan, bool& revised);
    WalkBlockage::Type checkCrossingStart(const MWWorld::Ptr& player, CrossingPlan& plan);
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
    // Correct a stalled surface swim without changing the bank, leaving
    // the channel or consuming the reserve for a planned dive.
    std::deque<osg::Vec3f> swimDetour(const Crossing& crossing, const osg::Vec3f& pos, float radius,
        const std::function<bool(const osg::Vec3f&, const osg::Vec3f&)>& clear, bool wading = false);
    std::deque<osg::Vec3f> swimDetour(const MWWorld::Ptr& player, const Crossing& crossing);
    std::optional<osg::Vec3f> channelOrigin(const WalkSurface& channel, const osg::Vec3f& position, bool wading);
    std::optional<CrossingPlan> remainingWaterCrossing(const MWWorld::Ptr& player, const CrossingPlan& old);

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
