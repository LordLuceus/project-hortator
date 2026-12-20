#include <gtest/gtest.h>

#include "apps/openmw/mwaccessibility/walkreachability.hpp"
#include "apps/openmw/mwaccessibility/walktarget.hpp"
#include "apps/openmw/mwphysics/raycasting.hpp"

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

    // A level link along the Y axis, with solid sides at the given distances.
    class Passage : public MWPhysics::RayCastingInterface
    {
    public:
        Passage(float left, float right)
            : mLeft(left)
            , mRight(right)
        {
        }

        MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
            const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int mask, int) const override
        {
            EXPECT_EQ(mask, MWPhysics::CollisionType_World);
            const float dx = to.x() - from.x();
            const float side = dx < 0 ? -mLeft : mRight;
            return { std::abs(dx) >= std::abs(side), from + osg::Vec3f(side, 0, 0), {}, {} };
        }

        MWPhysics::RayCastingResult castSphere(
            const osg::Vec3f&, const osg::Vec3f&, float radius, int mask, int) const override
        {
            EXPECT_EQ(mask, MWPhysics::CollisionType_World);
            return { mLeft < radius || mRight < radius, {}, {}, {} };
        }

        bool getLineOfSight(const MWWorld::ConstPtr&, const MWWorld::ConstPtr&) const override { return true; }

    private:
        float mLeft;
        float mRight;
    };

    TEST(AutoWalkTarget, BankCounterAllowsACentreRayButTooLittleSteeringRoom)
    {
        const Passage counter(29.9f, 29.9f);
        EXPECT_TRUE(isWalkPassageTooNarrow(counter, {}, { 0, 285, 0 }, 29.28f));
        EXPECT_FALSE(isWalkPassageTooNarrow(counter, {}, { 0, 285, 0 }, 22.f));
    }

    TEST(AutoWalkTarget, OneSidedObstaclesAndStairsAreInconclusive)
    {
        EXPECT_FALSE(isWalkPassageTooNarrow(Passage(10, 100), {}, { 0, 285, 0 }, 29.28f));
        EXPECT_FALSE(isWalkPassageTooNarrow(Passage(10, 56), {}, { 0, 285, 0 }, 29.28f));
        EXPECT_FALSE(isWalkPassageTooNarrow(Passage(20, 20), {}, { 0, 285, 256 }, 29.28f));
    }

    class JumpPassage : public Passage
    {
    public:
        JumpPassage()
            : Passage(29.9f, 29.9f)
        {
        }

        bool mDrop = false;
        bool mCeiling = false;

        MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f&,
            const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
        {
            return { !mDrop || from.y() < 90, { from.x(), from.y(), 0 }, { 0, 0, 1 }, {} };
        }

        MWPhysics::RayCastingResult castSphere(
            const osg::Vec3f& from, const osg::Vec3f&, float radius, int, int) const override
        {
            return { mCeiling && from.z() + radius > 175.f, {}, {}, {} };
        }
    };

    TEST(AutoWalkTarget, JumpRunUpAllowsLongitudinalErrorButRequiresAlignment)
    {
        WalkBlockage passage{ WalkBlockage::Type::Narrow, {}, { 0, -1, 0 } };
        EXPECT_TRUE(isInJumpRunUp(passage, { 10, 134, -5 }));
        EXPECT_FALSE(isInJumpRunUp(passage, { 24, 110, 0 }));
        EXPECT_FALSE(isInJumpRunUp(passage, { 0, 110, -128 }));
        EXPECT_FALSE(isInJumpRunUp(passage, { 0, 70, 0 }));
        EXPECT_FALSE(isInJumpRunUp(passage, { 0, -110, 0 }));
        passage.mDirection = { 1, 0, 0 };
        EXPECT_TRUE(isInJumpRunUp(passage, { -110, 0, 0 }));
    }

    TEST(AutoWalkTarget, OnlyJumpLowPassagesWithFootingAndHeadroom)
    {
        JumpPassage physics;
        const osg::Vec3f half(29.28f, 28.48f, 66.5f);
        WalkBlockage passage{ WalkBlockage::Type::Narrow, {}, { 0, 1, 0 } };
        EXPECT_TRUE(canJumpPassage(physics, passage, half));
        physics.mDrop = true;
        EXPECT_FALSE(canJumpPassage(physics, passage, half));
        physics.mDrop = false;
        physics.mCeiling = true;
        EXPECT_FALSE(canJumpPassage(physics, passage, half));
        physics.mCeiling = false;
        passage.mType = WalkBlockage::Type::Locked;
        EXPECT_FALSE(canJumpPassage(physics, passage, half));
        passage.mType = WalkBlockage::Type::Trapped;
        EXPECT_FALSE(canJumpPassage(physics, passage, half));
    }
}
