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
            Shore,
            Hazard
        };
        Type mType = Type::None;
        osg::Vec3f mCentre;
        osg::Vec3f mDirection;
    };

    // Check the physical surface independently of navmesh projections and authored links.
    struct WalkSurface
    {
        const MWPhysics::RayCastingInterface& mPhysics;
        osg::Vec3f mHalf;
        std::function<bool(const osg::Vec3f&)> mDeepWater;

        std::optional<osg::Vec3f> step(const osg::Vec3f& from, const osg::Vec3f& to, bool clearance) const;
        std::optional<osg::Vec3f> follow(const osg::Vec3f& from, const osg::Vec3f& to) const;
        bool connects(const osg::Vec3f& from, const osg::Vec3f& to, bool clearance = true) const;
        std::optional<osg::Vec3f> shore(const osg::Vec3f& start, const osg::Vec3f& goal) const;
        bool canHopOntoStep(const osg::Vec3f& pos, const osg::Vec3f& goal, const osg::Vec3f& facing, float jump) const;
        // How long to hold this heading through the jump and any runout,
        // or no value if the body could hit an obstacle or miss safe footing.
        std::optional<float> safeJumpDuration(
            const osg::Vec3f& start, const osg::Vec3f& direction, float speed, float jump, float driveTime = 0.f) const;
        std::deque<osg::Vec3f> detour(const osg::Vec3f& start, const osg::Vec3f& end,
            const std::function<bool(const osg::Vec3f&)>& reached) const;
    };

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
