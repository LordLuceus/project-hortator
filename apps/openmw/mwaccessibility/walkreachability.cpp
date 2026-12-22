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
        const osg::Vec3f& b, float playerRadius, osg::Vec3f* passageCentre)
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
            {
                if (passageCentre)
                    *passageCentre = (left.mHitPos + right.mHitPos) * 0.5f - up;
                return true;
            }
        }
        return false;
    }

    bool isInJumpRunUp(const WalkBlockage& passage, const osg::Vec3f& position)
    {
        const auto delta = passage.mCentre - position;
        const auto& dir = passage.mDirection;
        const float remaining = delta * dir;
        const float lateral = delta.x() * dir.y() - delta.y() * dir.x();
        return remaining >= 90.f && remaining <= 145.f && std::abs(lateral) <= 16.f && std::abs(delta.z()) <= 12.f;
    }

    bool canJumpPassage(const MWPhysics::RayCastingInterface& physics, const WalkBlockage& passage,
        const osg::Vec3f& halfExtents)
    {
        if (passage.mType != WalkBlockage::Type::Narrow)
            return false;
        const float radius = std::max(halfExtents.x(), halfExtents.y());
        const auto& centre = passage.mCentre;
        const auto& dir = passage.mDirection;
        const auto mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_Door
            | MWPhysics::CollisionType_HeightMap;
        // Require level footing before and after the obstacle. Never infer that
        // a gap in a railing is a safe jump across a stairwell or drop.
        for (float distance : { -100.f, -70.f, 90.f, 120.f, 150.f })
        {
            const auto feet = centre + dir * distance;
            const auto floor = physics.castRay(feet + osg::Vec3f(0, 0, 24), feet - osg::Vec3f(0, 0, 24), mask);
            if (!floor.mHit || std::abs(floor.mHitPos.z() - feet.z()) > 12.f || floor.mHitNormal.z() < 0.8f)
                return false;
        }
        // Even a failed jump must have a surface beneath it.
        for (float distance : { -45.f, -15.f, 15.f, 45.f, 70.f })
        {
            const auto feet = centre + dir * distance;
            const auto hit = physics.castRay(feet + osg::Vec3f(0, 0, 80), feet - osg::Vec3f(0, 0, 12), mask);
            if (!hit.mHit || hit.mHitNormal.z() < 0.8f)
                return false;
        }
        // Check the whole player's width at several heights above a low lip.
        // A tall wall, shut door or low ceiling rules the manoeuvre out.
        const float top = 2 * halfExtents.z() + 76.f - radius;
        for (float z : { 76.f + radius, halfExtents.z() + 76.f, top })
        {
            const auto point = centre + osg::Vec3f(0, 0, z);
            if (physics.castSphere(point - dir * 100.f, point + dir * 120.f, radius, mask).mHit)
                return false;
        }
        return true;
    }

    bool alignPassageJump(const MWPhysics::RayCastingInterface& physics, WalkBlockage& passage,
        const osg::Vec3f& halfExtents)
    {
        const auto& dir = passage.mDirection;
        const osg::Vec3f side(dir.y(), -dir.x(), 0);
        const float radius = std::max(halfExtents.x(), halfExtents.y());
        const int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_Door;
        // A tight centre line may be a poor fit for the corners of a box.
        // Prefer spare clearance at shoulder height, then at takeoff and landing.
        int best = -10;
        const auto centre = passage.mCentre;
        for (float scale : { 0.f, 0.8f, -0.8f, 1.25f, -1.25f })
        {
            auto candidate = passage;
            candidate.mCentre = centre + side * (scale * radius);
            if (!canJumpPassage(physics, candidate, halfExtents))
                continue;
            const auto body = candidate.mCentre + osg::Vec3f(0, 0, 40);
            const auto chest = candidate.mCentre + osg::Vec3f(0, 0, 76.f + 1.5f * radius);
            int score = 0;
            if (!physics.castSphere(chest - dir * 90.f, chest + dir * 90.f, radius * 1.5f, mask).mHit)
                score += 4;
            if (!physics.castSphere(body - dir * 150.f, body - dir * 105.f, radius + 4.f, mask).mHit)
                ++score;
            if (!physics.castSphere(body + dir * 105.f, body + dir * 150.f, radius + 4.f, mask).mHit)
                ++score;
            // A standing actor can block the box corners just beyond a gap,
            // even though the centre line and the jump itself are clear.
            for (float edge : { -radius, 0.f, radius })
            {
                const auto p = body + side * edge;
                if (physics.castRay(p - dir * 175.f, p + dir * 175.f, MWPhysics::CollisionType_Actor).mHit)
                    score -= 2;
            }
            if (score > best)
            {
                best = score;
                passage = candidate;
            }
            if (best == 6)
                break;
        }
        return best > -10;
    }

    bool isWalkRouteBlocked(MWBase::World& world, const MWWorld::Ptr& player, const MWWorld::Ptr& target,
        const DetourNavigator::AgentBounds& bounds, DetourNavigator::Flags flags, const std::deque<osg::Vec3f>& path,
        WalkBlockage& blockage)
    {
        const auto* physics = world.getRayCasting();
        const auto* navigator = world.getNavigator();
        if (!physics || !navigator || path.size() < 2)
            return false;
        const auto half = world.getHalfExtents(player);
        const float radius = std::max(half.x(), half.y());
        const auto blocked = [&](const osg::Vec3f& a, const osg::Vec3f& b, WalkBlockage* reason) {
            const osg::Vec3f up(0, 0, 40);
            const auto hit = physics->castRay(a + up, b + up, MWPhysics::CollisionType_Door);
            const auto& door = hit.mHitObject;
            if (hit.mHit && !door.isEmpty() && door != target && isClosedWalkDoor(door)
                && (door.getCellRef().isLocked() || !door.getCellRef().getTrap().empty()))
            {
                if (reason)
                    reason->mType = door.getCellRef().isLocked() ? WalkBlockage::Type::Locked
                                                               : WalkBlockage::Type::Trapped;
                return true;
            }
            if (!isWalkPassageTooNarrow(*physics, a, b, radius, reason ? &reason->mCentre : nullptr))
                return false;
            if (reason)
            {
                reason->mType = WalkBlockage::Type::Narrow;
                reason->mDirection = osg::Vec3f(b.x() - a.x(), b.y() - a.y(), 0);
                reason->mDirection.normalize();
            }
            return true;
        };
        WalkBlockage first;
        for (std::size_t i = 1; i < path.size(); ++i)
        {
            WalkBlockage segment;
            if (!blocked(path[i - 1], path[i], &segment))
                continue;
            if (first.mType == WalkBlockage::Type::None || segment.mType != WalkBlockage::Type::Narrow)
                first = segment;
            if (first.mType != WalkBlockage::Type::Narrow)
                break;
        }
        if (first.mType == WalkBlockage::Type::None)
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
                if (blocked(vertex(0), vertex(1), nullptr))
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
        if (excluded)
            blockage = first;
        return excluded;
    }
}
