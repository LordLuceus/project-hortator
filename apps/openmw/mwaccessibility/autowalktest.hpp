#ifndef OPENMW_MWACCESSIBILITY_AUTOWALKTEST_H
#define OPENMW_MWACCESSIBILITY_AUTOWALKTEST_H

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <osg/Vec3f>

#include <components/esm3/refnum.hpp>

namespace MWAccessibility
{
    // One isolated profile per route. See scripts/test_autowalk.py.
    class AutoWalkTest
    {
    public:
        static bool requested();
        AutoWalkTest(const std::filesystem::path& directory, const std::string& cell, bool replay);
        void update(float dt);

    private:
        enum class Stage
        {
            Loading,
            Settling,
            Walking,
            CheckingStop,
            ManualFall,
            ManualReturn,
            Opening,
            Closing,
            WaitingForDialogue,
            Finished
        };

        void finish(const char* result);

        std::ofstream mTrace;
        std::ofstream mResult;
        osg::Vec3f mStart;
        osg::Vec3f mTarget;
        std::string mKind;
        std::string mRecord;
        ESM::RefNum mRef;
        bool mDoorExit = false;
        bool mMeasureReturn = false;
        float mReturnStart = 0.f;
        float mReturnBreath = 0.f;
        float mReturnHeight = 0.f;
        unsigned mReturnTurns = 0;
        bool mReturnAngled = false;
        float mTolerance;
        float mTimeout;
        float mElapsed = 0;
        std::vector<std::string> mCrossings;
        std::size_t mChoice = 0;
        bool mMapPausePending = false;
        float mPromptTime = 0.f;
        float mHudTime = 0.f;
        float mGuiTime = 0.f;
        bool mHudOpen = false;
        float mNextSample = 0;
        bool mMoved = false;
        bool mGround = false;
        bool mSwimming = false;
        bool mSubmerged = false;
        float mTraceJumpUntil = 0;
        Stage mStage = Stage::Loading;
    };
}

#endif
