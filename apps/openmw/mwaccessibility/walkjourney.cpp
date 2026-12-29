#include "walkjourney.hpp"

#include "walkdive.hpp"

#include <osg/Math>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <queue>
#include <tuple>

#include <components/debug/debuglog.hpp>
#include <components/misc/constants.hpp>

#include "../mwphysics/constants.hpp"
#include "../mwphysics/raycasting.hpp"

namespace MWAccessibility
{
    namespace
    {
        struct Node
        {
            JourneyStep mStep;
            std::size_t mParent;
            float mDistance;
            float mCost;
            bool mReached = false;
        };

        // Keep different floors and swimming states separate, including the
        // shallow part of a crossing below a walkable bridge.
        using Key = std::tuple<int, int, int, bool, bool>;

        // A short riser is steeper than a walkable ramp. The engine can
        // step onto the next tread if the entire rise fits in one step.
        // Never skip unsupported ground, a cross slope or a wet landing.
        bool shortRiser(const JourneyGraph& graph, const osg::Vec3f& from, const osg::Vec3f& to)
        {
            const auto& land = graph.mLand;
            auto forward = to - from;
            forward.z() = 0.f;
            const float length = forward.normalize();
            const float radius = std::max(land.mHalf.x(), land.mHalf.y());
            if (to.z() <= from.z() || to.z() - from.z() > Constants::sStepSizeUp || length > radius * 2
                || land.mDeepWater(to))
                return false;

            constexpr int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap;
            const osg::Vec3f up(0, 0, Constants::sStepSizeUp);
            for (float portion : { 0.25f, 0.5f, 0.75f })
            {
                const auto point = from + forward * (length * portion);
                const auto floor = land.mPhysics.castRay(point + up, point - osg::Vec3f(0, 0, 1), mask);
                if (!floor.mHit || floor.mHitPos.z() > to.z() + 1.f || floor.mHitNormal.z() <= 0.f
                    || land.mDeepWater(floor.mHitPos) || graph.mHazard(floor.mHitPos))
                    return false;
                if (portion == 0.5f
                    && -(floor.mHitNormal * forward)
                        <= std::tan(osg::DegreesToRadians(Constants::sMaxSlope)) * floor.mHitNormal.z())
                    return false;
            }
            const auto tread = land.step(to, to + forward * (radius * 0.5f), false);
            return tread && std::abs(tread->z() - to.z()) <= Constants::sStepSizeUp && !graph.mHazard(*tread);
        }

        // The centre ray can miss at a seam between two planks or
        // adjoining sections of a bridge. Require level, dry support
        // on both sides within one footprint, across the width of the
        // body. Never use this to step through a wall or out of water.
        std::optional<osg::Vec3f> acrossSeam(const JourneyGraph& graph, const osg::Vec3f& from, const osg::Vec3f& point)
        {
            const auto& land = graph.mLand;
            const float radius = std::max(land.mHalf.x(), land.mHalf.y());
            auto along = point - from;
            along.z() = 0.f;
            const float reach = std::min(radius * 0.45f, along.normalize() * 0.5f);
            if (reach < 1.f || land.mDeepWater(from))
                return {};
            const osg::Vec3f side(along.y(), -along.x(), 0.f);
            const auto near = land.step(from, point - along * reach, true);
            if (!near || std::abs(near->z() - from.z()) > reach)
                return {};
            const auto far = land.step(*near, point + along * reach, true);
            if (!far || std::abs(far->z() - near->z()) > reach
                || (graph.mOnBank && (!graph.mOnBank(*near) || !graph.mOnBank(*far))))
                return {};

            for (const float offset : { -0.75f * radius, 0.f, 0.75f * radius })
            {
                const auto a = land.step(*near, *near + side * offset, false);
                const auto b = land.step(*far, *far + side * offset, false);
                if (!a || !b || std::abs(a->z() - near->z()) > reach || std::abs(b->z() - near->z()) > reach
                    || graph.mHazard(*a) || graph.mHazard(*b) || graph.mHazard((*a + *b) * 0.5f))
                    return {};
                // A raised lip can also hide the floor from a downward ray.
                constexpr int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
                    | MWPhysics::CollisionType_Door;
                const osg::Vec3f up(0.f, 0.f, Constants::sStepSizeUp);
                if (land.mPhysics.castRay(*a + up, *b + up, mask).mHit
                    || land.mPhysics.castRay(*b + up, *a + up, mask).mHit)
                    return {};
            }
            return far;
        }

        // A narrow depression between two dry treads can put a centre
        // sample on the steep side of a rock. Both feet still overlap
        // support. Limit this to one footprint, with a solid bottom, no
        // obstruction above the treads and room to step on and off.
        bool acrossDip(const JourneyGraph& graph, const osg::Vec3f& from, const osg::Vec3f& to)
        {
            const auto& land = graph.mLand;
            auto along = to - from;
            along.z() = 0.f;
            const float length = along.normalize();
            const float radius = std::min(land.mHalf.x(), land.mHalf.y());
            if (length > 2 * radius || length < 1.f || std::abs(to.z() - from.z()) > Constants::sStepSizeUp
                || land.mDeepWater(from) || land.mDeepWater(to) || graph.mHazard(from) || graph.mHazard(to))
                return false;
            const auto end = land.step(from, to, true);
            if (!end || std::abs(end->z() - to.z()) > 1.f)
                return false;
            const auto offset = along * (radius * 0.5f);
            const auto before = land.step(from, from - offset, false);
            const auto after = land.step(to, to + offset, false);
            if (!before || !after || std::abs(before->z() - from.z()) > Constants::sStepSizeUp
                || std::abs(after->z() - to.z()) > Constants::sStepSizeUp || graph.mHazard(*before)
                || graph.mHazard(*after))
                return false;
            constexpr int mask
                = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
            const float bottom = std::min(from.z(), to.z());
            const float top = std::max(from.z(), to.z());
            bool lower = false;
            for (int i = 1; i < 6; ++i)
            {
                auto p = from + (to - from) * (i / 6.f);
                p.z() = top + Constants::sStepSizeUp;
                const auto floor
                    = land.mPhysics.castRay(p, { p.x(), p.y(), bottom - 2 * Constants::sStepSizeUp }, mask);
                if (!floor.mHit || floor.mHitNormal.z() <= 0.f || floor.mHitPos.z() > top + 1.f
                    || land.mDeepWater(floor.mHitPos) || graph.mHazard(floor.mHitPos))
                    return false;
                lower |= floor.mHitPos.z() < bottom - 1.f;
            }
            return lower;
        }

        // A step can lift the feet out of a sphere while the body
        // still overlaps the blocked spot. Measure height separately.
        auto stallFootprint(const osg::Vec3f& half, const osg::Vec3f& pos, float yaw, bool wide)
        {
            const float radius = std::max(half.x(), half.y());
            const osg::Vec3f forward(std::sin(yaw), std::cos(yaw), 0.f);
            const osg::Vec3f right(forward.y(), -forward.x(), 0.f);
            const auto obstacle = pos + forward * (2 * radius);
            // On a slope, cutting back as soon as the centre passes
            // the obstacle can send the player sliding down it again.
            // Allow for a turning footprint on each side of contact.
            const float width = 2 * std::hypot(half.x(), half.y());
            return [=](const osg::Vec3f& p) {
                const auto offset = p - obstacle;
                if (std::abs(offset.z()) >= 2 * half.z())
                    return false;
                if (wide)
                    return std::abs(offset * forward) < 1.5f * radius && std::abs(offset * right) < width;
                return std::hypot(offset.x(), offset.y()) < 1.5f * radius;
            };
        }

        Journey reconstruct(std::deque<Node>& nodes, std::size_t i)
        {
            Journey result;
            while (i != 0)
            {
                result.push_back(std::move(nodes[i].mStep));
                i = nodes[i].mParent;
            }
            std::reverse(result.begin(), result.end());
            return result;
        }
    }

    bool pinnedOnWalk(float stationary, float withoutProgress, float nearby)
    {
        return stationary >= sWalkWedgeTime || (withoutProgress >= sWalkWedgeTime && nearby >= sWalkWedgeTime);
    }

    bool longWalkDetour(float direct, float alongRoute)
    {
        return alongRoute >= Constants::CellSizeInUnits && alongRoute >= 2.f * direct;
    }

    float remainingWalkDistance(
        const osg::Vec3f& position, const std::deque<osg::Vec3f>& bypass, const std::deque<osg::Vec3f>& path)
    {
        if (bypass.empty())
            return remainingWalkDistance(position, path);
        return remainingWalkDistance(position, bypass) + remainingWalkDistance(bypass.back(), path);
    }

    float remainingWalkDistance(const osg::Vec3f& position, const std::deque<osg::Vec3f>& path)
    {
        float total = 0.f;
        auto previous = position;
        for (const auto& point : path)
        {
            total += (point - previous).length();
            previous = point;
        }
        return total;
    }

    float takeoffInput(const osg::Vec3f& position, const std::deque<osg::Vec3f>& path, float radius, float stride)
    {
        // Leave time for movement already queued for physics, even when
        // there are several short steps before the final turning point.
        const float range = std::max({ 1.f, 2 * radius, 5 * stride });
        float distance = 0.f;
        auto previous = position;
        for (const auto& point : path)
        {
            const auto delta = point - previous;
            distance += std::hypot(delta.x(), delta.y());
            if (distance >= range)
                return 1.f;
            previous = point;
        }
        return distance / range;
    }

    bool retraceCrossing(const JourneyGraph& graph, const CrossingPlan& offered, CrossingPlan& fresh)
    {
        const bool entry = offered.mDrop > 0.f || offered.mBankStep;
        if (offered.mPath.empty() || (entry ? fresh.mPath.size() != 1 : !fresh.mPath.empty()))
            return false;
        const auto& land = graph.mLand;
        auto previous = fresh.mStart;
        for (const auto& point : offered.mApproach)
        {
            if (!land.connects(previous, point) && !acrossDip(graph, previous, point))
                return false;
            fresh.mApproach.push_back(point);
            previous = point;
        }
        auto last = previous;
        if (entry)
        {
            fresh.mIndirect = offered.mDrop > 0.f && !fresh.mApproach.empty();
            last = fresh.mPath.front();
            if ((last - offered.mPath.front()).length2() >= 4.f || graph.mHazard(last))
                return false;
            if (!land.mDeepWater(last))
                return offered.mWater == 0.f && offered.mPath.size() == 1 && fresh.mDepth == 0.f;
            fresh.mWater = offered.mBankStep ? std::hypot(last.x() - previous.x(), last.y() - previous.y())
                                             : 2 * std::max(land.mHalf.x(), land.mHalf.y());
        }
        if (offered.mWater <= 0.f)
            return false;
        if (offered.divePoints() >= offered.mPath.size())
            return false;
        const auto end = offered.mPath.size() - offered.divePoints();
        // Keep the entire channel to the first bank, including shallow
        // sections. Do not silently cross new land or enter water again.
        bool swimming = entry;
        for (std::size_t i = entry ? 1 : 0; i < end; ++i)
        {
            const auto from = last;
            const auto delta = offered.mPath[i] - from;
            const int count = WalkSurface::segmentSteps(delta);
            for (int step = 1; step <= count; ++step)
            {
                const auto floor = graph.mChannel.step(last, from + delta * (static_cast<float>(step) / count), true);
                if (!floor || graph.mHazard(*floor))
                    return false;
                last = *floor;
                // A step from a dry approach must still enter deep water
                // at the offered point. Only wading after that entry is
                // part of this crossing.
                const bool deep = land.mDeepWater(last);
                if (!swimming && !deep)
                    return false;
                swimming = deep || !graph.mOnBank(last);
                if (!swimming && (i + 1 != end || step != count || !land.step(last, last, true)))
                    return false;
            }
            if ((last - offered.mPath[i]).length2() >= 4.f)
                return false;
            fresh.mWater += std::hypot(delta.x(), delta.y());
            fresh.mPath.push_back(last);
        }
        return swimming == (fresh.mDepth > 0.f);
    }

    bool retraceWalk(const JourneyGraph& graph, const CrossingPlan& offered, const osg::Vec3f& landing)
    {
        if (offered.mOnwardGuide.empty())
            return false;
        // The mesh may still be incomplete after the crossing. Test the
        // original dry continuation with all the usual floor, clearance,
        // hazard and reach checks. No extra expansions or new crossings.
        auto walk = graph;
        walk.mGuides = { &offered.mOnwardGuide };
        JourneyStats stats;
        return !findJourney(walk, landing, offered.mGoal, true, 0, stats).empty();
    }

    std::vector<osg::Vec3f> walkCheckpoints(
        const std::deque<osg::Vec3f>& fromStart, const std::deque<osg::Vec3f>& fromGoal, float radius)
    {
        // Split a long detour by polygon crossings. The reverse search
        // supplies only interior checkpoints in forward order. The player
        // must never follow an edge just because it works downhill.
        std::vector<osg::Vec3f> points;
        if (fromGoal.size() < 3)
            return points;
        // When neither search reached the far end, the approaches
        // themselves can be longer than a single query can resolve.
        // Include the closest point on the first guide and the end
        // of the second, leaving the connection to the forward search.
        if (!fromStart.empty() && (fromGoal.back() - fromStart.front()).length() > 2 * radius)
        {
            const auto distance = [&](const auto& p) { return (p - fromGoal.back()).length2(); };
            const auto nearest = std::min_element(fromStart.begin(), fromStart.end(),
                [&](const auto& left, const auto& right) { return distance(left) < distance(right); });
            if (nearest != fromStart.begin() && distance(*nearest) > radius * radius)
                points.push_back(*nearest);
            points.push_back(fromGoal.back());
        }
        const auto count = fromGoal.size() - 1;
        const auto parts = std::min<std::size_t>(4, count);
        for (std::size_t i = 1; i < parts; ++i)
            points.push_back(fromGoal[count - i * count / parts]);
        return points;
    }

    bool canAddDeparture(std::span<const CrossingPlan> departures, const osg::Vec3f& landing, bool wet, float radius)
    {
        unsigned count = 0;
        for (const auto& other : departures)
        {
            if ((other.mWater > 0.f) != wet)
                continue;
            if (++count >= 8 || (other.mPath.front() - landing).length() < 2 * radius)
                return false;
        }
        return true;
    }

    WalkBlockage::Type JourneyStats::failure(
        const osg::Vec3f& start, const osg::Vec3f& goal, float height, bool swimming, bool submerged) const
    {
        using Type = WalkBlockage::Type;
        if (!mLimited)
        {
            if (mBlockedDrops && !mLaunches && !mEntries && !mFields)
                return Type::BlockedLanding;
            // Name a physical constraint only when every failed step
            // agreed, with no other kind of crossing to account for.
            if (mBlocked && !mRejected && !mHazards && !mLaunches && !mEntries && !mExits && !mDiveBlocked
                && !mDiveOutOfReach && !swimming && !submerged)
            {
                if (mClearance == mBlocked)
                    return Type::NoClearance;
                if (mNoSupport == mBlocked)
                    return Type::NoSupport;
                if (mTooSteep == mBlocked)
                    return Type::TooSteep;
            }
            return Type::NoConnection;
        }

        // Describe the unfinished part of the search. A rejected launch
        // or a wall on one branch cannot prove the whole trip impossible.
        if (submerged)
        {
            if (mDiveBlocked || mDiveOutOfReach || mDiveExpanded)
                return Type::DiveSearchLimit;
            // The search got into the water but never reached a place
            // close enough to test a dive. The swim remains unverified.
            if (swimming || mEntries)
                return Type::SwimSearchLimit;
            // A physical obstruction below a high ledge and an unfinished
            // search for another bank can both matter to the player.
            if (mBlockedDrops && !mLaunches && !mFields && !mWaterDepartures && start.z() > goal.z() + height)
                return Type::BlockedLandingSearchLimit;
            return Type::EntrySearchLimit;
        }
        else
        {
            if ((swimming || mNearestSwimming) && !mExits)
                return Type::ExitSearchLimit;
            if (goal.z() > std::max(start.z(), mNearest.z()) + height)
                return Type::AscentSearchLimit;
            if (goal.z() < std::min(start.z(), mNearest.z()) - height)
                return Type::DescentSearchLimit;
        }
        return Type::SearchLimit;
    }

    Journey findJourney(const JourneyGraph& graph, const osg::Vec3f& start, const osg::Vec3f& goal, bool dry,
        unsigned budget, JourneyStats& stats, std::span<const CrossingPlan> departures)
    {
        const auto& land = graph.mLand;
        const float radius = std::max(land.mHalf.x(), land.mHalf.y());
        const bool distant = (goal - start).length() > 2048.f;
        const float spacing = std::clamp((distant ? 4.f : 3.f) * radius, 48.f, 128.f);
        const float resolution = spacing / (distant ? 2.f : 3.f);
        const bool swimming = land.mDeepWater(start);
        if (dry && swimming)
            return {};

        // Weighted A*. Use actual distance plus a penalty for each new
        // hazard, so a short beach or turn does not invite repeated entries.
        using Entry = std::pair<float, std::size_t>;
        using Queue = std::priority_queue<Entry, std::vector<Entry>, std::greater<>>;
        std::array<Queue, 2> open;
        std::array<unsigned, 2> reserved{};
        bool returned = false;
        std::deque<Node> nodes;
        std::map<Key, float> best;
        std::optional<std::size_t> finish;
        nodes.push_back({ { start, swimming, {} }, 0, 0.f, 0.f });
        open[swimming].emplace(0.f, 0);
        // A tight turn at the start can be smaller than a search cell.
        // On a second pass keep short steps local to the original surface.
        // Once clear, share the ordinary grid and costs with the first pass.
        bool refined = false;
        const auto local = [&](const JourneyStep& step) {
            return refined && step.mSwimming == swimming && (step.mPoint - start).length2() < 9 * spacing * spacing;
        };
        const auto key = [&](const JourneyStep& step) -> Key {
            const bool fine = local(step);
            const float size = fine ? resolution * 0.5f : resolution;
            const auto& p = step.mPoint;
            return { std::lround(p.x() / size), std::lround(p.y() / size), std::lround(p.z() / Constants::sStepSizeUp),
                step.mSwimming, fine };
        };
        best.emplace(key(nodes.front().mStep), 0.f);

        // Cheap dead ends (especially open water below a ledge) can use up
        // the search before even one costly transition gets a turn. Reserve
        // half the mixed search for the way onwards from a costly landing.
        // Keep full costs, including accumulated damage, for dominance.
        const unsigned reserve = dry ? 0 : budget / 2;
        bool progress = false;
        const auto priority = [&](const Node& node) {
            const float remaining = (node.mStep.mPoint - goal).length();
            if (!progress)
                return node.mCost + 1.65f * remaining;
            const float penalty = std::log1p((node.mCost - node.mDistance) / spacing);
            return node.mDistance + spacing * penalty + 2.f * remaining;
        };

        // Guided and free edges have the same cost and the same checks.
        // Keep a checked guide's parent chain even if two of its turns
        // occupy one search cell. Only the better one needs expansion.
        const auto visit = [&](std::size_t parent, JourneyStep step, bool guided, bool retain = false) {
            const auto& current = nodes[parent];
            const bool wet = current.mStep.mSwimming;
            const auto k = key(step);
            const bool entry = step.mSwimming && !wet;
            const auto* crossing = step.mCrossing.get();
            auto previous = current.mStep.mPoint;
            float length = 0.f;
            if (crossing)
            {
                for (const auto& wp : crossing->mApproach)
                {
                    length += (wp - previous).length();
                    previous = wp;
                }
            }
            length += (step.mPoint - previous).length();
            const float damage = crossing ? crossing->mDamage : 0.f;
            // Prefer a gradual wade to a similar swim reached by
            // stepping off a narrow shelf. Retain the shelf as an
            // option when a smoother entry would be a long detour.
            const float shelf = crossing && crossing->mBankStep ? 2 * spacing : 0.f;
            const float cost = current.mCost + length * (wet ? 1.15f : 1.f) + (entry || crossing ? spacing * 4 : 0.f)
                + shelf + damage * spacing;
            const auto it = best.find(k);
            const bool better = it == best.end() || it->second > cost + 1.f;
            // A checked route to an object can end in the same grid cell
            // as a cheaper point just outside activation reach. Keep the
            // best actual finish even if the queue runs out of expansions.
            const bool reached = (better || guided || (step.mPoint - goal).length2() < 4 * spacing * spacing)
                && graph.mReached(step.mPoint, step.mSwimming);
            const bool improved = reached && (!finish || cost < nodes[*finish].mCost);
            if (better)
            {
                best.insert_or_assign(k, cost);
                if (guided)
                    ++stats.mGuided;
                // Reserve fresh turns for walking again after a swim,
                // or swimming again after a walk. A jump between two
                // dry shelves does not give the swimmer a way out.
                // Reset only once to bound repeated transitions.
                if (!returned && wet != swimming && step.mSwimming == swimming)
                {
                    returned = true;
                    reserved[swimming] = 0;
                }
                if (entry)
                    ++stats.mEntries;
                if (wet && !step.mSwimming)
                    ++stats.mExits;
                if (crossing)
                {
                    if (crossing->mTerrain.empty())
                        ++stats.mLaunches;
                    else
                        ++stats.mFields;
                }
            }
            else if (!guided && !retain && !improved)
                return parent;
            nodes.push_back({ std::move(step), parent, current.mDistance + length, cost, reached });
            if (improved)
                finish = nodes.size() - 1;
            if (better || improved)
                open[nodes.back().mStep.mSwimming].emplace(priority(nodes.back()), nodes.size() - 1);
            return nodes.size() - 1;
        };

        // Stop on support changes so that a checked guide cannot silently
        // connect two bodies of water or turn a blocked link into a launch.
        const int joinLimit = static_cast<int>(std::min(256u, budget / 2));
        unsigned guideSamples = 0;
        const auto march = [&](std::size_t index, osg::Vec3f delta, bool guided) {
            const auto& current = nodes[index];
            const auto& from = current.mStep.mPoint;
            bool wet = current.mStep.mSwimming;
            const int count = WalkSurface::segmentSteps(delta);
            auto last = from;
            for (int i = 1; i <= count; ++i)
            {
                if (guided && ++guideSamples > 2048)
                    return index;
                const auto point = from + delta * (static_cast<float>(i) / count);
                WalkSurface::StepFailure failure;
                const auto& surface = dry ? land : graph.mChannel;
                auto next = surface.step(last, point, true, &failure);
                if (!next && !wet && guided && count == 2 && i == 1 && failure == WalkSurface::StepFailure::TooSteep)
                {
                    if (const auto tread = surface.step(last, from + delta, true);
                        tread && shortRiser(graph, last, *tread))
                    {
                        next = tread;
                        ++i;
                        ++stats.mRisers;
                    }
                }
                if (!next && guided && !wet && i < count && failure == WalkSurface::StepFailure::NoSupport)
                {
                    next = acrossSeam(graph, last, point);
                    if (next)
                        ++stats.mSeams;
                }
                if (!next && !guided && !wet && failure != WalkSurface::StepFailure::Water
                    && failure != WalkSurface::StepFailure::Clearance && local(current.mStep))
                {
                    // Fit a tread to the body, even when the last few free
                    // steps in the fine search are much shorter than it.
                    auto direction = delta;
                    direction.z() = 0.f;
                    direction.normalize();
                    for (float scale : { 1.45f, 1.9f })
                    {
                        const auto beyond = land.step(last, last + direction * (radius * scale), true);
                        if (!beyond || !acrossDip(graph, last, *beyond))
                            continue;
                        if ((last - from).length2() > 1.f)
                            index = visit(index, { last, false, {} }, false, true);
                        ++stats.mSeams;
                        return visit(index, { *beyond, false, {} }, false);
                    }
                }
                if (!next)
                {
                    ++stats.mBlocked;
                    switch (failure)
                    {
                        case WalkSurface::StepFailure::NoSupport:
                            ++stats.mNoSupport;
                            break;
                        case WalkSurface::StepFailure::TooSteep:
                            ++stats.mTooSteep;
                            break;
                        case WalkSurface::StepFailure::Water:
                            ++stats.mWaterBlocked;
                            break;
                        case WalkSurface::StepFailure::Clearance:
                            ++stats.mClearance;
                            break;
                    }
                    if (!guided && !dry && !wet && graph.mLaunch)
                    {
                        const bool obstructed = land.step(last, point, false).has_value();
                        delta.normalize();
                        auto launch = graph.mLaunch(from, last, delta, current.mDistance, obstructed);
                        if (launch)
                        {
                            const auto end = launch->mPath.front();
                            visit(index, { end, land.mDeepWater(end), std::move(launch) }, false);
                        }
                    }
                    break;
                }
                if (graph.mHazard(*next))
                {
                    ++stats.mHazards;
                    // Damaging ground always terminates an ordinary edge.
                    // Traverse it only as a separate, measured decision.
                    if (!guided && !dry && !wet && graph.mField)
                    {
                        delta.normalize();
                        if (auto field = graph.mField(from, *next, delta))
                        {
                            const auto end = field->mPath.back();
                            visit(index, { end, false, std::move(field) }, false);
                        }
                    }
                    break;
                }
                const bool afloat = !dry && (land.mDeepWater(*next) || (wet && !graph.mOnBank(*next)));
                if (afloat != wet)
                {
                    if (!afloat && !land.step(*next, *next, true))
                        break;
                    // Retain the last supported point of the approach.
                    // Otherwise commitment could start a full mesh edge
                    // before the proposed water entry.
                    if (!wet && (last - nodes[index].mStep.mPoint).length() > 1.f)
                        index = visit(index, { last, false, {} }, guided, true);
                    index = visit(index, { *next, afloat, {} }, guided);
                    if (!guided)
                        return index;
                    wet = afloat;
                }
                last = *next;
            }
            const float minimum = local(current.mStep) ? resolution * 0.25f : resolution * 0.5f;
            if ((last - nodes[index].mStep.mPoint).length() >= (guided ? 1.f : minimum))
                index = visit(index, { last, wet, {} }, guided);
            return index;
        };

        const auto follow = [&](std::size_t parent, const std::deque<osg::Vec3f>& guide, bool horizontal = false,
                                JourneyStats::Corridor* trace = nullptr) -> std::optional<std::size_t> {
            for (const auto& wp : guide)
            {
                const auto blocked = stats.mBlocked;
                const auto hazards = stats.mHazards;
                parent = march(parent, wp - nodes[parent].mStep.mPoint, true);
                const auto delta = nodes[parent].mStep.mPoint - wp;
                if (trace)
                {
                    trace->mLast = nodes[parent].mStep.mPoint;
                    trace->mNext = wp;
                }
                if (guideSamples >= 2048 || std::hypot(delta.x(), delta.y()) > 1.f
                    || (!horizontal && std::abs(delta.z()) > land.mHalf.z()))
                {
                    if (trace)
                        trace->mResult = guideSamples >= 2048 ? "limit"
                            : stats.mHazards > hazards        ? "hazard"
                            : stats.mBlocked > blocked        ? "step"
                                                              : "support";
                    return std::nullopt;
                }
            }
            return parent;
        };
        // The rejected pathgrid may head towards a different ledge
        // from the mesh. Keep only the physically verified parts of
        // each guide and share the same sample budget between them.
        if (!swimming)
        {
            for (const auto* path : { graph.mGuides.mMesh, graph.mGuides.mPathgrid })
                if (path && !path->empty())
                    follow(0, *path);
        }

        // A bank can require a turn that the mesh missed. Walk the
        // proposed approach and channel through the same step, support
        // and hazard checks as any other edge. Even a checked landing
        // is only a starting point for the rest of the search.
        if (!dry)
        {
            for (const auto& channel : graph.mChannels)
            {
                if (const auto end = follow(0, channel); end && *end && !nodes[*end].mStep.mSwimming)
                    ++stats.mChannels;
            }
        }

        // A precisely measured lip can be between samples of the graph.
        // Its checked approach and landing remain useful even if the mesh
        // has no onward corridor. Reaching the landing alone is not success.
        if (!dry && !swimming)
        {
            for (const auto& departure : departures)
            {
                const auto& landing = departure.mPath.front();
                if (!graph.mHazard(landing))
                {
                    ++stats.mDepartures;
                    const bool wet = land.mDeepWater(landing);
                    if (wet)
                        ++stats.mWaterDepartures;
                    visit(0, { landing, wet, std::make_unique<CrossingPlan>(departure) }, true);
                }
            }
        }

        if (!dry && !swimming)
        {
            std::size_t parent = 0;
            for (const auto& leg : graph.mTerraces)
            {
                if (leg.mPath.size() != 1 || graph.mHazard(leg.mPath.front()))
                    break;
                const auto& landing = leg.mPath.front();
                const bool wet = land.mDeepWater(landing);
                if (wet != (leg.mWater > 0.f))
                    break;
                parent = visit(parent, { landing, wet, std::make_unique<CrossingPlan>(leg) }, true);
                if (wet)
                    break;
            }
        }

        // A landing can be on a different mesh island. Obtain a fresh
        // corridor from there, including after a swim or an indirect drop.
        // Limit both the number of requests and their total sampled length.
        auto& corridors = stats.mCorridors;
        corridors.clear();
        bool probedWater = false;
        while (true)
        {
            if (open[0].empty() && open[1].empty())
            {
                // Refine only a dead end on the starting surface, once.
                // Keep all the original budgets, including guide samples.
                if (dry || refined || finish || budget <= reserve || stats.mEntries || stats.mExits || stats.mLaunches
                    || stats.mFields)
                    break;
                refined = true;
                best.emplace(key(nodes.front().mStep), 0.f);
                open[swimming].emplace(0.f, 0);
            }
            // The caller can give a newly connected walk priority once.
            // Avoid exhausting the entire search on the old guides
            // when the result would immediately have to be discarded.
            if ((!dry || stats.mExpanded > 0) && graph.mGuides.mRefresh && stats.mExpanded % 32 == 0
                && graph.mGuides.mRefresh())
            {
                stats.mRefresh = true;
                return {};
            }
            if (!progress && reserve && budget == reserve)
            {
                progress = true;
                for (auto& queue : open)
                {
                    Queue remaining;
                    while (!queue.empty())
                    {
                        const auto i = queue.top().second;
                        queue.pop();
                        remaining.emplace(priority(nodes[i]), i);
                    }
                    queue.swap(remaining);
                }
            }

            // A beach can be farther from the goal than a blocked cliff.
            // Reserve a quarter of the second half for each newly
            // connected mode. Until we reach a bank, do not divert the
            // search back to an already explored cliff to meet a quota.
            const auto quota = progress ? (reserve - budget) / 4 + 1 : 0u;
            const auto preferWater = [&] {
                if (open[0].empty() || open[1].empty())
                    return open[0].empty();
                if (reserved[0] < quota || reserved[1] < quota)
                    return reserved[1] < quota;
                return open[1].top() < open[0].top();
            };
            auto& queue = open[preferWater()];
            const auto index = queue.top().second;
            queue.pop();
            const auto& current = nodes[index];
            if (!current.mReached && current.mCost > best.at(key(current.mStep)))
                continue;
            const auto& from = current.mStep.mPoint;
            const bool wet = current.mStep.mSwimming;
            const float remaining = (from - goal).length();
            if (remaining < stats.mClosest)
            {
                stats.mClosest = remaining;
                stats.mNearest = from;
                stats.mNearestSwimming = wet;
            }
            if (current.mReached)
                return reconstruct(nodes, *finish);
            if (budget == 0)
            {
                stats.mLimited = true;
                break;
            }
            --budget;
            ++stats.mExpanded;
            const bool fine = local(current.mStep);
            if (fine)
                ++stats.mFineSteps;
            if (progress || (wet == swimming && !returned))
                ++reserved[wet];
            if (wet)
                ++stats.mExpandedWater;
            if (!dry && graph.mCorridor
                && (!index || current.mStep.mCrossing || wet != nodes[current.mParent].mStep.mSwimming))
            {
                // A partial corridor can end partway around an obstacle.
                // Ask again from its checked end, sharing the request and
                // sample limits. Never continue from a failed segment.
                auto cursor = index;
                for (int i = 0; i < 3 && corridors.size() < 8 && guideSamples < 2048; ++i)
                {
                    const auto& origin = nodes[cursor].mStep.mPoint;
                    if (std::any_of(corridors.begin(), corridors.end(),
                            [&](const auto& c) { return (c.mFrom - origin).length() < 3 * spacing; }))
                        break;
                    const auto guide = graph.mCorridor(origin);
                    corridors.push_back({ origin, guide.empty() ? origin : guide.back(), origin, origin,
                        guide.empty() ? "empty" : "checked" });
                    const auto end = follow(cursor, guide, false, &corridors.back());
                    if (!end || *end == cursor)
                        break;
                    cursor = *end;
                    if (nodes[cursor].mReached)
                        break;
                }
            }

            // From open water a headland can hide the bank as well as a
            // dive. Try long sight lines on both sides before filling the
            // shoreline with short steps. Aim along the surface, even if
            // the target stands high above the far bank. Every sample
            // still needs clearance and a supported floor or swim channel.
            if (wet && !probedWater && !finish && remaining > 6 * spacing && land.mDeepWater(from))
            {
                probedWater = true;
                const osg::Vec3f surfaceGoal(goal.x(), goal.y(), from.z());
                const auto along = (surfaceGoal - from) / 3.f;
                const osg::Vec3f across(goal.y() - from.y(), from.x() - goal.x(), 0.f);
                follow(index, { goal });
                for (const float side : { 0.25f, -0.25f, 0.5f, -0.5f })
                {
                    if (guideSamples >= 2048 || finish)
                        break;
                    // Keep the middle third parallel to the intended swim
                    // so a wide obstruction is clear before turning back.
                    const auto offset = across * side;
                    // The turns have no authored height. Follow the measured
                    // floor through shallows instead of requiring a swimmer's
                    // full depth at each turn.
                    const auto turn = follow(index, { from + along + offset, surfaceGoal - along + offset }, true);
                    if (!turn)
                        continue;
                    follow(*turn, { goal });
                    // A point of land can extend to the goal. Continue
                    // offshore along the same heading before turning back.
                    if (!finish && nodes[*turn].mStep.mSwimming && guideSamples < 2048)
                        follow(*turn, { surfaceGoal + offset, goal }, true);
                }
            }

            // March each edge in body-clearance samples. End the edge on a
            // change of support or just before a blockage, so the next node
            // can turn along the obstacle or explore an entirely different exit.
            const auto expand = [&](const osg::Vec3f& delta) { march(index, delta, false); };
            auto towards = goal - from;
            towards.z() = 0.f;
            const float distance = towards.normalize();
            const float stride = fine ? spacing * 0.5f : spacing;
            if (distance > 1.f)
                expand(towards * std::min(distance, stride * 2));
            for (int x = -1; x <= 1; ++x)
                for (int y = -1; y <= 1; ++y)
                    if (x != 0 || y != 0)
                        expand({ x * stride, y * stride, 0.f });
        }
        if (!finish && stats.mLimited && !land.mDeepWater(goal) && guideSamples < 2048)
        {
            // A coarse cell can cover a narrow turn at the far bank or
            // the only spot in reach. Use the existing short-step search
            // from the closest supported point and the closest bank.
            // Recheck each join as a guide, including damaging surfaces.
            std::optional<std::size_t> closest, bank, water;
            const auto distance = [&](std::size_t i) { return (nodes[i].mStep.mPoint - goal).length2(); };
            for (std::size_t i = 1; i < nodes.size(); ++i)
            {
                if (distance(i) > 256 * spacing * spacing)
                    continue;
                if (nodes[i].mStep.mSwimming)
                {
                    if (!water || distance(i) < distance(*water))
                        water = i;
                    continue;
                }
                if (!closest || distance(i) < distance(*closest))
                    closest = i;
                if (nodes[nodes[i].mParent].mStep.mSwimming && (!bank || distance(i) < distance(*bank)))
                    bank = i;
            }
            if (closest == bank)
                bank.reset();
            for (const auto index : { closest, bank, water })
            {
                if (!index || finish || guideSamples >= 2048)
                    continue;
                const auto& origin = nodes[*index].mStep.mPoint;
                int left = joinLimit;
                const auto& approach = index == water ? graph.mChannel : land;
                const auto steps = approach.detour(
                    origin, goal,
                    [&](const osg::Vec3f& p) {
                        return !land.mDeepWater(p) && graph.mReached(p, false) && !graph.mHazard(p)
                            && (!nodes[*index].mStep.mSwimming || graph.mOnBank(p));
                    },
                    &left);
                stats.mApproachNodes += joinLimit - left;
                if (!steps.empty() && !follow(*index, steps))
                    ++stats.mApproachBlocked;
            }
        }
        if (finish)
            return reconstruct(nodes, *finish);
        if (!dry && graph.mDive && !stats.mRefresh)
        {
            // The surface can end at an overhang before a vertical dive
            // becomes possible. Keep the same checked land and water paths.
            std::vector<DiveStart> starts;
            for (std::size_t i = 0; i < nodes.size(); ++i)
            {
                const auto& node = nodes[i];
                if (node.mStep.mSwimming && land.mDeepWater(node.mStep.mPoint))
                    starts.push_back({ i, node.mStep.mPoint, node.mCost });
            }
            auto& dive = *graph.mDive;
            const auto origin = dive.find(starts, reserve);
            if (dive.mOrigins && (!stats.mDiveOrigins || dive.mClosest < stats.mDiveClosest))
                stats.mDiveClosest = dive.mClosest;
            stats.mDiveOrigins += dive.mOrigins;
            stats.mDiveExpanded += dive.mExpanded;
            stats.mDiveObstacles += dive.mBlocked;
            stats.mDiveLimited |= dive.mLimited;
            stats.mLimited |= dive.mLimited;
            if (origin)
            {
                if (*origin != 0)
                    return reconstruct(nodes, *origin);
                Journey direct;
                direct.push_back({ start, true, {} });
                return direct;
            }
        }
        return {};
    }

    bool shiftedStall(const std::deque<osg::Vec3f>& recent, float radius)
    {
        if (recent.size() < 2)
            return false;
        const auto delta = recent.back() - recent[recent.size() - 2];
        return std::abs(delta.z()) <= Constants::sStepSizeUp && std::hypot(delta.x(), delta.y()) > 2 * radius;
    }

    unsigned recordStall(std::deque<osg::Vec3f>& recent, const osg::Vec3f& pos, float radius, unsigned attempts)
    {
        // A sidestep down a slope can leave the oscillation radius and
        // change floors, yet the next replan leads back to the same spot.
        // Count only returns to the same footprint and height. Leave room
        // for an intervening stall at the other end of a short loop.
        const auto count = std::count_if(recent.begin(), recent.end(), [&](const osg::Vec3f& point) {
            const auto delta = pos - point;
            return std::abs(delta.z()) <= Constants::sStepSizeUp && std::hypot(delta.x(), delta.y()) <= 2 * radius;
        });
        recent.push_back(pos);
        while (recent.size() > 2 * attempts)
            recent.pop_front();
        return static_cast<unsigned>(count);
    }

    std::size_t stallRejoin(
        const std::deque<osg::Vec3f>& path, const osg::Vec3f& pos, const osg::Vec3f& half, float yaw)
    {
        const float width = 2 * std::max(half.x(), half.y());
        const auto blocked = stallFootprint(half, pos, yaw, false);
        std::size_t index = 0;
        // A short sequence of mesh points can describe a single turn.
        // Never skip the endpoint or a point beyond the stalled body.
        while (index + 1 < path.size() && ((path[index] - pos).length() <= width || blocked(path[index])))
            ++index;
        return index;
    }

    std::deque<osg::Vec3f> stallDetour(
        const WalkSurface& surface, const osg::Vec3f& pos, const osg::Vec3f& goal, float yaw, const WalkOccupant* actor)
    {
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        const float remaining = (goal - pos).length();
        // A straight hillside can have widely spaced mesh points.
        // Permit a longer join within the same 128-node budget.
        if (remaining <= 2 * radius || remaining > Constants::CellSizeInUnits * 0.5f)
            return {};

        // A bank can be only a few steps wide. First try to clear
        // just the blocked spot. Reserve extra turning room for the
        // second pass at an ordinary corner, never for a wading exit.
        const auto blocked = stallFootprint(surface.mHalf, pos, yaw, false);
        // A body can be well off the centre ray. Use both footprints,
        // including the corners of a turning box, for this attempt only.
        // Leave room to back away from contact before going round it.
        const auto occupied = [&](const osg::Vec3f& p) {
            if (!actor)
                return blocked(p);
            // The centre can still be on deck while a turning corner
            // hangs over deep water. Prefer the side with room to pass.
            if (!surface.canLandFrom(p, p))
                return true;
            const auto delta = p - actor->mFeet;
            if (delta.z() >= 2 * actor->mHalf.z() || -delta.z() >= 2 * surface.mHalf.z())
                return false;
            const auto away = pos - actor->mFeet;
            if ((p.x() - pos.x()) * away.x() + (p.y() - pos.y()) * away.y() > 0.f)
                return false;
            const auto width = [](const osg::Vec3f& half) { return std::hypot(half.x(), half.y()); };
            return std::hypot(delta.x(), delta.y()) < width(surface.mHalf) + width(actor->mHalf) + 6.f;
        };
        if (actor && occupied(goal))
            return {};
        const JourneyGraph graph{ surface, surface, {}, occupied,
            [&](const osg::Vec3f& p, bool) { return (p - goal).length() < radius && surface.connects(p, goal); }, {} };
        JourneyStats stats;
        const auto detour = findJourney(graph, pos, goal, true, 128, stats);
        if (detour.empty())
        {
            Log(Debug::Info) << std::dec << "[a11y] autowalk no stall detour from=" << pos.x() << "," << pos.y() << ","
                             << pos.z() << " to=" << goal.x() << "," << goal.y() << "," << goal.z()
                             << " expanded=" << stats.mExpanded << " limited=" << stats.mLimited
                             << " closest=" << stats.mClosest << " clearance=" << stats.mClearance
                             << " noSupport=" << stats.mNoSupport << " steep=" << stats.mTooSteep
                             << " water=" << stats.mWaterBlocked << " occupied=" << stats.mHazards;
            return {};
        }
        std::deque<osg::Vec3f> around;
        for (const auto& step : detour)
            around.push_back(step.mPoint);
        if ((around.back() - goal).length() > 1.f)
            around.push_back(goal);
        return around;
    }

    namespace
    {
        // A grounded actor can be standing on a corner of the collision
        // box while the ray under its centre hits a steeper triangle.
        // Look only under the current footprint first. Require dry ground
        // across the step and another walkable step in the same direction.
        std::optional<osg::Vec3f> cornerSupport(
            const WalkSurface& surface, const osg::Vec3f& pos, float yaw, const WalkTrail& trail)
        {
            WalkSurface::StepFailure reason;
            if (surface.step(pos, pos, false, &reason) || reason != WalkSurface::StepFailure::TooSteep
                || surface.mDeepWater(pos))
                return {};
            constexpr int mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap;
            const osg::Vec3f up(0.f, 0.f, Constants::sStepSizeUp);
            const auto supported = [&](const osg::Vec3f& p) {
                const auto hit = surface.mPhysics.castRay(p + up, p - up, mask);
                return hit.mHit && hit.mHitNormal.z() > 0.5f && !surface.mDeepWater(hit.mHitPos);
            };
            if (!supported(pos))
                return {};
            const osg::Vec3f forward(std::sin(yaw), std::cos(yaw), 0.f);
            const osg::Vec3f right(forward.y(), -forward.x(), 0.f);
            const auto front = forward * surface.mHalf.y();
            const auto side = right * surface.mHalf.x();
            for (const auto& offset :
                { side, -side, -front, front, front + side, front - side, side - front, -front - side })
            {
                const auto step = surface.step(pos, pos + offset, true);
                if (step && std::abs(step->z() - pos.z()) <= Constants::sStepSizeUp && supported(pos + offset * 0.5f)
                    && surface.step(*step, *step + offset * 0.5f, true))
                    return step;
            }
            // If the player has slid sideways onto a steeper face, the
            // last solid tread may be just outside the current footprint.
            // Consider only a recent, unbroken stretch of grounded
            // movement. Recheck support across the entire return step.
            if (trail.empty())
                return {};
            const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
            auto last = pos;
            bool slipped = false;
            float time = trail.back().first;
            for (auto it = trail.rbegin(); it != trail.rend(); ++it)
            {
                const auto& [when, prior] = *it;
                const auto delta = prior - pos;
                if (time - when > 0.15f || (last - prior).length() > 2 * radius || delta.length() > 3 * radius)
                    break;
                last = prior;
                time = when;
                slipped |= prior.z() - pos.z() > Constants::sStepSizeUp;
                if (delta.length() < radius || std::abs(delta.z()) > 2 * Constants::sStepSizeUp)
                    continue;
                const auto back = surface.step(pos, prior, true);
                if (!back || std::abs(back->z() - pos.z()) > Constants::sStepSizeUp
                    || std::abs(back->z() - prior.z()) > Constants::sStepSizeUp)
                    continue;
                const int count = WalkSurface::segmentSteps(*back - pos);
                bool clear = true;
                for (int i = 1; i < count; ++i)
                    clear &= supported(pos + (*back - pos) * (static_cast<float>(i) / count));
                if (clear && surface.step(*back, *back + delta * 0.5f, true))
                    return back;
            }
            if (!slipped)
                return {};
            // The trail can lead straight back up the slippery face. A
            // single step along its contour can return to the route without
            // trying to climb that face. Only consider a bank whose rise
            // under half of the player is still within one step.
            const auto floor = surface.mPhysics.castRay(pos + up, pos - up, mask);
            if (!floor.mHit || floor.mHitNormal.z() <= 0.f)
                return {};
            osg::Vec3f tangent(floor.mHitNormal.y(), -floor.mHitNormal.x(), 0.f);
            if (tangent.normalize() * radius > Constants::sStepSizeUp * floor.mHitNormal.z())
                return {};
            if (tangent * forward < 0.f)
                tangent = -tangent;
            for (float distance : { 1.5f * radius, 2 * radius })
            {
                for (const auto& direction : { tangent, -tangent })
                {
                    const auto step = surface.step(pos, pos + direction * distance, true);
                    if (!step || std::abs(step->z() - pos.z()) > Constants::sStepSizeUp
                        || std::abs(step->z() - floor.mHitPos.z()) > Constants::sStepSizeUp
                        || !surface.step(*step, *step + direction * radius, true))
                        continue;
                    bool clear = true;
                    for (int i = 1; i < 6; ++i)
                    {
                        const auto p = floor.mHitPos + (*step - floor.mHitPos) * (i / 6.f);
                        if (!supported(p))
                        {
                            clear = false;
                            break;
                        }
                    }
                    if (clear)
                        return step;
                }
            }
            return {};
        }
    }

    std::deque<osg::Vec3f> detourPastTurn(const WalkSurface& surface, const osg::Vec3f& pos,
        const std::deque<osg::Vec3f>& path, float yaw, std::size_t& rejoin, const WalkTrail& trail)
    {
        if (path.empty())
            return {};
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        // The next turn can itself be inside the obstruction. Once a short
        // correction has failed, aim for a walkable spot beyond the turn.
        // Leave the rest of the route, including the final approach, intact.
        std::size_t i = 0;
        while (i + 1 < path.size() && (path[i] - pos).length() < 18 * radius)
            ++i;
        const auto goal = path[i];
        if ((goal - pos).length() < 4 * radius || (goal - pos).length() > Constants::CellSizeInUnits * 0.5f)
            return {};

        const auto blocked = stallFootprint(surface.mHalf, pos, yaw, true);
        const auto occupied = [&](const osg::Vec3f& p) {
            if (blocked(p))
                return true;
            const float distance = (p - pos).length();
            if (distance < 2 * radius || distance > 7 * radius || (p - goal).length() < radius)
                return false;
            // A mesh path can follow a usable centre line while the leading
            // edge of the body hits a steeper triangle and slides back.
            const float edge = 0.9f * radius;
            for (const auto& offset :
                { osg::Vec3f(edge, 0, 0), osg::Vec3f(-edge, 0, 0), osg::Vec3f(0, edge, 0), osg::Vec3f(0, -edge, 0) })
            {
                if (!surface.step(p, p + offset, false))
                    return true;
            }
            return false;
        };
        const JourneyGraph graph{ surface, surface, {}, occupied,
            [&](const osg::Vec3f& p, bool) { return (p - goal).length() < radius && surface.connects(p, goal); }, {} };
        JourneyStats stats;
        auto detour = findJourney(graph, pos, goal, true, 192, stats);
        Log(Debug::Info) << std::dec << "[a11y] autowalk wider turn from=" << pos.x() << "," << pos.y() << ","
                         << pos.z() << " to=" << goal.x() << "," << goal.y() << "," << goal.z() << " rejoin=" << i
                         << " expanded=" << stats.mExpanded << " limited=" << stats.mLimited
                         << " closest=" << stats.mClosest << " excluded=" << stats.mHazards
                         << " points=" << detour.size();
        std::deque<osg::Vec3f> around;
        if (detour.empty())
        {
            // A line of waypoints can all lie on the same raised wall.
            // Look for a supported approach to the route beyond the wall,
            // keeping the search local even on long outdoor walks.
            std::size_t last = i;
            float length = (goal - pos).length();
            while (last + 1 < path.size() && last < i + 12)
            {
                length += (path[last + 1] - path[last]).length();
                if (length > Constants::CellSizeInUnits)
                    break;
                ++last;
            }
            const auto foot
                = stats.mExpanded == 1 && stats.mTooSteep ? cornerSupport(surface, pos, yaw, trail) : std::nullopt;
            if (!foot && last == i)
                return {};

            const auto contact
                = [&](const osg::Vec3f& p) { return blocked(p) && (!foot || (p - pos).length() > 3 * radius); };
            const auto join = [&](const osg::Vec3f& p) {
                // After a slip, the route may turn back downhill within
                // a few steps. Rejoin it beyond the bend if possible,
                // instead of climbing back to a turn we have passed.
                for (std::size_t end = last + 1; end > (foot ? 0 : i + 1); --end)
                {
                    const auto k = end - 1;
                    if (k < i && path[k].z() > pos.z())
                        continue;
                    // On the far side of the obstruction a straight,
                    // supported walk can already reach the next turn.
                    // Do not require the search to retrace that walk
                    // in small steps. Keep clear of the failed approach.
                    const float distance = (path[k] - p).length();
                    const float direct = (path[k] - pos).length();
                    const bool beyond = (p - pos).length() > 5 * radius && direct > distance + 4 * radius;
                    const float reach = k < i || beyond ? 14 * radius : 4 * radius;
                    if (direct >= 4 * radius && distance < reach && surface.connects(p, path[k]))
                        return k;
                }
                return path.size();
            };
            const JourneyGraph onward{ surface, surface, {}, contact,
                [&](const auto& p, bool) { return join(p) < path.size(); }, {} };
            JourneyStats retry;
            detour = findJourney(onward, foot.value_or(pos), path[last], true, 384, retry);
            Log(Debug::Info) << std::dec << "[a11y] autowalk past blocked turns first=" << i << " last=" << last
                             << " aiming=" << path[last].x() << "," << path[last].y() << "," << path[last].z()
                             << " corner=" << foot.has_value() << " step=" << (foot ? foot->x() - pos.x() : 0.f) << ","
                             << (foot ? foot->y() - pos.y() : 0.f) << " expanded=" << retry.mExpanded
                             << " limited=" << retry.mLimited << " closest=" << retry.mClosest
                             << " points=" << detour.size();
            if (detour.empty())
                return {};
            i = join(detour.back().mPoint);
            if (i >= path.size())
                return {};
            if (foot && (*foot - detour.front().mPoint).length() > 1.f)
                around.push_back(*foot);
        }
        for (const auto& step : detour)
            around.push_back(step.mPoint);
        if ((around.back() - path[i]).length() > 1.f)
            around.push_back(path[i]);
        rejoin = i;
        return around;
    }

    std::deque<osg::Vec3f> cornerDetour(const WalkSurface& surface, const osg::Vec3f& pos, const osg::Vec3f& goal,
        bool skipCorner, std::optional<float> stalledYaw)
    {
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        const float remaining = (goal - pos).length();
        WalkSurface local = surface;
        if (stalledYaw && remaining > 4 * radius)
        {
            // Exclude the failed approach from both the short steps and
            // the straight segments that can replace them. The original
            // surface (and its water checks) remains unchanged.
            const auto blocked = stallFootprint(surface.mHalf, pos, *stalledYaw, true);
            local.mDeepWater = [blocked, &surface](const osg::Vec3f& p) { return surface.mDeepWater(p) || blocked(p); };
        }
        return local.detour(pos, goal, [&](const osg::Vec3f& p) {
            const float distance = (goal - p).length();
            return (distance < radius && !skipCorner)
                || (distance < 512.f && (distance < radius || distance + 3 * radius < remaining)
                    && local.connects(p, goal));
        });
    }

    std::deque<osg::Vec3f> approachDetour(const WalkSurface& surface, const Crossing& crossing, const osg::Vec3f& pos,
        float yaw, const WalkOccupant* actor)
    {
        const auto& plan = crossing.mPlan;
        const auto& points = plan.mApproach;
        const auto& effects = plan.mEffects;
        if (crossing.mCommitted || points.empty() || !plan.mTerrain.empty() || plan.mSill > 0.f || plan.mGap > 0.f
            || effects.mWaterWalking.active() || effects.mLevitate.active())
            return {};
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        // A long approach can have several tight turns. Another detour
        // needs more forward progress than the full correction allowance.
        const float allowance = 6 * radius;
        const auto toEntry = points.back() - pos;
        if (remainingWalkDistance(pos, points) + allowance >= crossing.mDetouredAt
            || std::hypot(toEntry.x(), toEntry.y()) <= 4 * radius || surface.mDeepWater(pos))
            return {};

        // A turn far beyond a blocking actor need not be part of the
        // local search. Rejoin the same supported line well before it.
        // On a descent, keep both the final run-up and takeoff intact.
        const auto approach = points.front() - pos;
        const float span = std::hypot(approach.x(), approach.y());
        const bool toBank = plan.mWater > 0.f && plan.mDrop == 0.f;
        const bool straight = actor && (toBank || points.size() > 2) && span > 10 * radius;
        if (!straight && points.size() < 3)
            return {};

        // A person can stand on the planned turn itself. Rejoin one
        // point later, on the same dry approach, allowing enough room
        // to move away from contact first.
        if (actor)
        {
            const float width = radius + std::max(actor->mHalf.x(), actor->mHalf.y()) + 6.f;
            const auto occupied = [&](const osg::Vec3f& p) {
                const auto delta = p - actor->mFeet;
                if (delta.z() >= 2 * actor->mHalf.z() || -delta.z() >= 2 * surface.mHalf.z())
                    return false;
                const auto start = pos - actor->mFeet;
                const float distance = std::hypot(delta.x(), delta.y());
                return distance < width && distance < std::hypot(start.x(), start.y()) + 1.f;
            };
            auto goal = points.front();
            if (straight)
            {
                // Keep the grade of the approved approach. A ramp can
                // lose more than a step of height around one body.
                const auto back = surface.follow(pos, pos + approach * (allowance / span));
                if (!back || !canWalkToBank(surface, *back, points.front()))
                    return {};
                goal = *back;
            }
            else if (occupied(goal))
                goal = points[1];
            if (occupied(goal) || (goal - pos).length() > 2 * allowance)
                return {};
            WalkSurface free = surface;
            free.mDeepWater = [&](const auto& p) { return surface.mDeepWater(p) || occupied(p); };
            // Even a diagonal first step needs to fit between the
            // two bodies on the same supported floor. Use a short
            // stride so that the search and recheck sample it alike.
            const float stride = std::min(14.f, radius * 0.45f);
            int budget = 128;
            auto path = free.detour(
                pos, goal, [&](const auto& p) { return (goal - p).length() < 2 * radius && free.connects(p, goal); },
                &budget, stride);
            if (path.empty())
                return {};
            path.push_back(goal);
            auto previous = pos;
            float extra = -(goal - pos).length();
            for (const auto& point : path)
            {
                if (!free.connects(previous, point))
                    return {};
                extra += (point - previous).length();
                previous = point;
            }
            if (extra > allowance)
                return {};
            if (straight)
                path.push_back(points.front());
            return path;
        }

        // The player can slide sideways by a radius while trying to
        // reach a corner. Only skip it on a supported, hazard-free line
        // to the very next dry point. Never skip the final approach.
        const auto delta = points.front() - pos;
        const float distance = std::hypot(delta.x(), delta.y());
        if (distance <= 3 * radius && std::abs(delta.z()) <= Constants::sStepSizeUp
            && canWalkToBank(surface, pos, points[1]))
            return { points[1] };
        if (distance <= 2 * radius)
            return {};

        // Do not turn a short alignment correction into a new trip.
        auto around = stallDetour(surface, pos, points.front(), yaw);
        float extra = -delta.length();
        auto previous = pos;
        for (const auto& point : around)
        {
            extra += (point - previous).length();
            previous = point;
        }
        if (!around.empty() && extra <= allowance)
            return around;

        // A slide uphill can look like a solid obstruction. Excluding
        // the whole footprint can then send the detour back downhill.
        // Try one step across the grade and rejoin the very same point.
        // Check both legs on the real surface and keep the higher tread.
        if (delta.z() <= Constants::sStepSizeUp || distance > 2 * allowance)
            return {};
        const auto side = osg::Vec3f(delta.y(), -delta.x(), 0.f) * (1.5f * radius / distance);
        std::optional<osg::Vec3f> across;
        for (const auto& offset : { side, -side })
        {
            const auto step = surface.step(pos, pos + offset, true);
            if (!step || (across && step->z() <= across->z())
                || (*step - pos).length() + (points.front() - *step).length() > delta.length() + allowance)
                continue;
            if (surface.connects(pos, *step) && surface.connects(*step, points.front()))
                across = step;
        }
        if (!across)
            return {};
        Log(Debug::Info) << "[a11y] autowalk crossing uphill step from=" << pos.x() << "," << pos.y() << "," << pos.z()
                         << " across=" << across->x() << "," << across->y() << "," << across->z()
                         << " rise=" << delta.z() << " distance=" << distance;
        return { *across, points.front() };
    }

    std::deque<osg::Vec3f> bankDetour(
        const WalkSurface& surface, const Crossing& crossing, const osg::Vec3f& pos, float yaw)
    {
        const auto& plan = crossing.mPlan;
        if (!crossing.mCommitted || crossing.mAdjustedBank || plan.mWater <= 0.f || plan.mPath.empty()
            || plan.mDepth > 0.f || plan.mDrop > 0.f || plan.mEffects.mWaterWalking.active()
            || plan.mEffects.mLevitate.active() || surface.mDeepWater(pos))
            return {};
        const auto& bank = plan.mPath.back();
        const float remaining = remainingWalkDistance(pos, plan.mPath);
        const float radius = std::max(surface.mHalf.x(), surface.mHalf.y());
        if (remaining > 4 * surface.mHalf.z() || surface.mDeepWater(bank))
            return {};

        // Use the ordinary dry search from the character's actual feet.
        // Keep the correction small and check the whole walk to the exit.
        auto around = stallDetour(surface, pos, bank, yaw);
        // At the waterline a sidestep can still be in deep water and the
        // first diagonal can run into the same obstruction. Try gaining
        // ground obliquely without leaving the approved bank.
        if (around.empty() && bank.z() - pos.z() > Constants::sStepSizeUp)
        {
            const auto blocked = stallFootprint(surface.mHalf, pos, yaw, false);
            WalkSurface local = surface;
            local.mDeepWater = [&](const auto& p) { return blocked(p) || surface.mDeepWater(p); };
            const osg::Vec3f forward(std::sin(yaw), std::cos(yaw), 0);
            const osg::Vec3f side(forward.y(), -forward.x(), 0);
            for (float lateral : { -1.5f, 1.5f, -2.f, 2.f })
            {
                auto direction = forward + side * lateral;
                direction.normalize();
                auto feet = pos;
                for (float distance = 20.f; distance <= 5 * radius; distance += 20.f)
                {
                    const auto step = local.step(feet, pos + direction * distance, true);
                    if (!step)
                        break;
                    feet = *step;
                    if (distance < 3 * radius || feet.z() <= pos.z() || !local.connects(pos, feet)
                        || !local.connects(feet, bank))
                        continue;
                    if (remainingWalkDistance(pos, { feet, bank }) <= remaining + 6 * radius)
                    {
                        around = { feet, bank };
                        break;
                    }
                }
                if (!around.empty())
                    break;
            }
        }
        if (around.empty() || remainingWalkDistance(pos, around) > remaining + 6 * radius)
            return {};
        auto last = pos;
        for (const auto& point : around)
        {
            if (surface.mDeepWater(point) || !surface.connects(last, point))
                return {};
            last = point;
        }
        return around;
    }

    std::span<const JourneyStep> firstLeg(const Journey& journey, CrossingPlan& plan)
    {
        auto previous = plan.mStart;
        bool wet = plan.mResume;
        std::size_t next = 0;
        for (const auto& step : journey)
        {
            ++next;
            if (const auto& crossing = step.mCrossing)
            {
                plan.mApproach.insert(plan.mApproach.end(), crossing->mApproach.begin(), crossing->mApproach.end());
                plan.mLip = crossing->mLip;
                plan.mDirection = crossing->mDirection;
                plan.mSill = crossing->mSill;
                plan.mGap = crossing->mGap;
                plan.mDrop = crossing->mDrop;
                plan.mTakeoffRise = crossing->mTakeoffRise;
                plan.mSlope = crossing->mSlope;
                plan.mSlopeStart = crossing->mSlopeStart;
                plan.mBankStep = crossing->mBankStep;
                plan.mDescentAim = crossing->mDescentAim;
                plan.mFurther = crossing->mFurther;
                plan.mWater = crossing->mWater;
                plan.mSlopeLanding = crossing->mSlopeLanding;
                plan.mIndirect = plan.mDrop > 0.f && !plan.mApproach.empty();
                plan.mPath = crossing->mPath;
                if (!crossing->mTerrain.empty())
                {
                    plan.mSpan = crossing->mSpan;
                    plan.mDamage = crossing->mDamage;
                    plan.mTerrain = crossing->mTerrain;
                    plan.mUnknownRate = crossing->mUnknownRate;
                    plan.mTerrainObjects = crossing->mTerrainObjects;
                }
                if (!step.mSwimming)
                    break;
            }
            else if (wet || step.mSwimming)
            {
                const auto delta = step.mPoint - previous;
                plan.mWater += std::hypot(delta.x(), delta.y());
                plan.mPath.push_back(step.mPoint);
                if (!step.mSwimming)
                    break;
            }
            else
                plan.mApproach.push_back(step.mPoint);
            previous = step.mPoint;
            wet = step.mSwimming;
        }
        const auto onward = std::span(journey).subspan(next);
        if ((plan.mDrop <= 0.f && plan.mWater <= 0.f) || plan.mResume)
            return onward;
        if (plan.mDrop > 0.f && plan.mWater <= 0.f)
        {
            // Count only the later drops on the selected route, including
            // graph launches that weren't part of a precomputed chain.
            plan.mFurther = {};
            for (const auto& step : onward)
            {
                if (const auto& later = step.mCrossing; later && later->mDrop > 0.f)
                {
                    ++plan.mFurther.mCount;
                    plan.mFurther.mDamage += later->mDamage;
                    plan.mDropsToWater |= later->mWater > 0.f;
                }
            }
        }
        for (const auto& step : onward)
        {
            if (step.mSwimming || step.mCrossing)
            {
                plan.mOnwardGuide.clear();
                break;
            }
            plan.mOnwardGuide.push_back(step.mPoint);
        }
        return onward;
    }

    float onwardSeconds(std::span<const JourneyStep> steps, osg::Vec3f from, float walking, float swimming)
    {
        float seconds = 0.f;
        const auto add = [&](const osg::Vec3f& next, float speed) {
            seconds += (next - from).length() / speed;
            from = next;
        };
        bool wet = false;
        for (const auto& step : steps)
        {
            // Search costs can already include the trip to a later lip.
            // Count each segment just once, using the requested stance.
            if (const auto& crossing = step.mCrossing)
            {
                for (const auto& point : crossing->mApproach)
                    add(point, walking);
                for (const auto& point : crossing->mPath)
                    add(point, walking);
            }
            else
                add(step.mPoint, wet || step.mSwimming ? swimming : walking);
            wet = step.mSwimming;
        }
        return seconds;
    }
}
