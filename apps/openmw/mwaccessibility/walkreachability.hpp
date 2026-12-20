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
    bool isClosedWalkDoor(const MWWorld::Ptr& door);

    bool isWalkPassageTooNarrow(const MWPhysics::RayCastingInterface& physics, const osg::Vec3f& a,
        const osg::Vec3f& b, float playerRadius);

    bool isWalkRouteBlocked(MWBase::World& world, const MWWorld::Ptr& player, const MWWorld::Ptr& target,
        const DetourNavigator::AgentBounds& bounds, DetourNavigator::Flags flags, const std::deque<osg::Vec3f>& path);
}

#endif
