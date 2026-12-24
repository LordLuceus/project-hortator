#include <gtest/gtest.h>

#include "apps/openmw/mwaccessibility/walkreachability.hpp"
#include "apps/openmw/mwaccessibility/walktarget.hpp"
#include "apps/openmw/mwphysics/raycasting.hpp"

namespace
{
    using namespace MWAccessibility;

    TEST(AutoWalkTarget, MapElevationIsAPlaceholderButExactCoordinatesKeepTheirHeight)
    {
        const osg::Vec3f pin(100, 200, 300);
        for (const float height : { -100.f, 700.f })
        {
            const osg::Vec3f end(115, 210, height);
            EXPECT_TRUE(reachedWalkPoint(WaypointKind::Map, end, pin, pin, 48, 192.f));
            EXPECT_TRUE(reachedWalkPoint(WaypointKind::Map, end, pin, end, 48));
            EXPECT_FALSE(reachedWalkPoint(WaypointKind::Exact, end, pin, end, 48, 192.f));
            EXPECT_FALSE(reachedWalkPoint(WaypointKind::Exact, end, pin, end, 48));
        }
        EXPECT_TRUE(reachedWalkPoint(WaypointKind::Exact, { 100, 200, 348 }, pin, pin, 48));
        EXPECT_FALSE(reachedWalkPoint(WaypointKind::Map, { 100, 400, 300 }, pin, pin, 48, 192.f));
    }

    TEST(AutoWalkTarget, NearbyChecksStoredHeightAtTheEndpointAndOnArrival)
    {
        const osg::Vec3f target(100, 200, 300);
        const osg::Vec3f below(100, 200, 140), lowerApproach(200, 200, 140);
        const osg::Vec3f upperApproach(200, 200, 312);

        // A wide horizontal search and a projected endpoint directly under
        // the saved position must both respect the original floor.
        for (const auto& feet : { below, lowerApproach })
        {
            EXPECT_FALSE(reachedWalkPoint(WaypointKind::Nearby, feet, target, lowerApproach, 48, 192.f));
            EXPECT_FALSE(reachedWalkPoint(WaypointKind::Nearby, feet, target, lowerApproach, 48));
        }
        // Even a well-placed endpoint cannot stand in for the player's feet.
        EXPECT_FALSE(reachedWalkPoint(WaypointKind::Nearby, below, target, target, 48));
        EXPECT_FALSE(reachedWalkPoint(WaypointKind::Nearby, lowerApproach, target, upperApproach, 48, 192.f));
        EXPECT_FALSE(reachedWalkPoint(WaypointKind::Nearby, lowerApproach, target, upperApproach, 48));

        EXPECT_TRUE(reachedWalkPoint(WaypointKind::Nearby, upperApproach, target, target, 48, 192.f));
        EXPECT_FALSE(reachedWalkPoint(WaypointKind::Nearby, upperApproach, target, target, 48));
        EXPECT_TRUE(reachedWalkPoint(WaypointKind::Nearby, upperApproach, target, upperApproach, 48));
    }

    TEST(AutoWalkTarget, NearbyHeightToleranceIsIndependentOfHorizontalReach)
    {
        const osg::Vec3f target(0, 0, 0);
        for (const float sign : { -1.f, 1.f })
        {
            const osg::Vec3f edge(48, 0, sign * 48), beyond(0, 0, sign * 49);
            EXPECT_TRUE(reachedWalkPoint(WaypointKind::Nearby, edge, target, target, 48));
            EXPECT_FALSE(reachedWalkPoint(WaypointKind::Nearby, beyond, target, beyond, 48, 192.f));
            EXPECT_FALSE(reachedWalkPoint(WaypointKind::Nearby, beyond, target, beyond, 48));
        }
    }

    TEST(AutoWalkTarget, RoadApproachMustStayInsideTheActualCheckpoint)
    {
        const osg::Vec3f centre(256, -256, 0), approach(512, -256, 100);
        EXPECT_TRUE(reachedWalkPoint(WaypointKind::Road, approach, centre, centre, 48, 192.f));
        EXPECT_TRUE(reachedWalkPoint(WaypointKind::Road, approach, centre, approach, 48));
        const osg::Vec3f limit(640, -256, 100), beyond(641, -256, 100);
        EXPECT_TRUE(reachedWalkPoint(WaypointKind::Road, limit, centre, centre, 48, 192.f));
        EXPECT_FALSE(reachedWalkPoint(WaypointKind::Road, beyond, centre, limit, 48, 1000.f));
        EXPECT_FALSE(reachedWalkPoint(WaypointKind::Road, beyond, centre, limit, 48));
        EXPECT_FALSE(reachedWalkPoint(WaypointKind::Road, limit, centre, approach, 48));
    }

    TEST(AutoWalkTarget, ClearUphillBendsBeforeTurning)
    {
        const osg::Vec3f bend(0, 300, 100);
        EXPECT_EQ(uphillTurnOffset({}, bend, { 200, 500, 200 }, 22), osg::Vec3f(0, 44, 0));
        EXPECT_EQ(uphillTurnOffset({}, bend, { 0, 500, 200 }, 22), osg::Vec3f());
        EXPECT_EQ(uphillTurnOffset({}, bend, { 200, 500, 10 }, 22), osg::Vec3f());
        EXPECT_EQ(uphillTurnOffset({}, bend, { 100, 100, 200 }, 22), osg::Vec3f());
    }

    TEST(AutoWalkTarget, PassingFirstWaypointDoesNotSkipADistantTurn)
    {
        const osg::Vec3f start(20, 15, 0), corner(0, 300, 0);
        EXPECT_TRUE(passedWalkWaypoint(start, {}, corner, 64));
        EXPECT_FALSE(passedWalkWaypoint(start, corner, { 490, 270, 0 }, 64));
        EXPECT_FALSE(passedWalkWaypoint({ 20, 15, -256 }, {}, corner, 64));
        EXPECT_FALSE(passedWalkWaypoint({ 0, -10, 0 }, {}, corner, 64));
    }

    TEST(AutoWalkTarget, PathgridEntryMustRetraceTheSameGround)
    {
        const osg::Vec3f start(0, 0, 0), entry(4, -50, 0), turn(5, -110, 0), next(5, 80, 0);
        EXPECT_TRUE(retracesWalkStart(start, entry, turn, next, 32));
        EXPECT_FALSE(retracesWalkStart(start, entry, turn, { 200, -110, 0 }, 32));
        EXPECT_FALSE(retracesWalkStart(start, { 90, -50, 0 }, turn, next, 32));
        EXPECT_FALSE(retracesWalkStart({ 0, 0, -160 }, entry, turn, next, 32));
        EXPECT_FALSE(retracesWalkStart(start, entry, turn, { 5, 80, 200 }, 32));
    }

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

    class Waterfront : public MWPhysics::RayCastingInterface
    {
    public:
        float mEnd = 1000.f;
        float mWidth = 1000.f;
        float mShore = -1000.f;
        float mRise = 0.f;
        float mCeiling = 1000.f;
        bool mPanel = false;
        bool mArch = false;

        MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
            const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
        {
            if (mArch && from.z() > 130.f && from.x() < -26.f && from.y() <= 80.f && to.y() >= 80.f)
                return { true, { from.x(), 80.f, from.z() }, { 0, -1, 0 }, {} };
            if (from.z() < mCeiling && to.z() >= mCeiling)
                return { true, { from.x(), from.y(), mCeiling }, { 0, 0, -1 }, {} };
            if (from.z() <= to.z() || from.y() > mEnd || std::abs(from.x()) > mWidth)
                return {};
            const float floor = from.y() < mShore ? -500.f : (from.y() >= 80.f ? mRise : 0.f);
            if (floor > from.z() || floor < to.z())
                return {};
            return { true, { from.x(), from.y(), floor }, { 0, 0, 1 }, {} };
        }

        MWPhysics::RayCastingResult castSphere(
            const osg::Vec3f& from, const osg::Vec3f& to, float radius, int, int) const override
        {
            const bool hit = mPanel && std::min(from.y(), to.y()) < 80 + radius
                && std::max(from.y(), to.y()) > 80 - radius && std::min(from.x(), to.x()) < radius;
            return { hit, {}, {}, {} };
        }

        bool getLineOfSight(const MWWorld::ConstPtr&, const MWWorld::ConstPtr&) const override { return true; }
    };

    TEST(AutoWalkSurface, RequiresSupportAndChecksTheDestinationLevel)
    {
        Waterfront world;
        const WalkSurface surface{ world, { 29, 29, 66 }, [](const auto& p) { return p.z() < -100.f; } };
        EXPECT_TRUE(surface.follow({}, { 0, 200, 0 }));
        EXPECT_FALSE(surface.follow({}, { 0, 200, 400 }));
        EXPECT_FALSE(surface.follow({}, { 0, 0, 2000 }));
        world.mRise = 24;
        EXPECT_TRUE(surface.follow({}, { 0, 200, 24 }));
        world.mRise = 80;
        EXPECT_FALSE(surface.follow({}, { 0, 200, 80 }));
        world.mRise = 0;
        world.mEnd = 100;
        EXPECT_FALSE(surface.follow({}, { 0, 200, 0 }));
        EXPECT_FALSE(surface.follow({ 0, 200, 0 }, {}));
    }

    TEST(AutoWalkSurface, ChecksWaterBetweenDryEndpointsButAllowsDecks)
    {
        Waterfront world;
        const auto water = [](const osg::Vec3f& p) { return p.y() > 60 && p.y() < 140 && p.z() < 10; };
        const WalkSurface surface{ world, { 22, 22, 65 }, water };
        EXPECT_FALSE(surface.follow({}, { 0, 200, 0 }));
        world.mRise = 20;
        // Move the crossing onto the raised deck.
        EXPECT_TRUE(surface.follow({ 0, 80, 20 }, { 0, 200, 20 }));
    }

    TEST(AutoWalkSurface, GoesAroundAnOpenPanelWithBodyClearance)
    {
        Waterfront world;
        world.mPanel = true;
        const WalkSurface surface{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        const osg::Vec3f exit(0, 180, 0);
        const auto nearExit = [&](const auto& p) { return (p - exit).length() < 25.f; };
        EXPECT_FALSE(surface.connects({}, exit));
        auto path = surface.detour({}, exit, nearExit);
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(nearExit(path.back()));
        osg::Vec3f previous;
        for (const auto& point : path)
        {
            EXPECT_TRUE(surface.connects(previous, point));
            previous = point;
        }
        world.mWidth = 24;
        EXPECT_TRUE(surface.detour({}, exit, nearExit).empty());
    }

    TEST(AutoWalkSurface, GivesTheTopCornerOfABoxRoomToClearAnArch)
    {
        Waterfront world;
        world.mArch = true;
        const WalkSurface surface{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        const osg::Vec3f exit(0, 180, 0);
        EXPECT_TRUE(surface.connects({}, exit, false));
        EXPECT_FALSE(surface.connects({}, exit));
        EXPECT_TRUE(surface.connects({ 12, 0, 0 }, { 12, 180, 0 }));
        const auto path = surface.detour({}, exit, [&](const auto& p) { return (p - exit).length() < 25.f; });
        ASSERT_FALSE(path.empty());
        auto previous = osg::Vec3f();
        for (const auto& point : path)
        {
            EXPECT_TRUE(surface.connects(previous, point));
            previous = point;
        }
    }

    TEST(AutoWalkSurface, RejectsFastAndOffEdgeJumpsOnBothSides)
    {
        Waterfront world;
        world.mWidth = 250;
        const WalkSurface surface{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        for (const float side : { -1.f, 1.f })
        {
            const osg::Vec3f direction(side, 0, 0);
            EXPECT_TRUE(surface.safeJumpDuration({}, direction, 100, 160));
            EXPECT_FALSE(surface.safeJumpDuration({}, direction, 600, 160));
            EXPECT_FALSE(surface.safeJumpDuration({}, direction, 100, 450));
            EXPECT_FALSE(surface.safeJumpDuration(direction * 200, direction, 100, 160));
        }
        world.mWidth = 12;
        EXPECT_FALSE(surface.safeJumpDuration({}, { 0, 1, 0 }, 100, 160));
    }

    TEST(AutoWalkSurface, RunningAndTurningCanInvalidateAJump)
    {
        Waterfront world;
        world.mEnd = 450;
        world.mWidth = 100;
        const WalkSurface surface{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        const osg::Vec3f ahead(0, 1, 0), diagonal(0.6f, 0.8f, 0);
        EXPECT_TRUE(surface.safeJumpDuration({}, ahead, 150, 200));
        EXPECT_FALSE(surface.safeJumpDuration({}, diagonal, 150, 200));
        EXPECT_FALSE(surface.safeJumpDuration({}, ahead, 340, 300));
    }

    TEST(AutoWalkSurface, ChecksRemainingMovementAfterAShortJump)
    {
        Waterfront world;
        world.mEnd = 220;
        const WalkSurface surface{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f forward(0, 1, 0);
        EXPECT_TRUE(surface.safeJumpDuration({}, forward, 300, 75));
        EXPECT_FALSE(surface.safeJumpDuration({}, forward, 300, 75, 0.6f));
    }

    TEST(AutoWalkSurface, HoldsTheCheckedHeadingThroughLanding)
    {
        Waterfront world;
        const WalkSurface surface{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f forward(0, 1, 0);
        const auto shortJump = surface.safeJumpDuration({}, forward, 200, 75, 0.6f);
        ASSERT_TRUE(shortJump);
        EXPECT_FLOAT_EQ(*shortJump, 0.6f);
        const auto longJump = surface.safeJumpDuration({}, forward, 200, 300, 0.6f);
        ASSERT_TRUE(longJump);
        EXPECT_GT(*longJump, 0.6f);
        // Space for the initial strafe alone is insufficient.
        world.mEnd = 300.f;
        EXPECT_FALSE(surface.safeJumpDuration({}, forward, 200, 300, 0.6f));
    }

    TEST(AutoWalkSurface, StandingHopRequiresARaisedAndSupportedLanding)
    {
        Waterfront world;
        bool flooded = false;
        const WalkSurface surface{ world, { 29, 29, 66 },
            [&](const auto& p) { return flooded && p.y() > 25.f && p.y() < 65.f; } };
        const osg::Vec3f forward(0, 1, 0), step(0, 90, 45);
        EXPECT_FALSE(surface.canHopOntoStep({}, step, forward, 300));
        world.mRise = 45;
        EXPECT_TRUE(surface.canHopOntoStep({}, step, forward, 300));
        EXPECT_FALSE(surface.canHopOntoStep({}, step, -forward, 300));
        EXPECT_FALSE(surface.canHopOntoStep({}, step, forward, 100));
        world.mEnd = 100;
        EXPECT_FALSE(surface.canHopOntoStep({}, step, forward, 300));
        world.mEnd = 200;
        flooded = true;
        EXPECT_FALSE(surface.canHopOntoStep({}, step, forward, 300));
    }

    TEST(AutoWalkSurface, RejectsJumpsUnderLowBeamsAndOverWater)
    {
        Waterfront world;
        bool flooded = false;
        const WalkSurface surface{ world, { 22, 22, 65 }, [&](const auto& p) { return flooded && p.y() > 60; } };
        const osg::Vec3f forward(0, 1, 0);
        EXPECT_FALSE(surface.safeJumpDuration({}, forward, 200, 0));
        EXPECT_TRUE(surface.safeJumpDuration({}, forward, 200, 250));
        world.mCeiling = 135;
        EXPECT_TRUE(surface.connects({}, { 0, 200, 0 }));
        EXPECT_FALSE(surface.safeJumpDuration({}, forward, 200, 250));
        world.mCeiling = 1000;
        flooded = true;
        EXPECT_FALSE(surface.safeJumpDuration({}, forward, 200, 250));
    }

    TEST(AutoWalkSurface, RequiresAReachableWadingExit)
    {
        Waterfront world;
        const WalkSurface surface{ world, { 22, 22, 65 }, [](const auto& p) { return p.z() < -9.f; } };
        world.mShore = 100;
        const osg::Vec3f goal(0, 200, 0);
        EXPECT_TRUE(surface.shore({ 0, 0, -10 }, goal));
        EXPECT_FALSE(surface.shore({ 0, 0, -100 }, goal));
        world.mWidth = 20;
        world.mPanel = true;
        EXPECT_FALSE(surface.shore({ 0, 0, -10 }, goal));
        world.mPanel = false;
        world.mWidth = 1000;
        world.mShore = 2000;
        EXPECT_FALSE(surface.shore({ 0, 0, -10 }, goal));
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
        bool mPanel = false;
        bool mActor = false;

        MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f&,
            const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int mask, int) const override
        {
            if (mask == MWPhysics::CollisionType_Actor)
                return { mActor && from.x() < -20.f, {}, {}, {} };
            return { !mDrop || from.y() < 90, { from.x(), from.y(), 0 }, { 0, 0, 1 }, {} };
        }

        MWPhysics::RayCastingResult castSphere(
            const osg::Vec3f& from, const osg::Vec3f&, float radius, int, int) const override
        {
            const bool panel = mPanel && from.x() - radius < -32.f;
            return { panel || (mCeiling && from.z() + radius > 175.f), {}, {}, {} };
        }
    };

    TEST(AutoWalkTarget, JumpAvoidsRaisedPanelFromEitherSide)
    {
        JumpPassage physics;
        physics.mPanel = true;
        const osg::Vec3f half(29.f, 28.f, 66.f);
        for (float direction : { -1.f, 1.f })
        {
            WalkBlockage passage{ WalkBlockage::Type::Narrow, {}, { 0, direction, 0 } };
            ASSERT_TRUE(alignPassageJump(physics, passage, half));
            EXPECT_GT(passage.mCentre.x(), 0.f);
            EXPECT_FLOAT_EQ(passage.mCentre.y(), 0.f);
        }
        physics.mCeiling = true;
        WalkBlockage blocked{ WalkBlockage::Type::Narrow, {}, { 0, 1, 0 } };
        EXPECT_FALSE(alignPassageJump(physics, blocked, half));
        EXPECT_EQ(blocked.mCentre, osg::Vec3f());
    }

    TEST(AutoWalkTarget, KeepLandingClearOfNearbyActors)
    {
        JumpPassage physics;
        WalkBlockage passage{ WalkBlockage::Type::Narrow, {}, { 0, 1, 0 } };
        ASSERT_TRUE(alignPassageJump(physics, passage, { 29, 28, 66 }));
        EXPECT_EQ(passage.mCentre, osg::Vec3f());
        physics.mActor = true;
        ASSERT_TRUE(alignPassageJump(physics, passage, { 29, 28, 66 }));
        EXPECT_GT(passage.mCentre.x(), 0.f);
    }

    TEST(AutoWalkTarget, OnlyWaitForDistantPartialExteriorPathsWithinBudget)
    {
        EXPECT_TRUE(retryPartialWalk(true, false, 1200, 0));
        EXPECT_TRUE(retryPartialWalk(true, false, 1200, 7));
        EXPECT_FALSE(retryPartialWalk(true, false, 1200, 8));
        EXPECT_FALSE(retryPartialWalk(false, false, 1200, 0));
        EXPECT_FALSE(retryPartialWalk(true, true, 1200, 0));
        EXPECT_FALSE(retryPartialWalk(true, false, 500, 0));
    }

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
