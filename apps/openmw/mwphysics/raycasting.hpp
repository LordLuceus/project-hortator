#ifndef OPENMW_MWPHYSICS_RAYCASTING_H
#define OPENMW_MWPHYSICS_RAYCASTING_H

#include <functional>
#include <limits>
#include <span>

#include <osg/BoundingBox>
#include <osg/Vec3f>

#include "../mwworld/ptr.hpp"

#include "collisiontype.hpp"

namespace MWPhysics
{
    class RayCastingResult
    {
    public:
        bool mHit = false;
        osg::Vec3f mHitPos;
        osg::Vec3f mHitNormal;
        MWWorld::Ptr mHitObject;
    };

    struct WalkSample
    {
        osg::Vec3f mFeet;
        bool mGrounded;
        bool mSteep;
    };

    // A standing jump starts with vertical input only. Forward motion
    // starts once the feet have risen far enough to clear the obstacle.
    struct WalkJump
    {
        float mSpeed = 0.f;
        float mAdvanceHeight = 0.f;
    };

    struct WalkPreview
    {
        std::span<WalkSample> mPath;
        float mSlowFallSeconds = std::numeric_limits<float>::infinity();
        WalkJump mJump{};

        // Called with the simulated prefix only. Stop once a landing is
        // decided, before simulating a walk beyond the edge of interest.
        std::function<bool(std::span<const WalkSample>)> mStop{};

        template <class Advance>
        void run(Advance advance) const
        {
            for (std::size_t i = 0; i < mPath.size(); ++i)
            {
                mPath[i] = advance(i);
                if (mStop && mStop(mPath.first(i + 1)))
                    break;
            }
        }
    };

    class RayCastingInterface
    {
    public:
        virtual ~RayCastingInterface() = default;

        /// @param ignore Optional, a list of Ptr to ignore in the list of results. targets are actors to filter for,
        /// ignoring all other actors.
        virtual RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to,
            const std::vector<MWWorld::ConstPtr>& ignore = {}, const std::vector<MWWorld::Ptr>& targets = {},
            int mask = CollisionType_Default, int group = 0xff) const = 0;

        RayCastingResult castRay(const osg::Vec3f& from, const osg::Vec3f& to, int mask) const
        {
            return castRay(from, to, {}, {}, mask);
        }

        virtual RayCastingResult castSphere(const osg::Vec3f& from, const osg::Vec3f& to, float radius,
            int mask = CollisionType_Default, int group = 0xff) const = 0;

        /// Sweep the actor's own shape against solid scenery and doors,
        /// facing the direction of travel. Both endpoints are feet positions.
        virtual bool isActorPathClear(
            const MWWorld::ConstPtr& actor, const osg::Vec3f& from, const osg::Vec3f& to) const = 0;

        /// Predict a few fixed steps against scenery from a standing start.
        /// Ignores other actors and does not register collisions or move the actor.
        /// At a ledge the remaining Slowfall time can limit its effect partway through.
        virtual bool previewWalk(
            const MWWorld::ConstPtr&, const osg::Vec3f&, const osg::Vec3f&, const WalkPreview&) const
        {
            return false;
        }

        /// World bounds of the collision shape. An invalid box means the bounds are unknown.
        virtual osg::BoundingBox getBoundingBox(const MWWorld::ConstPtr&) const { return {}; }

        /// Return true if actor1 can see actor2.
        virtual bool getLineOfSight(const MWWorld::ConstPtr& actor1, const MWWorld::ConstPtr& actor2) const = 0;
    };
}

#endif
