#include "walkmesh.hpp"

#include "../mwphysics/constants.hpp"
#include "../mwphysics/raycasting.hpp"
#include "walkreachability.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <queue>
#include <tuple>
#include <unordered_set>
#include <utility>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <components/detournavigator/flags.hpp>
#include <components/detournavigator/settingsutils.hpp>
#include <components/misc/constants.hpp>

namespace MWAccessibility
{
    namespace
    {
        bool openBorder(const dtNavMesh& mesh, const dtMeshTile& tile, const dtPoly& poly)
        {
            for (unsigned j = 0; j < poly.vertCount; ++j)
            {
                if ((poly.neis[j] & DT_EXT_LINK) == 0)
                    continue;
                // Detour uses the four even-numbered sides for ground portals.
                int x = tile.header->x;
                int y = tile.header->y;
                switch (poly.neis[j] & 0xff)
                {
                    case 0:
                        ++x;
                        break;
                    case 2:
                        ++y;
                        break;
                    case 4:
                        --x;
                        break;
                    case 6:
                        --y;
                        break;
                    default:
                        continue;
                }
                if (!mesh.getTileAt(x, y, tile.header->layer))
                    return true;
            }
            return false;
        }

        osg::Vec3f centre(const dtMeshTile& tile, const dtPoly& poly)
        {
            osg::Vec3f sum;
            for (unsigned i = 0; i < poly.vertCount; ++i)
            {
                const float* p = &tile.verts[3 * poly.verts[i]];
                sum += osg::Vec3f(p[0], p[1], p[2]);
            }
            return sum / poly.vertCount;
        }
    }

    std::vector<osg::Vec3f> WalkMesh::checkpoints(std::size_t from, std::size_t to) const
    {
        // Each area is a breadth-first tree. A child's index always
        // exceeds its parent's. Join both arms at their common ancestor
        // even when a short gap precedes a very long climb.
        std::vector<std::size_t> first;
        std::vector<std::size_t> last;
        while (from != to)
        {
            auto& child = from > to ? from : to;
            if (child >= mParents.size() || mParents[child].mPolygon >= child)
                return {};
            (from > to ? first : last).push_back(child);
            child = mParents[child].mPolygon;
        }
        if (first.empty() && last.empty())
            return {};
        first.push_back(from);
        first.insert(first.end(), last.rbegin(), last.rend());

        // These are hints for full forward Detour queries, never permission
        // to walk directly to a polygon centre.
        constexpr std::size_t interval = 32;
        std::vector<osg::Vec3f> result;
        for (auto i = first.size(); i > interval; i -= interval)
            result.push_back(mParents[first[i - interval]].mPosition);
        std::reverse(result.begin(), result.end());
        return result;
    }

    bool WalkMesh::canGrow(float radius) const
    {
        if (mAreas.size() < 2)
            return false;
        // The polygon closest to a door may be a tiny isolated doorstep.
        // Look for a missing tile on any plausible approach to the door.
        const bool atEnd = std::any_of(
            mAreas.begin() + 1, mAreas.end(), [](const Area& area) { return area.mOpen && !area.mNearGoal.empty(); });
        if (atEnd && mAreas.front().mOpen)
            return true;

        // A short break in the mesh can precede the missing turn at
        // either end. Adjacent ground is only a reason to wait for work
        // in progress. The walk must still pass every physical check.
        std::vector<osg::Vec3f> edges;
        for (const auto& area : mAreas)
            if (area.mOpen)
                for (const auto& p : area.mBorder)
                    edges.push_back(p.mPosition);
        if (edges.empty())
            return false;

        std::sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) { return a.x() < b.x(); });
        const float gap = 16 * radius;
        const auto adjacent = [&](const Area& area) {
            for (const auto& p : area.mBorder)
            {
                auto i = std::lower_bound(edges.begin(), edges.end(), p.mPosition.x() - gap,
                    [](const auto& a, float x) { return a.x() < x; });
                for (; i != edges.end() && i->x() < p.mPosition.x() + gap; ++i)
                {
                    const auto d = *i - p.mPosition;
                    if (d.length2() < gap * gap && std::abs(d.z()) <= std::hypot(d.x(), d.y()) + Constants::sStepSizeUp)
                        return true;
                }
            }
            return false;
        };
        return (mAreas.front().mOpen || adjacent(mAreas.front()))
            && (atEnd || std::any_of(mAreas.begin() + 1, mAreas.end(), [&](const Area& area) {
                   return !area.mNearGoal.empty() && adjacent(area);
               }));
    }

    WalkMesh collectWalkMesh(const dtNavMeshQuery& query, const DetourNavigator::RecastSettings& settings,
        const osg::Vec3f& half, const osg::Vec3f& start, const osg::Vec3f& goal, float range)
    {
        using namespace DetourNavigator;
        WalkMesh result;
        const auto* mesh = query.getAttachedNavMesh();
        if (!mesh || std::min(half.x(), half.y()) <= 0.f)
            return result;
        const auto origin = toNavMeshCoordinates(settings, start);
        const auto target = toNavMeshCoordinates(settings, goal);
        const auto extents = toNavMeshCoordinates(settings, half * 4.f);
        dtQueryFilter filter;
        filter.setIncludeFlags(Flag_walk);
        dtPolyRef first = 0;
        osg::Vec3f nearest;
        if (dtStatusFailed(query.findNearestPoly(origin.ptr(), extents.ptr(), &filter, &first, nearest.ptr()))
            || first == 0)
            return result;

        // Only look for gaps near the walk, but allow a connected path to
        // leave this box. The foot of a ramp can be far behind the player.
        constexpr unsigned limit = 24576;
        constexpr int maxSeeds = 16384;
        // Most mesh seams are small, but they need not be near either
        // endpoint. A full cell also covers turns around a neighbouring hill.
        const float pad = toNavMeshCoordinates(settings, static_cast<float>(Constants::CellSizeInUnits));
        const float radius = std::max(half.x(), half.y());
        const auto delta = (target - origin) * 0.5f;
        const auto mid = (target + origin) * 0.5f;
        const osg::Vec3f box(std::abs(delta.x()) + pad, std::abs(delta.y()) + pad, std::abs(delta.z()) + pad);
        std::vector<dtPolyRef> seeds(maxSeeds + 1);
        seeds.front() = first;
        int count = 0;
        const auto state = query.queryPolygons(mid.ptr(), box.ptr(), &filter, seeds.data() + 1, &count, maxSeeds);
        if (dtStatusFailed(state))
            return result;
        result.mLimited = dtStatusDetail(state, DT_BUFFER_TOO_SMALL);
        seeds.resize(count + 1);

        std::vector<dtPolyRef> queue;
        std::unordered_set<dtPolyRef> seen;
        for (const auto seed : seeds)
        {
            if (seen.size() >= limit)
            {
                result.mLimited = true;
                break;
            }
            if (!seen.insert(seed).second)
                continue;
            const bool initial = result.mAreas.empty();
            auto& area = result.mAreas.emplace_back();
            const auto offset = queue.size();
            queue.push_back(seed);
            result.mParents.push_back({ {}, offset });
            for (std::size_t i = offset; i < queue.size(); ++i)
            {
                const auto ref = queue[i];
                const dtMeshTile* tile = nullptr;
                const dtPoly* poly = nullptr;
                if (dtStatusFailed(mesh->getTileAndPolyByRef(ref, &tile, &poly))
                    || poly->getType() != DT_POLYTYPE_GROUND || !(poly->flags & Flag_walk))
                    continue;

                area.mOpen = area.mOpen || openBorder(*mesh, *tile, *poly);
                for (unsigned j = poly->firstLink; j != DT_NULL_LINK; j = tile->links[j].next)
                {
                    if (seen.size() >= limit)
                    {
                        result.mLimited = true;
                        break;
                    }
                    const auto next = tile->links[j].ref;
                    if (seen.insert(next).second)
                    {
                        queue.push_back(next);
                        result.mParents.push_back({ {}, i });
                    }
                }
                const auto centrePoint = centre(*tile, *poly);
                result.mParents[i].mPosition = fromNavMeshCoordinates(settings, centrePoint);
                const auto diff = centrePoint - mid;
                if (std::abs(diff.x()) > box.x() || std::abs(diff.y()) > box.y() || std::abs(diff.z()) > box.z())
                    continue;

                osg::Vec3f spot;
                if (dtStatusSucceed(query.closestPointOnPoly(ref, target.ptr(), spot.ptr(), nullptr)))
                {
                    const auto p = fromNavMeshCoordinates(settings, spot);
                    const float distance = (p - goal).length();
                    if (initial && (result.mNearest < 0.f || distance < result.mNearest))
                    {
                        result.mClosest = p;
                        result.mNearest = distance;
                    }
                    if (distance <= range)
                        area.mNearGoal.push_back({ p, i });
                }

                const auto vertex = [&](unsigned j) {
                    const float* p = &tile->verts[3 * poly->verts[j]];
                    return fromNavMeshCoordinates(settings, osg::Vec3f(p[0], p[1], p[2]));
                };
                for (unsigned j = 0; j < poly->vertCount; ++j)
                {
                    if (poly->neis[j] != 0)
                        continue;
                    const auto a = vertex(j);
                    const auto edge = vertex((j + 1) % poly->vertCount) - a;
                    const int steps = std::max(1, static_cast<int>(std::ceil(edge.length() / (radius * 3))));
                    osg::Vec3f outward(edge.y(), -edge.x(), 0.f);
                    outward.normalize();
                    if ((a - result.mParents[i].mPosition) * outward < 0.f)
                        outward = -outward;
                    for (int k = 0; k < steps; ++k)
                        area.mBorder.push_back({ a + edge * ((k + 0.5f) / steps), i, outward });
                }
            }

            std::stable_sort(area.mNearGoal.begin(), area.mNearGoal.end(), [&](const auto& a, const auto& b) {
                return (a.mPosition - goal).length2() < (b.mPosition - goal).length2();
            });
        }
        return result;
    }

    namespace
    {
        using Path = std::deque<osg::Vec3f>;
        using Point = WalkMesh::Point;

        // A character following an incline stands on the uphill edge of
        // their feet. Even the last half step can change activation reach.
        // Check the approach and the room above it before relying on that
        // height. The engine rechecks reach at the actual standing position.
        std::optional<osg::Vec3f> lastStep(const WalkSurface& surface, const osg::Vec3f& p, const osg::Vec3f& goal,
            const std::function<bool(const osg::Vec3f&)>& reached)
        {
            const float radius = std::min(surface.mHalf.x(), surface.mHalf.y());
            auto forward = goal - p;
            forward.z() = 0.f;
            if (forward.normalize() < 1.f)
                return {};
            const osg::Vec3f side(forward.y(), -forward.x(), 0.f);
            const osg::Vec3f up(0, 0, Constants::sStepSizeUp);
            if (!reached(p + forward * radius + up))
                return {};
            const std::array directions{ forward, (forward + side) * 0.7071f, (forward - side) * 0.7071f, side, -side };
            for (float distance : { 0.5f * radius, radius, 1.5f * radius })
            {
                for (const auto& dir : directions)
                {
                    const auto point = surface.step(p, p + dir * distance, true);
                    if (!point || !surface.connects(p, *point))
                        continue;
                    if (reached(*point))
                        return point;
                    if (!reached(*point + up))
                        continue;
                    for (const auto& offset : directions)
                    {
                        for (float factor : { 1.f, 0.8f, 0.6f })
                        {
                            // A riser can meet the front of the foot before the
                            // centre leaves the lower tread. Keep the centre on the
                            // checked floor. The riser itself is never a waypoint.
                            constexpr int ground = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap;
                            const osg::Vec3f head(0, 0, 2 * surface.mHalf.z());
                            const auto front = *point + offset * (radius * factor);
                            const auto contact = surface.mPhysics.castRay(front + up, front, ground);
                            if (!contact.mHit || contact.mHitNormal.z() <= 0.f || surface.mDeepWater(contact.mHitPos))
                                continue;
                            const osg::Vec3f feet(point->x(), point->y(), contact.mHitPos.z());
                            if (!reached(feet) || !surface.step(feet, *point, true))
                                continue;
                            const int mask = ground | MWPhysics::CollisionType_Door;
                            const auto clear = [&](float sideOffset) {
                                const auto top = head + side * sideOffset;
                                return !surface.mPhysics.castRay(*point + top, feet + top, mask).mHit;
                            };
                            if (clear(0.f) && clear(radius) && clear(-radius))
                                return feet;
                        }
                    }
                }
            }
            return {};
        }

        // A character can straddle two treads or a shallow crease even
        // if the centre ray hits the steep face between them. Check the
        // whole step at walking height and require dry ground under it.
        bool shortTread(
            const WalkSurface& surface, const osg::Vec3f& a, const osg::Vec3f& b, WalkSurface::StepFailure reason)
        {
            using Failure = WalkSurface::StepFailure;
            if (reason != Failure::TooSteep && reason != Failure::Clearance)
                return false;
            constexpr int ground = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap;
            const float bottom = std::min(a.z(), b.z());
            const float top = std::max(a.z(), b.z());
            if (top - bottom > Constants::sStepSizeUp
                || std::hypot(b.x() - a.x(), b.y() - a.y()) > 2 * std::min(surface.mHalf.x(), surface.mHalf.y()))
                return false;
            // Keep the body on both treads. Lowering its centre into a
            // narrow dip can make the chest probe hit the next riser.
            // Still sweep the chest and both top corners across the step.
            const auto edge = surface.step(a, b, true);
            if (!edge || std::abs(edge->z() - b.z()) > 1.f)
                return false;
            bool dip = false;
            const osg::Vec3f chest(0, 0, surface.mHalf.z());
            for (int k = 1; k < 6; ++k)
            {
                const auto centre = a + (b - a) * (k / 6.f);
                const osg::Vec3f p(centre.x(), centre.y(), top + Constants::sStepSizeUp);
                const osg::Vec3f below(p.x(), p.y(), bottom - Constants::sStepSizeUp);
                const auto hit = surface.mPhysics.castRay(p, below, ground);
                if (!hit.mHit || hit.mHitNormal.z() <= 0.f || hit.mHitPos.z() > bottom + Constants::sStepSizeUp
                    || surface.mDeepWater(hit.mHitPos))
                    return false;
                const auto feet = centre.z() > hit.mHitPos.z() ? centre : hit.mHitPos;
                if (surface.mPhysics.castRay(centre + chest, feet + chest * 2, ground | MWPhysics::CollisionType_Door)
                        .mHit)
                    return false;
                dip |= hit.mHitPos.z() < bottom - 1.f;
            }
            return dip || (reason == Failure::TooSteep && top - bottom > 1.f);
        }

        bool acrossCrease(const WalkSurface& surface, const osg::Vec3f& start, const osg::Vec3f& end)
        {
            const auto delta = end - start;
            const int count = WalkSurface::segmentSteps(delta);
            const float width = 2 * std::min(surface.mHalf.x(), surface.mHalf.y());
            auto pos = start;
            bool crossed = false;
            for (int i = 1; i <= count; ++i)
            {
                WalkSurface::StepFailure reason;
                const auto point = start + delta * (static_cast<float>(i) / count);
                if (const auto next = surface.step(pos, point, true, &reason))
                {
                    pos = *next;
                    continue;
                }
                if (crossed || reason != WalkSurface::StepFailure::TooSteep)
                    return false;
                for (int j = i + 1; j <= count; ++j)
                {
                    const auto far = start + delta * (static_cast<float>(j) / count);
                    if (std::hypot(far.x() - pos.x(), far.y() - pos.y()) > width)
                        return false;
                    const auto edge = surface.step(pos, far, true, &reason);
                    if (!edge && reason == WalkSurface::StepFailure::TooSteep)
                        continue;
                    if (!edge || !shortTread(surface, pos, *edge, WalkSurface::StepFailure::TooSteep))
                        return false;
                    pos = *edge;
                    crossed = true;
                    i = j;
                    break;
                }
                if (!crossed)
                    return false;
            }
            return std::abs(end.z() - pos.z()) <= Constants::sStepSizeUp;
        }

        struct Link
        {
            std::size_t mFrom;
            std::size_t mTo;
            Point mExit;
            Point mEntry;
            float mCost;
            float mPriority;
            bool mNearStart;

            // A connection to the player's area can finish the entire
            // walk. Check it before spending the budget on other islands.
            bool operator<(const Link& other) const
            {
                if ((mFrom == 0) != (other.mFrom == 0))
                    return mFrom != 0;
                if (mNearStart != other.mNearStart)
                    return !mNearStart;
                return mPriority > other.mPriority;
            }
        };

        struct Tail
        {
            std::size_t mNext = 0;
            std::size_t mPolygon = 0;
            float mCost = 0.f;
            Path mPath;
            RemainingDescents mDrops{};
            std::shared_ptr<const DescentGuide> mGuide{};
        };

        // Prefer short gaps, with alternatives at different places along
        // the border. A wall may block just the closest pair of points.
        void consider(std::vector<Link>& group, const Link& link, float spacing, unsigned count)
        {
            const auto close = std::find_if(group.begin(), group.end(), [&](const Link& candidate) {
                return (candidate.mExit.mPosition - link.mExit.mPosition).length2() < spacing * spacing
                    && (candidate.mEntry.mPosition - link.mEntry.mPosition).length2() < spacing * spacing;
            });
            if (close != group.end())
            {
                if (link.mCost < close->mCost)
                    *close = link;
            }
            else if (group.size() < count)
                group.push_back(link);
            else
            {
                const auto worst = std::max_element(
                    group.begin(), group.end(), [](const Link& a, const Link& b) { return a.mCost < b.mCost; });
                if (link.mCost < worst->mCost)
                    *worst = link;
            }
        }

        class GroundSearch
        {
            using Failure = WalkSurface::StepFailure;
            using Cell = std::pair<int, int>;
            struct Border
            {
                std::size_t mArea;
                Point mPoint;
            };

            // All the approaches and bends share one local search budget.
            static constexpr unsigned sBudget = 480;
            const WalkMesh& mMesh;
            const WalkSurface& mSurface;
            const osg::Vec3f& mStart;
            const osg::Vec3f& mGoal;
            const std::function<bool(const osg::Vec3f&)>& mReached;
            const GroundRoute& mRoute;
            WalkMeshStats& mStats;
            const float mRadius;
            const float mSpan;
            const bool mDescending;
            float mAirSpeed = 0.f;
            // Each entry starts at the corresponding area's checked rim
            // and ends in deep water. Filled only for a lower bank search.
            std::vector<std::vector<WalkDescent>> mToWater;

            std::vector<Tail> mTails;
            std::map<Cell, std::vector<Border>> mGrid;
            std::priority_queue<Link> mOpen;
            std::vector<bool> mNearStart;
            std::vector<osg::Vec3f> mDepartures;
            unsigned mProbes = 0;
            int mCorrections = sBudget;

            Path corridor(const Point& origin, const Point& to) const
            {
                const auto& from = origin.mPosition;
                ++mStats.mPaths;
                auto path = mRoute(from, to.mPosition, {});
                if (path.empty())
                {
                    const auto via = mMesh.checkpoints(origin.mPolygon, to.mPolygon);
                    if (via.empty())
                        return {};
                    ++mStats.mPaths;
                    path = mRoute(from, to.mPosition, via);
                    if (path.empty())
                        return {};
                }
                // Detour projects both endpoints. A nearby floor need not be
                // the one we are standing on or the one the next leg uses.
                if ((from - path.front()).length() > 2 * mRadius || (to.mPosition - path.back()).length() > 2 * mRadius)
                    return {};
                if ((from - path.front()).length() > 1.f && !mSurface.connects(from, path.front()))
                    return {};
                if ((to.mPosition - path.back()).length() > 1.f)
                {
                    if (!mSurface.connects(path.back(), to.mPosition))
                        return {};
                    path.push_back(to.mPosition);
                }
                return path;
            }

            // Both the walk to the lip and the onward walk from the
            // landing must stay dry. A projected line can graze a
            // small rock or the corner of a bank. Check a short bend
            // in the actual direction of travel before rejecting it.
            Path dryCorridor(const Point& start, const Point& end)
            {
                const auto path = corridor(start, end);
                auto previous = start.mPosition;
                Path checked;
                for (std::size_t index = 0; index < path.size(); ++index)
                {
                    const auto& turn = path[index];
                    if (const auto error = mSurface.blockedStep(previous, turn, false);
                        error && (*error != Failure::TooSteep || !acrossCrease(mSurface, previous, turn)))
                    {
                        // A corner itself may sit on the unwalkable
                        // face. Permit a checked rejoin just beyond it.
                        const auto nearby = [&](const auto& p) {
                            const float distance = (p - turn).length();
                            if (distance < 3 * mRadius && mSurface.connects(p, turn))
                                return true;
                            if (distance > 6 * mRadius)
                                return false;
                            for (auto next = index + 1; next < path.size(); ++next)
                            {
                                if (mSurface.connects(p, path[next]))
                                {
                                    index = next;
                                    return true;
                                }
                                if ((path[next] - turn).length() > 6 * mRadius)
                                    break;
                            }
                            return false;
                        };
                        if (nearby(previous))
                        {
                            checked.push_back(path[index]);
                            previous = path[index];
                            continue;
                        }
                        const auto bend = mSurface.detour(previous, turn, nearby, &mCorrections);
                        mStats.mCorrections = sBudget - mCorrections;
                        if (bend.empty())
                        {
                            mStats.mLimited |= mCorrections == 0;
                            rejected(*error);
                            return {};
                        }
                        auto p = previous;
                        for (const auto& q : bend)
                        {
                            if (const auto blocked = mSurface.blockedStep(p, q, true);
                                blocked && !shortTread(mSurface, p, q, *blocked))
                            {
                                rejected(*blocked);
                                return {};
                            }
                            checked.push_back(q);
                            p = q;
                        }
                    }
                    checked.push_back(path[index]);
                    previous = path[index];
                }
                return checked;
            }

            // Always try a complete walk on the player's own ground
            // before waiting for a distant turn.
            Path direct(const std::function<bool()>& wait)
            {
                std::vector<osg::Vec3f> tested;
                std::vector<Path> partial;
                for (const auto& point : mMesh.mAreas.front().mNearGoal)
                {
                    if (std::any_of(tested.begin(), tested.end(),
                            [&](const auto& p) { return (p - point.mPosition).length2() < 4 * mRadius * mRadius; }))
                        continue;
                    if (tested.size() == 8)
                    {
                        mStats.mLimited = true;
                        break;
                    }
                    tested.push_back(point.mPosition);
                    ++mStats.mApproaches;
                    auto path = corridor({ mStart }, point);
                    if (path.empty())
                        continue;
                    if (mReached(path.back()))
                        return path;
                    partial.push_back(std::move(path));
                }
                if (wait())
                {
                    mStats.mWaiting = true;
                    return {};
                }
                // A near miss on the player's ground can be underneath the door.
                // Leave part of the same step budget for joining other approaches.
                const bool anotherApproach = std::any_of(mMesh.mAreas.begin() + 1, mMesh.mAreas.end(),
                    [](const auto& area) { return !area.mNearGoal.empty(); });
                const auto limit = anotherApproach ? sBudget / 3 : sBudget;
                for (auto& path : partial)
                {
                    if (mStats.mSteps >= limit)
                        break;
                    const auto floor = mSurface.step(path.back(), path.back(), true);
                    if (!floor)
                        continue;
                    int local = static_cast<int>(std::min(limit - mStats.mSteps, 160u));
                    const int before = local;
                    const auto last = mSurface.detour(*floor, mGoal, mReached, &local);
                    mStats.mSteps += before - local;
                    mStats.mLimited |= local == 0 && last.empty();
                    if (!last.empty() && mReached(last.back()))
                    {
                        path.insert(path.end(), last.begin(), last.end());
                        return path;
                    }
                }
                return {};
            }

            // The final area can have a checked approach of its own.
            // Every tail ends at a usable stance or joins a previous
            // tail. We never enter the player's area from another area,
            // so index zero marks the end of a route.
            void seedTargets()
            {
                mTails.resize(mMesh.mAreas.size());
                for (std::size_t i = 1; i < mTails.size(); ++i)
                {
                    for (const auto& p : mMesh.mAreas[i].mNearGoal)
                    {
                        const auto floor = mSurface.step(p.mPosition, p.mPosition, true);
                        if (!floor || !mReached(*floor))
                            continue;
                        mTails[i] = { 0, p.mPolygon, 0.f, { *floor } };
                        ++mStats.mTargets;
                        break;
                    }
                }
            }

            Cell cell(const osg::Vec3f& p) const
            {
                return { static_cast<int>(std::floor((p.x() - mGoal.x()) / mSpan)),
                    static_cast<int>(std::floor((p.y() - mGoal.y()) / mSpan)) };
            }

            using Choices = std::map<std::size_t, std::vector<Link>>;

            void propose(std::size_t to, const Point& entry, const Border& border, Choices& choices)
            {
                const auto& [from, exit] = border;
                if (!mTails[from].mPath.empty() || (to == 0 && mNearStart[from]))
                    return;
                const auto gap = entry.mPosition - exit.mPosition;
                const float length2 = gap.length2();
                if (mAirSpeed > 0.f)
                {
                    // A step from a high rim can be much steeper than a
                    // walkable slope. Limit the run and fall separately.
                    const float run2 = gap.x() * gap.x() + gap.y() * gap.y();
                    if (run2 > mSpan * mSpan || run2 < mRadius * mRadius
                        || std::abs(gap.z()) > 2.f * Constants::GravityUnits)
                        return;
                }
                else if (length2 > mSpan * mSpan || length2 < mRadius * mRadius
                    || std::abs(gap.z()) > 1.05f * std::hypot(gap.x(), gap.y()) + Constants::sStepSizeUp)
                    return;
                // The fallback descends in the direction of travel.
                // The first pass out of area zero runs in reverse.
                if (mDescending && (to == 0 ? gap.z() : -gap.z()) <= MWPhysics::sStepSizeDown)
                    return;
                if (to == 0)
                {
                    mNearStart[from] = true;
                    return;
                }

                if (mDescending && from && !mNearStart[from])
                {
                    // In addition to the two nearest terraces, allow
                    // one lower ledge leading to the water's edge.
                    if (mToWater.empty() || mToWater[to].size() != 1)
                        return;
                }
                if (!mToWater.empty() && from && mToWater[to].size() >= 3)
                {
                    mStats.mLimited = true;
                    return;
                }

                // Prefer a short gap along this journey to a similar one
                // on the other side of a large area of open ground.
                ++mStats.mPairs;
                float cost = std::sqrt(length2) + mTails[to].mCost + 2 * mRadius;
                if (mAirSpeed > 0.f)
                {
                    // Rank points near the expected runout. The actual
                    // solver still has to find a landing and a way onward.
                    const float fall = std::sqrt(-2.f * gap.z() / Constants::GravityUnits);
                    const float travel = 3 * mRadius + mAirSpeed * fall;
                    cost = -gap.z() * 0.6f + std::abs(std::hypot(gap.x(), gap.y()) - travel) + mTails[to].mCost;
                }
                const float via = (exit.mPosition - mStart).length() + (entry.mPosition - mGoal).length();
                // An indirect approach to water can span several shelves.
                // A ledge near the starting height need not lead to the
                // water. Give lower alternatives a turn in the same budget.
                consider(choices[from],
                    { from, to, exit, entry, cost, cost + 0.1f * via, mToWater.empty() && mNearStart[from] },
                    (from == 0 && !mDescending ? 2 : 3) * mRadius, (from == 0 || mDescending) ? 16u : 4u);
            }

            void neighbours(std::size_t to, Choices& choices)
            {
                // Crowded modded cells can put many unrelated floors in
                // one bucket. Spend at most an eighth on initial ranking.
                const unsigned limit = to == 0 ? 1000000 : 8000000;
                for (const auto& entry : mMesh.mAreas[to].mBorder)
                {
                    const auto [x, y] = cell(entry.mPosition);
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        for (int dy = -1; dy <= 1; ++dy)
                        {
                            const auto it = mGrid.find({ x + dx, y + dy });
                            if (it == mGrid.end())
                                continue;
                            for (const auto& border : it->second)
                            {
                                if (mProbes >= limit || mStats.mPairs >= 1000000)
                                {
                                    mStats.mLimited = true;
                                    return;
                                }
                                ++mProbes;
                                propose(to, entry, border, choices);
                            }
                        }
                    }
                }
            }

            void extend(std::size_t to)
            {
                Choices choices;
                neighbours(to, choices);
                for (auto& [from, group] : choices)
                {
                    if (mAirSpeed > 0.f || !mToWater.empty())
                    {
                        // Give each intermediate shelf a turn. A cluster
                        // of overlapping approaches below the same cliff
                        // can otherwise consume all the forecasts.
                        std::sort(group.begin(), group.end(),
                            [](const auto& a, const auto& b) { return a.mPriority < b.mPriority; });
                        if (from != 0)
                            for (std::size_t n = 0; n < group.size(); ++n)
                                group[n].mPriority += static_cast<float>(n) * mSpan;
                    }
                    for (const auto& link : group)
                        mOpen.push(link);
                    mStats.mEdges += static_cast<unsigned>(group.size());
                    if (from == 0)
                        mStats.mInitialLinks += static_cast<unsigned>(group.size());
                }
            }

            void prepare()
            {
                mNearStart.resize(mTails.size());
                const auto insert = [&](std::size_t i) {
                    for (const auto& p : mMesh.mAreas[i].mBorder)
                        mGrid[cell(p.mPosition)].push_back({ i, p });
                };
                // First rank intermediate areas within one possible link
                // of the player. Avoid comparing a large border with itself.
                for (std::size_t i = 1; i < mTails.size(); ++i)
                    if (mTails[i].mPath.empty())
                        insert(i);
                extend(0);
                insert(0);
                for (std::size_t i = 1; i < mTails.size(); ++i)
                    if (!mTails[i].mPath.empty())
                        extend(i);
            }

            // An edge can overhang the walkable face of a hill. If
            // necessary put the anchor a step inside its polygon.
            std::optional<osg::Vec3f> anchor(const Point& point, Failure& failure) const
            {
                auto p = point.mPosition;
                auto floor = mSurface.step(p, p, true, &failure);
                if (!floor && point.mPolygon < mMesh.mParents.size())
                {
                    auto offset = mMesh.mParents[point.mPolygon].mPosition - p;
                    const float length = offset.normalize();
                    p += offset * std::min(mRadius, length);
                    floor = mSurface.step(p, p, true, &failure);
                }
                return floor;
            }

            // Several links can leave exactly the same point for
            // neighbouring spots on a single border. Give each distinct
            // departure a turn. Save steps for the approach on the far side.
            int allowance(const Link& link, const osg::Vec3f& a, const osg::Vec3f& b)
            {
                const bool direct = link.mFrom == 0;
                if (!direct && !link.mNearStart && !mReached(b))
                    return 0;
                const bool crowded = direct && mStats.mInitialLinks > 4;
                const unsigned limit = crowded ? sBudget - 96 : sBudget;
                if (mStats.mSteps >= limit)
                {
                    mStats.mLimited = true;
                    return 0;
                }
                if (crowded)
                {
                    if (std::any_of(mDepartures.begin(), mDepartures.end(),
                            [&](const auto& p) { return (p - a).length2() < mRadius * mRadius; }))
                        return 0;
                    mDepartures.push_back(a);
                }
                // When many edges lead to the same ground, keep sharing
                // the remaining steps. A pair of blocked corners should not
                // use the last steps before we try another part of the border.
                const unsigned left = limit - mStats.mSteps;
                const unsigned count = !direct ? 48 : (crowded ? std::max(16u, left / 4) : 160);
                return static_cast<int>(std::min(count, left));
            }

            Path bend(const Link& link, const osg::Vec3f& a, const osg::Vec3f& b)
            {
                if ((a - b).length() > mSpan + 2 * mRadius)
                    return {};
                int local = allowance(link, a, b);
                if (local == 0)
                    return {};
                const int before = local;
                std::optional<osg::Vec3f> finish;
                const auto arrived = [&](const osg::Vec3f& p) {
                    if (mReached(p) || ((p - b).length() < 3 * mRadius && mSurface.connects(p, b)))
                        return true;
                    finish = lastStep(mSurface, p, mGoal, mReached);
                    return finish.has_value();
                };
                // On a wider gap fit whole strides to the gap to leave
                // enough of the search budget for a turn around its edge.
                const float distance = std::hypot(b.x() - a.x(), b.y() - a.y());
                const float stride = distance > 10 * mRadius ? distance / std::ceil(distance / mRadius) : 22.f;
                auto path = mSurface.detour(a, b, arrived, &local, stride);
                if (finish)
                    path.push_back(*finish);
                mStats.mSteps += before - local;
                mStats.mLimited |= local == 0 && path.empty();
                auto previous = a;
                for (const auto& step : path)
                {
                    const auto error = mSurface.blockedStep(previous, step, true);
                    if (error && !shortTread(mSurface, previous, step, *error))
                    {
                        rejected(*error);
                        return {};
                    }
                    previous = step;
                }
                return path;
            }

            void rejected(Failure error)
            {
                switch (error)
                {
                    case Failure::NoSupport:
                        ++mStats.mNoSupport;
                        break;
                    case Failure::TooSteep:
                        ++mStats.mTooSteep;
                        break;
                    case Failure::Water:
                        ++mStats.mWater;
                        break;
                    case Failure::Clearance:
                        ++mStats.mBlocked;
                        break;
                }
            }

            // Although the search expands backwards, always check the
            // steps, clearance and corridor in the direction of travel.
            Tail check(const Link& link)
            {
                Failure failure;
                const auto a = anchor(link.mExit, failure);
                const auto b = anchor(link.mEntry, failure);
                if (!a || !b)
                {
                    rejected(failure);
                    return {};
                }
                Path leg;
                const auto error = mSurface.blockedStep(*a, *b, true);
                if (error && (*error != Failure::TooSteep || !acrossCrease(mSurface, *a, *b)))
                {
                    rejected(*error);
                    leg = bend(link, *a, *b);
                    if (leg.empty())
                        return {};
                    // Sometimes a turn itself brings a door into reach.
                    if (mReached(leg.back()))
                    {
                        leg.push_front(*a);
                        return { 0, link.mExit.mPolygon, link.mCost, std::move(leg) };
                    }
                }
                const auto& tail = mTails[link.mTo];
                const auto rest = corridor({ *b, link.mEntry.mPolygon }, { tail.mPath.front(), tail.mPolygon });
                if (rest.empty())
                    return {};
                leg.push_front(*a);
                leg.push_back(*b);
                append(leg, rest);
                return { link.mTo, link.mExit.mPolygon, link.mCost, std::move(leg) };
            }

            static void append(Path& path, const Path& next)
            {
                auto first = next.begin();
                if (path.back() == *first)
                    ++first;
                path.insert(path.end(), first, next.end());
            }

            Path follow(const Tail& leg)
            {
                auto path = corridor({ mStart }, { leg.mPath.front(), leg.mPolygon });
                if (path.empty())
                    return {};
                for (const auto* section = &leg;; section = &mTails[section->mNext])
                {
                    append(path, section->mPath);
                    if (section->mNext == 0)
                        break;
                }
                if (!mReached(path.back()))
                    return {};
                return path;
            }

        public:
            GroundSearch(const WalkMesh& mesh, const WalkSurface& surface, const osg::Vec3f& start,
                const osg::Vec3f& goal, const std::function<bool(const osg::Vec3f&)>& reached, const GroundRoute& route,
                WalkMeshStats& stats, bool descending = false)
                : mMesh(mesh)
                , mSurface(surface)
                , mStart(start)
                , mGoal(goal)
                , mReached(reached)
                , mRoute(route)
                , mStats(stats)
                , mRadius(std::max(surface.mHalf.x(), surface.mHalf.y()))
                , mSpan((descending ? 22 : 16) * mRadius)
                , mDescending(descending)
            {
            }

            bool clearEdge(const osg::Vec3f& a, const osg::Vec3f& b) const
            {
                auto ahead = b - a;
                ahead.z() = 0.f;
                const float distance = ahead.normalize();
                if (distance < mRadius)
                    return false;
                const auto edge = a + ahead * std::min(distance, 3 * mRadius);
                constexpr int solid = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
                    | MWPhysics::CollisionType_Door;
                const osg::Vec3f chest(0, 0, mSurface.mHalf.z());
                // Before a costly forecast reject a heading into a wall
                // or along the top of a ledge instead of off its edge.
                return !mSurface.mPhysics
                            .castRay(edge + chest, edge - osg::Vec3f(0, 0, MWPhysics::sStepSizeDown), solid)
                            .mHit
                    && !mSurface.mPhysics.castSphere(a + chest, edge + chest, 0.8f * mRadius, solid).mHit;
            }

            std::optional<WalkDescent> descend(const DownhillProbe& probe, float airSpeed = 0.f)
            {
                if (mMesh.mAreas.size() < 2 || mRadius <= 0.f)
                    return {};
                mAirSpeed = airSpeed;
                if (mToWater.empty())
                    seedTargets();
                if (!mStats.mTargets)
                    return {};
                prepare();
                // Only try a short descent onto reachable ground. A
                // trajectory can carry the player beyond the near edge.
                // Require a stable landing with its own forward corridor.
                const auto checks = mStats.mChecked + (mAirSpeed > 0.f ? 192 : 32);
                while (!mOpen.empty() && mStats.mChecked < checks && mStats.mSteepProbes < 24)
                {
                    const auto link = mOpen.top();
                    mOpen.pop();
                    if (!mTails[link.mFrom].mPath.empty())
                        continue;
                    ++mStats.mChecked;
                    Failure reason;
                    const auto a = anchor(link.mExit, reason);
                    auto b = anchor(link.mEntry, reason);
                    if (!a || !b || a->z() - b->z() <= MWPhysics::sStepSizeDown)
                        continue;
                    if (mAirSpeed > 0.f)
                    {
                        if (!clearEdge(*a, *b))
                            continue;
                        ++mStats.mSteepProbes;
                    }
                    const auto error = mSurface.blockedStep(*a, *b, false);
                    if (error == Failure::Water)
                        continue;
                    ++mStats.mSteps;
                    const auto landing = probe(*a, *b);
                    if (!landing)
                        continue;
                    ++mStats.mLandings;
                    const auto& tail = mTails[link.mTo];
                    const auto floor = mSurface.step(landing->mFeet, landing->mFeet, true);
                    if (!floor)
                        continue;
                    auto onward = dryCorridor({ *floor, link.mEntry.mPolygon }, { tail.mPath.front(), tail.mPolygon });
                    if (onward.empty())
                        continue;
                    ++mStats.mJoined;
                    onward.back() = tail.mPath.front();
                    std::shared_ptr<const DescentGuide> guide;
                    if (mToWater.empty())
                        guide = std::make_shared<DescentGuide>(
                            DescentGuide{ *b, std::nullopt, std::move(onward), tail.mGuide, *landing });
                    else
                    {
                        auto& chain = mToWater[link.mFrom];
                        chain = mToWater[link.mTo];
                        chain.front().mApproach = std::move(onward);
                        if (link.mFrom != 0)
                            chain.insert(chain.begin(), WalkDescent{ {}, *b, *landing, tail.mDrops });
                    }
                    if (link.mFrom != 0)
                    {
                        mTails[link.mFrom] = { link.mTo, link.mExit.mPolygon, link.mCost, { *a },
                            { tail.mDrops.mCount + 1, landing->mDamage + tail.mDrops.mDamage }, std::move(guide) };
                        extend(link.mFrom);
                        continue;
                    }
                    auto path = dryCorridor({ mStart }, { *a, link.mExit.mPolygon });
                    if (path.empty())
                        continue;
                    path.back() = *a;
                    return WalkDescent{ std::move(path), *b, *landing, tail.mDrops, std::move(guide) };
                }
                mStats.mLimited |= !mOpen.empty();
                return {};
            }

            // The player can land well past the border of an open area.
            // Look for a reachable lower shelf only after the actual runout
            // has failed to connect to a checked approach to the target.
            std::size_t lowerShelf(const osg::Vec3f& landing) const
            {
                std::size_t nearest = 0;
                float distance = 6 * mRadius;
                const auto [x, y] = cell(landing);
                for (int dx = -1; dx <= 1; ++dx)
                {
                    for (int dy = -1; dy <= 1; ++dy)
                    {
                        const auto it = mGrid.find({ x + dx, y + dy });
                        if (it == mGrid.end())
                            continue;
                        for (const auto& [area, point] : it->second)
                        {
                            const float gap = (point.mPosition - landing).length();
                            if (area && gap < distance && mTails[area].mPath.empty())
                            {
                                nearest = area;
                                distance = gap;
                            }
                        }
                    }
                }
                return nearest;
            }

            struct Launch
            {
                float mCost;
                std::size_t mIndex;
                osg::Vec3f mLip;
                osg::Vec3f mDirection;
            };

            std::vector<Launch> launches(const osg::Vec3f& from, std::size_t area) const
            {
                const auto& rim = mMesh.mAreas[area].mBorder;
                std::vector<std::pair<float, std::size_t>> edges;
                for (std::size_t i = 0; i < rim.size(); ++i)
                {
                    const auto& p = rim[i].mPosition;
                    if (p.z() - mGoal.z() > 2 * MWPhysics::sStepSizeDown && rim[i].mOutward.length2() > 0.f)
                        edges.emplace_back((p - mGoal).length() + 0.25f * (p - from).length(), i);
                }
                std::sort(edges.begin(), edges.end());
                if (edges.size() > 64)
                {
                    mStats.mLimited = true;
                    edges.resize(64);
                }

                // Rank headings by the floor below the expected runout.
                // A short line to a door can end on the roof above it.
                float height = mGoal.z();
                for (const auto& tail : mTails)
                    if (!tail.mPath.empty() && !tail.mDrops.mCount)
                        height = std::min(height, tail.mPath.front().z());
                constexpr int solid = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
                    | MWPhysics::CollisionType_Door;
                std::vector<Launch> choices;
                std::size_t normals = 0;
                for (const auto& [priority, index] : edges)
                {
                    const auto& edge = rim[index];
                    const auto back = edge.mPosition - edge.mOutward * (mRadius / 3);
                    const auto lip = mSurface.step(back, back, true);
                    if (!lip || lip->z() <= height)
                        continue;
                    const float fall = std::sqrt(2.f * (lip->z() - height) / Constants::GravityUnits);
                    for (const float angle : { 0.f, -15.f, 15.f, -20.f, 20.f })
                    {
                        const float r = angle * std::numbers::pi_v<float> / 180.f;
                        const osg::Vec3f side(edge.mOutward.y(), -edge.mOutward.x(), 0.f);
                        const auto dir = edge.mOutward * std::cos(r) + side * std::sin(r);
                        const auto end = *lip + dir * (3 * mRadius + mAirSpeed * fall);
                        const auto hit = mSurface.mPhysics.castRay(end + osg::Vec3f(0, 0, Constants::sStepSizeUp),
                            { end.x(), end.y(), height - mSpan }, solid);
                        const float offset = hit.mHit ? std::abs(hit.mHitPos.z() - height)
                                + std::max(0.f, 0.75f - hit.mHitNormal.z()) * 10 * mRadius
                                                      : mSpan;
                        const float cost = offset + 0.15f * std::hypot(end.x() - mGoal.x(), end.y() - mGoal.y())
                            + 0.07f * (*lip - from).length();
                        // On a small platform reserve part of the budget
                        // for perpendicular departures, including those
                        // away from the goal. These can lead to a safer
                        // intermediate landing on the opposite side.
                        const bool direct = !area && rim.size() <= 24 && angle == 0.f && normals < 8;
                        if (direct)
                            ++normals;
                        choices.push_back({ direct ? -1.f : cost, index, *lip, dir });
                    }
                }
                std::stable_sort(
                    choices.begin(), choices.end(), [](const auto& a, const auto& b) { return a.mCost < b.mCost; });
                return choices;
            }

            // Probe across each edge rather than along the wall toward
            // the nearest polygon below. Only use a measured standing
            // jump when the solver verifies the entire drop. Check both
            // walking corridors and require a separate offer on each shelf.
            std::optional<WalkDescent> perimeter(const osg::Vec3f& from, std::size_t area, const RimProbe& probe)
            {
                if (area >= mMesh.mAreas.size() || mTails.empty())
                    return {};
                std::vector<std::size_t> tested;
                const auto limit = std::min(32u, mStats.mRimProbes + (area ? 14u : 32u));
                unsigned checks = 0;
                std::optional<WalkDescent> best;
                float risk = std::numeric_limits<float>::max();
                for (const auto& choice : launches(from, area))
                {
                    if (++checks > 160 || mStats.mRimProbes >= limit)
                    {
                        mStats.mLimited = true;
                        break;
                    }
                    const auto& edge = mMesh.mAreas[area].mBorder[choice.mIndex];
                    auto lip = choice.mLip;
                    const auto& dir = choice.mDirection;
                    const auto landing = probe(lip, dir, area == 0);
                    if (!landing || landing->mDamage >= risk)
                        continue;
                    ++mStats.mLandings;
                    const auto floor = mSurface.step(landing->mFeet, landing->mFeet, true);
                    if (!floor)
                        continue;
                    RemainingDescents further;
                    Path onward;
                    std::shared_ptr<const DescentGuide> nextGuide;
                    for (const auto& tail : mTails)
                    {
                        if (tail.mPath.empty() || tail.mDrops.mCount > (area ? 0u : 1u))
                            continue;
                        onward = dryCorridor({ *floor }, { tail.mPath.front(), tail.mPolygon });
                        if (!onward.empty())
                        {
                            onward.back() = tail.mPath.front();
                            nextGuide = tail.mGuide;
                            further = tail.mDrops;
                            break;
                        }
                    }
                    if (onward.empty() && !area && floor->z() - mGoal.z() > 2 * MWPhysics::sStepSizeDown)
                    {
                        const auto next = lowerShelf(*floor);
                        if (next && std::find(tested.begin(), tested.end(), next) == tested.end())
                        {
                            tested.push_back(next);
                            if (auto later = perimeter(*floor, next, probe))
                            {
                                further = { 1, later->mLanding.mDamage };
                                onward = std::move(later->mApproach);
                                nextGuide = std::move(later->mGuide);
                            }
                        }
                    }
                    const float cost = landing->mDamage + further.mDamage;
                    if (onward.empty() || cost >= risk)
                        continue;
                    ++mStats.mJoined;
                    auto path = dryCorridor({ from }, { lip, edge.mPolygon });
                    if (path.empty())
                        continue;
                    path.back() = lip;
                    const auto aim = lip + dir * (landing->mFeet - lip).length();
                    risk = cost;
                    best = WalkDescent{ std::move(path), aim, *landing, further,
                        std::make_shared<DescentGuide>(
                            DescentGuide{ aim, dir, std::move(onward), std::move(nextGuide), *landing }) };
                    if (risk <= 0.f)
                        return best;
                }
                return best;
            }

            std::vector<WalkDescent> toWater(const DownhillProbe& probe)
            {
                std::vector<WalkDescent> result;
                if (mMesh.mAreas.empty() || mRadius <= 0.f)
                    return result;
                mStats.mLimited = mMesh.mLimited;
                const bool lower = !mToWater.empty();
                std::vector<std::tuple<float, std::size_t, std::size_t>> ranked;
                for (std::size_t area = lower ? 1 : 0; area < (lower ? mMesh.mAreas.size() : 1); ++area)
                {
                    const auto& rim = mMesh.mAreas[area].mBorder;
                    for (std::size_t i = 0; i < rim.size(); ++i)
                    {
                        const auto& p = rim[i].mPosition;
                        if (lower
                            && (mStart.z() - p.z() <= MWPhysics::sStepSizeDown
                                || p.z() - mGoal.z() <= 2 * mSurface.mHalf.z()))
                            continue;
                        // Favour a shorter swim without excluding a walk
                        // away from the destination to get above a rail.
                        ranked.emplace_back((p - mGoal).length() + 0.25f * (p - mStart).length(), area, i);
                    }
                }
                std::sort(ranked.begin(), ranked.end());
                for (const auto& [priority, area, index] : ranked)
                {
                    if (lower && !mToWater[area].empty())
                        continue;
                    if (mStats.mChecked >= 128 || mStats.mSteps >= 24 || result.size() >= 4 || mStats.mTargets >= 4)
                    {
                        mStats.mLimited = true;
                        break;
                    }
                    ++mStats.mChecked;
                    const auto& point = mMesh.mAreas[area].mBorder[index];
                    Failure failure{};
                    const auto lip = anchor(point, failure);
                    if (!lip || lip->z() - mGoal.z() < MWPhysics::sStepSizeDown)
                        continue;
                    // Sample both sides of the bearing. Alongside a wall,
                    // the way into the water is often perpendicular to it.
                    const auto to = mGoal - *lip;
                    constexpr float octant = std::numbers::pi_v<float> / 4.f;
                    const float toward = std::round(std::atan2(to.y(), to.x()) / octant);
                    for (int i : { 0, 1, -1, 2, -2, 3, -3, 4 })
                    {
                        if (mStats.mSteps >= 24)
                            break;
                        const float angle = (toward + i) * octant;
                        auto aim = *lip + osg::Vec3f(std::cos(angle), std::sin(angle), 0.f) * (4 * mRadius);
                        aim.z() = mGoal.z();
                        if (!clearEdge(*lip, aim))
                            continue;
                        ++mStats.mSteps;
                        const auto landing = probe(*lip, aim);
                        if (!landing)
                            continue;
                        ++mStats.mLandings;
                        if (lower)
                        {
                            mTails[area] = { 0, point.mPolygon, 0.f, { *lip }, { 1, 0.f } };
                            mToWater[area].push_back({ {}, aim, *landing, {} });
                            ++mStats.mTargets;
                            break;
                        }
                        if (std::any_of(result.begin(), result.end(), [&](const auto& other) {
                                return (other.mLanding.mFeet - landing->mFeet).length() < 3 * mRadius;
                            }))
                            continue;
                        auto path = dryCorridor({ mStart }, { *lip, point.mPolygon });
                        if (path.empty())
                            break;
                        path.back() = *lip;
                        result.push_back({ std::move(path), aim, *landing, {} });
                        ++mStats.mJoined;
                        break;
                    }
                }
                return result;
            }

            std::vector<WalkDescent> terraces(const DownhillProbe& bank, const DownhillProbe& dry)
            {
                if (mMesh.mAreas.size() < 2)
                    return {};
                mTails.resize(mMesh.mAreas.size());
                mToWater.resize(mMesh.mAreas.size());
                toWater(bank);
                auto first = descend(dry);
                if (!first)
                    return {};
                auto chain = std::move(mToWater.front());
                chain.insert(chain.begin(), std::move(*first));
                return chain;
            }

            Path find(const std::function<bool()>& wait)
            {
                mStats.mLimited = mMesh.mLimited;
                if (mMesh.mAreas.empty() || mRadius <= 0.f)
                {
                    mStats.mWaiting = wait();
                    return {};
                }
                auto path = direct(wait);
                if (!path.empty() || mStats.mWaiting || mMesh.mAreas.size() < 2)
                    return path;

                seedTargets();
                if (!mStats.mTargets)
                    return {};
                prepare();
                while (!mOpen.empty() && mStats.mChecked < 96)
                {
                    const auto link = mOpen.top();
                    mOpen.pop();
                    if (!mTails[link.mFrom].mPath.empty())
                        continue;
                    ++mStats.mChecked;
                    if (link.mFrom == 0)
                        ++mStats.mInitialChecks;
                    auto leg = check(link);
                    if (leg.mPath.empty())
                        continue;
                    ++mStats.mJoined;
                    if (link.mFrom == 0)
                    {
                        path = follow(leg);
                        if (!path.empty())
                            return path;
                    }
                    else
                    {
                        mTails[link.mFrom] = std::move(leg);
                        extend(link.mFrom);
                    }
                }
                mStats.mLimited |= !mOpen.empty();
                return {};
            }
        };
    }

    std::optional<WalkDescent> findGroundDescent(const WalkMesh& mesh, const WalkSurface& surface,
        const osg::Vec3f& start, const osg::Vec3f& goal, const std::function<bool(const osg::Vec3f&)>& reached,
        const GroundRoute& route, const DownhillProbe& probe, WalkMeshStats& stats, float airSpeed, const RimProbe& rim)
    {
        auto result = GroundSearch(mesh, surface, start, goal, reached, route, stats, true).descend(probe);
        // The next drop can lead to the foot of a hill. In particular,
        // the first landing may already be below the destination. Rank
        // links by the two edges and check the whole walk back uphill.
        if (result || stats.mTargets == 0 || airSpeed <= 0.f)
            return result;
        GroundSearch search(mesh, surface, start, goal, reached, route, stats, true);
        result = search.descend(probe, airSpeed);
        if (!result && rim && start.z() - goal.z() >= MWPhysics::sStepSizeDown * 2)
            result = search.perimeter(start, 0, rim);
        return result;
    }

    std::optional<WalkDescent> recheckGroundDescent(const WalkSurface& surface, const osg::Vec3f& start,
        const std::deque<osg::Vec3f>& approach, const std::shared_ptr<const DescentGuide>& guide,
        const std::function<bool(const osg::Vec3f&)>& reached, const DownhillProbe& probe, const RimProbe& rim,
        WalkMeshStats& stats)
    {
        if (!guide || approach.empty())
            return {};
        auto pos = start;
        const auto walk = [&](const Path& path) {
            if (path.empty())
                return false;
            ++stats.mPaths;
            for (const auto& next : path)
            {
                if (const auto error = surface.blockedStep(pos, next, true); error
                    && !shortTread(surface, pos, next, *error)
                    && (*error != WalkSurface::StepFailure::TooSteep || !acrossCrease(surface, pos, next)))
                    return false;
                pos = next;
            }
            const auto floor = surface.step(pos, pos, true);
            return floor && std::abs(pos.z() - floor->z()) <= Constants::sStepSizeUp;
        };
        if (!walk(approach))
            return {};

        std::optional<WalkDescent> result;
        std::shared_ptr<DescentGuide> previous;
        for (auto* leg = guide.get(); leg; leg = leg->mNext.get())
        {
            auto lip = pos;
            auto aim = leg->mAim;
            std::optional<WalkLanding> landing;
            if (leg->mRimDirection)
            {
                if (!rim)
                    return {};
                landing = rim(lip, *leg->mRimDirection, !result);
            }
            else
            {
                ++stats.mSteps;
                landing = probe(lip, aim);
            }
            if (!landing || lip != pos || aim != leg->mAim)
                return {};
            ++stats.mLandings;
            const auto floor = surface.step(landing->mFeet, landing->mFeet, true);
            if (!floor || std::abs(landing->mFeet.z() - floor->z()) > Constants::sStepSizeUp)
                return {};
            pos = *floor;
            if (!walk(leg->mOnward))
                return {};
            ++stats.mJoined;
            // Keep the new landing heights for the timed protection
            // estimate without changing the guide under review.
            auto checked = std::make_shared<DescentGuide>(*leg);
            checked->mLanding = *landing;
            if (!result)
                result = WalkDescent{ approach, aim, *landing, {}, checked };
            else
            {
                previous->mNext = checked;
                ++result->mFurther.mCount;
                result->mFurther.mDamage += landing->mDamage;
            }
            previous = std::move(checked);
        }
        if (!reached(pos))
            return {};
        return result;
    }

    std::vector<WalkDescent> findWaterDescents(const WalkMesh& mesh, const WalkSurface& surface,
        const osg::Vec3f& start, const osg::Vec3f& goal, const GroundRoute& route, const DownhillProbe& probe,
        WalkMeshStats& stats)
    {
        return GroundSearch(mesh, surface, start, goal, {}, route, stats, true).toWater(probe);
    }

    std::vector<WalkDescent> findLowerBank(const WalkMesh& mesh, const WalkSurface& surface, const osg::Vec3f& start,
        const osg::Vec3f& goal, const GroundRoute& route, const DownhillProbe& bank, const DownhillProbe& dry,
        WalkMeshStats& stats)
    {
        return GroundSearch(mesh, surface, start, goal, {}, route, stats, true).terraces(bank, dry);
    }

    std::deque<osg::Vec3f> findGroundRoute(const WalkMesh& mesh, const WalkSurface& surface, const osg::Vec3f& start,
        const osg::Vec3f& goal, const std::function<bool(const osg::Vec3f&)>& reached, const GroundRoute& route,
        const std::function<bool()>& wait, WalkMeshStats& stats)
    {
        return GroundSearch(mesh, surface, start, goal, reached, route, stats).find(wait);
    }
}
