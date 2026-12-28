#ifndef OPENMW_MWACCESSIBILITY_WALKTARGET_H
#define OPENMW_MWACCESSIBILITY_WALKTARGET_H

#include "roadroutes.hpp"

#include <osg/BoundingBox>
#include <osg/Vec3f>

#include <algorithm>

#include <cmath>
#include <optional>

namespace MWAccessibility
{
    enum class WaypointKind
    {
        Nearby, // A position with a real height, such as a Mark.
        Map, // Notes and discovered locations store only XY.
        Road, // A tile with a terrain-height hint.
        Exact // Shafts require the actual three-dimensional position.
    };

    // Use the same rule to validate a proposed endpoint and to finish a
    // route. While following it, keep aiming for the closer approach.
    inline bool reachedWalkPoint(WaypointKind kind, const osg::Vec3f& feet, const osg::Vec3f& target,
        const osg::Vec3f& approach, float tolerance, std::optional<float> endRange = std::nullopt)
    {
        if (kind == WaypointKind::Exact)
            return (feet - target).length2() <= tolerance * tolerance;
        // Mark and Back can finish beside the saved spot, but only on its
        // level. Neither a wider search nor a snapped approach changes that Z.
        if (kind == WaypointKind::Nearby && std::abs(feet.z() - target.z()) > tolerance)
            return false;

        const osg::Vec2f pos(feet.x(), feet.y());
        const osg::Vec2f goal(target.x(), target.y());
        if (kind == WaypointKind::Road)
        {
            if (!roadCheckpointReached(roadTileAt(goal), pos))
                return false;
            if (endRange)
                return true;
        }
        const float range = endRange.value_or(tolerance);
        return (pos - goal).length2() <= range * range
            || (pos - osg::Vec2f(approach.x(), approach.y())).length2() <= tolerance * tolerance;
    }

    // On a sustained uphill bend the actor needs to get the trailing edge of
    // the body over the lip before turning. Leave room for waypoint tolerance.
    inline osg::Vec3f uphillTurnOffset(const osg::Vec3f& previous, const osg::Vec3f& turn,
        const osg::Vec3f& next, float radius)
    {
        auto in = turn - previous;
        auto out = next - turn;
        if (in.z() <= radius * 2 || out.z() <= radius * 2)
            return {};
        in.z() = out.z() = 0.f;
        if (in.normalize() < radius * 4 || out.normalize() < radius * 4)
            return {};
        const float cosine = in * out;
        if (cosine <= 0.f || cosine > 0.9f)
            return {};
        return in * (radius * 2);
    }

    // Passing the plane through a waypoint only counts when we are actually
    // near the following segment. Folded routes can cross the same plane on
    // another floor or on the opposite side of a counter.
    inline bool passedWalkWaypoint(const osg::Vec3f& player, const osg::Vec3f& node, const osg::Vec3f& next,
        float tolerance)
    {
        const auto segment = next - node;
        const auto delta = player - node;
        const float along = delta * segment;
        if (segment.length2() < 1.f || along <= 0.f)
            return false;
        const auto nearest = along >= segment.length2() ? next : node + segment * (along / segment.length2());
        return (player - nearest).length2() <= tolerance * tolerance;
    }

    // A link to the pathgrid can run past the player and double back.
    // The entry must lie between the turn and the player, and the return
    // leg must pass through the player's position on the same level.
    inline bool retracesWalkStart(const osg::Vec3f& player, const osg::Vec3f& entry, const osg::Vec3f& turn,
        const osg::Vec3f& next, float tolerance)
    {
        return passedWalkWaypoint(entry, turn, player, tolerance) && passedWalkWaypoint(player, turn, next, tolerance);
    }

    // The projected route can end at the boundary of the currently loaded tiles.
    inline bool retryPartialWalk(bool exterior, bool finalApproach, float remaining, unsigned retries)
    {
        return exterior && !finalApproach && remaining > 700.f && retries < 8;
    }

    // A single collision hull can cover several open shelves. Aim through
    // the centre and above/below it to see past a shelf lip. Cast to the
    // reach limit so even a hit beyond the aim point must be in range.
    template <class HitsTarget>
    bool visibleActivationSurface(const osg::BoundingBox& bounds, const osg::Vec3f& eye, float reach, bool door,
        HitsTarget hitsTarget)
    {
        const auto visible = [&](const osg::Vec3f& aim) {
            auto direction = aim - eye;
            return direction.normalize() > 0.f && hitsTarget(eye, eye + direction * reach);
        };
        auto centre = bounds.center();
        if (door)
        {
            // Recessed doors can sit behind the collision hull of the frame.
            centre.z() = std::clamp(eye.z(), bounds.zMin(), bounds.zMax());
            return visible(centre);
        }
        const osg::Vec3f offset(0.f, 0.f, 0.3f * (bounds.zMax() - bounds.zMin()));
        return visible(centre) || visible(centre - offset) || visible(centre + offset);
    }

    // A tall door may have its origin well above the threshold, and the
    // side nearest the player may be against a wall. Spread probes around
    // the whole perimeter, leaving room within reach for a change in height.
    inline osg::Vec3f doorApproachProbe(const osg::BoundingBox& box, const osg::Vec3f& direction, float reach)
    {
        const auto centre = box.center();
        const float side = std::max(std::abs(direction.x()), std::abs(direction.y()));
        if (side == 0.f)
            return centre;
        const osg::Vec3f point(centre.x() + direction.x() / side * (box.xMax() - centre.x()),
            centre.y() + direction.y() / side * (box.yMax() - centre.y()), centre.z());
        return point + direction * (0.65f * reach);
    }

    // Keep the nearest horizontal face even for doors with offset pivots. From
    // upstairs, probing at player height picks the lintel and can snap the path
    // to the floor above the exit (Briricca Private Bank). Probe at the door's
    // own elevation instead, still clamped to its mesh by nearestBoundsPoint.
    inline osg::Vec3f walkBoundsProbe(const osg::Vec3f& player, const osg::Vec3f& origin, bool isDoor)
    {
        return osg::Vec3f(player.x(), player.y(), isDoor ? origin.z() : player.z());
    }
}

#endif
