#include "walkdive.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>
#include <tuple>
#include <utility>
#include <vector>

namespace MWAccessibility
{
    std::optional<std::size_t> DiveSearch::find(std::span<const DiveStart> starts, unsigned budget)
    {
        mPath.clear();
        mOrigins = static_cast<unsigned>(starts.size());
        mExpanded = mBlocked = 0;
        mLimited = false;
        mClosest = 0.f;
        if (starts.empty())
            return std::nullopt;

        // Search once from the entire reachable waterline. Trying another
        // full search at each surface sample makes a blocked cave expensive.
        struct Point
        {
            osg::Vec3f mPosition;
            std::size_t mParent;
            std::size_t mStart;
            float mCost;
        };
        std::deque<Point> nodes;
        using Entry = std::pair<float, std::size_t>;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
        using Key = std::tuple<int, int, int>;
        std::map<Key, float> best;
        // Keep vertical samples a radius apart. A shoulder-height gap
        // can be narrower than the horizontal separation of two turns.
        const float layer = std::clamp(mRadius, 16.f, 40.f);
        const float spacing = 1.5f * layer;
        const auto key = [&](const osg::Vec3f& p) -> Key {
            const auto v = (p - mGoal) / (spacing * 0.5f);
            return { std::lround(v.x()), std::lround(v.y()), std::lround(v.z()) };
        };
        const auto add = [&](const osg::Vec3f& p, std::size_t parent, std::size_t start, float cost) {
            const auto cell = key(p);
            const auto it = best.find(cell);
            if (it != best.end() && it->second <= cost + 1.f)
                return;
            if (parent < nodes.size() && !mClear(nodes[parent].mPosition, p))
            {
                ++mBlocked;
                return;
            }
            best.insert_or_assign(cell, cost);
            open.emplace(cost + 2.25f * (p - mGoal).length(), nodes.size());
            nodes.push_back({ p, parent, start, cost });
        };
        // Surface travel is much cheaper than spending breath. Retain the
        // originating journey index independently of queue order or pruning.
        for (const auto& start : starts)
            add(start.mPoint, nodes.size(), start.mIndex, 0.1f * start.mCost);
        mClosest = (nodes.front().mPosition - mGoal).length();
        while (!open.empty())
        {
            const auto index = open.top().second;
            open.pop();
            const auto& node = nodes[index];
            const auto& point = node.mPosition;
            if (node.mCost > best.at(key(point)))
                continue;
            if (mExpanded == budget)
            {
                mLimited = true;
                break;
            }
            ++mExpanded;
            mClosest = std::min(mClosest, (point - mGoal).length());
            if (const auto end = mFinish(point))
            {
                // Remove grid turns only along a newly swept chord. The
                // distance used for breath includes every remaining turn.
                mPath.push_front(*end);
                std::size_t cursor = index;
                while (nodes[cursor].mParent != cursor)
                {
                    const auto parent = nodes[cursor].mParent;
                    if (!mClear(nodes[parent].mPosition, mPath.front()))
                        mPath.push_front(nodes[cursor].mPosition);
                    cursor = parent;
                }
                return node.mStart;
            }
            // Vertical motion matters at a low opening and at the far
            // side of a shelf. A flat mesh cannot represent either turn.
            for (int z = -1; z <= 1; ++z)
                for (int y = -1; y <= 1; ++y)
                    for (int x = -1; x <= 1; ++x)
                    {
                        if (x == 0 && y == 0 && z == 0)
                            continue;
                        const osg::Vec3f step(x * spacing, y * spacing, z * layer);
                        add(point + step, index, node.mStart, node.mCost + step.length());
                    }
        }
        return std::nullopt;
    }
}
