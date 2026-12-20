#ifndef OPENMW_MWACCESSIBILITY_WALKTARGET_H
#define OPENMW_MWACCESSIBILITY_WALKTARGET_H

#include <osg/Vec3f>

namespace MWAccessibility
{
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
