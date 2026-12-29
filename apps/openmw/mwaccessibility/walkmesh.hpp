#ifndef OPENMW_MWACCESSIBILITY_WALKMESH_H
#define OPENMW_MWACCESSIBILITY_WALKMESH_H

#include <osg/Vec3f>

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class dtNavMeshQuery;

namespace DetourNavigator
{
    struct RecastSettings;
}

namespace MWAccessibility
{
    struct WalkSurface;

    // A snapshot of ordinary ground around the walk. Polygon references are
    // valid only while holding the mesh lock. Keep positions for subsequent
    // path queries, clearance checks and activation tests outside that lock.
    struct WalkMesh
    {
        struct Point
        {
            osg::Vec3f mPosition;
            std::size_t mPolygon = 0;
            // Border samples also retain the direction away from the floor.
            osg::Vec3f mOutward = {};
        };

        struct Area
        {
            std::vector<Point> mBorder;
            std::vector<Point> mNearGoal;
            bool mOpen = false;
        };

        std::vector<Area> mAreas; // The player's connected ground comes first.
        std::vector<Point> mParents;
        osg::Vec3f mClosest;
        float mNearest = -1.f;
        bool mLimited = false;

        std::vector<osg::Vec3f> checkpoints(std::size_t from, std::size_t to) const;
        bool canGrow(float radius) const;
    };

    WalkMesh collectWalkMesh(const dtNavMeshQuery& query, const DetourNavigator::RecastSettings& settings,
        const osg::Vec3f& half, const osg::Vec3f& start, const osg::Vec3f& goal, float range);

    struct WalkMeshStats
    {
        unsigned mApproaches = 0;
        unsigned mSteps = 0;
        unsigned mTargets = 0;
        unsigned mEdges = 0;
        unsigned mPairs = 0;
        unsigned mChecked = 0;
        unsigned mInitialLinks = 0;
        unsigned mInitialChecks = 0;
        unsigned mNoSupport = 0;
        unsigned mTooSteep = 0;
        unsigned mWater = 0;
        unsigned mBlocked = 0;
        unsigned mJoined = 0;
        unsigned mPaths = 0;
        unsigned mLandings = 0;
        unsigned mSteepProbes = 0;
        unsigned mRimProbes = 0;
        unsigned mSills = 0;
        unsigned mTightSills = 0;
        unsigned mCorrections = 0;
        bool mLimited = false;
        bool mWaiting = false;
    };

    using GroundRoute
        = std::function<std::deque<osg::Vec3f>(const osg::Vec3f&, const osg::Vec3f&, std::span<const osg::Vec3f>)>;

    struct WalkLanding
    {
        osg::Vec3f mFeet;
        float mDrop;
        float mDamage = 0.f;
        float mSill = 0.f;
        bool mRim = false;
    };

    // A checked route may cross several terraces. Count every later
    // drop, including harmless ones, but grant no permission for them.
    struct RemainingDescents
    {
        unsigned mCount = 0;
        float mDamage = 0.f;
    };

    // Preserve positions, not polygon references. Recheck the walk
    // after each landing and the exact heading at each exposed rim.
    // Later drops never share the player's permission for the first.
    struct DescentGuide
    {
        osg::Vec3f mAim;
        std::optional<osg::Vec3f> mRimDirection;
        std::deque<osg::Vec3f> mOnward;
        std::shared_ptr<const DescentGuide> mNext;
        WalkLanding mLanding;
    };

    struct WalkDescent
    {
        std::deque<osg::Vec3f> mApproach;
        osg::Vec3f mAim;
        WalkLanding mLanding;
        RemainingDescents mFurther;
        std::shared_ptr<const DescentGuide> mGuide{};
    };

    // A small change of bearing may be required to keep the runout
    // stable. Keep the actual aim for the driver and its takeoff check.
    using DownhillProbe = std::function<std::optional<WalkLanding>(const osg::Vec3f& from, osg::Vec3f& aim)>;

    // When the landing is far inside the lower floor, its nearest
    // mesh edge may give no useful heading. Survey outwards instead.
    // Only the first takeoff is part of the current confirmation.
    using RimProbe
        = std::function<std::optional<WalkLanding>(osg::Vec3f& from, const osg::Vec3f& direction, bool first)>;

    // Test a dry descent only after ordinary walks fail. A further
    // descent can establish an onward route but never shares consent.
    std::optional<WalkDescent> findGroundDescent(const WalkMesh& mesh, const WalkSurface& surface,
        const osg::Vec3f& start, const osg::Vec3f& goal, const std::function<bool(const osg::Vec3f&)>& reached,
        const GroundRoute& route, const DownhillProbe& probe, WalkMeshStats& stats, float airSpeed = 0.f,
        const RimProbe& rim = {});

    std::optional<WalkDescent> recheckGroundDescent(const WalkSurface& surface, const osg::Vec3f& start,
        const std::deque<osg::Vec3f>& approach, const std::shared_ptr<const DescentGuide>& guide,
        const std::function<bool(const osg::Vec3f&)>& reached, const DownhillProbe& probe, const RimProbe& rim,
        WalkMeshStats& stats);

    // A ramp or stair can put the player above the water far from the
    // closest blocked bank. The checked drops are only possible entries.
    // The journey search still needs to connect each swim to its goal.
    std::vector<WalkDescent> findWaterDescents(const WalkMesh& mesh, const WalkSurface& surface,
        const osg::Vec3f& start, const osg::Vec3f& goal, const GroundRoute& route, const DownhillProbe& probe,
        WalkMeshStats& stats);

    // If the player stands on a higher terrace, a candidate water
    // entry can also be the destination of a series of dry descents.
    // Return the entire chain so each crossing can be checked separately.
    std::vector<WalkDescent> findLowerBank(const WalkMesh& mesh, const WalkSurface& surface, const osg::Vec3f& start,
        const osg::Vec3f& goal, const GroundRoute& route, const DownhillProbe& bank, const DownhillProbe& dry,
        WalkMeshStats& stats);

    // Each corridor needs a full forward path. Only checked, dry steps can
    // bridge a break in the mesh. The destination must be usable from the end.
    std::deque<osg::Vec3f> findGroundRoute(const WalkMesh& mesh, const WalkSurface& surface, const osg::Vec3f& start,
        const osg::Vec3f& goal, const std::function<bool(const osg::Vec3f&)>& reached, const GroundRoute& route,
        const std::function<bool()>& wait, WalkMeshStats& stats);
}

#endif
