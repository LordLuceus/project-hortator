#include <gtest/gtest.h>

#include "apps/openmw/mwaccessibility/walktarget.hpp"

namespace
{
    using namespace MWAccessibility;

    TEST(AutoWalkTarget, BankExitUsesDoorElevationFromUpstairs)
    {
        const osg::Vec3f player(3448.55f, 2993.57f, 15361.f);
        const osg::Vec3f exitDoor(2640.7f, 3068.9f, 15104.2f);
        EXPECT_EQ(walkBoundsProbe(player, exitDoor, true), osg::Vec3f(player.x(), player.y(), exitDoor.z()));
    }

    TEST(AutoWalkTarget, OffsetDoorStillUsesPlayerSideOfMesh)
    {
        const osg::Vec3f player(500.f, -200.f, 10.f);
        EXPECT_EQ(walkBoundsProbe(player, osg::Vec3f(0.f, 0.f, 10.f), true), player);
    }

    TEST(AutoWalkTarget, OtherObjectsKeepNearestSurfaceAtPlayerHeight)
    {
        const osg::Vec3f player(12.f, 34.f, 56.f);
        EXPECT_EQ(walkBoundsProbe(player, osg::Vec3f(0.f, 0.f, -100.f), false), player);
    }
}
