#include "walkreachability.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <vector>

#include <components/detournavigator/navigatorutils.hpp>
#include <components/esm3/loaddoor.hpp>

#include "../mwbase/world.hpp"
#include "../mwphysics/raycasting.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/doorstate.hpp"

namespace MWAccessibility
{
    bool isClosedWalkDoor(const MWWorld::Ptr& door)
    {
        if (door.getType() != ESM::Door::sRecordId || door.getClass().getDoorState(door) != MWWorld::DoorState::Idle)
            return false;
        // A small nudge away from the authored rotation still leaves a door
        // across the opening. Use the same tolerance for planning and opening.
        constexpr float doorAjarTolerance = 0.03f;
        const float rotation = door.getRefData().getPosition().rot[2] - door.getCellRef().getPosition().rot[2];
        return std::abs(rotation) <= doorAjarTolerance;
    }

    bool isWalkPassageTooNarrow(const MWPhysics::RayCastingInterface& physics, const osg::Vec3f& a,
        const osg::Vec3f& b, float playerRadius)
    {
        // Allow two units of steering error on each side. The bank counter
        // leaves about 0.6 units per side even on a perfectly centred approach.
        const float radius = playerRadius + 2.f;
        const osg::Vec3f up(0, 0, 40);
        // Hand-authored pathgrid edges can cross a gap the player's body
        // cannot fit through. A single obstacle on one side is inconclusive.
        // Only count opposing solid surfaces across a level passage.
        osg::Vec3f side(a.y() - b.y(), b.x() - a.x(), 0);
        const float length = side.normalize();
        if (length < radius || length > 1024.f || std::abs(a.z() - b.z()) > 32.f)
            return false;
        const auto mask = MWPhysics::CollisionType_World;
        if (!physics.castSphere(a + up, b + up, radius, mask).mHit)
            return false;
        const float diameter = 2 * radius;
        const auto offset = side * diameter;
        for (float distance = 8; distance < length; distance += 12)
        {
            const auto centre = a + up + (b - a) * (distance / length);
            const auto left = physics.castRay(centre, centre + offset, mask);
            if (!left.mHit)
                continue;
            const auto right = physics.castRay(centre, centre - offset, mask);
            if (!right.mHit)
                continue;
            const auto width = (right.mHitPos - left.mHitPos).length();
            if (width < diameter)
                return true;
        }
        return false;
    }

    bool isWalkRouteBlocked(MWBase::World& world, const MWWorld::Ptr& player, const MWWorld::Ptr& target,
        const DetourNavigator::AgentBounds& bounds, DetourNavigator::Flags flags, const std::deque<osg::Vec3f>& path)
    {
        const auto* physics = world.getRayCasting();
        const auto* navigator = world.getNavigator();
        if (!physics || !navigator || path.size() < 2)
            return false;
        const auto half = world.getHalfExtents(player);
        const float radius = std::max(half.x(), half.y());
        const auto blocked = [&](const osg::Vec3f& a, const osg::Vec3f& b) {
            const osg::Vec3f up(0, 0, 40);
            const auto hit = physics->castRay(a + up, b + up, MWPhysics::CollisionType_Door);
            const auto& door = hit.mHitObject;
            if (hit.mHit && !door.isEmpty() && door != target && isClosedWalkDoor(door)
                && (door.getCellRef().isLocked() || !door.getCellRef().getTrap().empty()))
                return true;
            return isWalkPassageTooNarrow(*physics, a, b, radius);
        };
        if (std::adjacent_find(path.begin(), path.end(), blocked) == path.end())
            return false;

        // A bad shortcut alone proves nothing. Flood the same navigation mesh
        // without physically blocked links before rejecting a destination.
        const auto navMesh = navigator->getNavMesh(bounds);
        if (!navMesh)
            return false;
        const auto& settings = navigator->getSettings().mRecast;
        const auto locked = navMesh->lockConst();
        const auto& mesh = locked->getImpl();
        dtNavMeshQuery query;
        if (dtStatusFailed(query.init(&mesh, navigator->getSettings().mDetour.mMaxNavMeshQueryNodes)))
            return false;
        dtQueryFilter filter;
        filter.setIncludeFlags(flags);
        const auto polygon = [&](const osg::Vec3f& point) {
            const auto pos = DetourNavigator::toNavMeshCoordinates(settings, point);
            const auto extent = DetourNavigator::toNavMeshCoordinates(settings, bounds.mHalfExtents);
            dtPolyRef ref = 0;
            if (dtStatusFailed(query.findNearestPoly(pos.ptr(), extent.ptr(), &filter, &ref, nullptr)))
                return dtPolyRef(0);
            return ref;
        };
        const auto start = polygon(path.front());
        const auto end = polygon(path.back());
        if (!start || !end || start == end)
            return false;

        std::unordered_set<dtPolyRef> seen{ start };
        std::vector<dtPolyRef> pending{ start };
        // Bound synchronous work on unusually large or incomplete interiors.
        const auto limit = static_cast<std::size_t>(navigator->getSettings().mDetour.mMaxNavMeshQueryNodes);
        bool excluded = false;
        while (!pending.empty())
        {
            if (seen.size() > limit)
                return false;
            const auto ref = pending.back();
            pending.pop_back();
            const dtMeshTile* tile = nullptr;
            const dtPoly* poly = nullptr;
            if (dtStatusFailed(mesh.getTileAndPolyByRef(ref, &tile, &poly)))
                return false;
            if (!(poly->flags & flags))
                continue;
            if (poly->getType() == DT_POLYTYPE_OFFMESH_CONNECTION)
            {
                const auto vertex = [&](unsigned index) {
                    const auto* v = tile->verts + 3 * poly->verts[index];
                    return DetourNavigator::fromNavMeshCoordinates(settings, osg::Vec3f(v[0], v[1], v[2]));
                };
                if (blocked(vertex(0), vertex(1)))
                {
                    excluded = true;
                    continue;
                }
            }
            for (auto i = poly->firstLink; i != DT_NULL_LINK; i = tile->links[i].next)
            {
                const auto next = tile->links[i].ref;
                if (next == end)
                    return false;
                if (next && seen.insert(next).second)
                    pending.push_back(next);
            }
        }
        return excluded;
    }
}
