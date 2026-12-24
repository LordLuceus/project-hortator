#include "walkreachability.hpp"

#include "scanner.hpp"

#include <osg/Math>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <queue>
#include <tuple>
#include <unordered_set>
#include <vector>

#include <components/detournavigator/navigatorutils.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/misc/constants.hpp>

#include "../mwphysics/constants.hpp"

#include "../mwbase/world.hpp"
#include "../mwphysics/raycasting.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/doorstate.hpp"

namespace MWAccessibility
{
    std::optional<osg::Vec3f> WalkSurface::step(const osg::Vec3f& from, const osg::Vec3f& to, bool clearance) const
    {
        constexpr int ground = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap;
        // Follow the floor from the previous sample. Starting a ray high above the
        // interpolated line could silently switch to a roof or another storey.
        const osg::Vec3f top(to.x(), to.y(), from.z() + Constants::sStepSizeUp);
        const osg::Vec3f bottom(to.x(), to.y(), from.z() - MWPhysics::sStepSizeDown);
        const auto floor = mPhysics.castRay(top, bottom, ground);
        if (!floor.mHit || floor.mHitNormal.z() < std::cos(osg::DegreesToRadians(Constants::sMaxSlope))
            || mDeepWater(floor.mHitPos))
            return std::nullopt;
        if (clearance)
        {
            const float radius = std::max(mHalf.x(), mHalf.y());
            const osg::Vec3f up(0, 0, mHalf.z());
            const int mask = ground | MWPhysics::CollisionType_Door;
            if (mPhysics.castSphere(from + up, floor.mHitPos + up, radius, mask).mHit
                || mPhysics.castRay(floor.mHitPos + up, floor.mHitPos + up * 2, mask).mHit)
                return std::nullopt;

            // An arch can clear the chest and the centre of the head but
            // catch one top corner of the player's collision box.
            const auto delta = floor.mHitPos - from;
            osg::Vec3f side(delta.y(), -delta.x(), 0);
            if (side.normalize() > 0.f)
            {
                for (float offset : { -radius, radius })
                {
                    const auto corner = up * 2 + side * offset;
                    if (mPhysics.castRay(from + corner, floor.mHitPos + corner, mask).mHit)
                        return std::nullopt;
                }
            }
        }
        return floor.mHitPos;
    }

    std::optional<osg::Vec3f> WalkSurface::follow(const osg::Vec3f& from, const osg::Vec3f& to) const
    {
        // A ray between two treads can miss support that the player's feet
        // overlap. Sample the footprint as well, carrying actual support height
        // forward instead of using the authored point as the next floor.
        const auto delta = to - from;
        const float radius = std::max(mHalf.x(), mHalf.y());
        const int count = std::max(1, static_cast<int>(std::ceil(std::hypot(delta.x(), delta.y()) / 16.f)));
        const osg::Vec3f up(0, 0, mHalf.z());
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        // An ordinary closed door is a traversable part of a route. The
        // live door probe will open it before walking through. Never ignore
        // a locked, trapped or teleport door, or solid geometry behind it.
        const auto obstacle = [&](const osg::Vec3f& a, const osg::Vec3f& b) {
            const auto hit = mPhysics.castRay(a, b, mask);
            const auto& door = hit.mHitObject;
            if (!hit.mHit || door.isEmpty() || door.getCellRef().getTeleport() || door.getCellRef().isLocked()
                || !door.getCellRef().getTrap().empty()
                || (!isClosedWalkDoor(door) && Scanner::scriptedDoorState(door) != Scanner::ScriptedDoorState::Closed))
                return hit;
            return mPhysics.castRay(a, b, { door }, {}, mask);
        };
        osg::Vec3f pos = from;
        for (int i = 1; i <= count; ++i)
        {
            auto next = from + delta * (static_cast<float>(i) / count);
            auto floor = step(pos, next, false);
            if (!floor)
            {
                for (const auto& offset :
                    { osg::Vec3f(1, 0, 0), osg::Vec3f(-1, 0, 0), osg::Vec3f(0, 1, 0), osg::Vec3f(0, -1, 0) })
                {
                    floor = step(pos, next + offset * (radius * 0.75f), false);
                    if (floor)
                        break;
                }
            }
            if (!floor && pos.z() > from.z() && delta.z() > 0.f)
            {
                // A body on a steep ramp stands higher than the centre ray:
                // the leading foot can already be on the next tread.
                auto ahead = delta;
                ahead.z() = 0.f;
                ahead.normalize();
                if (const auto toe = step(pos, pos + ahead * radius, false); toe && toe->z() > pos.z())
                    floor = step(*toe, next, false);
                // At an overlapping lip the lower ramp extends underneath
                // the tread. Account for the rise across the footprint, at
                // most one radius and only on a sustained uphill approach.
                if (!floor)
                {
                    const auto rear = pos - ahead * (2 * radius);
                    const auto under = mPhysics.castRay(
                        rear + osg::Vec3f(0, 0, 1), rear - osg::Vec3f(0, 0, MWPhysics::sStepSizeDown), mask);
                    if (under.mHit && under.mHitNormal.z() > 0.5f && under.mHitNormal.z() < 0.99f)
                    {
                        const float lift = std::clamp(pos.z() - under.mHitPos.z(), 0.f, radius);
                        floor = step(pos + osg::Vec3f(0, 0, lift), next, false);
                    }
                }
            }
            if (!floor)
                return std::nullopt;
            next.z() = floor->z();
            if (obstacle(pos + up, next + up).mHit || obstacle(next + up, next + up * 2).mHit)
                return std::nullopt;
            if (mPhysics.castSphere(pos + up, next + up, radius, mask).mHit)
            {
                // A single exposed corner may brush the body. Two opposing
                // faces closer than the player's width cannot be negotiated.
                osg::Vec3f side(delta.y(), -delta.x(), 0);
                side.normalize();
                const auto a = obstacle(next + up, next + up + side * (radius * 2));
                const auto b = obstacle(next + up, next + up - side * (radius * 2));
                if (a.mHit && b.mHit && (a.mHitPos - b.mHitPos).length() < radius * 2)
                    return std::nullopt;
            }
            pos = next;
        }
        if (std::abs(pos.z() - to.z()) > mHalf.z())
            return std::nullopt;
        return pos;
    }

    bool WalkSurface::connects(const osg::Vec3f& from, const osg::Vec3f& to, bool clearance) const
    {
        const auto delta = to - from;
        const int count = std::max(1, static_cast<int>(std::ceil(std::hypot(delta.x(), delta.y()) / 20.f)));
        osg::Vec3f pos = from;
        for (int i = 1; i <= count; ++i)
        {
            const auto floor = step(pos, from + delta * (static_cast<float>(i) / count), clearance);
            if (!floor)
                return false;
            pos = *floor;
        }
        return std::abs(pos.z() - to.z()) <= Constants::sStepSizeUp;
    }

    std::deque<osg::Vec3f> WalkSurface::detour(
        const osg::Vec3f& start, const osg::Vec3f& end, const std::function<bool(const osg::Vec3f&)>& reached) const
    {
        // A bounded local search joins disconnected mesh edges and goes around
        // swung panels. Include height in the key so a ramp can cross itself.
        struct Node
        {
            osg::Vec3f mPoint;
            int mX, mY;
            float mCost;
            int mParent;
        };
        std::vector<Node> nodes{ { start, 0, 0, 0.f, -1 } };
        using Entry = std::pair<float, int>;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
        open.emplace(0.f, 0);
        std::map<std::tuple<int, int, int>, float> best;
        const float spacing = std::min(22.f, std::max(mHalf.x(), mHalf.y()));
        const auto keyFor = [](const Node& n) {
            return std::make_tuple(n.mX, n.mY, static_cast<int>(std::lround(n.mPoint.z() / Constants::sStepSizeUp)));
        };
        best.emplace(keyFor(nodes.front()), 0.f);
        for (int budget = 2400; !open.empty() && budget > 0; --budget)
        {
            int index = open.top().second;
            open.pop();
            const auto current = nodes[index];
            if (current.mCost > best.at(keyFor(current)))
                continue;
            if (reached(current.mPoint))
            {
                std::deque<osg::Vec3f> path;
                while (index > 0)
                {
                    const auto point = nodes[index].mPoint;
                    path.push_front(point);
                    index = nodes[index].mParent;
                    while (index > 0 && connects(nodes[nodes[index].mParent].mPoint, point))
                        index = nodes[index].mParent;
                }
                return path;
            }
            for (int dx = -1; dx <= 1; ++dx)
            {
                for (int dy = -1; dy <= 1; ++dy)
                {
                    if (!dx && !dy)
                        continue;
                    const int x = current.mX + dx, y = current.mY + dy;
                    const auto next = step(current.mPoint, start + osg::Vec3f(x * spacing, y * spacing, 0), true);
                    if (!next)
                        continue;
                    const float cost = current.mCost + (*next - current.mPoint).length();
                    const Node node{ *next, x, y, cost, index };
                    const auto key = keyFor(node);
                    const auto [it, added] = best.emplace(key, cost);
                    if (!added && it->second <= cost + 1.f)
                        continue;
                    it->second = cost;
                    open.emplace(cost + 2.2f * (end - *next).length(), static_cast<int>(nodes.size()));
                    nodes.push_back(node);
                }
            }
        }
        return {};
    }

    // A short, raised tread can be within a standing jump even when a
    // running jump or a sideways landing would carry us off a staircase.
    bool WalkSurface::canHopOntoStep(
        const osg::Vec3f& pos, const osg::Vec3f& goal, const osg::Vec3f& facing, float jump) const
    {
        if (jump <= 0.f)
            return false;
        const float apex = jump * jump / (2 * Constants::GravityUnits);
        const float radius = std::max(mHalf.x(), mHalf.y());
        const float rise = goal.z() - pos.z();
        auto direction = goal - pos;
        direction.z() = 0;
        const float distance = direction.normalize();
        if (rise < Constants::sStepSizeUp || rise > apex || apex > 160.f || distance < radius || distance > 4 * radius
            || direction * facing < 0.98f)
            return false;
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        const osg::Vec3f up(0, 0, mHalf.z() * 2 - radius);
        const osg::Vec3f lift(0, 0, apex);
        if (mPhysics.castSphere(pos + up, pos + up + lift, radius, mask).mHit
            || mPhysics.castSphere(pos + up + lift, pos + up + lift + direction * distance, radius, mask).mHit)
            return false;
        const auto floor = step(goal, goal, false);
        if (!floor || floor->z() - pos.z() > apex || floor->z() <= pos.z())
            return false;
        // The player can come down early on the way up a flight. A raised
        // landing across a gap is not a step.
        for (float d = radius * 0.5f; d < distance; d += radius * 0.5f)
        {
            const auto p = pos + direction * d;
            const auto ground = mPhysics.castRay(p + lift, p - osg::Vec3f(0, 0, MWPhysics::sStepSizeDown),
                MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap);
            if (!ground.mHit || mDeepWater(ground.mHitPos))
                return false;
        }
        const osg::Vec3f side(direction.y(), -direction.x(), 0);
        for (float lateral : { -radius, 0.f, radius })
        {
            const auto edge = *floor + side * lateral;
            if (!step(*floor, edge, false) || !step(*floor, edge + direction * radius, false))
                return false;
        }
        return true;
    }

    std::optional<float> WalkSurface::safeJumpDuration(
        const osg::Vec3f& start, const osg::Vec3f& direction, float speed, float jump, float driveTime) const
    {
        if (jump <= 0.f || speed <= 0.f)
            return std::nullopt;
        // A moving jump splits the launch impulse between forward and up.
        // Air control adds to the horizontal inertia. Check the whole range
        // through a landing one step lower, including a body-width runout.
        const float impulse = jump * 0.707f;
        const float flight
            = (impulse + std::sqrt(impulse * impulse + 2 * Constants::GravityUnits * MWPhysics::sStepSizeDown))
            / Constants::GravityUnits;
        const float radius = std::max(mHalf.x(), mHalf.y());
        // A short jump can land before the recovery input expires.
        const float duration = std::max(flight, driveTime);
        const float range = flight * impulse + duration * speed + radius;
        if (range > 1024.f)
            return std::nullopt;
        const osg::Vec3f side(direction.y(), -direction.x(), 0);
        const osg::Vec3f head(0, 0, mHalf.z() * 2 + impulse * impulse / (2 * Constants::GravityUnits));
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        auto last = start;
        const int steps = static_cast<int>(std::ceil(range / 20.f));
        for (int i = 1; i <= steps; ++i)
        {
            const auto next = step(last, start + direction * (range * i / steps), true);
            if (!next || std::abs(next->z() - start.z()) > MWPhysics::sStepSizeDown
                || mPhysics.castRay(*next + head * 0.5f, *next + head, mask).mHit)
                return std::nullopt;
            for (float offset : { -radius, radius })
                if (!step(*next, *next + side * offset, false))
                    return std::nullopt;
            last = *next;
        }
        return duration;
    }

    std::optional<osg::Vec3f> WalkSurface::shore(const osg::Vec3f& start, const osg::Vec3f& goal) const
    {
        constexpr int mask
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        const float radius = std::max(mHalf.x(), mHalf.y());
        const osg::Vec3f up(0, 0, mHalf.z());
        const float heading = std::atan2(goal.y() - start.y(), goal.x() - start.x());
        std::optional<osg::Vec3f> exit;
        float best = 1400.f;
        // Search outwards from swimming height. A high quay or the deck of a
        // bridge above us is not an exit. The first step must be shallow enough
        // to wade, with room for the body to continue onto the bank.
        constexpr int samples = 48;
        for (int i = 0; i < samples; ++i)
        {
            const int index = i % 2 ? (i + 1) / 2 : -i / 2;
            const float angle = heading + index * (2.f * std::numbers::pi_v<float> / samples);
            const osg::Vec3f direction(std::cos(angle), std::sin(angle), 0);
            for (float distance = 20.f; distance < best; distance += 20.f)
            {
                const auto p = start + direction * distance;
                const auto floor = step(start, p, false);
                if (!floor)
                    continue;
                if (mPhysics.castSphere(start + up, *floor + up, radius, mask).mHit)
                    break;
                const auto bank = step(*floor, *floor + direction * radius, true);
                if (!bank || mDeepWater(*bank - osg::Vec3f(0, 0, 8)))
                    continue;
                exit = *bank;
                best = distance;
                break;
            }
        }
        return exit;
    }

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
