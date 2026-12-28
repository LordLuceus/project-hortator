#ifndef OPENMW_MWACCESSIBILITY_WALKDIVE_H
#define OPENMW_MWACCESSIBILITY_WALKDIVE_H

#include <cstddef>
#include <deque>
#include <functional>
#include <optional>
#include <span>

#include <osg/Vec3f>

namespace MWAccessibility
{
    // Only surface positions already connected to the player can start a dive.
    // Keep the parent in the land/water search so its approach and permissions
    // are reconstructed exactly as for an ordinary near-vertical dive.
    struct DiveStart
    {
        std::size_t mIndex;
        osg::Vec3f mPoint;
        float mCost;
    };

    struct DiveSearch
    {
        osg::Vec3f mGoal;
        float mRadius;
        std::function<bool(const osg::Vec3f&, const osg::Vec3f&)> mClear;
        std::function<std::optional<osg::Vec3f>(const osg::Vec3f&)> mFinish;

        std::deque<osg::Vec3f> mPath;
        unsigned mOrigins = 0;
        unsigned mExpanded = 0;
        unsigned mBlocked = 0;
        float mClosest = 0.f;
        bool mLimited = false;

        std::optional<std::size_t> find(std::span<const DiveStart> starts, unsigned budget);
    };
}
#endif
