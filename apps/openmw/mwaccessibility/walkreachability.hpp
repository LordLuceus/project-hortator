#ifndef OPENMW_MWACCESSIBILITY_WALKREACHABILITY_H
#define OPENMW_MWACCESSIBILITY_WALKREACHABILITY_H

#include <deque>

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
            Narrow
        };
        Type mType = Type::None;
        osg::Vec3f mCentre;
        osg::Vec3f mDirection;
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
