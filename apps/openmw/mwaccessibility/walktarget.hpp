#ifndef OPENMW_MWACCESSIBILITY_WALKTARGET_H
#define OPENMW_MWACCESSIBILITY_WALKTARGET_H

#include <osg/Vec3f>

namespace MWAccessibility
{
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

    // The projected route can end at the boundary of the currently loaded tiles.
    inline bool retryPartialWalk(bool exterior, bool finalApproach, float remaining, unsigned retries)
    {
        return exterior && !finalApproach && remaining > 700.f && retries < 8;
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
