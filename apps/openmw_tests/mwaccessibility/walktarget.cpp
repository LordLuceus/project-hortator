#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <components/misc/constants.hpp>

#include "apps/openmw/mwaccessibility/walkcrossing.hpp"
#include "apps/openmw/mwaccessibility/walkdive.hpp"
#include "apps/openmw/mwaccessibility/walkjourney.hpp"
#include "apps/openmw/mwaccessibility/walkmesh.hpp"
#include "apps/openmw/mwaccessibility/walkreachability.hpp"
#include "apps/openmw/mwaccessibility/walktarget.hpp"
#include "apps/openmw/mwaccessibility/walktrace.hpp"
#include "apps/openmw/mwphysics/raycasting.hpp"

namespace
{
    using namespace MWAccessibility;

    TEST(AutoWalkDoor, OnlyAnOrdinaryLockWithItsKeyCanBeOpened)
    {
        using Type = WalkBlockage::Type;
        ESM::CellRef ref{};
        ref.mIsLocked = true;
        ref.mLockLevel = 15;
        EXPECT_EQ(walkDoorBlockage(MWWorld::CellRef(ref), true), Type::Locked);
        ref.mKey = ESM::RefId::stringRefId("test_key");
        EXPECT_EQ(walkDoorBlockage(MWWorld::CellRef(ref), false), Type::Locked);
        EXPECT_EQ(walkDoorBlockage(MWWorld::CellRef(ref), true), Type::None);
        ref.mTeleport = true;
        EXPECT_EQ(walkDoorBlockage(MWWorld::CellRef(ref), true), Type::Locked);
        ref.mTeleport = false;
        ref.mTrap = ESM::RefId::stringRefId("test_trap");
        EXPECT_EQ(walkDoorBlockage(MWWorld::CellRef(ref), true), Type::Trapped);
        ref.mIsLocked = false;
        EXPECT_EQ(walkDoorBlockage(MWWorld::CellRef(ref), false), Type::Trapped);
        ref.mTrap = {};
        EXPECT_EQ(walkDoorBlockage(MWWorld::CellRef(ref), false), Type::None);
    }

    TEST(ActivationSurface, FindsAnOpeningBelowTheCentreFromTheProposedPosition)
    {
        const osg::BoundingBox box(100, 10, 0, 140, 50, 40);
        const osg::Vec3f eye(20, 30, 100);
        const auto throughOpening = [&](const osg::Vec3f& from, const osg::Vec3f& end) {
            EXPECT_EQ(from, eye);
            const auto direction = end - from;
            EXPECT_NEAR(direction.length(), 150.f, 0.001f);
            const auto hit = from + direction * ((box.xMin() - from.x()) / direction.x());
            return box.contains(hit) && hit.z() < 30.f;
        };
        EXPECT_TRUE(visibleActivationSurface(box, eye, 150.f, false, throughOpening));
        EXPECT_FALSE(visibleActivationSurface(box, eye, 150.f, false, [](auto, auto) { return false; }));
    }

    TEST(ActivationSurface, CannotReachPastTheEndOfTheRay)
    {
        const osg::BoundingBox box(90, -10, 0, 130, 10, 20);
        const auto hitsBack = [](const auto&, const auto& end) { return end.x() >= 120.f; };
        EXPECT_FALSE(visibleActivationSurface(box, { 0, 0, 10 }, 100.f, false, hitsBack));
        EXPECT_TRUE(visibleActivationSurface(box, { 0, 0, 10 }, 121.f, false, hitsBack));
    }

    TEST(ActivationSurface, KeepsTheEyeHeightRayForRecessedDoors)
    {
        const osg::BoundingBox box(100, -10, 0, 110, 10, 160);
        EXPECT_TRUE(visibleActivationSurface(box, { 0, 0, 100 }, 120.f, true,
            [](const auto&, const auto& end) { return end.x() > 100 && end.z() == 100; }));
    }

    TEST(AutoWalkPreview, StopsAsSoonAsTheLandingCheckHasEnoughSamples)
    {
        std::array<MWPhysics::WalkSample, 180> path{};
        std::size_t count = 0;
        const auto landed = [&](std::span<const MWPhysics::WalkSample> steps) {
            EXPECT_EQ(steps.size(), count);
            EXPECT_FLOAT_EQ(steps.back().mFeet.x(), static_cast<float>(count));
            return steps.size() >= 6 && steps[steps.size() - 6].mGrounded;
        };
        const MWPhysics::WalkPreview preview{ path, 0.f, {}, landed };
        preview.run([&](std::size_t index) {
            EXPECT_EQ(index, count);
            ++count;
            return MWPhysics::WalkSample{ { static_cast<float>(count), 0, 0 }, index >= 10, false };
        });
        EXPECT_EQ(count, 16u);
        EXPECT_TRUE(path[15].mGrounded);
        EXPECT_FALSE(path[16].mGrounded);
    }

    TEST(AutoWalkPreview, ChecksFirstStepAndHonoursTheRequestedHorizon)
    {
        std::array<MWPhysics::WalkSample, 12> path{};
        std::size_t count = 0;
        const auto advance = [&](std::size_t) {
            ++count;
            return MWPhysics::WalkSample{ {}, true, false };
        };
        MWPhysics::WalkPreview preview{ path };
        preview.mStop = [](auto) { return true; };
        preview.run(advance);
        EXPECT_EQ(count, 1u);
        preview.mStop = [](auto) { return false; };
        preview.run(advance);
        EXPECT_EQ(count, 13u);
        preview.mStop = {};
        preview.run(advance);
        EXPECT_EQ(count, 25u);
    }

    TEST(AutoWalkTrace, RetainsRecentSamplesInTimeOrder)
    {
        WalkTrace trace;
        for (int i = 0; i < 80; ++i)
        {
            ASSERT_TRUE(trace.advance(0.25f, 60.f));
            WalkTrace::Sample sample{};
            sample.mTime = trace.mElapsed;
            trace.record(sample);
            EXPECT_FALSE(trace.advance(0.f, 60.f));
        }
        ASSERT_EQ(trace.mSamples.size(), 64u);
        EXPECT_DOUBLE_EQ(trace.mSamples.front().mTime, 4.25);
        EXPECT_DOUBLE_EQ(trace.mSamples.back().mTime, 20.0);
        EXPECT_FALSE(trace.mHurt);
    }

    TEST(AutoWalkTrace, DetectsDamageBetweenSamplesAndGroupsRepeatedLosses)
    {
        WalkTrace trace;
        trace.advance(0.f, 60.f);
        trace.record({});
        trace.mFall = 8.f;
        EXPECT_TRUE(trace.advance(0.01f, 52.f));
        EXPECT_TRUE(trace.reportDue());
        EXPECT_FLOAT_EQ(trace.mLoss, 8.f);
        trace.reported();
        EXPECT_TRUE(trace.mSamples.empty());
        EXPECT_TRUE(trace.mHurt);
        EXPECT_FLOAT_EQ(trace.mFall, 0.f);
        EXPECT_FALSE(trace.advance(0.01f, 51.f));
        trace.advance(0.5f, 55.f);
        trace.advance(0.5f, 53.f);
        EXPECT_FALSE(trace.reportDue());
        EXPECT_FLOAT_EQ(trace.mLoss, 3.f);
        trace.advance(1.f, 53.f);
        EXPECT_TRUE(trace.reportDue());
        trace = {};
        trace.advance(0.f, 10.f);
        EXPECT_FALSE(trace.mHurt);
        EXPECT_FALSE(trace.reportDue());
    }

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

    TEST(AutoWalkTarget, DoorApproachesIncludeTheFarSideAndSpanTheOpening)
    {
        const osg::BoundingBox door(-90, -10, -240, 150, 30, 600);
        EXPECT_EQ(doorApproachProbe(door, { 0, -1, 0 }, 100), osg::Vec3f(30, -75, 180));
        EXPECT_EQ(doorApproachProbe(door, { 0, 1, 0 }, 100), osg::Vec3f(30, 95, 180));
        EXPECT_EQ(doorApproachProbe(door, { 1, 0, 0 }, 100), osg::Vec3f(215, 10, 180));
        EXPECT_EQ(doorApproachProbe(door, { -1, 0, 0 }, 100), osg::Vec3f(-155, 10, 180));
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

        bool isActorPathClear(const MWWorld::ConstPtr&, const osg::Vec3f&, const osg::Vec3f&) const override
        {
            return false;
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
        float mGapEnd = 0.f;
        float mWidth = 1000.f;
        float mShore = -1000.f;
        float mRise = 0.f;
        float mCeiling = std::numeric_limits<float>::max();
        bool mPanel = false;
        bool mArch = false;
        bool mRiser = false;

        MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
            const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
        {
            if (mPanel && from.y() < 80.f && to.y() >= 80.f && from.z() < mRise)
                return { true, { from.x(), 80.f, from.z() }, { 0, -1, 0 }, {} };
            if (mRiser && from.x() > 20.f && from.z() < 12.f && from.y() < 25.f && to.y() >= 25.f)
                return { true, { from.x(), 25.f, from.z() }, { 0, -1, 0 }, {} };
            if (mArch && from.z() > 130.f && from.x() < -26.f && from.y() <= 80.f && to.y() >= 80.f)
                return { true, { from.x(), 80.f, from.z() }, { 0, -1, 0 }, {} };
            if (from.z() < mCeiling && to.z() >= mCeiling)
                return { true, { from.x(), from.y(), mCeiling }, { 0, 0, -1 }, {} };
            if (from.z() <= to.z() || from.y() > mEnd || std::abs(from.x()) > mWidth
                || (from.y() >= 56.f && from.y() < mGapEnd))
                return {};
            const float floor = from.y() < mShore ? -500.f : (from.y() >= 80.f ? mRise : 0.f);
            if (floor > from.z() || floor < to.z())
                return {};
            return { true, { from.x(), from.y(), floor }, { 0, 0, 1 }, {} };
        }

        MWPhysics::RayCastingResult castSphere(
            const osg::Vec3f& from, const osg::Vec3f& to, float radius, int, int) const override
        {
            const bool hit = std::max(from.z(), to.z()) + radius >= mCeiling
                || (mPanel && std::min(from.y(), to.y()) < 80 + radius && std::max(from.y(), to.y()) > 80 - radius
                    && std::min(from.x(), to.x()) < radius);
            return { hit, {}, {}, {} };
        }

        bool isActorPathClear(const MWWorld::ConstPtr&, const osg::Vec3f&, const osg::Vec3f&) const override
        {
            return false;
        }

        bool getLineOfSight(const MWWorld::ConstPtr&, const MWWorld::ConstPtr&) const override { return true; }
    };

    std::deque<osg::Vec3f> flatCorridor(const osg::Vec3f& from, const osg::Vec3f& to, std::span<const osg::Vec3f>)
    {
        return { from, to };
    }

    TEST(AutoWalkMesh, FollowsTheLongWayAroundInForwardOrder)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        WalkMesh mesh;
        const osg::Vec3f goal(0, 400, 0);
        mesh.mAreas.resize(1);
        for (std::size_t i = 0; i <= 80; ++i)
            mesh.mParents.push_back({ { -10.f * i, 0, 0 }, i == 0 ? 0 : i - 1 });
        mesh.mAreas.front().mNearGoal.push_back({ goal, 80 });
        const auto route = [&](const auto& from, const auto& to, std::span<const osg::Vec3f> via) {
            EXPECT_EQ(from, osg::Vec3f());
            EXPECT_EQ(to, goal);
            if (via.empty())
                return std::deque<osg::Vec3f>{};
            EXPECT_EQ(via.size(), 2u);
            if (via.size() != 2)
                return std::deque<osg::Vec3f>{};
            return std::deque<osg::Vec3f>{ from, via.front(), via.back(), to };
        };
        WalkMeshStats stats;
        auto path = findGroundRoute(
            mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, route, [] { return false; }, stats);
        ASSERT_EQ(path.size(), 4u);
        EXPECT_LT(path[1].x(), 0.f);
        EXPECT_LT(path[2].x(), path[1].x());
        EXPECT_EQ(path.back(), goal);
    }

    TEST(AutoWalkMesh, RequiresTheFullRouteToAUsableApproach)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        WalkMesh mesh;
        const osg::Vec3f behindWall(0, 400, 0);
        const osg::Vec3f clear(120, 400, 0);
        mesh.mAreas.emplace_back().mNearGoal = { { behindWall }, { clear } };
        const auto route = [&](const auto& from, const auto& to, std::span<const osg::Vec3f>) {
            return std::deque<osg::Vec3f>{ from, to == behindWall ? osg::Vec3f(0, 100, 0) : to };
        };
        WalkMeshStats stats;
        auto path = findGroundRoute(
            mesh, land, {}, behindWall, [&](const auto& p) { return p == clear; }, route, [] { return false; }, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.back(), clear);
        EXPECT_EQ(stats.mApproaches, 2u);
    }

    TEST(AutoWalkMesh, OnlyWaitsIfBothSidesCanReachUnloadedGround)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        WalkMesh mesh;
        const osg::Vec3f goal(0, 400, 0);
        mesh.mAreas.resize(3);
        mesh.mAreas[0].mOpen = true;
        mesh.mAreas[1].mNearGoal.push_back({ goal });
        mesh.mAreas[2].mOpen = true;
        EXPECT_FALSE(mesh.canGrow(22.f));
        mesh.mAreas[2].mNearGoal.push_back({ { 0, 360, 0 } });
        ASSERT_TRUE(mesh.canGrow(22.f));
        WalkMeshStats stats;
        EXPECT_TRUE(findGroundRoute(
            mesh, land, {}, goal, [](const auto&) { return true; }, flatCorridor, [] { return true; }, stats)
                        .empty());
        EXPECT_TRUE(stats.mWaiting);
        EXPECT_EQ(stats.mPaths, 0u);
        mesh.mAreas[0].mOpen = false;
        EXPECT_FALSE(mesh.canGrow(22.f));
    }

    TEST(AutoWalkMesh, WaitsForAPendingTurnBeyondTwoShortBreaks)
    {
        WalkMesh mesh;
        mesh.mAreas.resize(4);
        mesh.mAreas[0].mBorder.push_back({ { 0, 0, 0 } });
        mesh.mAreas[1].mNearGoal.push_back({ { 0, 1200, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 1100, 0 } });
        mesh.mAreas[2].mBorder.push_back({ { 0, 100, 0 } });
        mesh.mAreas[2].mOpen = true;
        EXPECT_FALSE(mesh.canGrow(22.f));
        mesh.mAreas[3].mBorder.push_back({ { 0, 1000, 0 } });
        mesh.mAreas[3].mOpen = true;
        EXPECT_TRUE(mesh.canGrow(22.f));
        mesh.mAreas[3].mBorder.front().mPosition.z() = 280;
        EXPECT_FALSE(mesh.canGrow(22.f));
    }

    TEST(AutoWalkMesh, AShortBreakCanPrecedeAnUnloadedTurn)
    {
        WalkMesh mesh;
        mesh.mAreas.resize(3);
        mesh.mAreas[0].mBorder.push_back({ { 0, 0, 0 } });
        mesh.mAreas[1].mOpen = true;
        mesh.mAreas[1].mNearGoal.push_back({ { 0, 400, 0 } });
        mesh.mAreas[2].mOpen = true;
        mesh.mAreas[2].mBorder.push_back({ { 0, 60, 110 } });
        EXPECT_FALSE(mesh.canGrow(24.f));
        mesh.mAreas[2].mBorder.front().mPosition.z() = 25.f;
        EXPECT_TRUE(mesh.canGrow(24.f));
        mesh.mAreas[2].mOpen = false;
        EXPECT_FALSE(mesh.canGrow(24.f));
        mesh.mAreas[0].mOpen = true;
        mesh.mAreas[1].mOpen = false;
        mesh.mAreas[1].mBorder.push_back({ { 0, 400, 0 } });
        EXPECT_FALSE(mesh.canGrow(24.f));
        mesh.mAreas[2].mBorder.push_back({ { 0, 480, 0 } });
        mesh.mAreas[2].mOpen = true;
        EXPECT_TRUE(mesh.canGrow(24.f));
    }

    TEST(AutoWalkMesh, ConnectsMultiplePiecesOfGroundInTheDirectionOfTravel)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        WalkMesh mesh;
        mesh.mAreas.resize(3);
        mesh.mAreas[0].mBorder.push_back({ { 0, 30, 0 } });
        mesh.mAreas[1].mBorder = { { { 0, 110, 0 } }, { { 0, 310, 0 } } };
        mesh.mAreas[2].mBorder.push_back({ { 0, 390, 0 } });
        const osg::Vec3f goal(0, 440, 0);
        mesh.mAreas[2].mNearGoal.push_back({ goal });
        const auto forward = [&](const auto& a, const auto& b, std::span<const osg::Vec3f> via) {
            EXPECT_LE(a.y(), b.y());
            return flatCorridor(a, b, via);
        };
        WalkMeshStats stats;
        const auto path = findGroundRoute(
            mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, forward, [] { return false; }, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.back(), goal);
        EXPECT_EQ(stats.mJoined, 2u);
        EXPECT_TRUE(
            std::is_sorted(path.begin(), path.end(), [](const auto& a, const auto& b) { return a.y() < b.y(); }));
    }

    TEST(AutoWalkMesh, ASecondLedgeChecksTheWholeChainButOnlyReturnsTheFirstDescent)
    {
        class Terraces : public Waterfront
        {
        public:
            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>& ignore, const std::vector<MWWorld::Ptr>& targets, int mask,
                int group) const override
            {
                if (from.y() >= 420.f && to.y() >= 420.f)
                {
                    if (from.z() >= -300.f && to.z() < -300.f)
                        return { true, { from.x(), from.y(), -300 }, { 0, 0, 1 }, {} };
                    return {};
                }
                return Waterfront::castRay(from, to, ignore, targets, mask, group);
            }
        } world;
        world.mRise = -150.f;
        bool blocked = false;
        const WalkSurface land{ world, { 22, 22, 65 },
            [&](const auto& p) { return blocked && p.y() >= 270.f && p.y() <= 310.f; } };
        const osg::Vec3f top(0, 40, 0), middle(0, 200, -150), lip(0, 340, -150), bottom(0, 560, -300);
        const osg::Vec3f goal(0, 640, -300);
        WalkMesh mesh;
        mesh.mAreas.resize(3);
        mesh.mAreas[0].mBorder.push_back({ top });
        mesh.mAreas[1].mBorder = { { middle }, { lip } };
        mesh.mAreas[2].mBorder.push_back({ bottom });
        mesh.mAreas[2].mNearGoal.push_back({ goal });
        const auto probe = [&](const auto& a, const auto& b) -> std::optional<WalkLanding> {
            if (a == top && b == middle)
                return WalkLanding{ middle, 150.f, 3.f };
            if (a == lip && b == bottom)
                return WalkLanding{ bottom, 150.f, 7.f };
            return {};
        };
        const auto find = [&] {
            WalkMeshStats stats;
            return findGroundDescent(
                mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, flatCorridor, probe, stats);
        };
        const auto result = find();
        ASSERT_TRUE(result);
        EXPECT_EQ(result->mLanding.mFeet, middle);
        EXPECT_EQ(result->mLanding.mDamage, 3.f);
        EXPECT_EQ(result->mFurther.mCount, 1u);
        EXPECT_EQ(result->mFurther.mDamage, 7.f);
        EXPECT_EQ(result->mApproach.back(), top);
        blocked = true;
        EXPECT_FALSE(find());
        blocked = false;
        ASSERT_TRUE(result->mGuide);
        ASSERT_TRUE(result->mGuide->mNext);
        bool inReach = true;
        bool lower = true;
        float risk = 7.f;
        const auto recheck = [&] {
            WalkMeshStats stats;
            const auto forecast = [&](const auto& a, const auto& b) -> std::optional<WalkLanding> {
                if (a == lip && b == bottom)
                {
                    if (!lower)
                        return {};
                    return WalkLanding{ bottom, 150.f, risk };
                }
                return probe(a, b);
            };
            return recheckGroundDescent(
                land, {}, result->mApproach, result->mGuide, [&](const auto& p) { return inReach && p == goal; },
                forecast, {}, stats);
        };
        // Loading can replace every polygon while speech is paused.
        mesh.mAreas.clear();
        risk = 14.f;
        const auto fresh = recheck();
        ASSERT_TRUE(fresh);
        EXPECT_EQ(fresh->mLanding.mFeet, middle);
        EXPECT_EQ(fresh->mFurther.mCount, 1u);
        EXPECT_EQ(fresh->mFurther.mDamage, 14.f);
        ASSERT_TRUE(fresh->mGuide && fresh->mGuide->mNext);
        EXPECT_EQ(fresh->mGuide->mNext->mLanding.mDamage, 14.f);
        EXPECT_EQ(result->mGuide->mNext->mLanding.mDamage, 7.f);
        inReach = false;
        EXPECT_FALSE(recheck());
        inReach = true;
        lower = false;
        EXPECT_FALSE(recheck());
        lower = true;
        blocked = true;
        EXPECT_FALSE(recheck());
    }

    TEST(AutoWalkMesh, FindsALandingBelowAnUphillDestinationWithAConnectedRamp)
    {
        class Valley : public Waterfront
        {
        public:
            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>& ignore, const std::vector<MWWorld::Ptr>& targets, int mask,
                int group) const override
            {
                if (from.y() < 80.f)
                    return Waterfront::castRay(from, to, ignore, targets, mask, group);
                const float floor = -560.f + std::max(0.f, from.y() - 280.f) / 2.f;
                if (floor < to.z() || floor > from.z())
                    return {};
                return { true, { from.x(), from.y(), floor }, { 0, 0, 1 }, {} };
            }
        } world;
        bool blocked = false;
        const WalkSurface land{ world, { 22, 22, 65 },
            [&](const auto& p) { return blocked && p.y() > 900.f && p.y() < 1100.f; } };
        const osg::Vec3f lip(0, 40, 0), aim(0, 240, -560), landing(0, 280, -560), goal(0, 1480, 40);
        WalkMesh mesh;
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ lip });
        mesh.mAreas[1].mBorder.push_back({ aim });
        mesh.mAreas[1].mNearGoal.push_back({ goal });

        const auto find = [&] {
            WalkMeshStats stats;
            const auto probe = [&](const auto& a, const auto& b) -> std::optional<WalkLanding> {
                EXPECT_EQ(a, lip);
                EXPECT_EQ(b, aim);
                return WalkLanding{ landing, 560.f, 8.f };
            };
            return findGroundDescent(
                mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, flatCorridor, probe, stats, 240.f);
        };
        const auto result = find();
        ASSERT_TRUE(result);
        EXPECT_EQ(result->mLanding.mFeet, landing);
        EXPECT_EQ(result->mFurther.mCount, 0u);
        blocked = true;
        EXPECT_FALSE(find());
    }

    TEST(AutoWalkMesh, RechecksAnExposedRimAtTheChosenHeadingAndRejectsAnObstruction)
    {
        Waterfront world;
        world.mRise = -730.f;
        const WalkSurface land{ world, { 24, 24, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f lip(0, 40, 0), goal(0, 560, -730), facing(0, 1, 0);
        WalkMesh mesh;
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ lip, 0, facing });
        mesh.mAreas[1].mNearGoal.push_back({ goal });

        const auto reached = [&](const auto& p) { return p == goal; };
        const auto miss = [](const auto&, const auto&) { return std::optional<WalkLanding>(); };
        bool moved = false;
        const auto rim = [&](auto& from, const auto& dir, bool first) -> std::optional<WalkLanding> {
            if (!first || dir != facing || from != lip - facing * 8.f)
                return {};
            if (moved)
                from.x() += 22.f;
            return WalkLanding{ { 0, 460, -730 }, 750.f, 14.f, 54.f, true };
        };
        WalkMeshStats initial;
        const auto result = findGroundDescent(mesh, land, {}, goal, reached, flatCorridor, miss, initial, 240.f, rim);
        ASSERT_TRUE(result);
        ASSERT_TRUE(result->mGuide);
        mesh.mAreas.clear();
        const auto recheck = [&] {
            WalkMeshStats stats;
            return recheckGroundDescent(land, {}, result->mApproach, result->mGuide, reached, miss, rim, stats);
        };
        const auto checked = recheck();
        ASSERT_TRUE(checked);
        EXPECT_EQ(checked->mAim, result->mAim);
        EXPECT_TRUE(checked->mLanding.mRim);
        moved = true;
        EXPECT_FALSE(recheck());
        moved = false;
        world.mCeiling = 76.f;
        EXPECT_FALSE(recheck());
        world.mCeiling = 200.f;
        world.mEnd = 505.f;
        EXPECT_FALSE(recheck());
    }

    TEST(AutoWalkMesh, HighLedgeRequiresAnOpenEdgeAndAnActualLanding)
    {
        Waterfront world;
        world.mRise = -730.f;
        const WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f lip(0, 40, 0), aim(0, 420, -730), landing(0, 460, -730), goal(0, 560, -730);
        WalkMesh mesh;
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ lip });
        mesh.mAreas[1].mBorder.push_back({ aim });
        mesh.mAreas[1].mNearGoal.push_back({ goal });

        unsigned probes = 0;
        bool supported = true;
        const auto find = [&](float speed) {
            WalkMeshStats stats;
            const auto probe = [&](const auto& a, const auto& b) -> std::optional<WalkLanding> {
                ++probes;
                EXPECT_EQ(a, lip);
                EXPECT_EQ(b, aim);
                if (!supported)
                    return {};
                return WalkLanding{ landing, 750.f, 15.f };
            };
            return findGroundDescent(
                mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, flatCorridor, probe, stats, speed);
        };
        EXPECT_FALSE(find(0.f));
        world.mPanel = true;
        EXPECT_FALSE(find(240.f));
        EXPECT_EQ(probes, 0u);
        world.mPanel = false;
        supported = false;
        EXPECT_FALSE(find(240.f));
        EXPECT_EQ(probes, 1u);
        supported = true;
        const auto result = find(240.f);
        ASSERT_TRUE(result);
        EXPECT_EQ(result->mLanding.mFeet, landing);
        EXPECT_EQ(result->mLanding.mDamage, 15.f);
    }

    TEST(AutoWalkMesh, SearchesPastARailingAndPrefersALessDamagingLandingWithAnOnwardWalk)
    {
        Waterfront world;
        world.mRise = -730.f;
        const WalkSurface land{ world, { 24, 24, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f lip(0, 40, 0), second(160, 40, 0), goal(0, 560, -730);
        const osg::Vec3f facing(0, 1, 0);
        WalkMesh mesh;
        mesh.mAreas.resize(2);
        // The lower area extends well beyond the landing, with no
        // border near the lip to suggest the actual bearing.
        mesh.mAreas[0].mBorder = { { lip, 0, facing }, { second, 0, facing } };
        mesh.mAreas[1].mNearGoal.push_back({ goal });

        bool rail = true;
        bool onward = true;
        bool approach = true;
        const auto find = [&] {
            WalkMeshStats stats;
            const auto probe = [&](const auto& a, const auto& dir, bool first) -> std::optional<WalkLanding> {
                EXPECT_TRUE(first);
                if (!rail || dir != facing)
                    return {};
                const osg::Vec3f feet(a.x(), 460, -730);
                return WalkLanding{ feet, 750.f, a.x() > 0 ? 14.f : 32.f, 54.f, true };
            };
            const auto walk = [&](const auto& a, const auto& b, std::span<const osg::Vec3f> via) {
                if ((!onward && a.z() < -700) || (!approach && b == second - facing * 8.f))
                    return std::deque<osg::Vec3f>{};
                return flatCorridor(a, b, via);
            };
            const auto miss = [](const auto&, const auto&) { return std::optional<WalkLanding>(); };
            return findGroundDescent(
                mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, walk, miss, stats, 240.f, probe);
        };
        auto result = find();
        ASSERT_TRUE(result);
        EXPECT_TRUE(result->mLanding.mRim);
        EXPECT_EQ(result->mLanding.mSill, 54.f);
        EXPECT_EQ(result->mLanding.mDamage, 14.f);
        EXPECT_EQ(result->mApproach.back(), second - facing * 8.f);
        approach = false;
        result = find();
        ASSERT_TRUE(result);
        EXPECT_EQ(result->mApproach.back(), lip - facing * 8.f);
        onward = false;
        EXPECT_FALSE(find());
        onward = true;
        rail = false;
        EXPECT_FALSE(find());
    }

    TEST(AutoWalkMesh, WaterDropNeedsBothAClearRimAndTheWalkUpToIt)
    {
        Waterfront world;
        world.mRise = -650.f;
        world.mPanel = true;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.z() < -490.f; } };
        WalkMesh mesh;
        const osg::Vec3f rail(0, 40, 0), lip(210, 40, 0), splash(210, 410, -560), goal(0, 490, -640);
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ rail });
        mesh.mAreas[1].mBorder.push_back({ lip });
        bool route = true;
        bool clear = true;
        const auto find = [&] {
            WalkMeshStats stats;
            const auto path = [&](const auto& a, const auto& b, std::span<const osg::Vec3f> via) {
                if (!route)
                    return std::deque<osg::Vec3f>{};
                return flatCorridor(a, b, via);
            };
            const auto forecast = [&](const auto& from, const auto& aim) -> std::optional<WalkLanding> {
                if (!clear || aim.y() < 120.f)
                    return {};
                // Only the open part of the bank should get this far.
                EXPECT_EQ(from, lip);
                return WalkLanding{ splash, 440.f };
            };
            return findWaterDescents(mesh, dry, {}, goal, path, forecast, stats);
        };
        EXPECT_TRUE(find().empty()); // An edge on a disconnected floor cannot be used.
        mesh.mAreas[0].mBorder.push_back({ lip });
        auto drops = find();
        ASSERT_EQ(drops.size(), 1u);
        ASSERT_FALSE(drops.front().mApproach.empty());
        EXPECT_EQ(drops.front().mApproach.back(), lip);
        EXPECT_EQ(drops.front().mLanding.mFeet, splash);
        route = false;
        EXPECT_TRUE(find().empty());
        route = true;
        clear = false;
        EXPECT_TRUE(find().empty());
    }

    TEST(AutoWalkMesh, LowerBankRetainsEveryApproachAndRejectsADisconnectedTerrace)
    {
        class Quay : public Waterfront
        {
        public:
            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
            {
                const float y = from.y();
                const float z = y < 80 ? 0.f : y < 370 ? -150.f : y < 645 ? -300.f : -950.f;
                if (from.z() < z || to.z() >= z)
                    return {};
                return { true, { from.x(), y, z }, { 0, 0, 1 }, {} };
            }
        } world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.z() < -700.f; } };
        const osg::Vec3f top(0, 40, 0), first(0, 200, -150), middle(0, 340, -150), second(0, 520, -300);
        const osg::Vec3f bank(0, 600, -300), entry(0, 840, -740), goal(10, 880, -810);
        WalkMesh mesh;
        mesh.mAreas.resize(3);
        mesh.mAreas[0].mBorder.push_back({ top });
        mesh.mAreas[1].mBorder = { { first }, { middle } };
        mesh.mAreas[2].mBorder = { { second }, { bank } };
        bool connected = true;
        bool clear = true;
        const auto find = [&] {
            WalkMeshStats stats;
            const auto path = [&](const auto& a, const auto& b, std::span<const osg::Vec3f> via) {
                if (!connected && a == first)
                    return std::deque<osg::Vec3f>{};
                return flatCorridor(a, b, via);
            };
            const auto water = [&](const auto& a, const auto& b) -> std::optional<WalkLanding> {
                if (clear && a == bank && b.y() > 680)
                    return WalkLanding{ entry, 320.f };
                return {};
            };
            const auto ledge = [&](const auto& a, const auto& b) -> std::optional<WalkLanding> {
                if (a == top && b == first)
                    return WalkLanding{ first, 150.f, 4.f };
                if (a == middle && b == second)
                    return WalkLanding{ second, 150.f, 7.f };
                return {};
            };
            return findLowerBank(mesh, dry, {}, goal, path, water, ledge, stats);
        };
        auto legs = find();
        ASSERT_EQ(legs.size(), 3u);
        for (const auto& leg : legs)
            ASSERT_FALSE(leg.mApproach.empty());
        EXPECT_EQ(legs[0].mApproach.back(), top);
        EXPECT_EQ(legs[0].mFurther.mCount, 2u);
        EXPECT_EQ(legs[0].mFurther.mDamage, 7.f);
        EXPECT_EQ(legs[1].mFurther.mCount, 1u);
        EXPECT_EQ(legs[2].mFurther.mCount, 0u);
        EXPECT_EQ(legs[1].mApproach.front(), first);
        EXPECT_EQ(legs[1].mApproach.back(), middle);
        EXPECT_EQ(legs[2].mApproach.front(), second);
        EXPECT_EQ(legs[2].mApproach.back(), bank);
        EXPECT_EQ(legs[2].mLanding.mFeet, entry);
        connected = false;
        EXPECT_TRUE(find().empty());
        connected = true;
        clear = false;
        EXPECT_TRUE(find().empty());
    }

    TEST(AutoWalkMesh, DryDescentRequiresAReachableLipAndAnOnwardWalkFromTheActualLanding)
    {
        Waterfront world;
        world.mRise = -150.f;
        bool wet = false;
        const WalkSurface land{ world, { 22, 22, 65 }, [&](const auto& p) { return wet && p.y() >= 230.f; } };
        WalkMesh mesh;
        const osg::Vec3f lip(0, 40, 0), aim(0, 200, -150), landed(0, 240, -150), goal(0, 320, -150);
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ lip });
        mesh.mAreas[1].mBorder.push_back({ aim });
        mesh.mAreas[1].mNearGoal.push_back({ goal });

        bool approach = true;
        bool onward = true;
        bool usable = true;
        bool supported = true;
        const auto find = [&] {
            WalkMeshStats stats;
            const auto route = [&](const auto& from, const auto& to, std::span<const osg::Vec3f> via) {
                if ((from == landed && to == goal && onward) || (from == osg::Vec3f() && to == lip && approach))
                    return flatCorridor(from, to, via);
                return std::deque<osg::Vec3f>{};
            };
            const auto probe = [&](const auto& start, const auto& end) -> std::optional<WalkLanding> {
                EXPECT_EQ(start, lip);
                EXPECT_EQ(end, aim);
                if (!supported)
                    return {};
                return WalkLanding{ landed, 150.f };
            };
            return findGroundDescent(
                mesh, land, {}, goal, [&](const auto& p) { return usable && p == goal; }, route, probe, stats);
        };

        const auto result = find();
        ASSERT_TRUE(result);
        EXPECT_EQ(result->mApproach.back(), lip);
        EXPECT_EQ(result->mLanding.mFeet, landed);
        EXPECT_EQ(result->mAim, aim);
        approach = false;
        EXPECT_FALSE(find());
        approach = true;
        onward = false;
        EXPECT_FALSE(find());
        onward = true;
        supported = false;
        EXPECT_FALSE(find());
        supported = true;
        usable = false;
        EXPECT_FALSE(find());
        usable = true;
        wet = true;
        EXPECT_FALSE(find());
        wet = false;
        std::swap(mesh.mAreas.front().mBorder, mesh.mAreas.back().mBorder);
        EXPECT_FALSE(find());
    }

    TEST(AutoWalkMesh, FindsCheckpointsOnBothSidesOfABendAfterAGap)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        WalkMesh mesh;
        const osg::Vec3f goal(0, 900, 0);
        mesh.mAreas.resize(2);
        mesh.mParents.push_back({ {}, 0 });
        mesh.mParents.push_back({ { -400, 500, 0 }, 1 });
        for (std::size_t arm = 0; arm < 2; ++arm)
        {
            std::size_t parent = 1;
            for (std::size_t j = 1; j <= 40; ++j)
            {
                const float offset = j * 10.f;
                const float y = arm == 0 ? 500.f - offset : 500.f + offset;
                mesh.mParents.push_back({ { -400.f + offset, y, 0 }, parent });
                parent = mesh.mParents.size() - 1;
            }
        }
        mesh.mAreas[0].mBorder.push_back({ { 0, 30, 0 }, 0 });
        mesh.mAreas[1].mBorder.push_back({ { 0, 100, 0 }, 41 });
        mesh.mAreas[1].mNearGoal.push_back({ goal, 81 });
        const auto bend = [&](const auto& from, const auto& to, std::span<const osg::Vec3f> via) {
            if (to != goal)
                return flatCorridor(from, to, via);
            if (via.size() != 2)
                return std::deque<osg::Vec3f>{};
            EXPECT_LT(via.front().y(), 500.f);
            EXPECT_GT(via.back().y(), 500.f);
            return std::deque<osg::Vec3f>{ from, via.front(), via.back(), to };
        };
        WalkMeshStats stats;
        auto path = findGroundRoute(
            mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, bend, [] { return false; }, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.back(), goal);
        EXPECT_EQ(stats.mInitialChecks, 1u);
        EXPECT_EQ(stats.mPaths, 3u);
        EXPECT_TRUE(mesh.checkpoints(0, 41).empty());
    }

    TEST(AutoWalkMesh, SeeksACompleteApproachBeforeWaitingOnOtherTiles)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        WalkMesh mesh;
        const osg::Vec3f goal(0, 500, 0);
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mOpen = true;
        mesh.mAreas[0].mNearGoal = { { { 100, 500, 0 } }, { goal } };
        mesh.mAreas[1].mOpen = true;
        mesh.mAreas[1].mNearGoal.push_back({ { 0, 400, 0 } });
        ASSERT_TRUE(mesh.canGrow(22.f));
        WalkMeshStats stats;
        const auto path = findGroundRoute(
            mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, flatCorridor, [] { return true; }, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.back(), goal);
        EXPECT_FALSE(stats.mWaiting);
        EXPECT_EQ(stats.mSteps, 0u);
    }

    TEST(AutoWalkMesh, ChecksAShortConnectionToThePlayerBeforeUnrelatedIslands)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        WalkMesh mesh;
        const osg::Vec3f goal(0, 300, 0);
        mesh.mAreas.resize(110);
        mesh.mAreas[0].mBorder.push_back({ { 0, 30, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 110, 0 } });
        mesh.mAreas[1].mNearGoal.push_back({ goal });
        for (std::size_t i = 2; i < mesh.mAreas.size(); ++i)
            mesh.mAreas[i].mBorder.push_back({ { 70, 110, 0 } });
        WalkMeshStats stats;
        const auto path = findGroundRoute(
            mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, flatCorridor, [] { return false; }, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_GT(stats.mEdges, 96u);
        EXPECT_EQ(stats.mChecked, 1u);
        EXPECT_EQ(stats.mInitialChecks, 1u);
    }

    TEST(AutoWalkMesh, FindsAnIntermediateAreaAmongManyShorterDeadEnds)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        WalkMesh mesh;
        const osg::Vec3f goal(690, 500, 0);
        mesh.mAreas.resize(110);
        mesh.mAreas[0].mBorder.push_back({ { 0, 0, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 90, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 560, 140, 0 } });
        mesh.mAreas[2].mBorder.push_back({ { 560, 300, 0 } });
        mesh.mAreas[2].mNearGoal.push_back({ goal });
        for (std::size_t i = 3; i < mesh.mAreas.size(); ++i)
            mesh.mAreas[i].mBorder.push_back({ { 500, 300, 0 } });
        WalkMeshStats stats;
        const auto path = findGroundRoute(
            mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, flatCorridor, [] { return false; }, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.back(), goal);
        EXPECT_GT(stats.mEdges, 96u);
        EXPECT_EQ(stats.mChecked, 2u);
        EXPECT_EQ(stats.mJoined, 2u);
    }

    TEST(AutoWalkMesh, AStepDownDoesNotAuthoriseAnUphillClimb)
    {
        Waterfront world;
        world.mRise = 48;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f low(0, 0, 0);
        const osg::Vec3f high(0, 170, 48);
        WalkMesh mesh;
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ { 0, 30, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 130, 48 } });
        const auto tryWalk = [&](const osg::Vec3f& a, const osg::Vec3f& b) {
            mesh.mAreas[0].mNearGoal.clear();
            mesh.mAreas[1].mNearGoal = { { b } };
            WalkMeshStats stats;
            return findGroundRoute(
                mesh, land, a, b, [&](const auto& p) { return p == b; }, flatCorridor, [] { return false; }, stats);
        };
        EXPECT_TRUE(tryWalk(low, high).empty());
        std::swap(mesh.mAreas[0], mesh.mAreas[1]);
        EXPECT_FALSE(tryWalk(high, low).empty());
    }

    TEST(AutoWalkMesh, GroundLinksCannotApproveWaterOrAnUnsupportedGap)
    {
        Waterfront world;
        bool water = false;
        WalkSurface land{ world, { 22, 22, 65 }, [&](const auto& p) { return water && p.y() >= 56 && p.y() < 96; } };
        const osg::Vec3f goal(0, 200, 0);
        WalkMesh mesh;
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ { 0, 30, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 130, 0 } });
        mesh.mAreas[1].mNearGoal.push_back({ goal });
        const auto tryWalk = [&](bool clear, const GroundRoute& route) {
            WalkMeshStats stats;
            return findGroundRoute(
                mesh, land, {}, goal, [&](const auto& p) { return clear && p == goal; }, route, [] { return false; },
                stats);
        };
        EXPECT_FALSE(tryWalk(true, flatCorridor).empty());
        EXPECT_TRUE(tryWalk(false, flatCorridor).empty());
        water = true;
        EXPECT_TRUE(tryWalk(true, flatCorridor).empty());
        water = false;
        world.mGapEnd = 96;
        EXPECT_TRUE(tryWalk(true, flatCorridor).empty());
        world.mGapEnd = 0;
        world.mPanel = true;
        world.mWidth = 12.f;
        EXPECT_TRUE(tryWalk(true, flatCorridor).empty());
        // When the floor extends around the panel, a bent link is
        // possible. Check every segment including the final rejoin.
        world.mWidth = 1000.f;
        const auto around = tryWalk(true, flatCorridor);
        ASSERT_FALSE(around.empty());
        auto previous = osg::Vec3f();
        bool passed = false;
        for (const auto& point : around)
        {
            EXPECT_TRUE(land.connects(previous, point));
            passed |= point.x() >= land.mHalf.x();
            previous = point;
        }
        EXPECT_TRUE(passed);
        EXPECT_EQ(around.back(), goal);
        world.mPanel = false;
        const auto wrongFloor = [](const auto& a, const auto& b, std::span<const osg::Vec3f>) {
            return std::deque<osg::Vec3f>{ a + osg::Vec3f(0, 0, 150), b };
        };
        EXPECT_TRUE(tryWalk(true, wrongFloor).empty());
    }

    TEST(AutoWalkMesh, ChecksTheLastBendAfterJoiningTwoPatchesOfGround)
    {
        Waterfront world;
        world.mPanel = true;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f start(0, -800, 0);
        const osg::Vec3f goal(0, 130, 0);
        WalkMesh mesh;
        mesh.mAreas.resize(3);
        mesh.mAreas[0].mBorder.push_back({ { 0, -690, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, -600, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 30, 0 } });
        mesh.mAreas[2].mBorder.push_back({ goal });
        mesh.mAreas[2].mNearGoal.push_back({ goal });
        const auto walk = [&] {
            WalkMeshStats stats;
            return findGroundRoute(
                mesh, land, start, goal, [&](const auto& p) { return p == goal; }, flatCorridor, [] { return false; },
                stats);
        };

        const auto path = walk();
        ASSERT_FALSE(path.empty());
        auto previous = start;
        for (const auto& p : path)
        {
            EXPECT_TRUE(land.connects(previous, p));
            previous = p;
        }
        EXPECT_EQ(previous, goal);
        land.mDeepWater = [](const auto& p) { return p.y() >= 40 && p.y() <= 110; };
        EXPECT_TRUE(walk().empty());
    }

    TEST(AutoWalkMesh, CrossesOnlyNarrowDryCreasesWithGroundUnderTheWholeStep)
    {
        struct Crease : Waterfront
        {
            bool mOverhang = false;
            float mWidthOfDip = 22;
            float mDepth = 22;
            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>& ignore, const std::vector<MWWorld::Ptr>& targets, int mask,
                int group) const override
            {
                if (mOverhang && std::abs(from.y() - 70.f) < 6.f && from.z() < 120 && to.z() > 120)
                    return { true, { from.x(), from.y(), 120 }, { 0, 0, -1 }, {} };
                if (from.z() <= to.z() || std::abs(from.y() - 70.f) > mWidthOfDip * 0.5f)
                    return Waterfront::castRay(from, to, ignore, targets, mask, group);
                if (from.z() < -mDepth || to.z() > -mDepth)
                    return {};
                return { true, { from.x(), from.y(), -mDepth }, { 0.f, 0.8f, 0.6f }, {} };
            }
        } world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        osg::Vec3f goal(0, 200, 0);
        WalkMesh mesh;
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ { 0, 30, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 130, 0 } });
        mesh.mAreas[1].mNearGoal.push_back({ goal });
        const auto walk = [&] {
            goal.z() = world.mRise;
            mesh.mAreas[1].mNearGoal.front().mPosition = goal;
            mesh.mAreas[1].mBorder.front().mPosition.z() = world.mRise;
            WalkMeshStats stats;
            return findGroundRoute(
                mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, flatCorridor, [] { return false; },
                stats);
        };
        ASSERT_FALSE(walk().empty());
        world.mWidthOfDip = 60;
        EXPECT_TRUE(walk().empty());
        world.mWidthOfDip = 22;
        world.mDepth = 90;
        EXPECT_TRUE(walk().empty());
        world.mDepth = -12;
        EXPECT_TRUE(walk().empty());
        // A short riser is only usable if it has a tread at the
        // new height, with clearance along the step between the two.
        world.mRise = 24;
        EXPECT_FALSE(walk().empty());
        world.mOverhang = true;
        EXPECT_TRUE(walk().empty());
        world.mOverhang = false;
        world.mRise = Constants::sStepSizeUp + 1;
        EXPECT_TRUE(walk().empty());
        world.mRise = 0;
        world.mDepth = 22;
        land.mDeepWater = [](const auto& p) { return p.z() < -10; };
        EXPECT_TRUE(walk().empty());
    }

    TEST(AutoWalkMesh, StraddlesADipOnlyWhenTheWholeBodyClearsBothTreads)
    {
        struct Dip : Waterfront
        {
            bool mOverhang = false;
            float mDepth = 12.f;

            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
            {
                if (std::abs(from.x()) > 4.f)
                    return {};
                if (mOverhang && from.y() > 57.f && from.y() < 72.f && from.z() < 120.f && to.z() >= 120.f)
                    return { true, { from.x(), from.y(), 120 }, { 0, 0, -1 }, {} };
                const float floor = from.y() < 57.f ? 0.f : (from.y() < 72.f ? -mDepth : 24.f);
                if (from.z() < floor || to.z() > floor || from.z() <= to.z())
                    return {};
                return { true, { from.x(), from.y(), floor }, { 0, 0, 1 }, {} };
            }

            MWPhysics::RayCastingResult castSphere(
                const osg::Vec3f& from, const osg::Vec3f& to, float, int, int) const override
            {
                if (std::min(from.z(), to.z()) < 64.f || (mPanel && from.y() < 70.f && to.y() >= 70.f))
                    return { true, {}, {}, {} };
                return {};
            }
        } world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 200, 24);
        WalkMesh mesh;
        mesh.mAreas.resize(2);
        mesh.mAreas[0].mBorder.push_back({ { 0, 30, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 130, 24 } });
        mesh.mAreas[1].mNearGoal.push_back({ goal });
        const auto walk = [&] {
            WalkMeshStats stats;
            return findGroundRoute(
                mesh, land, {}, goal, [&](const auto& p) { return p == goal; }, flatCorridor, [] { return false; },
                stats);
        };

        EXPECT_FALSE(walk().empty());
        world.mOverhang = true;
        EXPECT_TRUE(walk().empty());
        world.mOverhang = false;
        world.mPanel = true;
        EXPECT_TRUE(walk().empty());
        world.mPanel = false;
        world.mDepth = 120.f;
        EXPECT_TRUE(walk().empty());
        world.mDepth = 12.f;
        land.mDeepWater = [](const auto& p) { return p.z() < -6.f; };
        EXPECT_TRUE(walk().empty());
    }

    TEST(AutoWalkJourney, RecoversFromTheSupportedCornerOfAGroundedFootprint)
    {
        struct Bank : Waterfront
        {
            float mLimit = 28;
            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>& ignore, const std::vector<MWWorld::Ptr>& targets, int mask,
                int group) const override
            {
                auto hit = Waterfront::castRay(from, to, ignore, targets, mask, group);
                if (hit.mHit && std::hypot(from.x(), from.y()) < mLimit)
                    hit.mHitNormal.set(-0.8f, 0.f, 0.6f);
                return hit;
            }
        } world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const std::deque<osg::Vec3f> path{ { 0, 550, 0 } };
        std::size_t rejoin = 0;
        ASSERT_FALSE(land.step({}, {}, true));
        const auto turn = detourPastTurn(land, {}, path, 0, rejoin);
        ASSERT_FALSE(turn.empty());
        EXPECT_FLOAT_EQ(std::abs(turn.front().x()), 22.f);
        EXPECT_FLOAT_EQ(std::abs(turn.front().y()), 22.f);
        EXPECT_EQ(turn.back(), path.front());
        world.mLimit = 33;
        EXPECT_TRUE(detourPastTurn(land, {}, path, 0, rejoin).empty());
        WalkTrail trail{ { 1.f, { -42, 0, 0 } }, { 1.1f, { -20, 0, 0 } }, { 1.2f, {} } };
        const auto back = detourPastTurn(land, {}, path, 0, rejoin, trail);
        ASSERT_FALSE(back.empty());
        EXPECT_FLOAT_EQ(back.front().x(), -42.f);
        trail.front().first = 0.f;
        EXPECT_TRUE(detourPastTurn(land, {}, path, 0, rejoin, trail).empty());
        trail.front().first = 1.f;
        land.mDeepWater = [](const auto& p) { return p.x() < -10 && p.x() > -31; };
        EXPECT_TRUE(detourPastTurn(land, {}, path, 0, rejoin, trail).empty());
        world.mLimit = 28;
        land.mDeepWater = [](const auto& p) { return p.length() > 5 && p.length() < 20; };
        EXPECT_TRUE(detourPastTurn(land, {}, path, 0, rejoin).empty());
    }

    TEST(AutoWalkJourney, FollowsTheContourAfterSlippingPastAHillsideTurn)
    {
        struct Hillside : Waterfront
        {
            float mLimit = 40.f;
            float mNormalZ = 0.69f;
            bool mCut = false;

            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>& ignore, const std::vector<MWWorld::Ptr>& targets, int mask,
                int group) const override
            {
                const float across = std::abs(from.x());
                if (mCut && across > 12.f && across < 24.f)
                    return {};
                auto hit = Waterfront::castRay(from, to, ignore, targets, mask, group);
                if (hit.mHit && across < mLimit)
                    hit.mHitNormal.set(0.f, std::sqrt(1.f - mNormalZ * mNormalZ), mNormalZ);
                return hit;
            }
        } world;
        WalkSurface land{ world, { 32, 32, 65 }, [](const auto&) { return false; } };
        const std::deque<osg::Vec3f> path{ { 50, -180, 0 }, { 50, 180, 0 }, { 50, 650, 0 } };
        std::size_t rejoin = 0;
        WalkTrail trail{ { 1.f, { 0, -40, 42 } }, { 1.1f, { 0, -20, 21 } }, { 1.2f, {} } };
        const auto recover = [&] { return detourPastTurn(land, {}, path, 0, rejoin, trail); };

        const auto route = recover();
        ASSERT_FALSE(route.empty());
        EXPECT_EQ(rejoin, 1u);
        EXPECT_GE(route.front().x(), world.mLimit);
        EXPECT_EQ(route.back(), path[1]);
        EXPECT_EQ(std::adjacent_find(route.begin(), route.end()), route.end());

        world.mLimit = 70.f;
        EXPECT_TRUE(recover().empty());
        world.mLimit = 40.f;
        world.mNormalZ = 0.6f;
        EXPECT_TRUE(recover().empty());
        world.mNormalZ = 0.69f;
        world.mCut = true;
        EXPECT_TRUE(recover().empty());
        world.mCut = false;
        land.mDeepWater = [](const auto& p) { return std::abs(p.x()) > 12.f && std::abs(p.x()) < 24.f; };
        EXPECT_TRUE(recover().empty());
        land.mDeepWater = [](const auto&) { return false; };
        trail.front().first = 0.f;
        EXPECT_TRUE(recover().empty());
    }

    TEST(AutoWalkMesh, NeedsARealRiserAndHeadroomToReachFromTheLastTread)
    {
        struct Riser : Waterfront
        {
            float mLip = 22;
            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>& ignore, const std::vector<MWWorld::Ptr>& targets, int mask,
                int group) const override
            {
                if (from.z() <= to.z() || from.y() < 52 || from.y() > 130)
                    return Waterfront::castRay(from, to, ignore, targets, mask, group);
                if (from.z() < mLip || to.z() > mLip)
                    return {};
                return { true, { from.x(), from.y(), mLip }, { 0.f, -0.8f, 0.6f }, {} };
            }
        } world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 200, 0);
        WalkMesh mesh;
        mesh.mAreas.resize(3);
        mesh.mAreas[0].mBorder.push_back({ { 0, -650, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, -550, 0 } });
        mesh.mAreas[1].mBorder.push_back({ { 0, 30, 0 } });
        mesh.mAreas[2].mBorder.push_back({ { 0, 160, 0 } });
        mesh.mAreas[2].mNearGoal.push_back({ goal });
        const auto walk = [&] {
            WalkMeshStats stats;
            const auto reached = [](const auto& p) { return p.y() >= 150 || (p.y() >= 40 && p.z() >= 22); };
            return findGroundRoute(
                mesh, land, { 0, -800, 0 }, goal, reached, flatCorridor, [] { return false; }, stats);
        };

        const auto path = walk();
        ASSERT_FALSE(path.empty());
        EXPECT_GE(path.back().y(), 40);
        EXPECT_LT(path.back().y(), 52);
        EXPECT_FLOAT_EQ(path.back().z(), 22);
        world.mLip = 16;
        EXPECT_TRUE(walk().empty());
        world.mLip = 52;
        EXPECT_TRUE(walk().empty());
        world.mLip = 22;
        world.mCeiling = 145;
        EXPECT_TRUE(walk().empty());
        world.mCeiling = 200;
        land.mDeepWater = [](const auto& p) { return p.y() >= 52 && p.y() <= 130; };
        EXPECT_TRUE(walk().empty());
    }

    TEST(AutoWalkJourney, WiderTurnRejoinsOnCheckedGroundWithoutSwimming)
    {
        Waterfront world;
        const std::deque<osg::Vec3f> path{ { 0, 100, 0 }, { 0, 430, 0 }, { 0, 600, 0 } };
        bool water = false;
        WalkSurface land{ world, { 22, 22, 65 }, [&](const auto& p) { return water && p.y() > 40 && p.y() < 180; } };
        std::size_t rejoin = 0;
        const auto turn = detourPastTurn(land, {}, path, 0, rejoin);
        ASSERT_FALSE(turn.empty());
        EXPECT_EQ(rejoin, 1u);
        EXPECT_LT((turn.back() - path[1]).length(), 1e-4f);
        EXPECT_TRUE(std::any_of(turn.begin(), turn.end(), [](const auto& p) { return std::abs(p.x()) > 44.f; }));
        water = true;
        rejoin = 0;
        EXPECT_TRUE(detourPastTurn(land, {}, path, 0, rejoin).empty());
        EXPECT_EQ(rejoin, 0u);
    }

    TEST(AutoWalkJourney, RejoinsBeyondSeveralUnreachablePointsOnTheSameWall)
    {
        Waterfront world;
        world.mEnd = 2000;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const std::deque<osg::Vec3f> path{ { 0, 50, 80 }, { 0, 500, 80 }, { 0, 760, 80 }, { 0, 1000, 0 } };
        std::size_t rejoin = 0;
        const auto turn = detourPastTurn(dry, {}, path, 0, rejoin);
        ASSERT_FALSE(turn.empty());
        EXPECT_EQ(rejoin, 3u);
        EXPECT_LT((turn.back() - path[rejoin]).length(), 0.001f);
        // Once clear of the wall, use the straight, supported part of
        // the route. There is no need to search this stretch step by step.
        ASSERT_GE(turn.size(), 2u);
        EXPECT_GT((turn.back() - turn[turn.size() - 2]).length(), 4 * dry.mHalf.x());
        osg::Vec3f last;
        for (const auto& point : turn)
        {
            EXPECT_TRUE(dry.connects(last, point));
            last = point;
        }
        dry.mDeepWater = [](const auto& p) { return p.y() > 660 && p.y() < 850; };
        rejoin = 0;
        EXPECT_TRUE(detourPastTurn(dry, {}, path, 0, rejoin).empty());
        EXPECT_EQ(rejoin, 0u);
    }

    TEST(AutoWalkJourney, WaterWalkingAndWadingNeedMoreHeadroomThanSwimming)
    {
        Waterfront world;
        WalkSurface land{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        for (const bool box : { false, true })
        {
            ChannelClearance channel{ 110.f, 6.f, box, false };
            const osg::Vec3f swimmer(0, 0, -90);
            world.mCeiling = 70.f;
            EXPECT_FALSE(channel.blocked(land, swimmer, 20.f));
            EXPECT_TRUE(channel.blocked(land, { 0, 0, -25 }, 20.f));
            // The wader's head fits below this beam, but an actor
            // standing on the water surface would hit it.
            world.mCeiling = 120.f;
            EXPECT_FALSE(channel.blocked(land, { 0, 0, -25 }, 20.f));
            channel.mStanding = true;
            EXPECT_TRUE(channel.blocked(land, { 0, 0, -25 }, 20.f));
            EXPECT_TRUE(channel.blocked(land, swimmer, 20.f));
            channel.mStanding = false;
            world.mCeiling = 38.f;
            EXPECT_TRUE(channel.blocked(land, swimmer, 20.f));
        }
    }

    TEST(AutoWalkJourney, ASpellCanExpireAboveTheBottomOfTheShallows)
    {
        Waterfront world;
        WalkSurface channel{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        channel.mWaterFloor = [](const auto&) { return -120.f; };
        world.mRise = -60.f;
        const osg::Vec3f feet(0, 130, -58);
        const auto bottom = channelOrigin(channel, feet, true);
        ASSERT_TRUE(bottom);
        EXPECT_FLOAT_EQ(bottom->z(), -60.f);
        EXPECT_TRUE(channel.connects(*bottom, { 0, 230, -60 }));
        const auto swim = channelOrigin(channel, feet, false);
        ASSERT_TRUE(swim);
        EXPECT_FLOAT_EQ(swim->z(), -120.f);
        EXPECT_FALSE(channel.connects(*swim, { 0, 230, -60 }));
        world.mRise = -500.f;
        EXPECT_FALSE(channelOrigin(channel, feet, true));
        channel.mWaterFloor = [](const auto&) { return std::nullopt; };
        EXPECT_FALSE(channelOrigin(channel, feet, false));
    }

    TEST(AutoWalkCrossing, AStableFootprintCanStillRestOnTheForecastLedge)
    {
        class Shelf : public Waterfront
        {
        public:
            bool mSliding = false;
            bool mSteep = false;
            bool mGrounded = true;

            bool previewWalk(const MWWorld::ConstPtr&, const osg::Vec3f& start, const osg::Vec3f&,
                const MWPhysics::WalkPreview& preview) const override
            {
                preview.run([&](std::size_t n) {
                    auto p = start;
                    if (mSliding)
                        p.y() += static_cast<float>(n) / 4.f;
                    return MWPhysics::WalkSample{ p, mGrounded, mSteep };
                });
                return true;
            }
        } shelf;
        WalkSurface dry{ shelf, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f forward(0, 1, 0);
        const osg::Vec3f edge(0, 38, 0);
        const auto supported = [&](const osg::Vec3f& feet) { return supportedOnLanding(dry, {}, feet, edge, forward); };
        const osg::Vec3f feet(0, 54, 1);
        EXPECT_TRUE(supported(feet));
        EXPECT_FALSE(supported({ 0, 36, 1 })); // still short of the landing
        EXPECT_FALSE(supported({ 0, 61, 1 })); // off the ledge
        EXPECT_FALSE(supported({ 0, 54, 8 })); // different height
        shelf.mSliding = true;
        EXPECT_FALSE(supported(feet));
        shelf.mSliding = false;
        shelf.mSteep = true;
        EXPECT_FALSE(supported(feet));
        shelf.mSteep = false;
        shelf.mGrounded = false;
        EXPECT_FALSE(supported(feet));
        shelf.mGrounded = true;
        shelf.mEnd = 37;
        EXPECT_FALSE(supported(feet));
        shelf.mEnd = 100;
        shelf.mCeiling = 120;
        EXPECT_FALSE(supported(feet));
        shelf.mCeiling = 200;
        dry.mDeepWater = [](const auto& p) { return p.y() >= 50; };
        EXPECT_FALSE(supported(feet));
    }

    TEST(AutoWalkJourney, ASpellEndingOnAShoalStillRequiresPermissionForTheNextSwim)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f bank(0, 300, 0);
        EXPECT_TRUE(canWalkToBank(dry, {}, bank));
        dry.mDeepWater = [](const auto& p) { return p.y() > 100 && p.y() < 150; };
        EXPECT_FALSE(canWalkToBank(dry, {}, bank));
        dry.mDeepWater = [](const auto&) { return false; };
        world.mRise = 120;
        EXPECT_FALSE(canWalkToBank(dry, {}, bank));
    }

    TEST(AutoWalkJourney, EarlyFootingRequiresAnUnbrokenWalkToTheNextBankPoint)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.y() < -6; } };
        const osg::Vec3f turn(0, -16, -14), next(0, 100, 0);
        ASSERT_TRUE(dry.mDeepWater(turn));
        EXPECT_TRUE(atWalkableBank(dry, {}, turn, &next));
        EXPECT_FALSE(atWalkableBank(dry, {}, { 0, -26, -14 }, &next));
        EXPECT_FALSE(atWalkableBank(dry, {}, turn, &turn));
        dry.mDeepWater = [](const auto& p) { return p.y() > 20 && p.y() < 60; };
        EXPECT_FALSE(atWalkableBank(dry, {}, turn, &next));
        dry.mDeepWater = [](const auto&) { return false; };
        world.mRise = 120;
        EXPECT_FALSE(atWalkableBank(dry, {}, turn, &next));
    }

    TEST(AutoWalkJourney, AShallowExitMustBeOnTheSameWalkableBank)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f pos(0, 0, -18);
        const osg::Vec3f bank(0, 42, 0);
        EXPECT_TRUE(atWalkableBank(dry, pos, bank));
        EXPECT_FALSE(atWalkableBank(dry, pos, { 0, 140, 0 }));
        EXPECT_FALSE(atWalkableBank(dry, pos, { 0, 42, 96 }));
        dry.mDeepWater = [](const auto& p) { return p.y() < 35 && p.y() > 5; };
        EXPECT_FALSE(atWalkableBank(dry, pos, bank));
        dry.mDeepWater = [](const auto&) { return false; };
        world.mPanel = true;
        EXPECT_FALSE(atWalkableBank(dry, { 0, 51, 0 }, { 0, 90, 0 }));
    }

    TEST(AutoWalkJourney, WadingExitCanSpanSeveralSupportedSteps)
    {
        Waterfront world;
        world.mRise = 30;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f pos(0, 0, -22);
        const osg::Vec3f bank(0, 100, 30);
        EXPECT_TRUE(atWalkableBank(dry, pos, bank));
        world.mGapEnd = 95.f;
        EXPECT_FALSE(atWalkableBank(dry, pos, bank));
        world.mGapEnd = 0.f;
        world.mRise = 55.f;
        EXPECT_FALSE(atWalkableBank(dry, pos, { 0, 100, 55 }));
        world.mRise = 30;
        dry.mDeepWater = [](const auto& p) { return p.y() >= 40 && p.y() <= 60; };
        EXPECT_FALSE(atWalkableBank(dry, pos, bank));
    }

    TEST(AutoWalkJourney, HazardBoundsCoverRotatingCornersAndBothEndsOfTheFloorProbe)
    {
        WalkHazardBounds hazards;
        EXPECT_FALSE(hazards.mayTouch({}));
        const osg::Vec3f half(18, 24, 65);
        hazards.include({ -500, 60, 10, 500, 70, 18 }, half);
        EXPECT_TRUE(hazards.mayTouch({ 529, 62, 0 }));
        EXPECT_TRUE(hazards.mayTouch({ -510, 30, -24 }));
        EXPECT_TRUE(hazards.mayTouch({ 0, 100, 80 }));
        EXPECT_FALSE(hazards.mayTouch({ 0, 110, 0 }));
        EXPECT_FALSE(hazards.mayTouch({ 0, 70, 90 }));
        EXPECT_FALSE(hazards.mayTouch({ 0, 70, -35 }));
        hazards.include({ 250, -210, 0, 670, -180, 12 }, half);
        EXPECT_TRUE(hazards.mayTouch({ 500, -210, 0 }));
        EXPECT_FALSE(hazards.mayTouch({ 500, -80, 0 }));
        hazards.include({}, half);
        EXPECT_TRUE(hazards.mayTouch({ 500, -80, 0 }));
    }

    TEST(AutoWalkJourney, LooksForHazardsAlongActualMotionOnlyAsFarAsTheTurn)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const auto danger = [](const osg::Vec3f& p) { return p.x() >= 20 && p.y() >= 32 && p.z() == 0; };
        EXPECT_FALSE(hazardAhead(dry, {}, { 0, 1, 0 }, 80, danger));
        const osg::Vec3f diagonal(0.6f, 0.8f, 0.f);
        EXPECT_FALSE(hazardAhead(dry, {}, diagonal, 32, danger));
        const auto terrain = hazardAhead(dry, {}, diagonal, 66, danger);
        ASSERT_TRUE(terrain);
        EXPECT_FALSE(terrain->mWater);
        dry.mDeepWater = [](const osg::Vec3f& p) { return p.x() > 15; };
        const auto water = hazardAhead(dry, {}, diagonal, 66, danger);
        ASSERT_TRUE(water);
        EXPECT_TRUE(water->mWater);
        EXPECT_LT(water->mPoint.y(), terrain->mPoint.y());
    }

    TEST(AutoWalkJourney, FinishesWithinReachOnlyWithClearSupportedFooting)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 150, 100);
        const auto reachable = [](const auto& p) { return p.y() >= 10.f; };
        const auto step = interactionStep(dry, {}, goal, reachable);
        ASSERT_TRUE(step);
        EXPECT_TRUE(reachable(*step));
        EXPECT_LE(step->length(), 22);
        EXPECT_FALSE(interactionStep(dry, {}, goal, [](const auto&) { return false; }));
        world.mWidth = 19;
        EXPECT_FALSE(interactionStep(dry, {}, goal, reachable));
        world.mWidth = 100;
        dry.mDeepWater = [](const auto& p) { return p.y() > 25.f; };
        EXPECT_FALSE(interactionStep(dry, {}, goal, reachable));
        dry.mDeepWater = [](const auto&) { return false; };
        world.mPanel = true;
        EXPECT_FALSE(interactionStep(dry, { 0, 55, 0 }, goal, reachable));
    }

    TEST(AutoWalkJourney, APointOnASlopeCanBeTooNarrowForASecondTakeoff)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        world.mRise = -80;
        const osg::Vec3f lip(0, 68, 0);
        ASSERT_TRUE(dry.step(lip, lip, true));
        EXPECT_FALSE(dry.canLandFrom(lip, lip));
        world.mRise = -5;
        EXPECT_TRUE(dry.canLandFrom(lip, lip));
    }

    TEST(AutoWalkJourney, ABlockedCentreCanHaveAReachableSideWithFooting)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 140, 50);
        const auto exposed = [](const osg::Vec3f& p) { return p.x() < -10.f && p.y() > 10.f; };
        const auto step = interactionStep(dry, {}, goal, exposed);
        ASSERT_TRUE(step);
        EXPECT_TRUE(exposed(*step));
        EXPECT_LE(step->length(), 22.01f);
        dry.mDeepWater = [](const auto& p) { return p.x() < -24; };
        EXPECT_FALSE(interactionStep(dry, {}, goal, exposed));
        dry.mDeepWater = [](const auto&) { return false; };
        world.mWidth = 30;
        EXPECT_FALSE(interactionStep(dry, {}, goal, exposed));
    }

    TEST(AutoWalkJourney, CorrectsOnlyACaughtFootOverContinuousDryGround)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f next(0, 130, 0);
        EXPECT_FALSE(approachSideStep(dry, {}, next));
        world.mRiser = true;
        const auto side = approachSideStep(dry, {}, next);
        ASSERT_TRUE(side);
        EXPECT_LT(side->x(), 0);
        EXPECT_LE(side->length(), 44);
        EXPECT_TRUE(dry.connects(*side, next));
        world.mWidth = 12;
        EXPECT_FALSE(approachSideStep(dry, {}, next));
        world.mWidth = 200;
        dry.mDeepWater = [](const auto& p) { return p.x() < -10; };
        EXPECT_FALSE(approachSideStep(dry, {}, next));
    }

    TEST(AutoWalkJourney, TakeoffBrakingIncludesShortIntermediateSteps)
    {
        EXPECT_FLOAT_EQ(takeoffInput({}, { { 0, 20, 0 } }, 20, 4), 0.5f);
        EXPECT_FLOAT_EQ(takeoffInput({}, { { 0, 15, 5 }, { 10, 15, 10 } }, 20, 10), 0.5f);
        EXPECT_FLOAT_EQ(takeoffInput({}, { { 0, 80, 5 }, { 0, 15, 10 } }, 20, 10), 1.f);
        EXPECT_FLOAT_EQ(takeoffInput({}, {}, 0, 0), 0.f);
    }

    TEST(AutoWalkJourney, VerifyTheWalkFromTheBankWithoutApprovingIt)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.y() < 60; } };
        bool hazard = false;
        const JourneyGraph graph{ dry, dry, {}, [&](const auto& p) { return hazard && p.y() > 130; },
            [](const auto& p, bool wet) { return !wet && p.y() > 160; }, {} };
        auto drop = std::make_unique<CrossingPlan>();
        drop->mDrop = 450;
        drop->mWater = 120;
        drop->mPath.emplace_back(0.f, 0.f, 0.f);
        Journey route;
        route.push_back({ {}, true, std::move(drop) });
        route.push_back({ { 0, 60, 0 }, false, {} });
        route.push_back({ { 0, 120, 0 }, false, {} });
        route.push_back({ { 0, 180, 0 }, false, {} });
        CrossingPlan plan;
        plan.mGoal = { 0, 180, 0 };
        firstLeg(route, plan);
        ASSERT_EQ(plan.mPath.size(), 2u);
        EXPECT_EQ(plan.mPath.back(), osg::Vec3f(0, 60, 0));
        EXPECT_EQ(plan.mOnwardGuide.size(), 2u);
        EXPECT_TRUE(retraceWalk(graph, plan, plan.mPath.back()));
        hazard = true;
        EXPECT_FALSE(retraceWalk(graph, plan, plan.mPath.back()));
        hazard = false;
        world.mPanel = true;
        EXPECT_FALSE(retraceWalk(graph, plan, plan.mPath.back()));
        world.mPanel = false;
        route.back().mCrossing = std::make_unique<CrossingPlan>();
        CrossingPlan another;
        firstLeg(route, another);
        EXPECT_TRUE(another.mOnwardGuide.empty());
    }

    TEST(AutoWalkJourney, ShoreEntryHasToMatchEvenWhenTheMapFindsAShorterSwim)
    {
        Waterfront world;
        float start = 40.f;
        const WalkSurface dry{ world, { 22, 22, 65 }, [&](const auto& p) { return p.y() >= start && p.y() < 140; } };
        const WalkSurface channel{ world, dry.mHalf, [](const auto&) { return false; } };
        const JourneyGraph graph{ dry, channel, [](const auto& p) { return p.y() >= 140; },
            [](const auto&) { return false; }, [](const auto& p, bool wet) { return !wet && p.y() >= 180; }, {} };
        Journey route;
        route.push_back({ { 0, 20, 0 }, false, {} });
        route.push_back({ { 0, 40, 0 }, true, {} });
        route.push_back({ { 0, 120, 0 }, true, {} });
        route.push_back({ { 0, 140, 0 }, false, {} });
        route.push_back({ { 0, 180, 0 }, false, {} });
        CrossingPlan offered;
        offered.mGoal = { 0, 180, 0 };
        firstLeg(route, offered);
        EXPECT_FLOAT_EQ(offered.mWater, 120.f);
        CrossingPlan fresh;
        fresh.mGoal = offered.mGoal;
        ASSERT_TRUE(retraceCrossing(graph, offered, fresh));
        EXPECT_TRUE(offered.sameCrossing(fresh));
        EXPECT_TRUE(retraceWalk(graph, offered, fresh.mPath.back()));
        start = 60;
        fresh = {};
        EXPECT_FALSE(retraceCrossing(graph, offered, fresh));
        start = 40;
        world.mPanel = true;
        fresh = {};
        EXPECT_FALSE(retraceCrossing(graph, offered, fresh));
    }

    TEST(AutoWalkJourney, RecheckUsesTheActualLandingAndOriginalChannel)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.y() >= 40 && p.y() < 140; } };
        WalkSurface water{ world, dry.mHalf, [](const auto&) { return false; } };
        bool island = false;
        const auto bad = [&](const auto& p) { return island && p.y() >= 90 && p.y() <= 110; };
        const JourneyGraph graph{ dry, water, [](const auto& p) { return p.y() >= 140; }, bad, {}, {} };
        CrossingPlan offered;
        offered.mApproach = { { 0, 20, 0 } };
        offered.mDrop = 450;
        offered.mWater = 124;
        offered.mPath = { { 0, 60, 0 }, { 0, 120, 0 }, { 0, 140, 0 } };
        const auto check = [&](float offset = 0.f) {
            CrossingPlan fresh;
            fresh.mPath = { { offset, 60, 0 } };
            const bool valid = retraceCrossing(graph, offered, fresh);
            if (valid)
            {
                EXPECT_TRUE(fresh.mIndirect);
                EXPECT_EQ(fresh.mApproach, offered.mApproach);
                EXPECT_EQ(fresh.mPath, offered.mPath);
                EXPECT_EQ(fresh.mWater, offered.mWater);
            }
            return valid;
        };
        EXPECT_TRUE(check());
        EXPECT_FALSE(check(5));
        world.mPanel = true;
        EXPECT_FALSE(check());
        world.mPanel = false;
        island = true;
        EXPECT_FALSE(check());
        island = false;
        dry.mDeepWater = [](const auto& p) { return p.y() >= 40 && p.y() < 160; };
        EXPECT_FALSE(check());
        dry.mDeepWater = [](const auto& p) { return p.y() >= 15 && p.y() < 140; };
        EXPECT_FALSE(check());
        dry.mDeepWater = [](const auto&) { return false; };
        EXPECT_FALSE(check());
        offered.mWater = 0;
        offered.mPath.resize(1);
        EXPECT_TRUE(check());
    }

    TEST(AutoWalkJourney, ABlockedWalkCanGoAroundBothActorsFootprints)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 250, 0);
        const WalkOccupant actor{ { -8, 49, 0 }, { 24, 26, 44 } };
        // At contact, even the first sidestep could clip a corner of
        // the other body. Allow backing away on the dry side only.
        dry.mDeepWater = [](const auto& p) { return p.x() < -44; };
        const auto path = stallDetour(dry, {}, goal, 0.f, &actor);
        ASSERT_GT(path.size(), 1);
        EXPECT_EQ(path.back(), goal);
        osg::Vec3f last;
        float offset = 0.f;
        for (const auto& point : path)
        {
            EXPECT_TRUE(dry.connects(last, point));
            EXPECT_TRUE(dry.canLandFrom(point, point));
            EXPECT_GE(point.x(), -22.f);
            offset = std::max(offset, point.x());
            last = point;
        }
        EXPECT_GT(offset, 60.f);
        EXPECT_TRUE(stallDetour(dry, {}, { 0, 90, 0 }, 0.f, &actor).empty());
        world.mWidth = 40;
        EXPECT_TRUE(stallDetour(dry, {}, goal, 0.f, &actor).empty());
        const WalkOccupant above{ { 0, 60, 160 }, actor.mHalf };
        EXPECT_FALSE(stallDetour(dry, {}, goal, 0.f, &above).empty());
    }

    TEST(AutoWalkJourney, TheFirstDryTurnCanBeOccupiedOnTheWayToWater)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.x() < -33; } };
        Crossing state;
        auto& plan = state.mPlan;
        plan.mApproach = { { 0, 60, 0 }, { 0, 150, 0 }, { 0, 300, 0 } };
        const WalkOccupant actor{ { -8, 49, 0 }, { 24, 26, 44 } };
        const auto around = [&] { return approachDetour(dry, state, {}, 0.f, &actor); };
        const auto path = around();
        ASSERT_GT(path.size(), 1);
        EXPECT_EQ(path.back(), plan.mApproach[1]);
        osg::Vec3f previous;
        for (const auto& point : path)
        {
            EXPECT_TRUE(dry.connects(previous, point));
            EXPECT_GE((point - actor.mFeet).length(), 48.f);
            previous = point;
        }
        EXPECT_EQ(plan.mApproach.size(), 3);
        plan.mEffects.mWaterBreathing = { 1, 5 };
        EXPECT_FALSE(around().empty());
        plan.mEffects = {};
        state.mCommitted = true;
        EXPECT_TRUE(around().empty());
        state.mCommitted = false;
        world.mWidth = 30;
        EXPECT_TRUE(around().empty());
        world.mWidth = 1000;
        plan.mApproach.pop_back();
        EXPECT_TRUE(around().empty());
    }

    TEST(AutoWalkJourney, PassesAnActorOnALongApproachAndKeepsTheOriginalBank)
    {
        Waterfront world;
        world.mEnd = 600;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        Crossing state;
        auto& plan = state.mPlan;
        plan.mApproach = { { 0, 410, 0 } };
        plan.mWater = 150;
        const WalkOccupant actor{ { -8, 49, 0 }, { 24, 26, 44 } };
        const auto around = [&] { return approachDetour(dry, state, {}, 0.f, &actor); };
        const auto path = around();
        ASSERT_GT(path.size(), 2);
        EXPECT_EQ(path.back(), plan.mApproach.front());
        EXPECT_FLOAT_EQ(path[path.size() - 2].x(), 0.f);
        EXPECT_GT(path.back().y() - path[path.size() - 2].y(), 4 * dry.mHalf.x());
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
        plan.mDrop = 180;
        EXPECT_TRUE(around().empty());
        plan.mDrop = 0;
        dry.mDeepWater = [](const auto& p) { return p.y() > 210 && p.y() < 250; };
        EXPECT_TRUE(around().empty());
        plan.mApproach.front().y() = 110;
        EXPECT_TRUE(around().empty());
    }

    TEST(AutoWalkJourney, AStalledWadingExitCanOnlyDetourOnFootToTheApprovedBank)
    {
        Waterfront world;
        world.mPanel = true;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        Crossing state;
        auto& plan = state.mPlan;
        plan.mWater = 1000;
        plan.mPath = { { 0, 60, 0 }, { 0, 180, 0 } };
        EXPECT_TRUE(bankDetour(dry, state, {}, 0.f).empty());
        state.mCommitted = true;
        const auto around = bankDetour(dry, state, {}, 0.f);
        ASSERT_GT(around.size(), 1);
        EXPECT_EQ(around.back(), plan.mPath.back());
        osg::Vec3f feet;
        for (const auto& p : around)
        {
            EXPECT_TRUE(dry.connects(feet, p));
            feet = p;
        }
        state.mAdjustedBank = true;
        EXPECT_TRUE(bankDetour(dry, state, {}, 0.f).empty());
        state.mAdjustedBank = false;
        plan.mDepth = 80;
        EXPECT_TRUE(bankDetour(dry, state, {}, 0.f).empty());
        plan.mDepth = 0;
        plan.mEffects.mWaterWalking = { 10, 5 };
        EXPECT_TRUE(bankDetour(dry, state, {}, 0.f).empty());
        plan.mEffects = {};
        dry.mDeepWater = [](const auto& p) { return p.y() > 25.f && p.y() < 130.f; };
        EXPECT_TRUE(bankDetour(dry, state, {}, 0.f).empty());
    }

    class WaterfrontRamp : public Waterfront
    {
    public:
        float mGrade = 1.f;
        float mCrossGrade = 0.f;
        bool mStopShort = false;

        MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
            const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
        {
            const float floor = -from.y() * mGrade - from.x() * mCrossGrade;
            if (floor > from.z() || floor < to.z() || (mStopShort && from.y() < -33.f))
                return {};
            osg::Vec3f normal(mCrossGrade, mGrade, 1);
            normal.normalize();
            return { true, { from.x(), from.y(), floor }, normal, {} };
        }
    };

    TEST(AutoWalkJourney, WalksPastAnActorWellBeforeTheRunUpToADrop)
    {
        WaterfrontRamp world;
        world.mGrade = 0.125f;
        WalkSurface dry{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        Crossing state;
        auto& plan = state.mPlan;
        plan.mApproach = { { 0, 800, -100 }, { 40, 1000, -125 }, { 50, 1120, -140 } };
        plan.mDrop = 630;
        const WalkOccupant actor{ { -10, 70, -9 }, { 30, 30, 55 } };
        const auto around = [&] { return approachDetour(dry, state, {}, 0.f, &actor); };
        const auto path = around();
        ASSERT_GT(path.size(), 2);
        EXPECT_EQ(path.back(), plan.mApproach.front());
        const auto& back = path[path.size() - 2];
        EXPECT_GT(back.y(), actor.mFeet.y() + 2 * dry.mHalf.y());
        EXPECT_LT(back.y(), 0.5f * path.back().y());
        EXPECT_FLOAT_EQ(back.x(), 0.f);
        EXPECT_TRUE(dry.connects(back, path.back()));
        // The entire span after the local detour still needs checking.
        dry.mDeepWater = [](const auto& p) { return p.y() > 460 && p.y() < 520; };
        EXPECT_TRUE(around().empty());
        dry.mDeepWater = [](const auto&) { return false; };
        plan.mEffects.mSlowFall = { 10, 30 };
        EXPECT_EQ(around(), path);
        plan.mEffects = {};
        plan.mApproach.pop_back();
        EXPECT_TRUE(around().empty());
    }

    TEST(AutoWalkJourney, RejoinsTheSameRampBelowAnActorBeforeWading)
    {
        WaterfrontRamp world;
        world.mGrade = 0.5f;
        WalkSurface dry{ world, { 29, 29, 66 }, [](const auto& p) { return p.y() > 502.f; } };
        Crossing state;
        auto& plan = state.mPlan;
        plan.mApproach = { { 0, 500, -250 } };
        plan.mWater = 575;
        const WalkOccupant actor{ { -18, 60, 2 }, { 27, 24, 55 } };
        auto path = approachDetour(dry, state, {}, 0.f, &actor);
        ASSERT_GT(path.size(), 2);
        EXPECT_EQ(path.back(), plan.mApproach.front());
        path.pop_back();
        EXPECT_GE(path.back().y(), 4 * dry.mHalf.y());
        EXPECT_LT(path.back().z(), -dry.mHalf.z());
        EXPECT_TRUE(canWalkToBank(dry, path.back(), plan.mApproach.front()));
        world.mGrade = 1.4f;
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f, &actor).empty());
    }

    TEST(AutoWalkJourney, ShallowEndpointsDoNotAuthorizeSwimmingBetweenThem)
    {
        WaterfrontRamp world;
        world.mGrade = 0.25f;
        const WalkSurface dry{ world, { 22, 22, 65 },
            [](const auto& p) { return p.z() < -60.f && p.y() < 350.f && std::abs(p.x()) < 15.f; } };
        const osg::Vec3f end(0, 400, -100);
        ASSERT_FALSE(dry.mDeepWater({}));
        ASSERT_FALSE(dry.mDeepWater(end));
        EXPECT_EQ(dry.blockedStep({}, end, false), WalkSurface::StepFailure::Water);
        EXPECT_FALSE(dry.follow({}, end));
        EXPECT_FALSE(dry.connects({}, end));
        const auto detour
            = dry.detour({}, end, [&](const auto& p) { return (end - p).length() < 44.f && dry.connects(p, end); });
        ASSERT_FALSE(detour.empty());
        auto previous = osg::Vec3f();
        for (const auto& point : detour)
        {
            EXPECT_TRUE(dry.connects(previous, point));
            previous = point;
        }
        EXPECT_TRUE(dry.connects(previous, end));
    }

    TEST(AutoWalkJourney, UphillExitFitsBetweenDeepWaterAndTheBlockedApproach)
    {
        WaterfrontRamp world;
        world.mGrade = -0.25f;
        const WalkSurface dry{ world, { 22, 22, 65 },
            [](const auto& p) { return p.y() < 0.f || std::abs(p.x()) > 52.f; } };
        Crossing state;
        state.mCommitted = true;
        state.mPlan.mWater = 1000.f;
        state.mPlan.mPath = { { 0, 60, 15 }, { 0, 180, 45 } };
        // There is room for a sidestep on the bank, but the wider
        // turn for repeated stalls on land would re-enter deep water.
        const auto around = bankDetour(dry, state, {}, 0.f);
        ASSERT_GT(around.size(), 1);
        EXPECT_LT((around.back() - state.mPlan.mPath.back()).length(), 0.001f);
        EXPECT_TRUE(std::any_of(around.begin(), around.end(), [](const auto& p) { return std::abs(p.x()) >= 33.f; }));
        for (const auto& point : around)
            EXPECT_FALSE(dry.mDeepWater(point));
        auto narrow = dry;
        narrow.mDeepWater = [](const auto& p) { return p.y() < 0.f || std::abs(p.x()) > 30.f; };
        EXPECT_TRUE(bankDetour(narrow, state, {}, 0.f).empty());
    }

    TEST(AutoWalkJourney, CanClimbDiagonallyFromTheWaterlineWithoutSwimmingAgain)
    {
        WaterfrontRamp world;
        world.mGrade = -0.8f;
        world.mCrossGrade = -0.4f;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.z() < 8.f; } };
        Crossing state;
        state.mCommitted = true;
        auto& plan = state.mPlan;
        plan.mWater = 1000;
        plan.mPath = { { 80, 160, 160 } };
        // The leading edge of the body has found support before the
        // centre ray reaches wading depth. Sideways would mean swimming.
        const osg::Vec3f pos(0, 0, 15.f);
        const float yaw = std::atan2(1.f, 2.f);
        ASSERT_TRUE(stallDetour(dry, pos, plan.mPath.back(), yaw).empty());
        const auto around = bankDetour(dry, state, pos, yaw);
        ASSERT_GT(around.size(), 1);
        EXPECT_GT(around.front().z(), pos.z());
        EXPECT_GT(std::abs(around.front().x() * std::cos(yaw) - around.front().y() * std::sin(yaw)), 33.f);
        EXPECT_EQ(around.back(), plan.mPath.back());
        auto feet = pos;
        for (const auto& point : around)
        {
            EXPECT_TRUE(dry.connects(feet, point));
            feet = point;
        }
        plan.mEffects.mSlowFall = { 1, 3 };
        EXPECT_EQ(bankDetour(dry, state, pos, yaw), around);
        plan.mEffects.mWaterWalking = { 1, 3 };
        EXPECT_TRUE(bankDetour(dry, state, pos, yaw).empty());
        plan.mEffects = {};
        dry.mDeepWater = [](const auto& p) { return p.z() < 8.f || (p.y() > 84.f && p.y() < 116.f); };
        EXPECT_TRUE(bankDetour(dry, state, pos, yaw).empty());
    }

    TEST(AutoWalkJourney, AStallAtARiserKeepsTheBlockedFootprintOffTheDetour)
    {
        Waterfront world;
        world.mRise = 28;
        WalkSurface dry{ world, { 16, 16, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f start(0, 79, 0);
        const osg::Vec3f goal(0, 279, 28);
        ASSERT_TRUE(dry.connects(start, goal));
        const auto around = stallDetour(dry, start, goal, 0.f);
        ASSERT_FALSE(around.empty());
        EXPECT_EQ(around.back(), goal);
        EXPECT_TRUE(std::any_of(around.begin(), around.end(), [](const auto& p) { return std::abs(p.x()) >= 24.f; }));
        world.mWidth = 19;
        ASSERT_TRUE(dry.connects(start, goal));
        EXPECT_TRUE(stallDetour(dry, start, goal, 0.f).empty());
    }

    TEST(AutoWalkJourney, RepeatedStallCanReplaceCloseTurnsWithAWalkToTheNextLeg)
    {
        Waterfront world;
        world.mRise = -30.f;
        world.mEnd = 1600.f;
        WalkSurface dry{ world, { 29, 28, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f pos(0, 76, 0);
        const std::deque<osg::Vec3f> path{ { 0, 102, -30 }, { 0, 150, -30 }, { 0, 780, -30 }, { 0, 990, -30 } };
        EXPECT_TRUE(stallDetour(dry, pos, path.front(), 0.f).empty());
        const auto rejoin = stallRejoin(path, pos, dry.mHalf, 0.f);
        ASSERT_EQ(rejoin, 2u);
        const auto around = stallDetour(dry, pos, path[rejoin], 0.f);
        ASSERT_GT(around.size(), 1u);
        EXPECT_EQ(around.back(), path[rejoin]);
        EXPECT_TRUE(std::any_of(around.begin(), around.end(), [](const auto& p) { return std::abs(p.x()) >= 43.f; }));
        // A different facing leaves the second corner outside contact.
        EXPECT_EQ(stallRejoin(path, pos, dry.mHalf, 1.57f), 1u);
        EXPECT_EQ(stallRejoin({ path.front() }, pos, dry.mHalf, 0.f), 0u);
        dry.mDeepWater = [](const auto& p) { return p.y() >= 420 && p.y() <= 490; };
        EXPECT_TRUE(stallDetour(dry, pos, path[rejoin], 0.f).empty());
        dry.mDeepWater = [](const auto&) { return false; };
        world.mWidth = 28;
        EXPECT_TRUE(stallDetour(dry, pos, path[rejoin], 0.f).empty());
    }

    TEST(AutoWalkJourney, RetriedCornerKeepsRoomToTurnAndChecksTheWalkBack)
    {
        Waterfront world;
        const osg::Vec3f goal(0, 200, 0);
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        ASSERT_TRUE(dry.connects({}, goal));
        const auto direct = cornerDetour(dry, {}, goal, false, std::nullopt);
        ASSERT_FALSE(direct.empty());
        EXPECT_FLOAT_EQ(direct.front().x(), 0.f);
        const auto retry = cornerDetour(dry, {}, goal, false, 0.f);
        ASSERT_FALSE(retry.empty());
        EXPECT_TRUE(std::any_of(
            retry.begin(), retry.end(), [](const auto& p) { return std::abs(p.x()) >= 2 * std::hypot(22.f, 22.f); }));
        EXPECT_TRUE(dry.connects(retry.back(), goal));
        EXPECT_TRUE(dry.connects({}, goal));
        world.mWidth = 48;
        EXPECT_TRUE(cornerDetour(dry, {}, goal, false, 0.f).empty());
        world.mWidth = 200;
        WalkSurface wet = dry;
        wet.mDeepWater = [](const auto& p) { return p.y() >= 120.f && p.y() <= 180.f; };
        EXPECT_TRUE(cornerDetour(wet, {}, goal, true, 0.f).empty());
    }

    TEST(AutoWalkJourney, AStallCanRejoinADistantWaypointOnAContinuousSlope)
    {
        Waterfront world;
        world.mEnd = 3000;
        world.mPanel = true;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 1800, 0);
        const auto around = stallDetour(dry, {}, goal, 0.f);
        ASSERT_GT(around.size(), 1);
        EXPECT_EQ(around.back(), goal);
        dry.mDeepWater = [](const auto& p) { return p.y() > 900.f && p.y() < 1300.f; };
        EXPECT_TRUE(stallDetour(dry, {}, goal, 0.f).empty());
    }

    TEST(AutoWalkJourney, RejoinsTheSameClimbAcrossANarrowBendBeforeADrop)
    {
        WaterfrontRamp world;
        world.mGrade = -0.75f;
        auto wet = [](const osg::Vec3f& p) {
            // The higher shelf opens to the left only. A body-width
            // turn cannot fit at the pinch point farther up the ramp.
            return p.x() > 10.f || p.x() < (p.y() > 30.f ? -28.f : -36.f);
        };
        WalkSurface dry{ world, { 22, 22, 65 }, wet };
        Crossing state;
        auto& plan = state.mPlan;
        plan.mApproach = { { 0, 120, 90 }, { 0, 160, 120 }, { 0, 240, 180 } };
        plan.mDrop = 180;
        ASSERT_TRUE(stallDetour(dry, {}, plan.mApproach.front(), 0.f).empty());
        const auto path = approachDetour(dry, state, {}, 0.f);
        ASSERT_EQ(path.size(), 2);
        EXPECT_LT(path.front().x(), -dry.mHalf.x());
        EXPECT_EQ(path.back(), plan.mApproach.front());
        EXPECT_TRUE(dry.connects({}, path.front()));
        EXPECT_TRUE(dry.connects(path.front(), path.back()));

        plan.mEffects.mJump = { 10, 5 };
        EXPECT_EQ(approachDetour(dry, state, {}, 0.f), path);
        plan.mEffects = {};
        state.mCommitted = true;
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
        state.mCommitted = false;
        dry.mDeepWater = [&](const auto& p) { return wet(p) || (p.x() < -5.f && p.y() > 50.f); };
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
    }

    TEST(AutoWalkJourney, AStalledApproachCanWalkAroundAnObstacleBeforeTheRunUp)
    {
        Waterfront world;
        world.mPanel = true;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        Crossing state;
        auto& plan = state.mPlan;
        plan.mApproach = { { 0, 180, 0 }, { 0, 240, 0 }, { 0, 340, 0 } };
        plan.mDrop = 200;
        EXPECT_FALSE(dry.connects({}, plan.mApproach.front()));
        const auto path = approachDetour(dry, state, {}, 0.f);
        ASSERT_GT(path.size(), 1);
        EXPECT_EQ(path.back(), plan.mApproach.front());
        osg::Vec3f last;
        for (const auto& point : path)
        {
            EXPECT_TRUE(dry.connects(last, point));
            last = point;
        }
        state.mDetouredAt = remainingWalkDistance({}, plan.mApproach);
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
        state.mDetouredAt += 2 * dry.mHalf.x();
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
        state.mDetouredAt += 5 * dry.mHalf.x();
        EXPECT_FALSE(approachDetour(dry, state, {}, 0.f).empty());
        state.mCommitted = true;
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
        state.mCommitted = false;
        plan.mEffects.mSlowFall = { 30, 2 };
        EXPECT_EQ(approachDetour(dry, state, {}, 0.f), path);
        plan.mEffects = {};
        dry.mDeepWater = [](const auto& p) { return p.x() > 20; };
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
    }

    TEST(AutoWalkJourney, ACloseTurnOnAnApproachRequiresDrySupportToTheFollowingPoint)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        Crossing state;
        auto& points = state.mPlan.mApproach;
        points = { { 0, 35, 0 }, { 40, 100, 0 }, { 50, 180, 0 } };
        const auto path = approachDetour(dry, state, {}, 0.f);
        ASSERT_EQ(path.size(), 1);
        EXPECT_EQ(path.front(), points[1]);
        world.mGapEnd = 95.f;
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
        world.mGapEnd = 0.f;
        state.mPlan.mGap = 60;
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
        state.mPlan.mGap = 0;
        points.pop_back();
        EXPECT_TRUE(approachDetour(dry, state, {}, 0.f).empty());
    }

    TEST(AutoWalkJourney, ShortStallCorrectionMustRejoinTheSameDryTurn)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f corner(0, 40, 0);
        EXPECT_FALSE(approachSideStep(dry, {}, corner));
        const auto shift = approachSideStep(dry, {}, corner, 1.f);
        ASSERT_TRUE(shift);
        EXPECT_GT(shift->x(), 0);
        EXPECT_LT(shift->length(), 44);
        EXPECT_TRUE(dry.connects({}, *shift));
        EXPECT_TRUE(dry.connects(*shift, corner));
        const osg::Vec3f lip(0, 14, 0);
        EXPECT_FALSE(approachSideStep(dry, {}, lip));
        EXPECT_FALSE(approachSideStep(dry, {}, {}, 1.f));
        const auto beside = approachSideStep(dry, {}, lip, 1.f);
        ASSERT_TRUE(beside);
        EXPECT_TRUE(dry.connects({}, *beside));
        EXPECT_TRUE(dry.connects(*beside, lip));
        EXPECT_FALSE(approachSideStep(dry, {}, { 0, 105, 0 }, 1.f));
        EXPECT_FALSE(approachSideStep(dry, {}, { 0, 40, 60 }, 1.f));
        dry.mDeepWater = [](const auto& p) { return p.x() > 10; };
        const auto other = approachSideStep(dry, {}, corner, 1.f);
        ASSERT_TRUE(other);
        EXPECT_LT(other->x(), 0);
        // The channel is narrower at the turn. Back up into the wider
        // area only if the diagonal to the original corner also fits.
        dry.mDeepWater = [](const auto& p) { return p.y() > -20 && std::abs(p.x()) > 19; };
        const auto back = approachSideStep(dry, {}, corner, 1.f);
        ASSERT_TRUE(back);
        EXPECT_LT(back->y(), -20);
        EXPECT_TRUE(dry.connects({}, *back));
        EXPECT_TRUE(dry.connects(*back, corner));
        dry.mDeepWater = [](const auto& p) { return p.y() > 15; };
        EXPECT_FALSE(approachSideStep(dry, {}, corner, 1.f));
        dry.mDeepWater = [](const auto&) { return false; };
        world.mWidth = 12;
        EXPECT_FALSE(approachSideStep(dry, {}, corner, 1.f));
    }

    TEST(AutoWalkJourney, ChecksTheLandingColumnAndTheWholeFootprint)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f lip(0, 0, 500);
        const osg::Vec3f landing(0, 80, 0);
        EXPECT_TRUE(dry.canLandFrom(lip, landing));
        world.mPanel = true;
        EXPECT_FALSE(dry.canLandFrom(lip, landing));
        world.mPanel = false;
        world.mWidth = 19;
        EXPECT_FALSE(dry.canLandFrom(lip, landing));
        world.mWidth = 40;
        world.mGapEnd = 64;
        EXPECT_FALSE(dry.canLandFrom(lip, landing));
    }

    TEST(AutoWalkJourney, AStallDescribesOnlyTheCurrentLeg)
    {
        Crossing state;
        auto& plan = state.mPlan;
        plan.mDrop = 450;
        plan.mWater = 1000;
        plan.mDepth = 200;
        plan.mPath.resize(3);
        EXPECT_STREQ(walkFailureKey(state.stallReason()), "AutoWalkApproachStalled");
        state.mCommitted = true;
        EXPECT_STREQ(walkFailureKey(state.stallReason()), "AutoWalkStalled");
        plan.mPath.pop_front();
        plan.mDrop = 0;
        EXPECT_STREQ(walkFailureKey(state.stallReason()), "AutoWalkWaterStalled");
        plan.mPath.pop_front();
        EXPECT_STREQ(walkFailureKey(state.stallReason()), "AutoWalkDiveStalled");
    }

    TEST(AutoWalkJourney, StandingJumpsAndLandingsNeedMoreThanOneStillFrame)
    {
        Crossing state;
        EXPECT_FALSE(state.settled({}, 0.2f));
        EXPECT_FALSE(state.settled({ 0, 2, 0 }, 0.05f));
        EXPECT_FALSE(state.settled({}, 0.15f));
        EXPECT_TRUE(state.settled({}, 0.1f));
        EXPECT_EQ(state.mRestTime, 0.f);
        EXPECT_EQ(state.mStall, 0.f);
        EXPECT_FALSE(state.settled({}, 0.2f));
        EXPECT_STREQ(walkFailureKey(WalkBlockage::Type::MissedLedge), "AutoWalkMissedLedge");
    }

    TEST(AutoWalkJourney, DescentApprovalIncludesOnlyThePlannedWaterEntry)
    {
        Crossing state;
        state.mTakeoff = { 0, 0, 3500 };
        state.mPlan.mPath.emplace_back(100.f, 0.f, -120.f);
        state.mPlan.mDrop = 3500;
        state.mPlan.mWater = 1000;
        EXPECT_FALSE(state.withinDescent({ 0, 0, 3400 }, 29));
        state.mCommitted = true;
        EXPECT_TRUE(state.withinDescent({ 98, 0, -119 }, 29));
        EXPECT_FALSE(state.withinDescent({ 150, 0, -110 }, 29));
        EXPECT_FALSE(state.withinDescent({ 60, 75, 1200 }, 29));
        EXPECT_FALSE(state.withinDescent({ 100, 0, -300 }, 29));
        state.mPlan.mWater = 0;
        EXPECT_FALSE(state.withinDescent({ 100, 0, -119 }, 29));
        state.mPlan.mDrop = 0;
        EXPECT_FALSE(state.withinDescent({ 50, 0, 3400 }, 29));
    }

    TEST(AutoWalkJourney, MeasuresTakeoffOnTheActualGroundBehindALip)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f lip(0, 60, 0), edge(0, 93, 0);
        world.mRise = 24;
        const auto high = takeoffFooting(dry, edge, lip);
        ASSERT_TRUE(high);
        EXPECT_FLOAT_EQ(high->z(), 24.f);
        world.mRise = -20;
        const auto low = takeoffFooting(dry, edge, lip);
        ASSERT_TRUE(low);
        EXPECT_FLOAT_EQ(low->z(), -20.f);
        world.mRise = 128;
        EXPECT_FALSE(takeoffFooting(dry, edge, lip));
        world.mRise = 0;
        world.mPanel = true;
        EXPECT_FALSE(takeoffFooting(dry, edge, lip));
        world.mPanel = false;
        world.mGapEnd = 118;
        EXPECT_FALSE(takeoffFooting(dry, edge, lip));
    }

    TEST(AutoWalkJourney, MeasuresUphillCornerOfSteepTakeoff)
    {
        WaterfrontRamp world;
        WalkSurface surface{ world, { 24, 32, 65 }, [](const auto&) { return false; } };
        EXPECT_FLOAT_EQ(takeoffRise(surface, {}), 41.f);
        world.mStopShort = true;
        EXPECT_FLOAT_EQ(takeoffRise(surface, {}), 0.f);
        world.mStopShort = false;
        world.mGrade = 2.f;
        EXPECT_FLOAT_EQ(takeoffRise(surface, {}), 0.f);
        world.mGrade = 0.f;
        EXPECT_FLOAT_EQ(takeoffRise(surface, {}), 0.f);
    }

    TEST(AutoWalkJourney, DeepWaterBelowAnOverhangingPlatformIsNotAClearLanding)
    {
        Waterfront world;
        const WalkSurface surface{ world, { 22, 22, 65 }, [](const auto&) { return true; } };
        const osg::Vec3f lip(0, 0, 3500);
        const osg::Vec3f entry(0, 80, -120);
        EXPECT_TRUE(clearWaterLanding(surface, lip, entry));
        world.mPanel = true;
        EXPECT_FALSE(clearWaterLanding(surface, lip, entry));
        EXPECT_FALSE(clearWaterLanding(surface, lip, entry + osg::Vec3f(39, 0, 0)));
        EXPECT_TRUE(clearWaterLanding(surface, lip, entry + osg::Vec3f(53, 0, 0)));
    }

    TEST(AutoWalkJourney, ChecksForANewContactOnTheSameSlope)
    {
        std::deque<osg::Vec3f> recent;
        EXPECT_FALSE(shiftedStall(recent, 29));
        recordStall(recent, {}, 29, 6);
        EXPECT_FALSE(shiftedStall(recent, 29));
        recordStall(recent, { 51, 49, 23 }, 29, 6);
        EXPECT_TRUE(shiftedStall(recent, 29));
        recordStall(recent, { 51, 107, 24 }, 29, 6);
        EXPECT_FALSE(shiftedStall(recent, 29));
        recordStall(recent, { 51, 172, -32 }, 29, 6);
        EXPECT_FALSE(shiftedStall(recent, 29));
    }

    TEST(AutoWalkJourney, DetectsRepeatedStallsAfterSlidingBackToTheSameSpot)
    {
        std::deque<osg::Vec3f> recent;
        for (int i = 0; i < 6; ++i)
        {
            EXPECT_EQ(recordStall(recent, { 3.f * i, 5.f, 7.f }, 24, 6), i);
            EXPECT_EQ(recordStall(recent, { 15.f, 190.f, 85.f }, 24, 6), i);
        }
        EXPECT_EQ(recordStall(recent, { 4.f, 8.f, 6.f }, 24, 6), 6u);
        EXPECT_EQ(recordStall(recent, { 4.f, 8.f, 49.f }, 24, 6), 0u);
        for (int i = 0; i < 14; ++i)
            EXPECT_EQ(recordStall(recent, { 8.f, 9.f, 100.f + 36 * i }, 24, 6), 0u);
        EXPECT_EQ(recent.size(), 12);
        EXPECT_EQ(recordStall(recent, { 4.f, 8.f, 6.f }, 24, 6), 0u);
    }

    TEST(AutoWalkJourney, DeckSeamsRequireDrySupportAcrossTheWholeFootprint)
    {
        Waterfront world;
        world.mGapEnd = 64.f;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 140, 0);
        const std::deque<osg::Vec3f> across{ goal };
        bool hazard = false;
        bool bank = true;
        const JourneyGraph graph{ dry, dry, [&](const auto&) { return bank; },
            [&](const auto& p) { return hazard && std::abs(p.y() - 60) < 1.f; },
            [&](const auto& p, bool) { return (p - goal).length() < 1.f; }, {}, { &across } };
        const auto connected = [&](bool mixed) {
            JourneyStats stats;
            const auto path = findJourney(graph, {}, goal, !mixed, 0, stats);
            EXPECT_EQ(stats.mExpanded, 0u);
            EXPECT_EQ(stats.mLaunches, 0u);
            EXPECT_EQ(stats.mSeams, path.empty() ? 0u : 1u);
            return !path.empty();
        };
        EXPECT_TRUE(connected(false));
        EXPECT_TRUE(connected(true));
        bank = false;
        EXPECT_FALSE(connected(true));
        bank = true;
        hazard = true;
        EXPECT_FALSE(connected(true));
        hazard = false;
        world.mWidth = 12.f;
        EXPECT_FALSE(connected(true));
        world.mWidth = 100.f;
        world.mGapEnd = 80.f;
        EXPECT_FALSE(connected(false));
        EXPECT_FALSE(connected(true));
    }

    TEST(AutoWalkJourney, AShortRiserNeedsSupportAndClearanceAllTheWayAcross)
    {
        class Riser : public Waterfront
        {
        public:
            bool mMissing = false;
            bool mSideSlope = false;

            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
            {
                const float along = std::clamp((from.y() - 6.f) / 12.f, 0.f, 1.f);
                if (mMissing && along == 0.5f)
                    return {};
                const float height = along * mRise;
                osg::Vec3f normal(0, 0, 1);
                if (along > 0.f && along < 1.f)
                {
                    normal[mSideSlope ? 0 : 1] = -mRise / 12.f;
                    normal.normalize();
                }
                return { from.z() >= height && to.z() <= height, { from.x(), from.y(), height }, normal, {} };
            }
        } world;
        world.mRise = 24;
        bool hazard = false;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 300, 24);
        const std::deque<osg::Vec3f> guide{ { 0, 24, 24 }, goal };
        const JourneyGraph graph{ dry, dry, {}, [&](const auto& p) { return hazard && p.y() == 12; },
            [&](const auto& p, bool) { return p == goal; }, {}, { &guide } };
        const auto connected = [&] {
            JourneyStats stats;
            const auto path = findJourney(graph, {}, goal, true, 1, stats);
            return !path.empty() && stats.mRisers == 1;
        };
        EXPECT_TRUE(connected());
        hazard = true;
        EXPECT_FALSE(connected());
        hazard = false;
        world.mMissing = true;
        EXPECT_FALSE(connected());
        world.mMissing = false;
        world.mSideSlope = true;
        EXPECT_FALSE(connected());
        world.mSideSlope = false;
        world.mRise = 42;
        EXPECT_FALSE(connected());
    }

    TEST(AutoWalkJourney, ASlopeNeedsFootingBeyondTheCentreLine)
    {
        class Hillside : public Waterfront
        {
        public:
            float mStrip = 6.f;

            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
            {
                // A 45 degree traverse pinched between two steeper faces.
                const float x = from.x();
                const float edge = x - std::clamp(x, -mStrip, mStrip);
                const float height = -x - 0.125f * edge;
                osg::Vec3f normal(edge == 0.f ? 1.f : 1.125f, 0, 1);
                normal.normalize();
                return { from.z() >= height && to.z() <= height, { x, from.y(), height }, normal, {} };
            }
        } hill;
        const WalkSurface dry{ hill, { 26, 26, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 300, 0);
        const JourneyGraph graph{ dry, dry, {}, [](const auto&) { return false; },
            [&](const osg::Vec3f& p, bool) { return (p - goal).length() < 24; }, {} };
        JourneyStats narrow;
        EXPECT_TRUE(dry.connects({}, goal, false));
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 96, narrow).empty());
        EXPECT_GT(narrow.mTooSteep, 0u);

        hill.mStrip = 50.f;
        JourneyStats broad;
        EXPECT_TRUE(dry.connects({}, goal));
        EXPECT_FALSE(findJourney(graph, {}, goal, true, 96, broad).empty());
    }

    TEST(AutoWalkJourney, WalkCanStartAwayFromTheGoalAndNeverInvokesALaunch)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 360, 0);
        const auto hazard = [](const osg::Vec3f& p) {
            // A U-shaped field open to the south. The target is to the north.
            return std::abs(p.x()) < 220 && p.y() >= -100 && p.y() <= 150 && (p.y() > 80 || std::abs(p.x()) > 160);
        };
        JourneyGraph graph{ dry, dry, {}, hazard,
            [&](const osg::Vec3f& p, bool wet) { return !wet && (goal - p).length() < 24; }, {} };
        JourneyStats stats;
        auto path = findJourney(graph, {}, goal, true, 512, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_GT(stats.mHazards, 0u);
        EXPECT_TRUE(std::any_of(path.begin(), path.end(), [](const auto& step) { return step.mPoint.y() < -100; }));
        CrossingPlan plan;
        firstLeg(path, plan);
        EXPECT_EQ(plan.mApproach.size(), path.size());
        EXPECT_TRUE(plan.mPath.empty());
        EXPECT_TRUE(graph.mReached(plan.mApproach.back(), false));
    }

    TEST(AutoWalkJourney, CountsTheWalkAroundABlockedTurnOnceWhenReportingRemainingDistance)
    {
        const std::deque<osg::Vec3f> around{ { 30, 0, 0 }, { 30, 40, 0 }, { 0, 40, 0 } };
        const osg::Vec3f goal(0, 80, 0);
        EXPECT_FLOAT_EQ(remainingWalkDistance({}, around, { goal }), 140.f);
        EXPECT_FLOAT_EQ(remainingWalkDistance({}, around, { around.back(), goal }), 140.f);
        EXPECT_FLOAT_EQ(remainingWalkDistance({}, around, {}), 100.f);
        EXPECT_FLOAT_EQ(remainingWalkDistance({}, {}, { goal }), 80.f);
    }

    TEST(AutoWalkJourney, RecognisesBeingPinnedBeforeTheFirstRecoveryTurn)
    {
        EXPECT_TRUE(pinnedOnWalk(0.5f, 0.f, 0.f));
        EXPECT_TRUE(pinnedOnWalk(0.f, 0.86f, 1.7f)); // knocked from side to side
        EXPECT_FALSE(pinnedOnWalk(0.49f, 0.4f, 1.7f)); // still advancing
        EXPECT_FALSE(pinnedOnWalk(0.f, 1.2f, 0.1f)); // moved out of the area
        EXPECT_FALSE(pinnedOnWalk(0.f, 0.f, 0.f));
    }

    TEST(AutoWalkJourney, WarnOnlyAboutSubstantialDetoursRelativeToTheDestination)
    {
        constexpr float cell = Constants::CellSizeInUnits;
        EXPECT_FALSE(longWalkDetour(100.f, 300.f));
        EXPECT_FALSE(longWalkDetour(cell, cell + 200.f));
        EXPECT_FALSE(longWalkDetour(0.5f * cell + 1.f, cell));
        EXPECT_TRUE(longWalkDetour(0.5f * cell, cell));
        const auto route = remainingWalkDistance({}, { { 0, -cell, 0 }, { cell, -cell, 0 }, { cell, 0, 0 } });
        EXPECT_TRUE(longWalkDetour(cell, route));
    }

    TEST(AutoWalkJourney, ProgressAlongADetourCanLeadAwayFromTheGoal)
    {
        const osg::Vec3f start(0, 0, 0), goal(0, 0, 600);
        const auto shortLeg = remainingWalkDistance(start, { { 0, 120, 0 } });
        const std::deque<osg::Vec3f> climb{ { 0, 4000, 0 }, { 0, 4000, 600 }, goal };
        const osg::Vec3f along(0, 3500, 0);
        const auto remaining = remainingWalkDistance(along, climb);
        EXPECT_GT((goal - along).length(), (goal - start).length());
        EXPECT_GT(remaining, shortLeg);
        EXPECT_FLOAT_EQ(remainingWalkDistance(start, climb) - remaining, 3500.f);
        EXPECT_FLOAT_EQ(remainingWalkDistance(climb.front(), { climb[1], goal }), 4600.f);
        EXPECT_FLOAT_EQ(remainingWalkDistance(goal, {}), 0.f);
        EXPECT_STREQ(walkFailureKey(WalkBlockage::Type::StepJump), "AutoWalkStepJump");
        EXPECT_STREQ(walkFailureKey(WalkBlockage::Type::RepeatedStall), "AutoWalkRepeatedStall");
        EXPECT_STREQ(walkFailureKey(WalkBlockage::Type::NoProgress), "AutoWalkNoProgress");
    }

    TEST(AutoWalkJourney, MeasureANewMeshWalkFromTheEndOfABlockedDetour)
    {
        const WalkLeg detour{ false, true }, mesh{ false, false }, partial{ true, false };
        // At a blockage the old shortcut can have less than a second
        // left, but the replacement may head away for a long time.
        EXPECT_TRUE(mesh.shouldRemeasure(detour));
        EXPECT_TRUE(detour.shouldRemeasure(mesh));
        EXPECT_TRUE(mesh.shouldRemeasure(partial));
        // Rechecking the same route must not count as progress.
        EXPECT_FALSE(mesh.shouldRemeasure(mesh));
        EXPECT_FALSE(partial.shouldRemeasure(detour));
        EXPECT_FALSE(partial.shouldRemeasure(partial));
    }

    TEST(AutoWalkJourney, ARouteFromTheGoalSuppliesOnlyForwardCheckpoints)
    {
        const osg::Vec3f start(0, 0, 0), goal(0, 3600, 720);
        EXPECT_TRUE(walkCheckpoints({}, {}, 22.f).empty());
        EXPECT_TRUE(walkCheckpoints({ start }, { goal, start }, 22.f).empty());
        const osg::Vec3f bend(600, 4500, 0);
        const auto shortPath = walkCheckpoints({ start }, { goal, bend, start }, 22.f);
        ASSERT_EQ(shortPath.size(), 1u);
        EXPECT_EQ(shortPath.front(), bend);

        std::deque<osg::Vec3f> guide;
        for (int i = 80; i >= 0; --i)
            guide.emplace_back(0.f, 50.f * i, 9.f * i);
        const auto points = walkCheckpoints({ start, bend }, guide, 22.f);
        ASSERT_EQ(points.size(), 3u);
        EXPECT_EQ(points[0], guide[60]);
        EXPECT_EQ(points[1], guide[40]);
        EXPECT_EQ(points[2], guide[20]);
    }

    TEST(AutoWalkJourney, TwoPartialGuidesRetainTheTurnsOnBothSidesOfABend)
    {
        const osg::Vec3f start(0, 0, 0), corner(0, 400, 0), wall(-100, 430, 0);
        const osg::Vec3f ramp(300, 400, 0), bend(300, 0, 150), goal(0, 0, 150);
        const auto join = walkCheckpoints({ start, corner, wall }, { goal, bend, ramp }, 22.f);
        ASSERT_EQ(join.size(), 3u);
        EXPECT_EQ(join[0], corner);
        EXPECT_EQ(join[1], ramp);
        EXPECT_EQ(join[2], bend);
        const auto overlap = walkCheckpoints({ start, corner, ramp }, { goal, bend, ramp }, 22.f);
        ASSERT_EQ(overlap.size(), 2u);
        EXPECT_EQ(overlap[0], ramp);
        EXPECT_EQ(overlap[1], bend);
    }

    TEST(AutoWalkJourney, SkipTileWaitsForAnyTimedMovementEffect)
    {
        CrossingEffects effects;
        EXPECT_FALSE(effects.hasTimedEffect());
        for (auto* effect : { &effects.mSlowFall, &effects.mJump, &effects.mLevitate, &effects.mWaterWalking,
                 &effects.mWaterBreathing })
        {
            effect->mMagnitude = 1.f;
            EXPECT_FALSE(effects.hasTimedEffect());
            effect->mSeconds = 5.f;
            EXPECT_TRUE(effects.hasTimedEffect());
            effect->mMagnitude = 0.f;
            EXPECT_FALSE(effects.hasTimedEffect());
        }
    }

    TEST(AutoWalkJourney, OnlyChecksANearbyConnectionOnceWhileWaitingForADetour)
    {
        WalkTileWait wait;
        EXPECT_FALSE(wait.tryLocalConnection(-1.f, 24.f));
        EXPECT_FALSE(wait.tryLocalConnection(560.f, 24.f));
        ASSERT_TRUE(wait.advance(27, 0, true));
        EXPECT_TRUE(wait.tryLocalConnection(370.f, 24.f));
        EXPECT_TRUE(wait.advance(22, 1, true));
        EXPECT_FALSE(wait.tryLocalConnection(180.f, 24.f));
        EXPECT_FALSE(wait.advance(20, 16, true));
        wait = {};
        EXPECT_TRUE(wait.tryLocalConnection(180.f, 24.f));
    }

    TEST(AutoWalkJourney, WaitingForADetourRequiresLocalProgressAndHasATimeLimit)
    {
        WalkTileWait wait;
        EXPECT_FALSE(wait.advance(0, 4));
        EXPECT_TRUE(wait.advance(24, 4));
        EXPECT_TRUE(wait.advance(24, 5));
        EXPECT_TRUE(wait.advance(17, 6));
        EXPECT_TRUE(wait.advance(18, 7));
        EXPECT_FALSE(wait.advance(17, 8));

        wait = {};
        for (unsigned i = 4; i < 16; ++i)
            EXPECT_TRUE(wait.advance(50 - i, i));
        EXPECT_FALSE(wait.advance(1, 16));

        wait = {};
        EXPECT_TRUE(wait.advance(2, 4));
        EXPECT_TRUE(wait.advance(200, 5, true));
        EXPECT_TRUE(wait.mWide);
        EXPECT_TRUE(wait.advance(180, 6, true));
        EXPECT_TRUE(wait.advance(180, 7, true));
        EXPECT_FALSE(wait.advance(180, 8, true));
        EXPECT_FALSE(wait.advance(100, 16, true));

        wait = {};
        EXPECT_FALSE(wait.advance(100, 16, true, true));
        EXPECT_TRUE(wait.advance(100, 15, true, true));
        EXPECT_FALSE(wait.advance(100, 16, true, true));
        for (unsigned i = 16; i < 24; ++i)
            EXPECT_TRUE(wait.advance(100 - i, i, true, true));
        EXPECT_FALSE(wait.advance(1, 24, true, true));
    }

    TEST(AutoWalkJourney, RecheckASurfaceExitOnlyOnceWhenLocalTilesHaveLoaded)
    {
        using Action = ShoreTileWait::Action;
        ShoreTileWait wait{ 8 };
        EXPECT_EQ(wait.advance(5, 0.1f, true, true), Action::Wait);
        EXPECT_EQ(wait.advance(1, 2.9f, true, true), Action::Wait);
        EXPECT_EQ(wait.advance(0, 3.f, true, true), Action::Retry);
        EXPECT_EQ(wait.advance(0, 3.2f, true, true), Action::Stop);

        wait = { 8 };
        EXPECT_EQ(wait.advance(2, 0.1f, false, true), Action::Retry);
        wait = { 8 };
        EXPECT_EQ(wait.advance(8, 0.1f, false, true), Action::Stop);
    }

    TEST(AutoWalkJourney, ShoreWaitEndsOnDangerOrTimeoutEvenWithUnrelatedMapWork)
    {
        using Action = ShoreTileWait::Action;
        ShoreTileWait wait{ 8 };
        EXPECT_EQ(wait.advance(7, 0.1f, true, false), Action::Stop);
        EXPECT_EQ(wait.advance(0, 0.1f, false, false), Action::Stop);
        EXPECT_EQ(wait.advance(8, 1.f, true, true), Action::Wait);
        EXPECT_EQ(wait.advance(8, 4.f, true, true), Action::Stop);

        wait = { 8 };
        EXPECT_EQ(wait.advance(8, 1.f, true, true), Action::Wait);
        EXPECT_EQ(wait.advance(5, 3.f, true, true), Action::Wait);
        EXPECT_EQ(wait.advance(2, 4.f, true, true), Action::Wait);
        EXPECT_EQ(wait.advance(1, 9.f, true, true), Action::Retry);
        wait = { 8 };
        EXPECT_EQ(wait.advance(8, 13.f, true, true), Action::Wait);
        EXPECT_EQ(wait.advance(1, 14.f, true, true), Action::Retry);
    }

    TEST(AutoWalkJourney, NewTilesCanInterruptAnUnconfirmedMixedSearch)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 900, 0);
        unsigned polls = 0;
        JourneyGraph graph{ dry, dry, {}, [](const auto&) { return false; }, [](const auto&, bool) { return false; },
            {} };
        graph.mGuides.mRefresh = [&] { return ++polls > 1; };
        JourneyStats pending;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 128, pending).empty());
        EXPECT_TRUE(pending.mRefresh);
        EXPECT_FALSE(pending.mLimited);
        EXPECT_GT(pending.mExpanded, 0u);
        EXPECT_LT(pending.mExpanded, 128u);

        // A connected walk wins immediately. A confirmation or a second
        // attempt always gets its full search, even if tiles keep changing.
        graph.mReached = [&](const auto& p, bool) { return p == goal; };
        JourneyStats ordinary;
        EXPECT_FALSE(findJourney(graph, {}, goal, true, 128, ordinary).empty());
        EXPECT_FALSE(ordinary.mRefresh);
        graph.mGuides.mRefresh = {};
        JourneyStats full;
        EXPECT_FALSE(findJourney(graph, {}, goal, false, 128, full).empty());
        EXPECT_FALSE(full.mRefresh);
    }

    TEST(AutoWalkJourney, APartialGuideCannotSkipABarrierOrSwitchFloors)
    {
        Waterfront world;
        world.mWidth = 100;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 900, 0);
        const std::deque<osg::Vec3f> partial{ { 0, 100, 0 } };
        const std::deque<osg::Vec3f> guide{ { 0, 300, 0 }, { 0, 600, 0 }, goal };
        JourneyGraph graph{ dry, dry, {}, [](const auto&) { return false; },
            [&](const osg::Vec3f& p, bool) { return p == goal; }, {}, { &partial } };
        JourneyStats incomplete;
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 1, incomplete).empty());
        graph.mGuides.mPathgrid = &guide;
        JourneyStats clear;
        EXPECT_FALSE(findJourney(graph, {}, goal, true, 1, clear).empty());
        EXPECT_GE(clear.mGuided, 3u);
        world.mGapEnd = 120.f;
        JourneyStats hole;
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 64, hole).empty());
        world.mGapEnd = 0.f;
        world.mRise = 240.f;
        JourneyStats higher;
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 64, higher).empty());
    }

    TEST(AutoWalkJourney, ALongGuideKeepsEachWaterEntryAndBankSeparate)
    {
        Waterfront world;
        world.mEnd = 3100;
        world.mWidth = 40;
        const auto water = [](const osg::Vec3f& p) {
            // Keep the banks between samples so rounding at an exact
            // boundary cannot change the measured approach by one step.
            return (p.y() > 210 && p.y() < 390) || (p.y() > 910 && p.y() < 1390);
        };
        const WalkSurface land{ world, { 22, 22, 65 }, water };
        const WalkSurface channel{ world, land.mHalf, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 3000, 0);
        bool blocked = false;
        const JourneyGraph graph{ land, channel, [&](const auto& p) { return !water(p); },
            [&](const auto& p) { return blocked && p.y() >= 700 && p.y() <= 800; },
            [&](const auto& p, bool wet) { return !wet && p == goal; }, {}, {},
            [&](const auto&) { return std::deque{ goal }; } };
        JourneyStats stats;
        auto route = findJourney(graph, {}, goal, false, 1, stats);
        ASSERT_FALSE(route.empty());
        EXPECT_EQ(stats.mEntries, 2u);
        EXPECT_EQ(stats.mExits, 2u);
        CrossingPlan plan;
        firstLeg(route, plan);
        ASSERT_FALSE(plan.mApproach.empty());
        EXPECT_NEAR(plan.mApproach.back().y(), 200, 0.01f);
        ASSERT_FALSE(plan.mPath.empty());
        EXPECT_NEAR(plan.mPath.back().y(), 400, 0.01f);
        EXPECT_NEAR(plan.mWater, 200, 0.01f);
        blocked = true;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 128, stats).empty());
        EXPECT_GT(stats.mHazards, 0u);
    }

    TEST(AutoWalkJourney, ALongSwimCanRoundAHeadlandWithoutAMeshCorridor)
    {
        Waterfront world;
        world.mShore = 5000;
        WalkSurface land{ world, { 28, 28, 65 }, [](const auto& p) { return p.z() < -100; } };
        auto channel = land;
        channel.mWaterFloor = [](const auto&) { return -120.f; };
        channel.mDeepWater = [](const auto& p) { return p.y() > 1100 && p.y() < 2150 && std::abs(p.x()) < 950; };
        const osg::Vec3f start(0, 0, -120), goal(0, 3500, -120);
        const JourneyGraph graph{ land, channel, [](const auto&) { return false; }, [](const auto&) { return false; },
            [&](const auto& p, bool wet) { return wet && (p - goal).length() < 10; }, {} };
        JourneyStats stats;
        auto journey = findJourney(graph, start, goal, false, 32, stats);
        ASSERT_GT(journey.size(), 1);
        auto previous = start;
        for (const auto& step : journey)
        {
            EXPECT_TRUE(step.mSwimming);
            EXPECT_TRUE(channel.connects(previous, step.mPoint));
            previous = step.mPoint;
        }
        EXPECT_EQ(previous, goal);
        channel.mDeepWater = [](const auto& p) { return p.y() > 1100 && p.y() < 1140; };
        EXPECT_TRUE(findJourney(graph, start, goal, false, 32, stats).empty());
    }

    TEST(AutoWalkJourney, OffshoreTurnsFollowTheMeasuredFloorInTheShallows)
    {
        class Shoal : public Waterfront
        {
        public:
            MWPhysics::RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
                const std::vector<MWWorld::ConstPtr>&, const std::vector<MWWorld::Ptr>&, int, int) const override
            {
                const float distance = std::abs(from.y() - 1000.f);
                const float floor = -40.f - distance / 2;
                return { from.z() >= floor && to.z() <= floor, { from.x(), from.y(), floor }, { 0, 0, 1 }, {} };
            }
        } world;
        WalkSurface land{ world, { 28, 28, 65 }, [](const auto& p) { return p.z() < -100; } };
        auto channel = land;
        channel.mWaterFloor = [](const auto&) { return -120.f; };
        bool blocked = false;
        channel.mDeepWater
            = [&](const auto& p) { return p.y() > 1100 && p.y() < 2800 && (blocked || std::abs(p.x()) < 700); };
        const osg::Vec3f start(0, 0, -120), goal(0, 3000, -120);
        const JourneyGraph graph{ land, channel, [](const auto&) { return false; }, [](const auto&) { return false; },
            [&](const auto& p, bool wet) { return wet && (p - goal).length() < 10; }, {} };
        JourneyStats stats;
        auto journey = findJourney(graph, start, goal, false, 1, stats);
        ASSERT_FALSE(journey.empty());
        auto previous = start;
        bool waded = false;
        for (const auto& step : journey)
        {
            EXPECT_TRUE(step.mSwimming);
            EXPECT_TRUE(channel.connects(previous, step.mPoint));
            waded |= !land.mDeepWater(step.mPoint);
            previous = step.mPoint;
        }
        EXPECT_TRUE(waded);
        EXPECT_EQ(previous, goal);
        blocked = true;
        JourneyStats closed;
        EXPECT_TRUE(findJourney(graph, start, goal, false, 1, closed).empty());
    }

    TEST(AutoWalkJourney, ALongSwimCanRoundAHeadlandToAWalkableBank)
    {
        Waterfront world;
        world.mEnd = 3600;
        world.mShore = 3000;
        WalkSurface land{ world, { 28, 28, 65 }, [](const auto& p) { return p.z() < -10; } };
        auto channel = land;
        channel.mWaterFloor = [](const auto&) { return -20.f; };
        channel.mDeepWater = [](const auto& p) { return p.y() > 1100 && p.y() < 2150 && std::abs(p.x()) < 950; };
        const osg::Vec3f start(0, 0, -20), goal(0, 3500, 0);
        const JourneyGraph graph{ land, channel, [](const auto& p) { return p.z() >= 0; },
            [](const auto&) { return false; }, [&](const auto& p, bool wet) { return !wet && p == goal; }, {} };
        JourneyStats stats;
        auto journey = findJourney(graph, start, goal, false, 32, stats);
        ASSERT_FALSE(journey.empty());
        EXPECT_FALSE(journey.back().mSwimming);
        EXPECT_EQ(journey.back().mPoint, goal);
        CrossingPlan plan;
        plan.mStart = start;
        plan.mResume = true;
        firstLeg(journey, plan);
        ASSERT_FALSE(plan.mPath.empty());
        EXPECT_GE(plan.mPath.back().y(), world.mShore);
        EXPECT_LT(plan.mPath.back().y(), goal.y());
        channel.mDeepWater = [](const auto& p) { return p.y() > 1100 && p.y() < 1140; };
        JourneyStats blocked;
        EXPECT_TRUE(findJourney(graph, start, goal, false, 32, blocked).empty());
    }

    TEST(AutoWalkJourney, KeepsAnActualFinishEvenWhenAnotherPointInItsCellCostsLess)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 68, 0);
        const std::deque<osg::Vec3f> guide{ { 0, 66, 0 }, goal };
        JourneyGraph graph{ dry, dry, {}, [](const auto&) { return false; },
            [&](const auto& p, bool) { return p == goal; }, {} };
        graph.mGuides.mMesh = &guide;
        JourneyStats stats;
        auto path = findJourney(graph, {}, goal, true, 0, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.back().mPoint, goal);
        world.mEnd = 67.f;
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 0, stats).empty());
    }

    TEST(AutoWalkJourney, ContinuesAPartialCorridorOnlyFromCheckedGround)
    {
        Waterfront world;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 620, 0);
        const osg::Vec3f turn(0, 310, 0);
        JourneyGraph graph{ dry, dry, [](const auto&) { return true; }, [](const auto&) { return false; },
            [&](const auto& p, bool) { return (p - goal).length() < 5; }, {} };
        int requests = 0;
        graph.mCorridor = [&](const auto& p) {
            ++requests;
            return std::deque<osg::Vec3f>{ p == turn ? goal : turn };
        };
        JourneyStats stats;
        auto path = findJourney(graph, {}, goal, false, 1, stats);
        ASSERT_EQ(requests, 2);
        ASSERT_EQ(path.size(), 2);
        EXPECT_EQ(path.back().mPoint, goal);
        ASSERT_EQ(stats.mCorridors.size(), 2u);
        EXPECT_EQ(stats.mCorridors[1].mFrom, turn);
        EXPECT_EQ(stats.mCorridors[1].mLast, goal);
        EXPECT_STREQ(stats.mCorridors[1].mResult, "checked");
        world.mEnd = 260;
        requests = 0;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 1, stats).empty());
        EXPECT_EQ(requests, 1);
        ASSERT_EQ(stats.mCorridors.size(), 1u);
        const auto& stopped = stats.mCorridors.front();
        EXPECT_STREQ(stopped.mResult, "step");
        EXPECT_EQ(stopped.mEnd, turn);
        EXPECT_EQ(stopped.mNext, turn);
        EXPECT_GT(stopped.mLast.y(), 230);
        EXPECT_LE(stopped.mLast.y(), world.mEnd);
        world.mEnd = 800;
        graph.mHazard = [](const auto& p) { return p.y() > 200 && p.y() < 250; };
        JourneyStats hazard;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 1, hazard).empty());
        ASSERT_EQ(hazard.mCorridors.size(), 1u);
        EXPECT_STREQ(hazard.mCorridors.front().mResult, "hazard");
        EXPECT_LE(hazard.mCorridors.front().mLast.y(), 200);
    }

    TEST(AutoWalkJourney, AShelfCannotUseUpEveryAlternativeToTheWater)
    {
        std::vector<CrossingPlan> departures;
        for (unsigned i = 0; i < 8; ++i)
        {
            const osg::Vec3f p(100.f * i, 0, 0);
            ASSERT_TRUE(canAddDeparture(departures, p, false, 24));
            departures.emplace_back().mPath.push_back(p);
        }
        EXPECT_FALSE(canAddDeparture(departures, { 900, 0, 0 }, false, 24));
        const osg::Vec3f nearBank(0, 10, -5);
        ASSERT_TRUE(canAddDeparture(departures, nearBank, true, 24));
        auto& water = departures.emplace_back();
        water.mPath.push_back(nearBank);
        water.mWater = 48;
        EXPECT_FALSE(canAddDeparture(departures, { 10, 10, -5 }, true, 24));
        EXPECT_TRUE(canAddDeparture(departures, { 100, 10, -5 }, true, 24));
    }

    TEST(AutoWalkJourney, ACheckedChannelCanJoinAnOnwardWalkAfterADetour)
    {
        Waterfront world;
        world.mEnd = 4000.f;
        const auto water = [](const osg::Vec3f& p) { return p.y() > 200 && p.y() < 500; };
        const WalkSurface land{ world, { 22, 22, 65 }, water };
        const WalkSurface channel{ world, land.mHalf, [](const auto&) { return false; } };
        const osg::Vec3f goal(200, 3000, 0);
        // A strip of damaging terrain blocks the direct approach. The
        // clear opening is to one side, before the water.
        bool blocked = false;
        JourneyGraph graph{ land, channel, [&](const auto& p) { return !water(p); },
            [&](const auto& p) {
                return (p.y() > 40 && p.y() < 190 && std::abs(p.x() - 200.f) > 40.f)
                    || (blocked && p.y() > 300 && p.y() < 400);
            },
            [&](const auto& p, bool wet) { return !wet && p == goal; }, {}, {},
            [&](const auto& p) { return p.y() >= 500 ? std::deque{ goal } : std::deque<osg::Vec3f>{}; } };
        JourneyStats stats;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 4, stats).empty());

        const std::array channels{ std::deque<osg::Vec3f>{ { 200, 0, 0 }, { 200, 520, 0 } } };
        graph.mChannels = channels;
        stats = {};
        const auto route = findJourney(graph, {}, goal, false, 4, stats);
        ASSERT_FALSE(route.empty());
        EXPECT_EQ(stats.mChannels, 1u);
        EXPECT_EQ(route.back().mPoint, goal);
        CrossingPlan first;
        firstLeg(route, first);
        ASSERT_FALSE(first.mPath.empty());
        EXPECT_GE(first.mPath.back().y(), 500.f);
        EXPECT_LT(first.mPath.back().y(), 540.f);
        EXPECT_FALSE(first.mOnwardGuide.empty());

        blocked = true;
        stats = {};
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 4, stats).empty());
        EXPECT_EQ(stats.mChannels, 0u);
        EXPECT_GT(stats.mHazards, 0u);
    }

    TEST(AutoWalkJourney, AMeasuredDepartureStillNeedsAPathFromItsLanding)
    {
        Waterfront world;
        world.mRise = -260;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 490, -260);
        JourneyGraph graph{ dry, dry, [](const auto&) { return true; }, [](const auto&) { return false; },
            [&](const auto& pos, bool) { return (pos - goal).length() < 10.f; }, {} };
        CrossingPlan launch;
        launch.mApproach = { { -80, 0, 0 }, { -80, 34, 0 } };
        launch.mDrop = 260;
        launch.mPath = { { -80, 148, -260 } };
        const std::array departures{ launch };
        JourneyStats stats;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 128, stats).empty());
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 128, stats, departures).empty());
        const auto journey = findJourney(graph, {}, goal, false, 128, stats, departures);
        ASSERT_GT(journey.size(), 1);
        CrossingPlan first;
        firstLeg(journey, first);
        EXPECT_EQ(first.mApproach, launch.mApproach);
        EXPECT_EQ(first.mPath, launch.mPath);
        EXPECT_TRUE(first.mIndirect);
        world.mEnd = 260;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 128, stats, departures).empty());
        world.mEnd = 1000;
        graph.mHazard = [](const auto& p) { return p.y() == 148; };
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 128, stats, departures).empty());
    }

    TEST(AutoWalkJourney, CrossingKeepsTheCheckedHeadingAndSurfaceAfterAWaterDrop)
    {
        CrossingPlan launch;
        launch.mApproach = { { 100, -16, 0 }, { 175, 0, 35 } };
        launch.mLip = launch.mApproach.back();
        launch.mDirection = { 0, 1, 0 };
        launch.mDescentAim = osg::Vec3f(175, 100, -568);
        launch.mDrop = 450.f;
        launch.mWater = 44.f;
        launch.mPath = { { 175, 320, -540 } };
        Journey journey;
        journey.push_back({ launch.mPath.front(), true, std::make_unique<CrossingPlan>(launch) });
        journey.push_back({ { 40, 500, -540 }, true, {} });
        CrossingPlan first;
        firstLeg(journey, first);
        ASSERT_EQ(first.mPath.size(), 2u);
        EXPECT_TRUE(first.mIndirect);
        EXPECT_EQ(first.mDirection, launch.mDirection);
        EXPECT_EQ(first.mDescentAim, launch.mDescentAim);
        EXPECT_EQ(first.mPath.front(), launch.mPath.front());
        EXPECT_EQ(first.mPath.back(), journey.back().mPoint);
        EXPECT_GT(first.mWater, launch.mWater);
        auto changed = first;
        changed.mDescentAim.reset();
        EXPECT_EQ(first.confirmationFailure(changed), WalkBlockage::Type::TakeoffChanged);
    }

    TEST(AutoWalkJourney, TimesApproachToLaterDiveFromTheFirstLandingAtTheRespectiveSpeeds)
    {
        Journey journey;
        const auto drop = [&](float x, float z, bool wet) {
            auto step = std::make_unique<CrossingPlan>();
            step->mDrop = 200.f;
            step->mApproach.push_back({ x, 0, z + 200 });
            step->mPath.push_back({ x, 0, z });
            step->mSeconds = 100.f;
            journey.push_back({ { x, 0, z }, wet, std::move(step) });
        };
        drop(100, 400, false);
        journey.push_back({ { 400, 0, 400 }, false, {} });
        drop(500, 200, true);
        journey.push_back({ { 900, 0, 200 }, true, {} });
        CrossingPlan plan;
        plan.mStart = { 0, 0, 600 };
        const auto onward = firstLeg(journey, plan);
        ASSERT_EQ(onward.size(), 3u);
        ASSERT_EQ(plan.mPath.size(), 1u);
        // Only 600 units on foot and 400 in water remain.
        EXPECT_FLOAT_EQ(onwardSeconds(onward, plan.mPath.back(), 100, 50), 14.f);
        EXPECT_FLOAT_EQ(onwardSeconds(onward, plan.mPath.back(), 200, 100), 7.f);
    }

    TEST(AutoWalkJourney, CombinesDryDropsButStopsForANewDecisionOnEachLanding)
    {
        Journey journey;
        for (int i = 1; i <= 3; ++i)
        {
            auto step = std::make_unique<CrossingPlan>();
            const osg::Vec3f landing(0, i * 320.f, -i * 650.f);
            step->mPath = { landing };
            step->mDrop = 650;
            step->mDamage = i * 4.f;
            journey.push_back({ landing, false, std::move(step) });
        }
        CrossingPlan plan;
        firstLeg(journey, plan);
        ASSERT_EQ(plan.mPath.size(), 1u);
        EXPECT_EQ(plan.mPath.front(), journey.front().mPoint);
        EXPECT_EQ(plan.mFurther.mCount, 2u);
        EXPECT_FLOAT_EQ(plan.mFurther.mDamage, 20.f);
        EXPECT_FALSE(plan.mDropsToWater);
        auto single = plan;
        single.mOneWay = true;
        EXPECT_FALSE(plan.sameCrossing(single));
        EXPECT_TRUE(single.sameCrossing(single));
    }

    TEST(AutoWalkJourney, TerraceToWaterRequiresEveryLandingAndOnlyApprovesTheFirstDrop)
    {
        Waterfront world;
        world.mEnd = 48;
        WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.z() < -700.f; } };
        WalkSurface channel = dry;
        channel.mDeepWater = [](const auto&) { return false; };
        channel.mWaterFloor = [](const auto&) { return -750.f; };
        const osg::Vec3f first(0, 320, -200), second(-80, 670, -480), entry(40, 1000, -750);
        const osg::Vec3f goal(40, 1264, -750);
        bool blocked = false;
        bool reachable = true;
        JourneyGraph graph{ dry, channel, [](const auto&) { return false; },
            [&](const auto& p) { return blocked && p == second; },
            [&](const auto& p, bool swim) { return reachable && swim && p.y() >= goal.y(); }, {} };
        std::array<CrossingPlan, 3> drops;
        const std::array landings{ first, second, entry };
        auto from = osg::Vec3f();
        for (std::size_t i = 0; i < landings.size(); ++i)
        {
            auto& leg = drops[i];
            leg.mLip = from + osg::Vec3f(0, 32, 0);
            leg.mDescentAim = landings[i];
            leg.mApproach = { leg.mLip };
            leg.mPath = { landings[i] };
            leg.mDrop = 200.f;
            from = landings[i];
        }
        drops[0].mFurther = { 2, 10.f };
        drops[1].mDamage = 10.f;
        drops[2].mWater = 44.f;
        graph.mTerraces = drops;
        const auto find = [&] {
            JourneyStats stats;
            return findJourney(graph, {}, goal, false, 96, stats);
        };
        auto journey = find();
        ASSERT_GT(journey.size(), drops.size());
        CrossingPlan plan;
        firstLeg(journey, plan);
        EXPECT_EQ(plan.mApproach, drops[0].mApproach);
        EXPECT_EQ(plan.mPath, drops[0].mPath);
        EXPECT_EQ(plan.mWater, 0.f);
        EXPECT_EQ(plan.mFurther.mDamage, 10.f);
        EXPECT_EQ(plan.mFurther.mCount, 2u);
        EXPECT_TRUE(plan.mDropsToWater);
        auto changed = plan;
        changed.mDropsToWater = false;
        EXPECT_EQ(plan.confirmationFailure(changed), WalkBlockage::Type::TakeoffChanged);
        changed = plan;
        changed.mFurther.mCount = 1;
        EXPECT_EQ(plan.confirmationFailure(changed), WalkBlockage::Type::TakeoffChanged);
        blocked = true;
        EXPECT_TRUE(find().empty());
        blocked = false;
        reachable = false;
        EXPECT_TRUE(find().empty());
    }

    TEST(AutoWalkJourney, AMeasuredHazardKeepsEveryPointAndCanBeRefused)
    {
        Waterfront world;
        world.mWidth = 40;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        JourneyGraph graph{ dry, dry, [](const auto&) { return true; },
            [](const auto& p) { return p.y() > 90 && p.y() < 200; }, [](const auto& p, bool) { return p.y() > 300; },
            {} };
        const osg::Vec3f goal(0, 340, 0);
        JourneyStats stats;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 128, stats).empty());
        graph.mField = [](const auto&, const auto&, const osg::Vec3f& direction) {
            if (direction.y() < 0.99f)
                return std::unique_ptr<CrossingPlan>{};
            auto field = std::make_unique<CrossingPlan>();
            field->mTerrain = { "Test field" };
            field->mSpan = 110.f;
            field->mDamage = 8.f;
            field->mPath = { { 0, 100, 0 }, { 0, 180, 0 }, { 0, 260, 0 } };
            return field;
        };
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 128, stats).empty());
        const auto journey = findJourney(graph, {}, goal, false, 128, stats);
        ASSERT_FALSE(journey.empty());
        EXPECT_GT(stats.mFields, 0u);
        EXPECT_EQ(stats.mLaunches, 0u);
        CrossingPlan plan;
        firstLeg(journey, plan);
        ASSERT_EQ(plan.mPath.size(), 3u);
        EXPECT_EQ(plan.mPath.back().y(), 260);
        EXPECT_EQ(plan.mTerrain, std::vector<std::string>{ "Test field" });
        EXPECT_EQ(plan.mSpan, 110);
        EXPECT_EQ(plan.mDamage, 8);
    }

    TEST(AutoWalkJourney, SafeDeadEndsCannotStarveEveryCheckedCrossing)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        JourneyGraph graph{ dry, dry, [](const auto&) { return true; },
            [](const auto& p) { return p.y() > 90 && p.y() < 200; }, [](const auto& p, bool) { return p.y() > 300; },
            {} };
        graph.mField = [](const osg::Vec3f& from, const auto&, const osg::Vec3f& direction) {
            if (direction.y() < 0.99f)
                return std::unique_ptr<CrossingPlan>{};
            auto field = std::make_unique<CrossingPlan>();
            field->mTerrain = { "Test field" };
            field->mDamage = 35.f;
            field->mPath.emplace_back(from.x(), 260.f, 0.f);
            return field;
        };
        JourneyStats stats;
        auto journey = findJourney(graph, {}, { 0, 340, 0 }, false, 128, stats);
        ASSERT_FALSE(journey.empty());
        EXPECT_LE(stats.mExpanded, 128u);
        EXPECT_GT(stats.mNearest.y(), 300);
        EXPECT_FALSE(stats.mNearestSwimming);
        CrossingPlan plan;
        firstLeg(journey, plan);
        EXPECT_EQ(plan.mDamage, 35);
    }

    TEST(AutoWalkJourney, ChecksAnEntryAwayFromTheGoalBeforeRunningOutOfSteps)
    {
        Waterfront world;
        const auto water = [](const auto& p) { return p.x() < -600 && p.y() < 250; };
        const WalkSurface dry{ world, { 22, 22, 65 }, water };
        const WalkSurface wet{ world, dry.mHalf, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 950, 0), entry(-800, 0, 0);
        const JourneyGraph graph{ dry, wet, [&](const auto& p) { return !water(p); },
            [](const auto& p) { return p.y() >= 140 && p.y() < 240 && std::abs(p.x()) < 500; },
            [&](const auto& p, bool) { return p == goal; }, {}, {},
            [&](const auto& p) {
                std::deque<osg::Vec3f> path;
                if (p == entry)
                    path = { { -800, 950, 0 }, goal };
                return path;
            } };
        CrossingPlan drop;
        drop.mDamage = 30;
        drop.mPath.push_back(entry);
        const std::array departures{ drop };
        JourneyStats stats;
        auto path = findJourney(graph, {}, goal, false, 20, stats, departures);
        ASSERT_FALSE(path.empty());
        EXPECT_GT(stats.mExpandedWater, 0u);
        EXPECT_LE(stats.mExpanded, 20u);
        EXPECT_EQ(path.front().mPoint, entry);
        EXPECT_EQ(path.back().mPoint, goal);
    }

    TEST(AutoWalkJourney, TheOriginalShelfCannotSpendTheSearchForAnExitBeforeOneExists)
    {
        Waterfront world;
        world.mGapEnd = 580;
        const auto water = [](const auto& p) { return p.y() >= 580; };
        const WalkSurface dry{ world, { 22, 22, 65 }, water };
        const WalkSurface channel{ world, dry.mHalf, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 990, 0), entry(0, 600, 0);
        const JourneyGraph graph{ dry, channel, [&](const auto& p) { return !water(p); },
            [](const auto&) { return false; }, [&](const auto& p, bool wet) { return wet && p == goal; }, {} };
        // The costly landing is only considered in the second half.
        // Reaching the goal takes three more strokes, with no new land
        // to explore. All the dry positions are still on the same shelf.
        CrossingPlan drop;
        drop.mDamage = 30;
        drop.mPath.push_back(entry);
        const std::array departures{ drop };
        JourneyStats stats;
        auto path = findJourney(graph, {}, goal, false, 6, stats, departures);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.front().mPoint, entry);
        EXPECT_EQ(path.back().mPoint, goal);
        EXPECT_EQ(stats.mExits, 0u);
        EXPECT_LE(stats.mExpanded, 6u);
        // A separate drop to a dry shelf is not a way back from the
        // water. It cannot consume the allowance for reaching a bank.
        CrossingPlan shelf;
        shelf.mPath.emplace_back(-500.f, 0.f, 0.f);
        const std::array alternatives{ shelf, drop };
        JourneyStats mixed;
        auto swim = findJourney(graph, {}, goal, false, 6, mixed, alternatives);
        ASSERT_FALSE(swim.empty());
        EXPECT_EQ(swim.front().mPoint, entry);
        EXPECT_EQ(mixed.mDepartures, 2u);
        EXPECT_EQ(mixed.mExits, 0u);
        EXPECT_LE(mixed.mExpanded, 6u);
        JourneyStats limited;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 4, limited, departures).empty());
        EXPECT_TRUE(limited.mLimited);
        EXPECT_LE(limited.mExpanded, 4u);
    }

    TEST(AutoWalkJourney, WalkingToTheWaterCannotSpendTheSearchForTheWalkFromTheBank)
    {
        Waterfront world;
        const auto water = [](const auto& p) { return p.y() > 120 && p.y() < 800; };
        const WalkSurface dry{ world, { 22, 22, 65 }, water };
        const WalkSurface channel{ world, dry.mHalf, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 960, 0);
        // A shelf on the near side and water just short of the goal
        // are cheap to explore. The only exit is far out to one side.
        const std::deque<osg::Vec3f> around{ { 0, 500, 0 }, { 800, 500, 0 }, { 800, 920, 0 } };
        bool closed = false;
        const auto blocked = [&](const auto& p) {
            if (p.y() <= 120)
                return std::abs(p.x()) > 115 || p.y() < -70;
            return p.y() > 730 && p.y() < 815 && (closed || p.x() < 780);
        };
        const JourneyGraph graph{ dry, channel, [&](const auto& p) { return !water(p); }, blocked,
            [&](const auto& p, bool wet) { return !wet && (p - goal).length() < 24; }, {}, { &around } };
        JourneyStats stats;
        auto path = findJourney(graph, {}, goal, false, 96, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_GT(stats.mExpandedWater, 0u);
        EXPECT_LE(stats.mExpanded, 96u);
        EXPECT_LT((path.back().mPoint - goal).length(), 24.f);
        CrossingPlan plan;
        firstLeg(path, plan);
        ASSERT_FALSE(plan.mPath.empty());
        EXPECT_GE(plan.mPath.back().x(), 780);
        EXPECT_GE(plan.mPath.back().y(), 800);
        closed = true;
        JourneyStats refusal;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 96, refusal).empty());
        EXPECT_EQ(refusal.mExits, 0u);
        EXPECT_LE(refusal.mExpanded, 96u);
    }

    TEST(AutoWalkJourney, PrefersANearbyWadeButKeepsTheShelfWhenTheApproachIsBlocked)
    {
        Waterfront world;
        const auto water = [](const auto& p) { return p.y() > 160; };
        const WalkSurface dry{ world, { 22, 22, 65 }, water };
        const WalkSurface channel{ world, dry.mHalf, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 230, 0);
        bool closed = false;
        JourneyGraph graph{ dry, channel, [&](const auto& p) { return !water(p); },
            [&](const auto& p) { return closed && p.x() > 30 && p.y() > 80 && p.y() < 130; },
            [&](const auto& p, bool wet) { return wet && p == goal; }, {} };
        const std::array approaches{ std::deque<osg::Vec3f>{ { 45, 0, 0 }, { 45, 140, 0 }, goal } };
        graph.mChannels = approaches;
        CrossingPlan shelf;
        shelf.mBankStep = true;
        shelf.mApproach.emplace_back(0.f, 110.f, 0.f);
        shelf.mWater = 120.f;
        shelf.mPath.push_back(goal);
        const std::array choices{ shelf };
        JourneyStats stats;
        auto path = findJourney(graph, {}, goal, false, 4, stats, choices);
        ASSERT_FALSE(path.empty());
        EXPECT_FALSE(path.front().mCrossing);
        EXPECT_EQ(path.back().mPoint, goal);
        closed = true;
        stats = {};
        path = findJourney(graph, {}, goal, false, 4, stats, choices);
        ASSERT_FALSE(path.empty());
        ASSERT_TRUE(path.front().mCrossing);
        EXPECT_TRUE(path.front().mCrossing->mBankStep);
    }

    TEST(AutoWalkJourney, ShorterTurnsCanLeaveATightStartWithoutSkippingTheWaterEntry)
    {
        Waterfront world;
        world.mEnd = 2400.f;
        const auto water = [](const auto& p) { return p.y() > 56 && p.y() < 180; };
        const WalkSurface dry{ world, { 22, 22, 65 }, water };
        const WalkSurface channel{ world, dry.mHalf, [](const auto&) { return false; } };
        const osg::Vec3f goal(44, 2300, 0);
        bool closed = false;
        // The long stride ends beyond the turn. Backing up takes it
        // all the way to the start, on the other side of the opening.
        const auto blocked = [&](const auto& p) {
            if (p.y() < -10 || (closed && p.y() > 80))
                return true;
            if (p.y() < 10)
                return p.x() < -10 || p.x() > 80;
            return p.y() < 72 && std::abs(p.x() - 44) > 6;
        };
        const JourneyGraph graph{ dry, channel, [&](const auto& p) { return !water(p); }, blocked,
            [&](const auto& p, bool) { return (p - goal).length() < 5; }, {} };
        for (const float x : { -1.f, 0.f, 1.f })
        {
            const osg::Vec3f start(x, 0, 0);
            JourneyStats stats;
            const auto path = findJourney(graph, start, goal, false, 128, stats);
            ASSERT_FALSE(path.empty());
            EXPECT_GT(stats.mFineSteps, 0u);
            EXPECT_LE(stats.mExpanded, 128u);
            EXPECT_GT(stats.mEntries, 0u);
            EXPECT_GT(stats.mExits, 0u);
            CrossingPlan plan;
            firstLeg(path, plan);
            ASSERT_FALSE(plan.mPath.empty());
            EXPECT_TRUE(water(plan.mPath.front()));
            EXPECT_FALSE(water(plan.mPath.back()));
            EXPECT_LT(plan.mPath.back().y(), 210.f);
        }
        closed = true;
        JourneyStats refusal;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 128, refusal).empty());
        EXPECT_GT(refusal.mFineSteps, 0u);
        EXPECT_LE(refusal.mExpanded, 128u);
        EXPECT_GT(refusal.mHazards, 0u);
        EXPECT_EQ(refusal.mExits, 0u);
    }

    TEST(AutoWalkJourney, ChecksTheLastFewStepsToASmallInteractionSpot)
    {
        Waterfront world;
        world.mWidth = 36;
        world.mEnd = 350;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 348, 0), spot(22, 348, 0);
        bool hazard = false;
        const JourneyGraph graph{ dry, dry, {}, [&](const auto& p) { return hazard && p.x() > 5 && p.x() < 18; },
            [&](const auto& p, bool) { return (p - spot).length() < 1.f; }, {} };
        JourneyStats stats;
        const auto path = findJourney(graph, {}, goal, true, 16, stats);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.back().mPoint, spot);
        EXPECT_GT(stats.mApproachNodes, 0u);
        EXPECT_LE(stats.mApproachNodes, 8u);
        hazard = true;
        JourneyStats blocked;
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 16, blocked).empty());
        EXPECT_GT(blocked.mHazards, 0u);
    }

    TEST(AutoWalkJourney, RetainsTheNearestCheckedFootingWhenTheMapHasNoPath)
    {
        Waterfront world;
        world.mEnd = 960;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        JourneyGraph graph{ dry, dry, {}, [](const auto&) { return false; }, [](const auto&, bool) { return false; },
            {} };
        JourneyStats stats;
        const osg::Vec3f goal(0, 2300, -600);
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 64, stats).empty());
        EXPECT_TRUE(stats.mLimited);
        EXPECT_FALSE(stats.mNearestSwimming);
        EXPECT_GT(stats.mNearest.y(), 900);
        EXPECT_LE(stats.mNearest.y(), world.mEnd);
        EXPECT_EQ(stats.mNearest.z(), 0);
        EXPECT_TRUE(dry.connects({}, stats.mNearest));
    }

    TEST(AutoWalkJourney, LeavesRoomToExploreBeyondACostlyLanding)
    {
        Waterfront world;
        world.mRise = -200;
        world.mEnd = 3100;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f goal(0, 3000, -200);
        const JourneyGraph graph{ dry, dry, [](const auto&) { return true; }, [](const auto&) { return false; },
            [&](const auto& pos, bool) { return (pos - goal).length() < 10.f; }, {} };
        CrossingPlan drop;
        drop.mDrop = 200;
        drop.mDamage = 48;
        drop.mPath.emplace_back(0.f, 480.f, -200.f);
        const std::array departures{ drop };
        JourneyStats stats;
        auto journey = findJourney(graph, {}, goal, false, 40, stats, departures);
        ASSERT_FALSE(journey.empty());
        ASSERT_TRUE(journey.front().mCrossing);
        EXPECT_EQ(journey.front().mCrossing->mDamage, 48);
        EXPECT_EQ(journey.back().mPoint, goal);
        EXPECT_LE(stats.mExpanded, 40u);
        world.mEnd = 2000;
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 40, stats, departures).empty());
    }

    TEST(AutoWalkJourney, SearchLimitIsDifferentFromAClosedFrontier)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const JourneyGraph graph{ dry, dry, {}, [](const auto&) { return false; },
            [](const auto&, bool) { return false; }, {} };
        JourneyStats limited;
        EXPECT_TRUE(findJourney(graph, {}, { 0, 500, 0 }, true, 2, limited).empty());
        EXPECT_TRUE(limited.mLimited);
        EXPECT_EQ(limited.mExpanded, 2u);
        world.mWidth = 1;
        world.mEnd = 1;
        world.mShore = -1;
        JourneyStats closed;
        EXPECT_TRUE(findJourney(graph, {}, { 0, 500, 0 }, true, 2, closed).empty());
        EXPECT_FALSE(closed.mLimited);
        EXPECT_GT(closed.mBlocked, 0u);
        EXPECT_EQ(closed.mBlocked, closed.mNoSupport);
        EXPECT_STRNE(walkFailureKey(WalkBlockage::Type::SearchLimit), walkFailureKey(WalkBlockage::Type::NoConnection));
        EXPECT_STRNE(walkFailureKey(WalkBlockage::Type::SearchLimit), walkFailureKey(WalkBlockage::Type::CannotDive));
    }

    TEST(AutoWalkJourney, ReportsLoadingOnlyForAnIncompleteSearchWithLocalMapProgress)
    {
        WalkBlockage failure;
        using Type = WalkBlockage::Type;
        failure.mType = Type::DescentSearchLimit;
        failure.noteMapProgress(9, 3, true);
        EXPECT_TRUE(failure.mMapLoading);
        EXPECT_STREQ(walkFailureKey(failure.mType), "AutoWalkDescentSearchLimit");
        failure.noteMapProgress(9, 9, true);
        EXPECT_FALSE(failure.mMapLoading);
        failure.noteMapProgress(9, 0, true);
        EXPECT_FALSE(failure.mMapLoading);
        failure.noteMapProgress(9, 3, false);
        EXPECT_FALSE(failure.mMapLoading);
        failure.mType = Type::ExitSearchLimit;
        failure.noteMapProgress(9, 3, true);
        EXPECT_TRUE(failure.mMapLoading);
        for (auto reason : { Type::CannotDive, Type::NoFooting, Type::Locked, Type::TerrainChanged })
        {
            failure.mType = reason;
            failure.noteMapProgress(9, 3, true);
            EXPECT_FALSE(failure.mMapLoading);
            EXPECT_EQ(failure.mType, reason);
        }
    }

    TEST(AutoWalkJourney, OnlyAnExhaustedSearchCanNameAnUnambiguousPhysicalConstraint)
    {
        using Reason = WalkBlockage::Type;
        JourneyStats stats;
        auto failure = [&] { return stats.failure({}, {}, 130, false, false); };
        EXPECT_EQ(failure(), Reason::NoConnection);
        stats.mBlocked = 12;
        stats.mClearance = 12;
        EXPECT_EQ(failure(), Reason::NoClearance);
        EXPECT_TRUE(isIncompleteRoute(failure()));
        EXPECT_STREQ(walkFailureKey(failure()), "AutoWalkNoClearance");
        stats.mLimited = true;
        EXPECT_EQ(failure(), Reason::SearchLimit);
        stats.mLimited = false;
        stats.mClearance = stats.mNoSupport = 6;
        EXPECT_EQ(failure(), Reason::NoConnection);
        stats.mClearance = 0;
        stats.mNoSupport = 12;
        EXPECT_EQ(failure(), Reason::NoSupport);
        stats.mNoSupport = 0;
        stats.mTooSteep = 12;
        EXPECT_EQ(failure(), Reason::TooSteep);
        stats.mRejected = 1;
        EXPECT_EQ(failure(), Reason::NoConnection);
    }

    TEST(AutoWalkJourney, ReportsBlockedDropAndUnfinishedSearchForAnotherEntry)
    {
        using Reason = WalkBlockage::Type;
        JourneyStats stats;
        auto failure = [&] { return stats.failure({ 0, 0, 800 }, {}, 130, false, true); };
        stats.mLimited = true;
        EXPECT_EQ(failure(), Reason::EntrySearchLimit);
        stats.mBlockedDrops = 3;
        EXPECT_EQ(failure(), Reason::BlockedLandingSearchLimit);
        EXPECT_TRUE(isIncompleteRoute(failure()));
        EXPECT_STREQ(walkFailureKey(failure()), "AutoWalkBlockedLandingSearchLimit");
        stats.mWaterDepartures = 1;
        EXPECT_EQ(failure(), Reason::EntrySearchLimit);
        stats.mWaterDepartures = 0;
        stats.mEntries = 1;
        EXPECT_EQ(failure(), Reason::SwimSearchLimit);
        stats.mDiveExpanded = 1;
        EXPECT_EQ(failure(), Reason::DiveSearchLimit);
    }

    TEST(AutoWalkJourney, IncompleteSearchExplainsOnlyTheUnfinishedTransition)
    {
        using Reason = WalkBlockage::Type;
        JourneyStats stats;
        const osg::Vec3f high(0, 0, 300);
        stats.mBlockedDrops = 1;
        EXPECT_EQ(stats.failure(high, {}, 130, false, false), Reason::BlockedLanding);
        stats.mNearest = high;
        stats.mLimited = true;
        EXPECT_EQ(stats.failure(high, {}, 130, false, false), Reason::DescentSearchLimit);
        stats.mNearest = {};
        EXPECT_EQ(stats.failure({}, high, 130, false, false), Reason::AscentSearchLimit);
        EXPECT_EQ(stats.failure({}, {}, 130, false, false), Reason::SearchLimit);
        EXPECT_EQ(stats.failure({}, {}, 130, false, true), Reason::EntrySearchLimit);
        EXPECT_EQ(stats.failure({}, {}, 130, true, false), Reason::ExitSearchLimit);
        EXPECT_EQ(stats.failure({}, {}, 130, true, true), Reason::SwimSearchLimit);
        EXPECT_TRUE(isIncompleteRoute(Reason::SwimSearchLimit));
        EXPECT_STREQ(walkFailureKey(Reason::SwimSearchLimit), "AutoWalkSwimSearchLimit");
        stats.mEntries = stats.mExits = 1;
        EXPECT_EQ(stats.failure({}, {}, 130, false, true), Reason::SwimSearchLimit);
        EXPECT_EQ(stats.failure({}, {}, 130, true, false), Reason::SearchLimit);
        stats.mDiveBlocked = 2;
        EXPECT_EQ(stats.failure({}, {}, 130, true, true), Reason::DiveSearchLimit);
        EXPECT_TRUE(isIncompleteRoute(Reason::AscentSearchLimit));
        EXPECT_FALSE(isIncompleteRoute(Reason::CannotDive));
    }

    TEST(AutoWalkJourney, ConnectsGapSwimAndSecondLaunchButOnlyReturnsTheFirstDecision)
    {
        Waterfront world;
        world.mWidth = 40;
        const auto hole
            = [](const osg::Vec3f& p) { return (p.y() > 90 && p.y() < 180) || (p.y() > 620 && p.y() < 700); };
        const WalkSurface land{ world, { 22, 22, 65 },
            [&](const osg::Vec3f& p) { return hole(p) || (p.y() > 300 && p.y() < 450); } };
        const WalkSurface channel{ world, land.mHalf, hole };
        bool second = false;
        bool resumed = false;
        const JourneyGraph graph{ land, channel, [](const auto& p) { return p.y() >= 500; },
            [](const auto&) { return false; }, [](const auto& p, bool wet) { return p.y() > 810 && !wet; },
            [&](const auto& from, const auto& lip, const osg::Vec3f& dir, float distance, bool blocked) {
                if (blocked || dir.y() < 0.99f || (lip.y() > 500 && !second))
                    return std::unique_ptr<CrossingPlan>{};
                auto plan = std::make_unique<CrossingPlan>();
                plan->mApproach.push_back(from);
                plan->mGap = 90;
                if (lip.y() > 500 && !resumed)
                    EXPECT_GT(distance, 500);
                plan->mDamage = 3;
                plan->mPath.emplace_back(0.f, lip.y() < 500 ? 240.f : 750.f, 0.f);
                return plan;
            } };
        const osg::Vec3f goal(0, 850, 0);
        JourneyStats stats;
        EXPECT_TRUE(findJourney(graph, {}, goal, true, 300, stats).empty());
        EXPECT_TRUE(findJourney(graph, {}, goal, false, 300, stats).empty());
        second = true;
        const auto journey = findJourney(graph, {}, goal, false, 300, stats);
        ASSERT_FALSE(journey.empty());
        EXPECT_GT(stats.mEntries, 0u);
        EXPECT_GT(stats.mExits, 0u);
        EXPECT_GE(stats.mLaunches, 2u);
        CrossingPlan first;
        firstLeg(journey, first);
        ASSERT_EQ(first.mPath.size(), 1u);
        EXPECT_EQ(first.mPath.back().y(), 240);
        EXPECT_EQ(first.mGap, 90);
        EXPECT_EQ(first.mWater, 0);

        CrossingPlan next;
        next.mStart = first.mPath.back();
        resumed = true;
        const auto rest = findJourney(graph, next.mStart, goal, false, 300, stats);
        ASSERT_FALSE(rest.empty());
        firstLeg(rest, next);
        ASSERT_FALSE(next.mPath.empty());
        EXPECT_GE(next.mPath.back().y(), 500);
        EXPECT_LT(next.mPath.back().y(), 620);
        EXPECT_GT(next.mWater, 0);
        EXPECT_EQ(next.mGap, 0);
    }

    TEST(AutoWalkCrossing, SwimCorrectionRejoinsTheSameLegBeforeTheExit)
    {
        Crossing crossing;
        crossing.mCommitted = true;
        crossing.mPlan.mWater = 850.f;
        crossing.mPlan.mPath = { { 0, 65, 0 }, { 0, 700, 0 }, { 120, 765, 34 } };
        const auto rightBlocked
            = [](const auto& from, const auto& to) { return from.x() <= 0.f && to.x() <= 0.f && to.y() < 350.f; };
        const auto path = swimDetour(crossing, {}, 25.f, rightBlocked);
        ASSERT_EQ(path.size(), 5u);
        EXPECT_LT(path[0].x(), 0.f);
        EXPECT_LT(path[1].x(), 0.f);
        EXPECT_EQ(path[2].x(), 0.f);
        EXPECT_GT(path[2].y(), 65.f);
        EXPECT_EQ(path[3], crossing.mPlan.mPath[1]);
        EXPECT_EQ(path.back(), crossing.mPlan.mPath.back());
        crossing.mDetouredAt = remainingWalkDistance({}, crossing.mPlan.mPath);
        EXPECT_TRUE(swimDetour(crossing, {}, 25.f, rightBlocked).empty());
        crossing.mDetouredAt += 300.f;
        EXPECT_FALSE(swimDetour(crossing, {}, 25.f, rightBlocked).empty());
        EXPECT_TRUE(swimDetour(crossing, {}, 25.f, [](const auto&, const auto& p) { return p.x() != 0.f; }).empty());
    }

    TEST(AutoWalkCrossing, DrowningBelongsOnlyToTheCommittedSwimOrDive)
    {
        Crossing crossing;
        crossing.mPlan.mWater = 1500.f;
        crossing.mConfirmed = true;
        EXPECT_FALSE(crossing.committedToWater()); // A slip on the approach.
        crossing.mCommitted = true;
        EXPECT_TRUE(crossing.committedToWater()); // A collapse on the surface.
        crossing.mPlan.mWater = 0.f;
        crossing.mPlan.mDepth = 500.f;
        EXPECT_TRUE(crossing.committedToWater()); // A dive straight down.
        crossing.mPlan.mDepth = 0.f;
        crossing.mPlan.mDrop = 500.f;
        EXPECT_FALSE(crossing.committedToWater()); // A missed ledge.
        crossing.mPlan.mDrop = 0.f;
        crossing.mPlan.mTerrain = { "Lava" };
        EXPECT_FALSE(crossing.committedToWater());
    }

    TEST(AutoWalkCrossing, SwimCorrectionKeepsEveryTurnOfAnApprovedDive)
    {
        Crossing crossing;
        crossing.mCommitted = true;
        auto& plan = crossing.mPlan;
        plan.mWater = 410.f;
        plan.mDepth = 230.f;
        plan.mDiveTurns = 1;
        plan.mPath = { { 0, 60, 0 }, { 10, 90, -110 }, { 120, 140, -230 } };
        const auto find = [&] {
            return swimDetour(crossing, {}, 25.f,
                [](const auto& from, const auto& to) { return from.x() <= 0.f && to.x() <= 0.f && to.z() == 0.f; });
        };
        auto path = find();
        ASSERT_EQ(path.size(), 4u);
        EXPECT_LT(path.front().x(), 0.f);
        path.pop_front();
        EXPECT_EQ(path, plan.mPath);
        EXPECT_TRUE(swimDetour(crossing, {}, 25.f, [](const auto&, const auto& to) { return to.x() != 0.f; }).empty());
        plan.mPath.push_front({ 0, 45, 0 });
        EXPECT_TRUE(find().empty());
        plan.mPath.pop_front();
        plan.mPath.pop_front();
        EXPECT_TRUE(find().empty());
    }

    TEST(AutoWalkCrossing, SurfaceDetourBeforeADivePreservesTheDescent)
    {
        Crossing crossing;
        auto& plan = crossing.mPlan;
        plan.mWater = 850.f;
        plan.mDepth = 350.f;
        plan.mDiveTurns = 1;
        plan.mPath = { { 0, 250, 0 }, { 0, 550, 0 }, { 0, 600, -120 }, { 0, 660, -350 } };
        const auto find = [&] {
            return swimDetour(crossing, {}, 25.f,
                [](const auto& from, const auto& to) { return to.z() == 0.f && from.x() <= 0.f && to.x() <= 0.f; });
        };
        crossing.mCommitted = true;
        crossing.mConfirmed = true;
        EXPECT_TRUE(find().empty()); // Still on the bank.
        crossing.mLeftBank = true;
        const auto leg = find();
        ASSERT_EQ(leg.size(), plan.mPath.size() + 3);
        EXPECT_TRUE(std::equal(plan.mPath.rbegin(), plan.mPath.rend(), leg.rbegin()));
        plan.mPath.front().y() = 50.f;
        const auto turn = find();
        ASSERT_EQ(turn.size(), plan.mPath.size() + 2);
        EXPECT_TRUE(std::equal(plan.mPath.rbegin(), plan.mPath.rend() - 1, turn.rbegin()));
        plan.mEffects.mWaterBreathing = { 12.f, 8.f };
        EXPECT_FALSE(find().empty());
        plan.mEffects = {};
        plan.mPath.pop_front();
        // Rejoin a long final surface leg before descending, even when
        // the dive point is already the very next waypoint.
        const auto last = find();
        ASSERT_EQ(last.size(), plan.mPath.size() + 3);
        EXPECT_TRUE(std::equal(plan.mPath.rbegin(), plan.mPath.rend(), last.rbegin()));
        EXPECT_LT(last[2].y(), plan.mPath.front().y());
        EXPECT_EQ(last[2].z(), 0.f);
        plan.mPath.pop_front();
        EXPECT_TRUE(find().empty()); // Cannot take a shortcut to a submerged turn.
    }

    TEST(AutoWalkCrossing, ABlockedRejoinCanOnlyShortenACheckedSurfaceLegAfterProgress)
    {
        Crossing state;
        state.mConfirmed = state.mCommitted = state.mLeftBank = true;
        auto& plan = state.mPlan;
        plan.mWater = 800.f;
        plan.mDepth = 250.f;
        plan.mPath = { { 0, 80, 0 }, { 500, 140, 0 }, { 500, 140, -250 } };
        const auto open = [&](const auto& from, const auto& to) { return from == osg::Vec3f() && to == plan.mPath[1]; };
        state.mDetouredAt = remainingWalkDistance({}, plan.mPath);
        EXPECT_TRUE(swimDetour(state, {}, 25.f, open).empty());
        state.mDetouredAt += 50.f;
        EXPECT_TRUE(swimDetour(state, {}, 25.f, [](const auto&, const auto&) { return false; }).empty());
        auto path = swimDetour(state, {}, 25.f, open);
        plan.mPath.pop_front();
        EXPECT_EQ(path, plan.mPath);
        plan.mPath.front() = { 0, 70, 0 };
        state.mDetouredAt = remainingWalkDistance({}, plan.mPath) + 60.f;
        EXPECT_TRUE(swimDetour(state, {}, 25.f, open).empty()); // Keep the dive point.
    }

    TEST(AutoWalkCrossing, SwimmerCanShortenTheDetourAfterFinishingTheSidewaysStroke)
    {
        Crossing state;
        state.mConfirmed = state.mCommitted = state.mLeftBank = true;
        auto& plan = state.mPlan;
        plan.mWater = 800.f;
        plan.mDepth = 250.f;
        plan.mPath = { { 0, 800, 0 }, { 0, 800, -250 } };
        const auto open = [](const auto&, const auto& to) { return to.z() == 0.f; };
        auto bypass = swimDetour(state, {}, 25.f, open);
        ASSERT_EQ(bypass.size(), 5u);
        state.useSwimDetour({}, bypass, false);
        EXPECT_TRUE(swimDetour(state, {}, 25.f, open).empty());

        const auto side = plan.mPath.front();
        plan.mPath.pop_front();
        EXPECT_GT(remainingWalkDistance(side, plan.mPath), state.mDetouredAt);
        EXPECT_TRUE(swimDetour(state, side, 25.f, [](const auto&, const auto&) { return false; }).empty());
        auto direct = swimDetour(state, side, 25.f, open);
        plan.mPath.pop_front();
        ASSERT_EQ(direct, plan.mPath);
        EXPECT_EQ(direct.front(), bypass[2]);
    }

    TEST(AutoWalkCrossing, ABlockedFirstStrokeCanTryTheOtherSideOfTheSameSurfaceDetourOnce)
    {
        Crossing state;
        state.mConfirmed = state.mCommitted = state.mLeftBank = true;
        auto& plan = state.mPlan;
        plan.mWater = 850.f;
        plan.mDepth = 250.f;
        plan.mDiveTurns = 1;
        plan.mPath = { { 0, 800, 0 }, { 0, 820, -90 }, { 0, 850, -250 } };
        const auto open = [](const auto&, const auto& to) { return to.z() == 0.f; };
        const float initial = remainingWalkDistance({}, plan.mPath);
        auto right = swimDetour(state, {}, 25.f, open);
        ASSERT_EQ(right.size(), 6u);
        ASSERT_GT(right.front().x(), 0.f);
        state.useSwimDetour({}, right, false);
        EXPECT_TRUE(swimDetour(state, {}, 25.f, open).empty());
        state.mStall = 1.f;
        for (int blocked = 0; blocked < 3; ++blocked)
        {
            int segment = 0;
            const auto obstructed = [&](const auto&, const auto&) { return segment++ % (blocked + 1) != blocked; };
            EXPECT_TRUE(swimDetour(state, {}, 25.f, obstructed).empty());
            EXPECT_EQ(segment, 2 * (blocked + 1));
        }
        auto left = swimDetour(state, {}, 25.f, open);
        ASSERT_EQ(left.size(), right.size());
        EXPECT_LT(left.front().x(), 0.f);
        EXPECT_LT(left[1].x(), 0.f);
        EXPECT_TRUE(std::equal(left.begin() + 2, left.end(), right.begin() + 2));
        state.useSwimDetour({}, std::move(left), false);
        EXPECT_FLOAT_EQ(state.mDetouredAt, initial);
        state.mStall = 1.f;
        EXPECT_TRUE(swimDetour(state, {}, 25.f, open).empty());
    }

    TEST(AutoWalkCrossing, SlidingAlongABlockerCanLeaveRoomForAShorterTurnOnTheOtherSide)
    {
        Crossing state;
        state.mConfirmed = state.mCommitted = state.mLeftBank = true;
        auto& plan = state.mPlan;
        plan.mWater = 850.f;
        plan.mDepth = 250.f;
        plan.mPath = { { 0, 800, 0 }, { 0, 850, -250 } };
        constexpr float radius = 25.f;
        const auto clear = [](const auto&, const auto& to) { return to.z() == 0.f; };
        auto right = swimDetour(state, {}, radius, clear);
        ASSERT_EQ(right.size(), 5u);
        state.useSwimDetour({}, right, false);
        state.mStall = 1.f;
        // A little backward drift makes the original width too costly.
        const osg::Vec3f pos(20, -8, 0);
        const auto left = swimDetour(state, pos, radius, clear);
        ASSERT_EQ(left.size(), right.size());
        EXPECT_LT(left.front().x(), 0.f);
        EXPECT_LT((left.front() - pos).length(), right.front().length());
        EXPECT_TRUE(std::equal(left.begin() + 2, left.end(), right.begin() + 2));
        EXPECT_LE(remainingWalkDistance(pos, left), state.mDetouredAt + 6 * radius);
        EXPECT_TRUE(swimDetour(state, { 20, -30, 0 }, radius, clear).empty());
    }

    TEST(AutoWalkCrossing, ASecondBlockerCanInterceptTheOriginalSwimAfterRejoining)
    {
        Crossing state;
        state.mConfirmed = state.mCommitted = state.mLeftBank = true;
        auto& plan = state.mPlan;
        plan.mWater = 1000.f;
        plan.mDepth = 230.f;
        plan.mPath = { { 0, 1000, 0 }, { 0, 1000, -230 } };
        state.mDetouredAt = remainingWalkDistance({}, plan.mPath);
        const auto swim = [&](float distance) {
            return swimDetour(state, { 0, distance, 0 }, 25.f, [](const auto&, const auto& to) { return to.z() == 0; });
        };
        EXPECT_TRUE(swim(90.f).empty());
        const auto around = swim(125.f);
        ASSERT_GT(around.size(), plan.mPath.size());
        EXPECT_TRUE(std::equal(plan.mPath.rbegin(), plan.mPath.rend(), around.rbegin()));
        plan.mPath = around;
        EXPECT_TRUE(swim(125.f).empty());
    }

    constexpr auto openWater = [](const osg::Vec3f&, const osg::Vec3f&) { return true; };

    TEST(AutoWalkCrossing, AnObstructedFinalDiveStrokeCanOnlyShortenToACheckedPoint)
    {
        Crossing state;
        auto& plan = state.mPlan;
        plan.mDepth = 500.f;
        plan.mPath = { { 100, 0, -300 }, { 130, 0, -450 } };
        const osg::Vec3f pos(90, 0, -420);
        const auto clear = [](const auto&) { return true; };
        state.mConfirmed = state.mCommitted = true;
        EXPECT_FALSE(adjustDiveFinish(state, pos, 25.f, openWater, clear));
        state.mDiving = true;
        EXPECT_FALSE(adjustDiveFinish(state, pos, 25.f, openWater, clear));
        plan.mPath.pop_front();
        EXPECT_FALSE(adjustDiveFinish(state, { 50, 0, -420 }, 25.f, openWater, clear));
        EXPECT_FALSE(adjustDiveFinish(state, { 90, 0, -460 }, 25.f, openWater, clear));
        EXPECT_FALSE(adjustDiveFinish(state, pos, 25.f, openWater, [](const auto&) { return false; }));
        EXPECT_EQ(plan.mPath.front(), osg::Vec3f(130, 0, -450));
        auto shelf = state;
        EXPECT_TRUE(adjustDiveFinish(shelf, pos, 25.f, openWater, [](const auto& p) { return p.z() > -440; }));
        EXPECT_EQ(shelf.mPlan.mPath.front(), osg::Vec3f(90, 0, -435));
        EXPECT_TRUE(adjustDiveFinish(state, pos, 25.f, openWater, [](const auto& p) { return p.x() > 100; }));
        EXPECT_EQ(plan.mPath.front(), osg::Vec3f(110, 0, -450));
        EXPECT_FALSE(adjustDiveFinish(state, pos, 25.f, openWater, clear));
    }

    TEST(AutoWalkCrossing, VerticalDiveCanAngleTheLastStrokeWithoutSpendingMoreAirOrGoingDeeper)
    {
        Crossing crossing;
        crossing.mConfirmed = crossing.mCommitted = crossing.mDiving = true;
        crossing.mPlan.mDepth = 500.f;
        const osg::Vec3f end(25, 30, -440);
        const osg::Vec3f pos(25, 30, -350);
        crossing.mPlan.mPath = { end };
        const auto original = crossing;
        const auto checked = [&](const auto& point) {
            EXPECT_LT((point - pos).length(), (end - pos).length());
            EXPECT_GE(point.z(), end.z());
            return point.x() < pos.x() - 10.f && point.z() < -430.f;
        };
        EXPECT_FALSE(adjustDiveFinish(crossing, { 25, 30, -250 }, 25.f, openWater, checked));
        EXPECT_FALSE(adjustDiveFinish(crossing, pos, 25.f, openWater, [](const auto&) { return false; }));
        EXPECT_EQ(crossing.mPlan.mPath, original.mPlan.mPath);
        ASSERT_TRUE(adjustDiveFinish(crossing, pos, 25.f, openWater, checked));
        EXPECT_TRUE(checked(crossing.mPlan.mPath.front()));
        EXPECT_FALSE(adjustDiveFinish(crossing, pos, 25.f, openWater, checked));
    }

    TEST(AutoWalkCrossing, SidewaysDriftOnTheLastDiveStrokeCanStillEndInReach)
    {
        Crossing crossing;
        crossing.mConfirmed = crossing.mCommitted = crossing.mDiving = true;
        crossing.mPlan.mDepth = 480.f;
        const osg::Vec3f pos(0, 0, -460);
        const osg::Vec3f end(40, 0, -480);
        crossing.mPlan.mPath = { end };
        const auto clear = [&](const auto& p) {
            EXPECT_LT((p - pos).length(), (end - pos).length());
            EXPECT_GE(p.z(), end.z());
            return p.x() > 10 && p.y() > 10;
        };
        ASSERT_TRUE(adjustDiveFinish(crossing, pos, 25.f, openWater, clear));
        EXPECT_TRUE(clear(crossing.mPlan.mPath.front()));
    }

    TEST(AutoWalkCrossing, TheLastStrokeCanTurnWithinOneRadius)
    {
        Crossing state;
        state.mConfirmed = state.mCommitted = state.mDiving = true;
        state.mPlan.mDepth = 250.f;
        const osg::Vec3f pos(0, 0, -220);
        const osg::Vec3f goal(15, 0, -235);
        state.mPlan.mPath = { goal };
        const auto inReach = [&](const auto& p) {
            EXPECT_LT((p - pos).length(), (goal - pos).length());
            EXPECT_GE(p.z(), goal.z());
            return std::abs(p.y()) > 4.f || p == (pos + goal) * 0.5f;
        };
        ASSERT_TRUE(adjustDiveFinish(state, pos, 25.f, openWater, inReach));
        EXPECT_GT(std::abs(state.mPlan.mPath.front().y()), 4.f);
    }

    TEST(AutoWalkCrossing, ASecondShoveRequiresMeasurableProgressOnTheNewStroke)
    {
        Crossing state;
        state.mConfirmed = state.mCommitted = state.mDiving = true;
        state.mPlan.mDepth = 350.f;
        state.mPlan.mPath = { { 40, 0, -350 } };
        const auto adjust = [&](const osg::Vec3f& pos) {
            return adjustDiveFinish(state, pos, 25.f, openWater, [](const auto&) { return true; });
        };
        ASSERT_TRUE(adjust({ 0, 0, -290 }));
        const float initial = state.mLastDiveStroke;
        EXPECT_FALSE(adjust({ 0, 0, -294 }));
        ASSERT_TRUE(adjust({ -15, 0, -330 }));
        EXPECT_LT(state.mLastDiveStroke, initial);
        EXPECT_FALSE(adjust({ -15, 0, -330 }));
    }

    TEST(AutoWalkCrossing, AShiftAboveAShelfNeedsTwoClearStrokesWithinTheRemainingDistance)
    {
        Crossing state;
        state.mConfirmed = state.mCommitted = state.mDiving = true;
        state.mPlan.mDepth = 250.f;
        const osg::Vec3f pos(0, 0, -200);
        const osg::Vec3f goal(25, 0, -245);
        state.mPlan.mPath = { goal };
        const auto inReach = [](const auto& p) { return p.x() >= 15 && p.z() < -230; };
        const auto across = [](const auto& from, const auto& to) { return from.z() == to.z(); };
        EXPECT_FALSE(adjustDiveFinish(state, pos, 25.f, across, inReach));
        EXPECT_EQ(state.mPlan.mPath.front(), goal);
        const auto around = [&](const auto& a, const auto& b) { return across(a, b) || a.x() > 15.f; };
        ASSERT_TRUE(adjustDiveFinish(state, pos, 25.f, around, inReach));
        const auto& path = state.mPlan.mPath;
        ASSERT_EQ(path.size(), 2u);
        EXPECT_EQ(state.mPlan.divePoints(), 2u);
        EXPECT_TRUE(across(pos, path.front()));
        EXPECT_TRUE(around(path.front(), path.back()));
        EXPECT_TRUE(inReach(path.back()));
        EXPECT_LT(remainingWalkDistance(pos, path), (goal - pos).length());
        EXPECT_GE(path.back().z(), goal.z());
    }

    TEST(AutoWalkCrossing, TimeUninterruptedFallsUsingGravityAndTheFallSpeedLimit)
    {
        EXPECT_FLOAT_EQ(freeFallSeconds(0.f), 0.f);
        EXPECT_FLOAT_EQ(freeFallSeconds(Constants::GravityUnits / 2), 1.f);
        const float maximum = -Constants::MaxFallSpeed;
        const float time = maximum / Constants::GravityUnits;
        const float length = maximum * time / 2;
        EXPECT_NEAR(freeFallSeconds(length), time, 0.001f);
        EXPECT_NEAR(freeFallSeconds(length + maximum), time + 1.f, 0.001f);
        EXPECT_TRUE((CrossingEffect{ 1.f, 5.f }).covers(freeFallSeconds(1100.f)));
    }

    TEST(AutoWalkCrossing, WadingAroundASnagDoesNotReturnToTheSameBlockedTurn)
    {
        Crossing crossing;
        auto& plan = crossing.mPlan;
        plan.mWater = 800.f;
        plan.mDepth = 250.f;
        plan.mPath = { { 20, -4, -12 }, { 20, 18, -16 }, { 30, 190, -200 } };
        const auto find = [&](bool direct) {
            return swimDetour(
                crossing, {}, 25.f,
                [&](const auto& from, const auto& to) {
                    return to.z() >= -16.f && (direct || from != osg::Vec3f() || to != plan.mPath[1]);
                },
                true);
        };
        crossing.mCommitted = true;
        EXPECT_TRUE(find(true).empty());
        crossing.mConfirmed = true;
        const auto next = find(true);
        ASSERT_EQ(next.size(), 2u);
        EXPECT_EQ(next.front(), plan.mPath[1]);
        EXPECT_EQ(next.back(), plan.mPath.back());
        const auto around = find(false);
        ASSERT_EQ(around.size(), 3u);
        EXPECT_NE(around.front(), plan.mPath.front());
        EXPECT_EQ(around[1], plan.mPath[1]);
        EXPECT_EQ(around.back(), plan.mPath.back());
        plan.mBankStep = true;
        EXPECT_TRUE(find(true).empty());
        plan.mBankStep = false;
        plan.mPath.pop_front();
        EXPECT_TRUE(find(true).empty());
    }

    TEST(AutoWalkCrossing, AShortStepAroundAShoalStaysInsideTheApprovedSwim)
    {
        Crossing crossing;
        auto& plan = crossing.mPlan;
        plan.mWater = 800.f;
        plan.mDepth = 250.f;
        plan.mPath = { { 0, 40, -8 }, { 10, 90, -8 }, { 30, 190, -200 } };
        const auto find = [&] {
            return swimDetour(
                crossing, {}, 25.f, [](const auto& from, const auto& to) { return from.x() <= 0.f && to.x() <= 0.f; },
                true);
        };
        crossing.mCommitted = true;
        EXPECT_TRUE(find().empty());
        crossing.mConfirmed = true;
        EXPECT_TRUE(find().empty());
        crossing.mLeftBank = true;
        auto around = find();
        ASSERT_EQ(around.size(), plan.mPath.size() + 1);
        EXPECT_LT(around.front().x(), 0.f);
        around.pop_front();
        EXPECT_EQ(around, plan.mPath);
        // A trapped foot sometimes has to move sideways before it can
        // advance. A clear departure is not enough without a way back.
        const auto side = swimDetour(
            crossing, {}, 25.f,
            [](const auto& from, const auto& to) { return from.x() < 0.f || (to.y() == 0.f && to.x() < 0.f); }, true);
        ASSERT_EQ(side.size(), plan.mPath.size() + 1);
        EXPECT_EQ(side.front().y(), 0.f);
        EXPECT_LT(side.front().x(), 0.f);
        const auto stepBack = swimDetour(
            crossing, {}, 25.f,
            [&](const auto& from, const auto& to) {
                return from == osg::Vec3f() ? to.y() < -25.f : to == plan.mPath.front();
            },
            true);
        ASSERT_EQ(stepBack.size(), plan.mPath.size() + 1);
        EXPECT_LT(stepBack.front().y(), -25.f);
        EXPECT_EQ(stepBack[1], plan.mPath.front());
        EXPECT_TRUE(swimDetour(
            crossing, {}, 25.f, [](const auto& from, const auto&) { return from == osg::Vec3f(); }, true)
                        .empty()); // Cannot rejoin.
        plan.mEffects.mWaterBreathing = { 10.f, 4.f };
        EXPECT_FALSE(find().empty());
        plan.mEffects = {};
        // An occupied surface position can be bypassed, but the
        // next position (the start of the dive) must still be reached.
        auto past = swimDetour(
            crossing, {}, 25.f, [&](const auto&, const auto& to) { return to != plan.mPath.front(); }, true);
        ASSERT_EQ(past.size(), plan.mPath.size());
        EXPECT_EQ(past[1], plan.mPath[1]);
        EXPECT_EQ(past.back(), plan.mPath.back());
        const auto corner = swimDetour(
            crossing, {}, 25.f,
            [&](const auto& from, const auto& to) {
                if (to == plan.mPath.front())
                    return false;
                return to.x() < 0.f || (to == plan.mPath[1] && from.y() > plan.mPath.front().y());
            },
            true);
        ASSERT_EQ(corner.size(), plan.mPath.size() + 1);
        EXPECT_LT(corner[0].x(), 0.f);
        EXPECT_LT(corner[1].x(), 0.f);
        EXPECT_GT(corner[1].y(), plan.mPath.front().y());
        EXPECT_EQ(corner[2], plan.mPath[1]);
        EXPECT_EQ(corner.back(), plan.mPath.back());
        plan.mPath.front().y() = 550.f;
        const auto longLeg = find();
        ASSERT_EQ(longLeg.size(), plan.mPath.size() + 2);
        EXPECT_FLOAT_EQ(longLeg[1].y(), 75.f);
        EXPECT_EQ(longLeg[2], plan.mPath[0]);
        EXPECT_TRUE(swimDetour(
            crossing, {}, 25.f, [](const auto&, const auto& to) { return to.y() < 60.f; }, true)
                        .empty());
        plan.mPath.front().y() = 15.f;
        EXPECT_FALSE(find().empty());
        plan.mDrop = 180.f;
        EXPECT_TRUE(find().empty());
        plan.mDrop = 0.f;
        crossing.mDetouredAt = 280.f;
        EXPECT_TRUE(find().empty());
        crossing.mDetouredAt = 1000.f;
        plan.mDiveTurns = 1;
        EXPECT_TRUE(find().empty());
        plan.mDepth = 0.f;
        EXPECT_TRUE(find().empty());
    }

    TEST(AutoWalkCrossing, SwimCorrectionPreservesLaunchLandingAndDiveWithTimedBreathing)
    {
        Crossing crossing;
        auto& plan = crossing.mPlan;
        plan.mWater = 700.f;
        plan.mPath = { { 0, 700, 0 } };
        const auto find = [&] { return swimDetour(crossing, {}, 25.f, [](const auto&, const auto&) { return true; }); };
        EXPECT_TRUE(find().empty());
        crossing.mCommitted = true;
        ASSERT_EQ(find().size(), 4u);
        EXPECT_EQ(find().back(), plan.mPath.back());
        plan.mDrop = 120.f;
        EXPECT_TRUE(find().empty());
        plan.mDrop = 0.f;
        plan.mDepth = 150.f;
        EXPECT_TRUE(find().empty());
        plan.mDepth = 0.f;
        plan.mEffects.mWaterBreathing = { 10.f, 4.f };
        EXPECT_FALSE(find().empty());
        plan.mEffects = {};
        plan.mPath = { { 0, 75, 0 } };
        EXPECT_TRUE(find().empty());
    }

    TEST(AutoWalkCrossing, WaterSupportIsLocalAndNeverChangesOrdinaryRecovery)
    {
        Waterfront world;
        world.mEnd = 50;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto& p) { return p.z() < -100.f; } };
        auto channel = dry;
        channel.mDeepWater = [](const auto&) { return false; };
        channel.mWaterFloor = [](const auto&) { return -120.f; };
        EXPECT_FALSE(channel.step({ 0, 40, 0 }, { 0, 60, 0 }, true)); // Drop, not a gradual entry.
        EXPECT_TRUE(channel.connects({ 0, 80, -120 }, { 0, 180, -120 }));
        EXPECT_FALSE(dry.connects({ 0, 80, -120 }, { 0, 180, -120 }));
        EXPECT_FALSE(dry.safeJumpDuration({}, { 0, 1, 0 }, 300.f, 320.f));

        // Crossing support stays below a bridge, with headroom checked throughout.
        world.mEnd = 200.f;
        EXPECT_TRUE(channel.connects({}, { 0, 120, 0 }));
        world.mCeiling = 110.f;
        EXPECT_FALSE(channel.connects({}, { 0, 120, 0 }));
    }

    TEST(AutoWalkDive, StartsFromTheConnectedSideAndKeepsTurnsUnderAnOverhang)
    {
        const osg::Vec3f goal(0, 400, -160);
        const auto clear = [](const osg::Vec3f& from, const osg::Vec3f& to) {
            for (int i = 0; i <= 20; ++i)
            {
                const auto p = from + (to - from) * (i / 20.f);
                if (std::abs(p.x()) > 60.f || p.z() > 0.f || p.z() < -240.f)
                    return false;
                if (p.y() > 90.f && p.y() < 200.f && p.z() > -120.f)
                    return false;
            }
            return true;
        };
        const std::array<DiveStart, 2> starts{ { { 7, { 200, 320, 0 }, 0.f }, { 19, {}, 200.f } } };
        DiveSearch dive{ goal, 20.f, clear, [&](const auto& p) -> std::optional<osg::Vec3f> {
                            return clear(p, goal) ? std::optional(goal) : std::nullopt;
                        } };
        EXPECT_FALSE(clear(starts[1].mPoint, goal));
        EXPECT_EQ(dive.find(starts, 128), 19u);
        ASSERT_GT(dive.mPath.size(), 1u);
        EXPECT_EQ(dive.mPath.back(), goal);
        auto previous = starts[1].mPoint;
        for (const auto& p : dive.mPath)
        {
            EXPECT_TRUE(clear(previous, p));
            previous = p;
        }
        EXPECT_FALSE(dive.mLimited);
        EXPECT_LE(dive.mExpanded, 128u);
        EXPECT_EQ(dive.mOrigins, 2u);
        EXPECT_FALSE(dive.find({}, 128));
        EXPECT_TRUE(dive.mPath.empty());
    }

    TEST(AutoWalkDive, SharesALimitAcrossAllConnectedStartsAndNeverReturnsAPartialDive)
    {
        const std::array<DiveStart, 3> starts{ { { 0, {}, 0 }, { 3, { 90, 0, 0 }, 90 }, { 4, { -80, 0, 0 }, 80 } } };
        DiveSearch dive{ { 0, 600, -200 }, 32.f, [](const auto&, const auto& to) { return to.z() <= 0.f; },
            [](const auto&) { return std::nullopt; } };
        EXPECT_FALSE(dive.find(starts, 12));
        EXPECT_TRUE(dive.mPath.empty());
        EXPECT_TRUE(dive.mLimited);
        EXPECT_EQ(dive.mExpanded, 12u);
        EXPECT_GT(dive.mBlocked, 0u);
        dive.mClear = [](const auto&, const auto&) { return false; };
        EXPECT_FALSE(dive.find(starts, 12));
        EXPECT_FALSE(dive.mLimited);
        EXPECT_EQ(dive.mExpanded, starts.size());
    }

    TEST(AutoWalkDive, BreathIncludesEverySubmergedTurnAndExcludesTheSurfaceApproach)
    {
        CrossingPlan plan;
        plan.mPath = { { 1000, 0, 0 }, { 1000, 0, -180 }, { 1400, 0, -180 }, { 1400, 240, -180 } };
        plan.mDepth = 180;
        plan.mDiveTurns = 2;
        EXPECT_FLOAT_EQ(plan.diveDistance(), 820.f);
        EXPECT_TRUE(estimateDive(10, plan.diveDistance() / 100, 17, {}, 3).shortOfAir());
        EXPECT_FALSE(estimateDive(10, plan.diveDistance() / 100, 19, {}, 3).shortOfAir());
        plan.mPath.pop_front();
        plan.mStart = { 1000, 0, 0 };
        EXPECT_FLOAT_EQ(plan.diveDistance(), 820.f);
        Crossing state;
        state.mPlan = plan;
        state.mCommitted = true;
        EXPECT_EQ(state.stallReason(), WalkBlockage::Type::DiveStalled);
        auto changed = plan;
        --changed.mDiveTurns;
        EXPECT_EQ(plan.confirmationFailure(changed), WalkBlockage::Type::ChannelChanged);
        changed = plan;
        changed.mPath[1].x() += 100.f;
        EXPECT_FALSE(plan.sameCrossing(changed));
        plan.mDepth = 0;
        EXPECT_EQ(plan.divePoints(), 0u);
        EXPECT_FLOAT_EQ(plan.diveDistance(), 0.f);
    }

    TEST(AutoWalkDive, UsesOrdinaryBreathAfterProtectionExpires)
    {
        const auto unprotected = estimateDive(65, 11, 20, {}, 3);
        EXPECT_TRUE(unprotected.shortOfAir());
        EXPECT_FLOAT_EQ(unprotected.mDamage, 0);
        EXPECT_FLOAT_EQ(unprotected.mRoundTripDamage, 6);
        const auto shortSpell = estimateDive(65, 11, 20, { 1, 10 }, 3);
        EXPECT_FLOAT_EQ(shortSpell.mCoverage, 0);
        EXPECT_FALSE(unprotected.worsened(shortSpell));
        const auto partial = estimateDive(65, 11, 20, { 1, 70 }, 3);
        EXPECT_FLOAT_EQ(partial.mCoverage, 5);
        EXPECT_FALSE(partial.shortOfAir());
        EXPECT_TRUE(unprotected.worsened(partial));
        EXPECT_FALSE(estimateDive(65, 11, 20, { 1 }, 3).shortOfAir());
        EXPECT_TRUE(estimateDive(0, 9, 20, {}, 3).shortOfAir());
    }

    TEST(AutoWalkDive, AnotherTargetUnderwaterIncludesTheClimbFromTheStartingDepth)
    {
        CrossingPlan plan;
        plan.mStart = { 0, 0, -600 };
        plan.mPath.emplace_back(0.f, 0.f, -900.f);
        plan.mDepth = 900;
        plan.mSubmergedStart = true;
        EXPECT_FLOAT_EQ(plan.diveDistance(), 300.f);
        const auto swim = estimateDive(0, plan.diveDistance() / 100, 10, {}, 3, 6);
        EXPECT_EQ(swim.mSurface, 9);
        EXPECT_EQ(swim.mDamage, 0);
        EXPECT_EQ(swim.mRoundTripDamage, 6);
        EXPECT_TRUE(swim.shortOfAir());
        EXPECT_FALSE(estimateDive(0, 3, 10, {}, 3).shortOfAir());
    }

    TEST(AutoWalkDive, SeparatesOutboundDamageFromTheManualReturn)
    {
        const auto dive = estimateDive(12, 10, 3, { 1, 14 }, 4);
        EXPECT_FLOAT_EQ(dive.mUnderwater, 10);
        EXPECT_FLOAT_EQ(dive.mSurface, 10);
        EXPECT_FLOAT_EQ(dive.mDamage, 20);
        EXPECT_FLOAT_EQ(dive.mRoundTripDamage, 60);
        EXPECT_FALSE(dive.worsened(dive));
        EXPECT_TRUE(dive.worsened(estimateDive(12, 10, 3, { 1, 20 }, 4)));
    }

    TEST(AutoWalkCrossing, AcceptedDangerIsNotAConfirmationFailure)
    {
        CrossingPlan plan;
        plan.mHealth = 20;
        plan.mDrop = 1200;
        plan.mDamage = 30;
        plan.mLowFatigue = true;
        plan.mInCombat = true;
        EXPECT_TRUE(plan.sameCrossing(plan));
        EXPECT_FALSE(plan.riskIncreased(plan));
        plan.mDrop = 0;
        plan.mTerrain = { "field" };
        EXPECT_TRUE(plan.sameCrossing(plan));
        plan.mTerrain.clear();
        plan.mDamage = 0;
        plan.mDive = estimateDive(5, 20, 3, {}, 3);
        EXPECT_TRUE(plan.sameCrossing(plan));
        EXPECT_FALSE(plan.riskIncreased(plan));
    }

    TEST(AutoWalkCrossing, ResumedWaterLandingStopsEvenWithNoSwimLeft)
    {
        CrossingPlan landing;
        landing.mOneWay = true;
        landing.mWater = 80.f;
        EXPECT_TRUE(landing.endsInWater());
        landing.mResume = true;
        landing.mWater = 0.f;
        EXPECT_TRUE(landing.endsInWater());
        EXPECT_EQ(landing.riskName(), "open-water");
        EXPECT_TRUE(landing.sameCrossing(landing));
        auto through = landing;
        through.mOneWay = false;
        EXPECT_FALSE(through.endsInWater());
        EXPECT_FALSE(landing.sameCrossing(through));
        landing.mResume = false;
        EXPECT_FALSE(landing.endsInWater());
    }

    TEST(AutoWalkCrossing, MeasuresOnlyExposedPartsOfTheRemainingPath)
    {
        const std::deque<osg::Vec3f> path{ { 80, 0, 0 }, { 80, 0, 0 }, { 80, 96, 0 } };
        float edge = 48.f;
        const auto exposed = [&](const osg::Vec3f& p) { return p.x() >= edge && p.y() <= 24.f; };
        EXPECT_FLOAT_EQ(fieldExposure({ 0, 0, 0 }, path, exposed), 56.f);
        // Draining queued input on the dry approach does not change exposure.
        EXPECT_FLOAT_EQ(fieldExposure({ 5, 0, 0 }, path, exposed), 56.f);
        edge = 16.f;
        EXPECT_FLOAT_EQ(fieldExposure({ 5, 0, 0 }, path, exposed), 88.f);
        // Already on the field. Count only the distance still ahead.
        EXPECT_FLOAT_EQ(fieldExposure({ 53, 0, 0 }, path, exposed), 51.f);
    }

    TEST(AutoWalkCrossing, ReplacingTheFieldCancelsApprovalBeforeReplanningAtTheApproach)
    {
        Crossing crossing;
        crossing.mPlan.mTerrain = { "first" };
        crossing.mConfirmed = crossing.mAnnounced = crossing.mAtTakeoff = true;
        const osg::Vec3f position(70, 0, 20);
        crossing.replanFrom(nullptr, position);
        EXPECT_TRUE(crossing.mPlan.atStart(nullptr, position));
        EXPECT_TRUE(crossing.mReplanApproach);
        EXPECT_FALSE(crossing.mConfirmed);
        EXPECT_FALSE(crossing.mAnnounced);
        EXPECT_FALSE(crossing.mAtTakeoff);
        auto replacement = crossing.mPlan;
        replacement.mStartsOnHazard = true;
        EXPECT_TRUE(replacement.riskIncreased(crossing.mPlan));
        EXPECT_FALSE(replacement.riskIncreased(replacement));
        replacement.mStartsOnHazard = false;
        replacement.mTerrain = { "second" };
        EXPECT_EQ(crossing.mPlan.confirmationFailure(replacement), WalkBlockage::Type::TerrainChanged);
    }

    TEST(AutoWalkCrossing, ReconsidersNewExposureAndCumulativeDamage)
    {
        CrossingPlan approved;
        approved.mHealth = 40;
        approved.mDrop = 700;
        approved.mDamage = 15;
        approved.mFurther = { 2, 20 };
        auto now = approved;
        now.mHealth = 35;
        EXPECT_TRUE(now.riskIncreased(approved));
        EXPECT_TRUE(now.sameCrossing(now));
        EXPECT_FALSE(approved.riskIncreased(now));
        now = approved;
        now.mInCombat = true;
        EXPECT_TRUE(now.riskIncreased(approved));
        now = approved;
        now.mLowFatigue = true;
        EXPECT_TRUE(now.riskIncreased(approved));
        now = approved;
        now.mHealth = 39;
        EXPECT_FALSE(now.riskIncreased(approved));
        now.mDive = estimateDive(10, 10, 18, {}, 3);
        EXPECT_TRUE(now.riskIncreased(approved));
    }

    TEST(AutoWalkCrossing, DistinguishesPossibleDeathFromAnExpectedFatalImpactOrReturn)
    {
        using Risk = CrossingPlan::Risk;
        CrossingPlan plan;
        plan.mHealth = 25.f;
        plan.mDamage = 30.f;
        plan.mFallFactor = 0.7f;
        EXPECT_EQ(plan.risk(), Risk::MayDie);
        auto tired = plan;
        tired.mFallFactor = 0.85f;
        EXPECT_EQ(tired.risk(), Risk::FatalCrossing);
        EXPECT_TRUE(tired.riskIncreased(plan));
        plan.mFurther = { 1, 10.f };
        EXPECT_EQ(plan.risk(), Risk::FatalSeries);
        plan.mFurther = {};
        plan.mTerrain = { "field" };
        EXPECT_EQ(plan.risk(), Risk::FatalCrossing);

        plan.mTerrain.clear();
        plan.mDamage = 0.f;
        plan.mDive = estimateDive(0, 10, 9, {}, 3);
        EXPECT_EQ(plan.risk(), Risk::FatalReturn);
        plan.mHealth = 3.f;
        EXPECT_EQ(plan.risk(), Risk::FatalDive);
    }

    TEST(AutoWalkCrossing, DelayCanExposeALaterFallWhileTheFirstIsStillProtected)
    {
        CrossingPlan offered;
        offered.mHealth = 8.f;
        offered.mSeconds = offered.mDescentSeconds = 6.f;
        offered.mEffects.mSlowFall = { 1.f, 24.f };
        offered.mFurther = { 2, 20.f };
        offered.mLaterFalls = { { 6.f, 9.f, 3.f }, { 13.f, 11.f, 4.f } };
        offered.refreshLaterFalls();
        EXPECT_FLOAT_EQ(offered.mFurther.mDamage, 0.f);

        auto delayed = offered;
        delayed.mSeconds = delayed.mDescentSeconds = 4.f;
        delayed.mEffects.mSlowFall.mSeconds = 12.f;
        delayed.refreshLaterFalls();
        EXPECT_FLOAT_EQ(delayed.mFurther.mDamage, 11.f);
        EXPECT_EQ(delayed.risk(), CrossingPlan::Risk::FatalSeries);
        EXPECT_TRUE(delayed.riskIncreased(offered));

        auto rechecked = delayed;
        rechecked.mEffects.mSlowFall.mSeconds = 11.f;
        rechecked.refreshLaterFalls();
        EXPECT_FALSE(rechecked.riskIncreased(delayed));
        rechecked.mEffects.mSlowFall = {};
        rechecked.mEffects.mJump = { 100.f, 12.f };
        rechecked.refreshLaterFalls();
        EXPECT_FLOAT_EQ(rechecked.mFurther.mDamage, 14.f);
        rechecked.mEffects.mLevitate = { 10.f, 30.f };
        rechecked.refreshLaterFalls();
        EXPECT_FLOAT_EQ(rechecked.mFurther.mDamage, 0.f);
    }

    TEST(AutoWalkCrossing, FractionalHealthBelowOneIsFatalButOnePointSurvives)
    {
        using Risk = CrossingPlan::Risk;
        CrossingPlan plan;
        plan.mHealth = 10.f;
        plan.mDamage = 9.f;
        EXPECT_EQ(plan.risk(), Risk::MayDie);
        plan.mDamage += 0.1f;
        EXPECT_EQ(plan.risk(), Risk::FatalCrossing);
        plan.mDamage = 5.f;
        plan.mFurther = { 1, 4.5f };
        EXPECT_EQ(plan.risk(), Risk::FatalSeries);
        plan.mFurther = {};
        plan.mDive = estimateDive(0, 3, 4.5f, {}, 3);
        EXPECT_EQ(plan.risk(), Risk::FatalReturn);
        EXPECT_TRUE(plan.sameCrossing(plan));
    }

    TEST(AutoWalkCrossing, IdentifiesAcceptedDiveRiskEvenWhenTheDamageEstimateIsSurvivable)
    {
        CrossingPlan plan;
        plan.mHealth = 30.f;
        plan.mDive = estimateDive(60, 11, 20, {}, 3);
        EXPECT_EQ(plan.riskName(), "later-dive-risk");
        plan.mDepth = 500.f;
        EXPECT_EQ(plan.riskName(), "drowning-risk");
        plan.mHealth = 6.f;
        EXPECT_EQ(plan.riskName(), "fatal-return");
    }

    TEST(AutoWalkCrossing, AnUnknownTerrainRateWarnsAndStillAllowsTheSameChoice)
    {
        CrossingPlan plan;
        plan.mTerrain = { "field" };
        plan.mHealth = 30.f;
        plan.mDamage = 4.f;
        auto variable = plan;
        variable.mUnknownRate = true;
        variable.mDamage = 0.f;
        EXPECT_EQ(variable.risk(), CrossingPlan::Risk::MayDie);
        EXPECT_TRUE(variable.riskIncreased(plan));
        EXPECT_EQ(plan.confirmationFailure(variable), WalkBlockage::Type::RiskChanged);
        EXPECT_TRUE(variable.sameCrossing(variable));
    }

    TEST(AutoWalkCrossing, AdjacentHazardsRequireConsentForEverySurfaceInTheField)
    {
        CrossingPlan plan;
        plan.mTerrain = { "Lava" };
        plan.mHealth = 20.f;
        plan.mDamage = 30.f;
        EXPECT_EQ(plan.risk(), CrossingPlan::Risk::FatalCrossing);
        auto mixed = plan;
        mixed.mTerrain.push_back("Acid");
        EXPECT_EQ(plan.confirmationFailure(mixed), WalkBlockage::Type::TerrainChanged);
        mixed.mUnknownRate = true;
        EXPECT_EQ(mixed.risk(), CrossingPlan::Risk::MayDie);
        EXPECT_TRUE(mixed.sameCrossing(mixed));
    }

    TEST(AutoWalkCrossing, OneWayLandingAddsContinuingContactToTheFall)
    {
        using Risk = CrossingPlan::Risk;
        CrossingPlan plan;
        plan.mOneWay = true;
        plan.mHealth = 30.f;
        plan.mDrop = 900.f;
        plan.mDamage = 20.f;
        plan.mFallFactor = 0.7f;
        auto exposed = plan;
        exposed.mTerrain = { "contact hazard" };
        exposed.mStopDamagePerSecond = 15.f;
        EXPECT_FALSE(exposed.crossesField());
        EXPECT_EQ(exposed.risk(), Risk::MayDie);
        EXPECT_TRUE(exposed.riskIncreased(plan));
        EXPECT_EQ(plan.confirmationFailure(exposed), WalkBlockage::Type::RiskChanged);
        EXPECT_TRUE(exposed.sameCrossing(exposed));
        exposed.mStopDamagePerSecond = 16.f;
        EXPECT_EQ(exposed.risk(), Risk::FatalContact);
        exposed.mHealth = 10.f;
        EXPECT_EQ(exposed.risk(), Risk::FatalCrossing);
        exposed.mDrop = 0.f;
        EXPECT_TRUE(exposed.crossesField());
    }

    TEST(AutoWalkCrossing, FlightExpiryKeepsOnlyTheRemainingSurveyedRoute)
    {
        Crossing state;
        auto& plan = state.mPlan;
        const osg::Vec3f landing(0, 170, -120), bank(20, 600, 4);
        plan.mSurfacePath = { landing, bank };
        plan.mPath = { { 0, 0, 450 }, { 0, 170, 450 }, { 0, 170, 8 }, { 20, 600, 8 } };
        plan.mWater = 430;
        plan.mDrop = 400;
        state.mTakeoff.set(0, 0, 400);
        EXPECT_FALSE(state.withinDescent({ 0, 80, 120 }, 20));
        state.mCommitted = true;
        EXPECT_TRUE(state.withinDescent({ 0, 80, 120 }, 20));
        EXPECT_FALSE(state.withinDescent({ 80, 80, 120 }, 20));
        EXPECT_FALSE(state.withinDescent({ 0, 150, -300 }, 20));

        auto later = plan;
        plan.mPath.pop_front();
        plan.endFlight();
        ASSERT_EQ(plan.mPath.size(), 2u);
        EXPECT_EQ(plan.mPath.front(), landing);
        EXPECT_EQ(plan.mPath.back(), bank);
        later.mPath = { later.mPath.back() };
        later.endFlight();
        ASSERT_EQ(later.mPath.size(), 1u);
        EXPECT_EQ(later.mPath.front(), bank);
    }

    TEST(AutoWalkCrossing, StandingJumpIncludesGroundOffsetAndTimeToReachTheSill)
    {
        constexpr float jump = 280.609f;
        constexpr float sill = 95.41f;
        EXPECT_GT(sillReach(jump), sill);
        EXPECT_LT(sillReach(jump - 5.f), sill);
        Waterfront world;
        WalkSurface surface{ world, { 29, 29, 65 }, [](const auto&) { return false; } };
        const osg::Vec3f dir(0, 1, 0);
        const auto advance = [&](float speed, float height) {
            return measureSillJump(surface, {}, dir, height, jump, speed, 1.f / 60).updateAdvanceHeight(1.f / 60);
        };
        const float walk = advance(112.f, sill);
        const float run = advance(240.f, sill);
        EXPECT_GT(walk, 0.f);
        EXPECT_LT(walk, run);
        EXPECT_LT(run, sill - 34.f);
        EXPECT_FLOAT_EQ(advance(112.f, 65.f), 33.f);
    }

    TEST(AutoWalkCrossing, AChangedLaunchCannotUseTheExistingApproval)
    {
        CrossingPlan plan;
        plan.mLip = { 10, 0, 40 };
        plan.mDirection = { 1, 0, 0 };
        EXPECT_TRUE(plan.sameLaunch({ 11, 0, 40 }, { 1, 0.005f, 0 }));
        for (auto position : { osg::Vec3f(12, 0, 40), osg::Vec3f(10, 0, 42) })
        {
            auto changed = plan;
            changed.mLip = position;
            EXPECT_FALSE(plan.sameLaunch(changed.mLip, changed.mDirection));
            EXPECT_EQ(plan.confirmationFailure(changed), WalkBlockage::Type::TakeoffChanged);
        }
        auto changed = plan;
        changed.mDirection = { 0.999f, 0.04f, 0 };
        EXPECT_FALSE(plan.sameLaunch(changed.mLip, changed.mDirection));
        EXPECT_EQ(plan.confirmationFailure(changed), WalkBlockage::Type::TakeoffChanged);
    }

    TEST(AutoWalkCrossing, CentresTheFeetOnARaisedRimBeforeForecastingTheFall)
    {
        CrossingPlan plan;
        plan.mRim = true;
        EXPECT_FLOAT_EQ(plan.edgeTolerance(0.f), CrossingPlan::sEdgeTolerance);
        plan.mTakeoffRise = 36.f;
        EXPECT_LT(plan.edgeTolerance(0.f), 0.5f);
        EXPECT_FLOAT_EQ(plan.edgeTolerance(0.5f), CrossingPlan::sEdgeTolerance);
        plan.mSill = 30.f;
        EXPECT_FLOAT_EQ(plan.edgeTolerance(0.f), CrossingPlan::sEdgeTolerance);
        plan.mSill = 0.f;
        plan.mRim = false;
        EXPECT_FLOAT_EQ(plan.edgeTolerance(0.f), CrossingPlan::sEdgeTolerance);
    }

    TEST(AutoWalkCrossing, ARaisedFootCanReduceTheJumpAtTheSameCrest)
    {
        CrossingPlan plan;
        plan.mSill = 67.f;
        plan.mRim = true;
        EXPECT_TRUE(plan.sameSill(67.f, {}));
        EXPECT_TRUE(plan.sameSill(64.5f, { 0.6f, -0.8f, 2.4f }));
        EXPECT_FALSE(plan.sameSill(64.5f, {}));
        EXPECT_FALSE(plan.sameSill(64.5f, { 2, 0, 2.4f }));
        EXPECT_FALSE(plan.sameSill(25.f, { 0, 0, 42 }));
        EXPECT_FALSE(plan.sameSill(71.f, { 0, 0, -4 }));
        EXPECT_FALSE(plan.sameSill(0.f, { 0, 0, 67 }));
        plan.mRim = false;
        EXPECT_FALSE(plan.sameSill(64.5f, { 0, 0, 2.4f }));
    }

    TEST(AutoWalkCrossing, LeavesRoomForADelayedAirborneStepAtAnExposedRim)
    {
        constexpr float jump = 296.26f;
        constexpr float railing = 102.3f;
        EXPECT_GT(sillReach(jump), railing);
        EXPECT_LT(rimJumpReach(jump, 1.f / 60), railing);
        EXPECT_GT(rimJumpReach(jump, 1.f / 60), 96.f);
        EXPECT_GT(rimJumpReach(jump, 1.f / 120), rimJumpReach(jump, 1.f / 60));
        EXPECT_LT(rimJumpReach(jump, 1.f / 30), rimJumpReach(jump, 1.f / 60));
        EXPECT_GT(rimJumpReach(320.f, 1.f / 60), railing);
    }

    TEST(AutoWalkCrossing, AllowForFrameLatencyWhenAdvancingOverAHighSill)
    {
        Waterfront world;
        WalkSurface surface{ world, { 29, 29, 65 }, [](const auto&) { return false; } };
        const auto advance = [&](float frame, float sill = 97.f) {
            return measureSillJump(surface, {}, { 0, 1, 0 }, sill, 296.f, 240.f, 1.f / 60).updateAdvanceHeight(frame);
        };
        EXPECT_LT(advance(1.f / 30), advance(1.f / 60));
        EXPECT_FLOAT_EQ(advance(1.f / 30), advance(1.f));
        EXPECT_FLOAT_EQ(advance(1.f / 120), advance(1.f / 240));
        EXPECT_LT(advance(1.f / 30), sillReach(296.f) - Constants::sStepSizeUp);
        EXPECT_FLOAT_EQ(advance(1.f / 30, 65.f), advance(1.f / 60, 65.f));
    }

    TEST(AutoWalkCrossing, ASlowLaunchFrameDoesNotStartTheAdvanceEarly)
    {
        // Capture the narrow window between touching the wall too
        // early and not reaching it before the top of a standing jump.
        Waterfront world;
        world.mPanel = true;
        world.mRise = 95.f;
        WalkSurface surface{ world, { 29, 29, 65 }, [](const auto&) { return false; } };
        auto jump = measureSillJump(surface, { 0, 41, 0 }, { 0, 1, 0 }, world.mRise, 280.6f, 112.f, 1.f / 60);
        auto steady = jump;
        auto slower = jump;
        const float initial = jump.updateAdvanceHeight(0.028f);
        EXPECT_LT(initial, 52.8f);
        const float limit = steady.updateAdvanceHeight(0.018f);
        float threshold = initial;
        for (int i = 0; i < 16; ++i)
        {
            threshold = jump.updateAdvanceHeight(0.018f);
            EXPECT_FLOAT_EQ(slower.updateAdvanceHeight(0.028f), initial);
        }
        EXPECT_GT(threshold, 52.8f);
        EXPECT_LT(threshold, 55.f);
        EXPECT_NEAR(threshold, limit, 0.2f);
    }

    TEST(AutoWalkCrossing, ASlowdownDuringTheRiseLeavesTimeToAdvanceBeforeTheApex)
    {
        Waterfront world;
        world.mPanel = true;
        world.mRise = 95.f;
        WalkSurface surface{ world, { 29, 29, 65 }, [](const auto&) { return false; } };
        auto jump = measureSillJump(surface, { 0, 41, 0 }, { 0, 1, 0 }, world.mRise, 280.6f, 112.f, 1.f / 60);
        auto steady = jump;
        auto slow = jump;
        const float earliest = slow.updateAdvanceHeight(1.f / 30);
        const float normal = steady.updateAdvanceHeight(1.f / 60);
        for (int i = 0; i < 7; ++i)
            EXPECT_FLOAT_EQ(jump.updateAdvanceHeight(1.f / 60), normal);
        EXPECT_GT(jump.updateAdvanceHeight(0.06f), 52.f);
        // In the recorded rise, the next frame carried the player
        // from 52 units above takeoff to 57, too late to cross the lip.
        EXPECT_FLOAT_EQ(jump.updateAdvanceHeight(0.06f), earliest);
        EXPECT_LT(earliest, 52.f);
        EXPECT_GT(jump.updateAdvanceHeight(1.f / 60), earliest);
    }

    TEST(AutoWalkCrossing, NearerTakeoffDelaysTheAdvanceWithoutIncreasingJumpReach)
    {
        Waterfront world;
        world.mPanel = true;
        world.mRise = 95.f;
        WalkSurface surface{ world, { 29, 29, 65 }, [](const auto&) { return false; } };
        const auto height = [&](float distance) {
            return measureSillJump(
                surface, { 0, 80 - 29 - distance, 0 }, { 0, 1, 0 }, world.mRise, 281.f, 112.f, 1.f / 60)
                .updateAdvanceHeight(1.f / 60);
        };
        EXPECT_GT(height(7), height(14));
        EXPECT_FLOAT_EQ(height(14), height(20));
        EXPECT_LT(height(0), sillReach(281.f) - Constants::sStepSizeUp);
        world.mRise = 65.f;
        EXPECT_FLOAT_EQ(height(7), height(14));
    }

    TEST(AutoWalkCrossing, ChannelDetourChecksBetweenAdjacentGridPoints)
    {
        Waterfront world;
        const WalkSurface channel{ world, { 29, 29, 66 },
            [](const auto& p) { return p.y() > 9.f && p.y() < 13.f && std::abs(p.x()) < 50.f; },
            [](const auto&) { return -120.f; } };
        const osg::Vec3f end(0, 22, 0);
        EXPECT_FALSE(channel.connects({}, end));
        const auto path = channel.detour({}, end, [&](const auto& p) { return (p - end).length() < 10.f; });
        ASSERT_FALSE(path.empty());
        osg::Vec3f previous;
        for (const auto& point : path)
        {
            EXPECT_TRUE(channel.connects(previous, point));
            previous = point;
        }
    }

    TEST(AutoWalkCrossing, SharesWaterDetourLimitAcrossPossibleLandings)
    {
        Waterfront world;
        world.mPanel = true;
        const WalkSurface channel{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        const osg::Vec3f shore(0, 180, 0);
        const auto reached = [&](const auto& p) { return (p - shore).length() < 25.f; };
        int remaining = 3;
        EXPECT_TRUE(channel.detour({}, shore, reached, &remaining).empty());
        EXPECT_EQ(remaining, 0);
        EXPECT_TRUE(channel.detour({ 0, 145, 0 }, shore, reached, &remaining).empty());
        // The next ordinary route still gets an independent search.
        EXPECT_FALSE(channel.detour({}, shore, reached).empty());
    }

    TEST(AutoWalkCrossing, RequiresAnOpenGapWithRoomToLandAndStop)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        const auto jump = [&]() { return gapLanding(dry, {}, { 0, 1, 0 }, 320.f, 120.f); };
        EXPECT_FALSE(jump()); // Ordinary ground is never a reason to launch.
        world.mGapEnd = 152.f;
        const auto landing = jump();
        ASSERT_TRUE(landing);
        EXPECT_FLOAT_EQ(landing->mWidth, 96.f);
        EXPECT_GT(landing->mRunout.y(), world.mGapEnd);
        world.mPanel = true;
        EXPECT_FALSE(jump());
        world.mPanel = false;
        world.mWidth = 15.f;
        EXPECT_FALSE(jump());
        world.mWidth = 500.f;
        world.mEnd = landing->mRunout.y() - 12.f;
        EXPECT_FALSE(jump());
        world.mEnd = 1000.f;
        world.mGapEnd = 400.f;
        EXPECT_FALSE(jump());
    }

    TEST(AutoWalkCrossing, IncludingLandingContactNeverRelaxesTheGapOrTakeoffChecks)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 22, 22, 65 }, [](const auto&) { return false; } };
        world.mGapEnd = 152.f;
        unsigned samples = 0;
        const auto approve = [&](const auto& p) {
            EXPECT_GE(p.y(), world.mGapEnd);
            ++samples;
            return true;
        };
        const auto jump = [&]() { return gapLanding(dry, {}, { 0, 1, 0 }, 320.f, 120.f, approve); };
        ASSERT_TRUE(jump());
        EXPECT_GT(samples, 0u);
        EXPECT_FALSE(gapLanding(dry, {}, { 0, 1, 0 }, 320.f, 120.f, [](const auto&) { return false; }));
        world.mPanel = true;
        EXPECT_FALSE(jump());
        world.mPanel = false;
        world.mGapEnd = 400.f;
        EXPECT_FALSE(jump());

        CrossingPlan plan;
        plan.mOneWay = true;
        plan.mGap = 96.f;
        plan.mTerrain.push_back("contact");
        plan.mStopDamagePerSecond = 20.f;
        plan.mHealth = 4.f;
        EXPECT_FALSE(plan.crossesField());
        EXPECT_EQ(plan.risk(), CrossingPlan::Risk::FatalContact);
    }

    TEST(AutoWalkCrossing, ConfirmationNeedsTheOriginalFootingAndReportsWhichCheckFailed)
    {
        CrossingPlan plan;
        plan.mStart = { 100, 200, 300 };
        EXPECT_TRUE(plan.atStart(nullptr, { 101, 200, 300 }));
        EXPECT_FALSE(plan.atStart(nullptr, { 100, 200, 302 }));
        EXPECT_FALSE(plan.atStart(nullptr, { 100, 180, 300 }));
        using Reason = WalkBlockage::Type;
        EXPECT_STREQ(walkFailureKey(Reason::TakeoffChanged), "CrossingTakeoffChanged");
        EXPECT_STREQ(walkFailureKey(Reason::ApproachChanged), "CrossingApproachChanged");
        EXPECT_STREQ(walkFailureKey(Reason::TerrainChanged), "CrossingTerrainChanged");
        EXPECT_STREQ(walkFailureKey(Reason::RiskChanged), "CrossingRiskChanged");
        EXPECT_STREQ(walkFailureKey(Reason::LandingChanged), "CrossingLandingChanged");
        EXPECT_STREQ(walkFailureKey(Reason::ChannelChanged), "CrossingChannelChanged");
        EXPECT_STREQ(walkFailureKey(Reason::EffectChanged), "CrossingEffectChanged");
        EXPECT_STREQ(walkFailureKey(Reason::TargetChanged), "CrossingTargetChanged");
        EXPECT_STREQ(walkFailureKey(Reason::PositionChanged), "CrossingPositionChanged");
        EXPECT_STREQ(walkFailureKey(Reason::ActorAhead), "CrossingActorAhead");
    }

    TEST(AutoWalkCrossing, ConfirmationBindsPositionTargetLandingAndApproach)
    {
        CrossingPlan plan;
        plan.mStart = { 0, 0, 600 };
        plan.mGoal = { 100, 800, -250 };
        plan.mDrop = 600;
        plan.mDepth = 250;
        plan.mWater = 450;
        plan.mApproach = { { 100, 200, 600 } };
        plan.mPath = { { 100, 350, -120 }, plan.mGoal };
        ASSERT_TRUE(plan.sameCrossing(plan));
        auto changed = plan;
        changed.mStart.x() += 10;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mGoal.z() += 5;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mPath.front().z() += 32;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mApproach.clear();
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mSlope = true;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mLip.y() += 10;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mIndirect = true;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mDirection = { 1, 0, 0 };
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mGap = 60;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mTerrain = { "Fire" };
        EXPECT_FALSE(plan.sameCrossing(changed));
        plan.mTerrain = changed.mTerrain;
        plan.mTerrainObjects = { { 1, 0 } };
        changed.mTerrainObjects = { { 2, 0 } };
        EXPECT_FALSE(plan.sameCrossing(changed));
    }

    TEST(AutoWalkCrossing, ReportTheCheckThatInvalidatedTheOffer)
    {
        using Reason = WalkBlockage::Type;
        CrossingPlan plan;
        plan.mApproach = { { 100, 200, 600 } };
        plan.mDrop = 600;
        plan.mWater = 450;
        plan.mPath = { { 100, 350, -120 }, { 100, 800, 0 } };
        auto other = plan;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::None);
        other.mPath.back().y() += 10;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::ChannelChanged);
        other.mPath.front().z() += 10;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::LandingChanged);
        other.mApproach.front().x() += 10;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::ApproachChanged);
        other.mRim = true;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::TakeoffChanged);
        other = plan;
        other.mSill = 34;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::TakeoffChanged);
        other = plan;
        other.mTerrain = { "Fire" };
        EXPECT_EQ(plan.confirmationFailure(other), Reason::TerrainChanged);
        other = plan;
        other.mDamage = 10;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::RiskChanged);
        other.mDamage = std::numeric_limits<float>::quiet_NaN();
        EXPECT_FALSE(plan.sameCrossing(other));
    }

    TEST(AutoWalkCrossing, ChecksTheLastSurfaceTurnOnlyAfterEnteringTheApprovedSwim)
    {
        Crossing crossing;
        auto& plan = crossing.mPlan;
        plan.mDepth = 210.f;
        plan.mBankStep = true;
        plan.mPath = { { 100, 0, 0 }, { 220, 0, -180 } };
        EXPECT_FALSE(crossing.atDiveTurn());
        crossing.mCommitted = true;
        EXPECT_TRUE(crossing.atDiveTurn());
        plan.mDrop = 180.f;
        EXPECT_FALSE(crossing.atDiveTurn());
        plan.mDrop = 0.f;
        plan.mBankStep = false;
        EXPECT_FALSE(crossing.atDiveTurn());
        plan.mPassage = true;
        plan.mDiveTurns = 1;
        EXPECT_FALSE(crossing.atDiveTurn());
        plan.mPath.emplace_front(60.f, 0.f, 0.f);
        EXPECT_TRUE(crossing.atDiveTurn());
        plan.mPath.emplace_front(20.f, 0.f, 0.f);
        EXPECT_FALSE(crossing.atDiveTurn());
    }

    TEST(AutoWalkCrossing, WadingInTheChannelNeverSkipsTheEntryOrTheDive)
    {
        Waterfront floor;
        WalkSurface channel{ floor, { 28, 28, 64 }, [](const auto&) { return false; } };
        Crossing crossing;
        auto& plan = crossing.mPlan;
        plan.mDepth = 250.f;
        plan.mWater = 1000.f;
        plan.mPath = { { 4, 12, -14 }, { 4, 48, -14 }, { 80, 90, -14 }, { 130, 130, -200 } };
        auto clear = [&] { return canWadePastTurn(crossing, channel, {}); };
        EXPECT_FALSE(clear());
        crossing.mConfirmed = true;
        EXPECT_FALSE(clear());
        crossing.mCommitted = true;
        EXPECT_FALSE(clear());
        crossing.mLeftBank = true;
        EXPECT_TRUE(clear());
        channel.mDeepWater = [](const auto& p) { return p.y() > 5 && p.y() < 47; };
        EXPECT_FALSE(clear());
        channel.mDeepWater = [](const auto&) { return false; };
        floor.mCeiling = 110.f;
        EXPECT_FALSE(clear());
        floor.mCeiling = 250.f;
        EXPECT_FALSE(canWadePastTurn(crossing, channel, { 0, -6, 0 }));
        EXPECT_FALSE(canWadePastTurn(crossing, channel, { 0, 0, 60 }));
        // Already at the next surface turn after a step around the snag.
        EXPECT_TRUE(canWadePastTurn(crossing, channel, { 4, 43, -14 }));
        EXPECT_FALSE(canWadePastTurn(crossing, channel, { 4, 37, -14 }));
        plan.mPath[1].z() = -120.f;
        EXPECT_FALSE(canWadePastTurn(crossing, channel, { 4, 43, -14 }));
        plan.mPath[1].z() = -14.f;
        plan.mPath[1].y() = 90.f;
        EXPECT_FALSE(clear());
        plan.mPath[1].y() = 48.f;
        plan.mDrop = 180.f;
        EXPECT_FALSE(clear());
        plan.mDrop = 0.f;
        plan.mDepth = 0.f;
        EXPECT_FALSE(clear());
        plan.mDepth = 250.f;
        plan.mDiveTurns = 1;
        EXPECT_TRUE(clear()); // Still two surface points before the dive.
        plan.mDiveTurns = 2;
        EXPECT_FALSE(clear());
    }

    TEST(AutoWalkCrossing, ADirectPassageStillRequiresTheFullSwimCheck)
    {
        CrossingPlan plan;
        plan.mDepth = 340.f;
        plan.mPassage = true;
        plan.mPath = { { 0, 360, 0 }, { 0, 960, -340 } };
        EXPECT_GT(plan.diveDistance(), 600.f);
        auto other = plan;
        EXPECT_TRUE(plan.sameCrossing(other));
        other.mPassage = false;
        EXPECT_EQ(plan.confirmationFailure(other), WalkBlockage::Type::ChannelChanged);
    }

    TEST(AutoWalkCrossing, ApprovalDoesNotTransferToANewDescentOrAnotherHeading)
    {
        using Reason = WalkBlockage::Type;
        CrossingPlan plan;
        plan.mDescentAim = osg::Vec3f(0, 380, -200);
        plan.mDrop = 200;
        plan.mPath = { { 0, 400, -200 } };
        auto other = plan;
        EXPECT_TRUE(plan.sameCrossing(other));
        other.mFurther.mCount = 1;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::TakeoffChanged);
        plan.mFurther.mCount = 2;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::TakeoffChanged);
        other.mFurther = { 2, 14.f };
        EXPECT_EQ(plan.confirmationFailure(other), Reason::RiskChanged);
        other.mFurther.mDamage = 0.f;
        other.mDescentAim->x() += 10;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::TakeoffChanged);
        other.mDescentAim.reset();
        EXPECT_FALSE(plan.sameCrossing(other));
    }

    TEST(AutoWalkCrossing, LongerTravelCanChangeProtectionWithoutChangingTheSpell)
    {
        using Reason = WalkBlockage::Type;
        CrossingPlan plan;
        plan.mSeconds = 12;
        plan.mDescentSeconds = 3;
        plan.mEffects.mWaterWalking = { 1, 15 };
        plan.mEffects.mSlowFall = { 1, 5 };
        auto other = plan;
        other.mSeconds = 14;
        EXPECT_TRUE(plan.sameCrossing(other));
        other.mSeconds = 16;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::RiskChanged);
        other.mSeconds = 12;
        other.mDescentSeconds = 6;
        EXPECT_EQ(plan.confirmationFailure(other), Reason::RiskChanged);
        other.mEffects.mSlowFall = {};
        EXPECT_EQ(plan.confirmationFailure(other), Reason::EffectChanged);
    }

    TEST(AutoWalkCrossing, DelaysDoNotReduceTheProtectionNeededBeyondTheLip)
    {
        for (auto member : { &CrossingEffects::mSlowFall, &CrossingEffects::mLevitate, &CrossingEffects::mWaterWalking,
                 &CrossingEffects::mJump })
        {
            CrossingEffects original;
            original.*member = { 1.f, 12.f };
            auto now = original;
            (now.*member).mSeconds = 0.5f;
            EXPECT_TRUE(original.lostProtection(now, 10.f, 9.f, 4.f, 3.f));
            (now.*member).mSeconds = 4.f;
            EXPECT_EQ(original.lostProtection(now, 10.f, 9.f, 4.f, 3.f),
                member != &CrossingEffects::mSlowFall && member != &CrossingEffects::mJump);
            (now.*member).mSeconds = 5.f;
            EXPECT_FALSE(original.lostProtection(now, 10.f, 9.f, 4.f, 3.f));
        }
    }

    TEST(AutoWalkCrossing, LosingFallProtectionDoesNotAddDangerToALevelSwim)
    {
        CrossingEffects spells;
        spells.mSlowFall = { 1.f, 40.f };
        spells.mJump = { 10.f, 40.f };
        EXPECT_FALSE(spells.lostProtection({}, 30, 0, 20, 0));
        EXPECT_TRUE(spells.lostProtection({}, 30, 10, 20, 5));
    }

    TEST(AutoWalkCrossing, ADisclosedExpiryNeedsAnotherDecisionOnlyWhenTheDangerChanges)
    {
        CrossingPlan plan;
        plan.mDescentSeconds = 12.f;
        plan.mSeconds = 60.f;
        plan.mEffects.mSlowFall = { 1.f, 4.f };
        plan.mEffects.mJump = { 50.f, 3.f };
        plan.mEffects.mWaterBreathing = { 1.f, 18.f };
        plan.mDive = estimateDive(45, 15, 20, plan.mEffects.mWaterBreathing, 3);
        auto now = plan;
        now.mEffects = {};
        EXPECT_FALSE(plan.mEffects.lostProtection(now.mEffects, 60.f, 12.f, 40.f, 10.f));
        EXPECT_TRUE(plan.sameCrossing(now));
        now.mDive = estimateDive(45, 15, 10, {}, 3);
        EXPECT_EQ(plan.confirmationFailure(now), WalkBlockage::Type::RiskChanged);
    }

    TEST(AutoWalkCrossing, ASpellMustStillCoverTheCrossingWhenConfirmed)
    {
        CrossingPlan plan;
        plan.mSeconds = 12.f;
        plan.mEffects.mSlowFall = { 1.f };
        plan.mEffects.mWaterWalking = { 1.f, 20.f };
        auto changed = plan;
        changed.mEffects.mWaterWalking.mSeconds -= 2.f;
        EXPECT_TRUE(plan.sameCrossing(changed));
        changed.mEffects.mWaterWalking.mSeconds = 11.f;
        EXPECT_FALSE(plan.sameCrossing(changed));
        EXPECT_TRUE(plan.mEffects.matches(changed.mEffects, plan.mSeconds, 9.f));
        changed.mEffects.mWaterWalking = {};
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mEffects.mSlowFall = {};
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mEffects.mSlowFall.mSeconds = 30.f;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mEffects.mWaterBreathing = { 1.f };
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mEffects.mLevitate = { 10.f };
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mEffects.mJump = { 5.f };
        EXPECT_FALSE(plan.sameCrossing(changed));
    }

    TEST(AutoWalkCrossing, SlowfallMustCoverTheDescentButNotTheSwim)
    {
        CrossingPlan plan;
        plan.mDescentSeconds = 15.f;
        plan.mSeconds = 90.f;
        plan.mEffects.mSlowFall = { 1.f, 20.f };
        plan.mSlopeLanding = osg::Vec3f(100, 0, 400);
        auto changed = plan;
        changed.mEffects.mSlowFall.mSeconds = 16.f;
        EXPECT_TRUE(plan.sameCrossing(changed));
        changed.mEffects.mSlowFall.mSeconds = 14.f;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mSlopeLanding.reset();
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mTakeoffRise = 40.f;
        EXPECT_FALSE(plan.sameCrossing(changed));
        changed = plan;
        changed.mSlopeStart = true;
        EXPECT_FALSE(plan.sameCrossing(changed));
    }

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

    TEST(AutoWalkSurface, RecognisesTheActualTreadBelowAStepAtATurnOrDoor)
    {
        using StepMatch = WalkSurface::StepMatch;
        Waterfront world;
        const WalkSurface dry{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        // At the door, one frame can put the feet just above the normal
        // upward step tolerance. A missed turn has the same height error.
        EXPECT_EQ(dry.matchStep({ 7, 0, 35 }, {}, 8), StepMatch::OnStep);
        EXPECT_EQ(dry.matchStep({ 7, 0, 35 }, {}, 6), StepMatch::TooFar);
        EXPECT_EQ(dry.matchStep({ 2, 0, 45 }, {}, 6), StepMatch::OnStep);
        EXPECT_EQ(dry.matchStep({ 2, 0, 65 }, {}, 6), StepMatch::DifferentHeight);
        EXPECT_EQ(dry.matchStep({ 2, 0, -35 }, {}, 6), StepMatch::DifferentHeight);
        EXPECT_EQ(dry.matchStep({ 2, 0, 45 }, { 0, 0, 9 }, 6), StepMatch::DifferentHeight);
        const WalkSurface water{ world, dry.mHalf, [](const auto&) { return true; } };
        EXPECT_EQ(water.matchStep({ 2, 0, 45 }, {}, 6), StepMatch::DifferentHeight);
        world.mEnd = -1;
        EXPECT_EQ(dry.matchStep({ 2, 0, 45 }, {}, 6), StepMatch::DifferentHeight);
    }

    TEST(AutoWalkSurface, DistinguishesAHeightMismatchFromAnUnfinishedWalk)
    {
        using StepMatch = WalkSurface::StepMatch;
        Waterfront world;
        const WalkSurface dry{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        // A projected approach under a ledge can be close in plan view.
        // Do not treat it as a place where the player can already stand.
        const osg::Vec3f feet(0, 0, 0);
        const osg::Vec3f below(0, 6, -63);
        EXPECT_EQ(dry.matchStep(feet, below, 8), StepMatch::DifferentHeight);
        EXPECT_FALSE(dry.connects(feet, below));
        EXPECT_EQ(dry.matchStep(feet, { 0, 12, -63 }, 8), StepMatch::TooFar);
        EXPECT_EQ(dry.matchStep(feet, { 0, 6, 0 }, 8), StepMatch::OnStep);
        EXPECT_EQ(dry.matchStep(feet, { 0, 6, 140 }, 8), StepMatch::DifferentHeight);
    }

    TEST(AutoWalkSurface, ContinueAfterSteppingPastATurnOnlyWithSafeFooting)
    {
        Waterfront world;
        const WalkSurface dry{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        const osg::Vec3f corner(0, 0, 0), next(0, 150, 0), beyond(8, 15, 0);
        EXPECT_TRUE(dry.passedDetourCorner(beyond, corner, next));
        // The uphill edge supports the body above the centre of its feet.
        EXPECT_TRUE(dry.passedDetourCorner({ 8, 15, 44 }, corner, next));
        EXPECT_FALSE(dry.passedDetourCorner({ 8, -15, 44 }, corner, next));
        EXPECT_FALSE(dry.passedDetourCorner({ 8, 15, -44 }, corner, next));
        EXPECT_FALSE(dry.passedDetourCorner({ 8, -15, 0 }, corner, next));
        EXPECT_FALSE(dry.passedDetourCorner({ 40, 15, 0 }, corner, next));
        EXPECT_FALSE(dry.passedDetourCorner({ 0, 15, 150 }, corner, next));
        world.mPanel = true;
        EXPECT_FALSE(dry.passedDetourCorner(beyond, corner, next));
        world.mPanel = false;
        world.mGapEnd = 108;
        EXPECT_FALSE(dry.passedDetourCorner(beyond, corner, next));
        world.mGapEnd = 0;
        const WalkSurface bank{ world, dry.mHalf, [](const auto& p) { return p.y() > 60 && p.y() < 100; } };
        EXPECT_FALSE(bank.passedDetourCorner(beyond, corner, next));
    }

    TEST(AutoWalkSurface, CanRejoinTheOriginalSlopeAfterSlidingPastARecoveryTurn)
    {
        WaterfrontRamp world;
        world.mGrade = 0.8f;
        WalkSurface dry{ world, { 29, 29, 66 }, [](const auto&) { return false; } };
        // The uphill edge of the body is still on the higher tread.
        const osg::Vec3f feet(0, 0, 29);
        const osg::Vec3f corner(12, -29, 32);
        const osg::Vec3f route(24, 24, -19);
        EXPECT_TRUE(dry.passedDetourCorner(feet, corner, route));
        EXPECT_FALSE(dry.passedDetourCorner(feet, corner, { 24, 24, -150 }));
        dry.mDeepWater = [](const auto& p) { return p.y() > 5 && p.y() < 18; };
        EXPECT_FALSE(dry.passedDetourCorner(feet, corner, route));
        dry.mDeepWater = [](const auto&) { return false; };
        world.mGrade = 1.3f;
        EXPECT_FALSE(dry.passedDetourCorner(feet, corner, route));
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

    TEST(AutoWalkSurface, FinishesAShortWadingExitOnlyOnContinuousGround)
    {
        Waterfront world;
        world.mRise = 15.f;
        const osg::Vec3f pos(0, 50, 8);
        const osg::Vec3f bank(0, 105, 15);
        const WalkSurface land{ world, { 22, 22, 65 }, [](const auto& p) { return p.z() < 5; } };
        EXPECT_EQ(land.blockedStep(pos, pos, false), WalkSurface::StepFailure::Water);
        const WalkSurface actual{ world, land.mHalf, [](const auto& p) { return p.z() < -5; } };
        EXPECT_TRUE(actual.canFinishWading(pos, bank, 0.f));
        EXPECT_FALSE(actual.canFinishWading(pos, bank, static_cast<float>(osg::PI)));
        EXPECT_FALSE(actual.canFinishWading(pos, { 0, 200, 15 }, 0.f));
        EXPECT_FALSE(actual.canFinishWading({ 0, 102, 15 }, bank, 0.f));
        EXPECT_FALSE(actual.canFinishWading({ 0, 50, -10 }, bank, 0.f));
        world.mPanel = true;
        EXPECT_FALSE(actual.canFinishWading(pos, bank, 0.f));
        world.mPanel = false;
        world.mGapEnd = 79;
        EXPECT_FALSE(actual.canFinishWading(pos, bank, 0.f));
        world.mGapEnd = 0;
        const WalkSurface hollow{ world, land.mHalf, [](const auto& p) { return p.y() > 55 && p.y() < 79; } };
        EXPECT_FALSE(hollow.canFinishWading(pos, bank, 0.f));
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
