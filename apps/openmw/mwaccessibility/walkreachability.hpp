#ifndef OPENMW_MWACCESSIBILITY_WALKREACHABILITY_H
#define OPENMW_MWACCESSIBILITY_WALKREACHABILITY_H

#include <deque>
#include <functional>
#include <optional>

#include <components/detournavigator/agentbounds.hpp>
#include <components/detournavigator/flags.hpp>

#include "../mwworld/ptr.hpp"

namespace MWBase
{
    class World;
}

namespace MWPhysics
{
    class RayCastingInterface;
}

namespace MWAccessibility
{
    struct WalkTileWait
    {
        unsigned mMissing = 0;
        unsigned mUnchanged = 0;
        bool mWide = false;
        bool mTriedLocal = false;
        bool tryLocalConnection(float gap, float radius);
        bool advance(unsigned missing, unsigned retries, bool wide = false, bool distant = false);
    };

    struct ShoreTileWait
    {
        enum class Action
        {
            Wait,
            Retry,
            Stop
        };

        unsigned mMissing = 0;
        float mStart = 0.f;
        float mUntil = 0.f;
        float mNextCheck = 0.f;
        bool waiting() const { return mUntil > 0.f; }
        Action advance(unsigned missing, float elapsed, bool pending, bool safe);
    };

    struct WalkBlockage
    {
        enum class Type
        {
            None,
            Locked,
            Trapped,
            Narrow,
            Unsafe,
            Obstacle,
            NoProgress,
            RepeatedStall,
            StepJump,
            Shore,
            CannotDive,
            Hazard,
            SearchLimit,
            DiveSearchLimit,
            SwimSearchLimit,
            EntrySearchLimit,
            ExitSearchLimit,
            AscentSearchLimit,
            DescentSearchLimit,
            BlockedLanding,
            BlockedLandingSearchLimit,
            NoConnection,
            NoCrossing,
            NoClearance,
            NoSupport,
            TooSteep,
            NoNavigation,
            NavigationChanged,
            NoFooting,
            TooFar,
            UnsafeTerrain,
            DeepWater,
            Changed,
            ApproachChanged,
            TerrainChanged,
            RiskChanged,
            TakeoffChanged,
            LandingChanged,
            ChannelChanged,
            EffectChanged,
            PositionChanged,
            TargetChanged,
            ActorAhead,
            MissedLedge,
            ApproachStalled,
            WaterStalled,
            DiveStalled,
            Stalled
        };
        Type mType = Type::None;
        osg::Vec3f mCentre;
        osg::Vec3f mDirection;
        bool mMapLoading = false;
        ESM::RefNum mDoor{};

        void noteMapProgress(unsigned before, unsigned remaining, bool pending);
    };

    const char* walkFailureKey(WalkBlockage::Type type);

    bool isIncompleteRoute(WalkBlockage::Type type);

    // Check the physical surface independently of navmesh projections and authored links.
    struct WalkSurface
    {
        const MWPhysics::RayCastingInterface& mPhysics;
        osg::Vec3f mHalf;
        std::function<bool(const osg::Vec3f&)> mDeepWater;
        // Only a proposed water crossing supplies support at swimming depth.
        // Ordinary paths, recovery and jumps always require a solid floor.
        std::function<std::optional<float>(const osg::Vec3f&)> mWaterFloor{};
        MWWorld::Ptr mWalker{};

        enum class StepFailure
        {
            NoSupport,
            TooSteep,
            Water,
            Clearance
        };
        // If a sample fails, return its first failed check for diagnostics.
        std::optional<osg::Vec3f> step(
            const osg::Vec3f& from, const osg::Vec3f& to, bool clearance, StepFailure* failure = nullptr) const;
        std::optional<osg::Vec3f> follow(const osg::Vec3f& from, const osg::Vec3f& to) const;
        static int segmentSteps(const osg::Vec3f& delta);
        std::optional<StepFailure> blockedStep(const osg::Vec3f& from, const osg::Vec3f& to, bool clearance) const;
        bool connects(const osg::Vec3f& from, const osg::Vec3f& to, bool clearance = true) const
        {
            return !blockedStep(from, to, clearance);
        }
        // The character may have reached the turn horizontally while
        // standing higher on a rock or on a different floor.
        enum class StepMatch
        {
            TooFar,
            DifferentHeight,
            OnStep
        };
        StepMatch matchStep(const osg::Vec3f& pos, const osg::Vec3f& point, float tolerance) const;
        bool passedDetourCorner(const osg::Vec3f& pos, const osg::Vec3f& corner, const osg::Vec3f& next) const;
        // A ray to the floor can pass under a higher platform or miss a
        // narrow obstruction that would catch the actor on the way down.
        bool canLandFrom(const osg::Vec3f& lip, const osg::Vec3f& landing) const;
        std::optional<osg::Vec3f> shore(const osg::Vec3f& start, const osg::Vec3f& goal) const;
        // Already grounded on the ramp. Check the last few steps to the
        // selected bank against actual swimming depth, without a turn margin.
        bool canFinishWading(const osg::Vec3f& pos, const osg::Vec3f& bank, float yaw) const;
        bool canHopOntoStep(const osg::Vec3f& pos, const osg::Vec3f& goal, const osg::Vec3f& facing, float jump) const;
        // How long to hold this heading through the jump and any runout,
        // or no value if the body could hit an obstacle or miss safe footing.
        std::optional<float> safeJumpDuration(
            const osg::Vec3f& start, const osg::Vec3f& direction, float speed, float jump, float driveTime = 0.f) const;
        static constexpr int sDetourBudget = 2400;
        std::deque<osg::Vec3f> detour(const osg::Vec3f& start, const osg::Vec3f& end,
            const std::function<bool(const osg::Vec3f&)>& reached, int* remainingNodes = nullptr,
            float stride = 22.f) const;
    };

    WalkBlockage::Type walkDoorBlockage(const MWWorld::CellRef& ref, bool hasKey);
    bool hasDoorKey(const MWWorld::Ptr& player, const MWWorld::Ptr& door);
    bool isClosedWalkDoor(const MWWorld::Ptr& door);

    bool isWalkPassageTooNarrow(const MWPhysics::RayCastingInterface& physics, const osg::Vec3f& a,
        const osg::Vec3f& b, float playerRadius, osg::Vec3f* passageCentre = nullptr);

    bool isInJumpRunUp(const WalkBlockage& passage, const osg::Vec3f& position);

    bool canJumpPassage(const MWPhysics::RayCastingInterface& physics, const WalkBlockage& passage,
        const osg::Vec3f& halfExtents);

    // Prefer a line with extra room at shoulder height and at both ends of a jump.
    bool alignPassageJump(const MWPhysics::RayCastingInterface& physics, WalkBlockage& passage,
        const osg::Vec3f& halfExtents);

    bool isWalkRouteBlocked(MWBase::World& world, const MWWorld::Ptr& player, const MWWorld::Ptr& target,
        const DetourNavigator::AgentBounds& bounds, DetourNavigator::Flags flags, const std::deque<osg::Vec3f>& path,
        WalkBlockage& blockage);
}

#endif
