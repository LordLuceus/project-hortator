#ifndef OPENMW_MWACCESSIBILITY_WALKTRACE_H
#define OPENMW_MWACCESSIBILITY_WALKTRACE_H

#include <deque>
#include <optional>
#include <string>

#include <osg/Vec3f>

namespace MWAccessibility
{
    // Independent of the hazard monitor so accepted damage is still visible.
    struct WalkTrace
    {
        struct Sample
        {
            double mTime;
            osg::Vec3f mPosition, mNext;
            float mYaw, mForward, mSide, mHealth, mFatigue, mBreath, mSlowFall;
            const char* mPhase;
            bool mJump, mRun, mGround, mSwimming, mSubmerged, mFlying;
        };

        std::string mCell, mTarget;
        osg::Vec3f mStart;
        std::deque<Sample> mSamples;
        double mElapsed = 0;
        double mNextSample = 0;
        double mNextReport = 0;
        std::optional<float> mHealth;
        float mLoss = 0;
        float mFall = 0;
        float mTerrain = 0;
        float mDrowning = 0;
        bool mHurt = false;
        bool mJump = false;

        // Check health every moving frame. Limit reports during sustained damage.
        bool advance(float dt, float health)
        {
            mElapsed += dt;
            if (mHealth && health < *mHealth)
            {
                mLoss += *mHealth - health;
                mHurt = true;
            }
            mHealth = health;
            return mElapsed >= mNextSample || reportDue();
        }

        bool reportDue() const { return mLoss > 0 && mElapsed >= mNextReport; }

        void record(const Sample& sample)
        {
            if (mSamples.size() == 64)
                mSamples.pop_front();
            mSamples.push_back(sample);
            mNextSample = mElapsed + 0.2;
        }

        void reported()
        {
            mSamples.clear();
            mLoss = mFall = mTerrain = mDrowning = 0;
            mNextReport = mElapsed + 2;
        }
    };
}

#endif
