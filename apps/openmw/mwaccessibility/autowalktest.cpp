#include "autowalktest.hpp"

#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <stdexcept>
#include <string_view>

#include <components/serialization/osgyaml.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/statemanager.hpp"
#include "../mwbase/windowmanager.hpp"
#include "../mwbase/world.hpp"
#include "../mwgui/mode.hpp"
#include "../mwworld/cellstore.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/worldmodel.hpp"

#include "scanner.hpp"

namespace MWAccessibility
{
    bool AutoWalkTest::requested()
    {
        const char* value = std::getenv("OPENMW_AUTOWALK_TEST");
        return value && std::string_view(value) == "1";
    }

    AutoWalkTest::AutoWalkTest(const std::filesystem::path& directory, const std::string& cell)
    {
        std::ifstream input(directory / "route.json");
        const auto route = YAML::Load(input);
        mStart = route["start"].as<osg::Vec3f>();
        mTarget = route["target"].as<osg::Vec3f>();
        mKind = route["kind"].as<std::string>();
        mRecord = route["record"].as<std::string>("");
        mTimeout = route["timeout"].as<float>(60.f);
        mTolerance = route["tolerance"].as<float>(mKind == "point" ? 64.f : 2.f);
        if (route["cell"].as<std::string>() != cell || !std::isfinite(mStart.length2())
            || !std::isfinite(mTarget.length2()) || !(mTimeout > 0 && mTimeout <= 3600)
            || !(mTolerance > 0 && mTolerance <= 8192)
            || (mKind != "point" && mKind != "door" && mKind != "object" && mKind != "activate" && mKind != "talk"
                && mKind != "toggle")
            || (mKind == "point" && !mRecord.empty()))
            throw std::runtime_error("Invalid autowalk route");

        mTrace.open(directory / "trace.csv");
        mResult.open(directory / "result.txt");
        if (!mTrace || !mResult)
            throw std::runtime_error("Cannot write autowalk test output");
        mTrace << "seconds,x,y,z,active,arrived\n" << std::fixed << std::setprecision(3);
    }

    void AutoWalkTest::finish(const char* result)
    {
        mStage = Stage::Finished;
        mResult << result << ' ' << mElapsed << std::endl;
        MWBase::Environment::get().getStateManager()->requestQuit();
    }

    void AutoWalkTest::update(float dt)
    {
        if (mStage == Stage::WaitingForDialogue)
        {
            mElapsed += dt;
            if (MWBase::Environment::get().getWindowManager()->containsMode(MWGui::GM_Dialogue))
                return finish("pass");
            if (mElapsed >= mTimeout)
                return finish("no-dialogue");
            return;
        }
        if (mStage == Stage::Finished || !Scanner::isGameplayActive())
            return;

        auto& env = MWBase::Environment::get();
        MWBase::World* world = env.getWorld();
        const MWWorld::Ptr player = world->getPlayerPtr();
        if (player.isEmpty() || !player.isInCell())
            return;

        AutoWalker& walker = Scanner::instance().autoWalker();
        mElapsed += dt;
        if (mStage == Stage::Loading)
        {
            if (mElapsed >= 2.f)
            {
                world->moveObject(player, mStart, true);
                mStage = Stage::Settling;
                mElapsed = 0;
            }
            return;
        }

        const osg::Vec3f pos = player.getRefData().getPosition().asVec3();
        if (mStage == Stage::Opening || mStage == Stage::Closing)
        {
            const auto target = env.getWorldModel()->getPtr(mRef);
            const auto state = Scanner::scriptedDoorState(target);
            if (mElapsed >= mTimeout)
                return finish(mStage == Stage::Opening ? "not-opened" : "not-closed");
            if (mStage == Stage::Closing && state == Scanner::ScriptedDoorState::Closed)
                return finish("pass");
            if (mStage == Stage::Opening && state == Scanner::ScriptedDoorState::Open)
            {
                if (Scanner::instance().activateObject(target) != Scanner::ActivationResult::Dispatched)
                    return finish("close-failed");
                mStage = Stage::Closing;
            }
            return;
        }
        if (mStage == Stage::Settling)
        {
            if (mElapsed < 3.f)
                return;
            mElapsed = 0;
            if ((pos - mStart).length() > 64.f)
                return finish("start-drift");

            if (mKind == "point")
            {
                if (!walker.start(mTarget, "Test waypoint", /*exactArrival=*/true))
                    return finish(walker.unreachable() ? "unreachable" : "start-failed");
            }
            else
            {
                // Use the authored position, so a moving NPC or swinging door
                // still resolves to the same reference on every run.
                MWWorld::Ptr target;
                const auto record = ESM::RefId::stringRefId(mRecord);
                bool ambiguous = false;
                player.getCell()->forEach([&](const MWWorld::Ptr& ptr) {
                    const auto& ref = ptr.getCellRef();
                    if (ptr == player || ref.getCount() <= 0 || !ptr.getRefData().isEnabled()
                        || (mKind == "door" && !ptr.getClass().isDoor())
                        || (ref.getPosition().asVec3() - mTarget).length() > mTolerance
                        || (!mRecord.empty() && ref.getRefId() != record))
                        return true;
                    ambiguous = !target.isEmpty();
                    target = ptr;
                    return !ambiguous;
                });
                if (ambiguous)
                    return finish("ambiguous-target");
                if (target.isEmpty())
                    return finish("missing-target");
                if (mKind == "activate" || mKind == "toggle")
                {
                    if (mKind == "toggle" && Scanner::scriptedDoorState(target) != Scanner::ScriptedDoorState::Closed)
                        return finish("not-initially-closed");
                    mTrace << mElapsed << ',' << pos.x() << ',' << pos.y() << ',' << pos.z() << ",0,0" << std::endl;
                    const auto result = Scanner::instance().activateObject(target);
                    if (result == Scanner::ActivationResult::Unhandled)
                        return finish("unhandled");
                    if (result == Scanner::ActivationResult::Blocked)
                        return finish("blocked");
                    if (result == Scanner::ActivationResult::TooFar)
                        return finish("out-of-reach");
                    if (mKind == "toggle")
                    {
                        mRef = target.getCellRef().getRefNum();
                        mStage = Stage::Opening;
                        return;
                    }
                    if (!target.getClass().isNpc())
                        return finish("pass");
                    mStage = Stage::WaitingForDialogue;
                    return;
                }
                mRef = target.getCellRef().getRefNum();
                if (!walker.start(target))
                    return finish(walker.unreachable() ? "unreachable" : "start-failed");
            }
            mStage = Stage::Walking;
        }

        if (mElapsed >= mNextSample || !walker.isActive() || mElapsed >= mTimeout)
        {
            mTrace << mElapsed << ',' << pos.x() << ',' << pos.y() << ',' << pos.z() << ',' << walker.isActive()
                   << ',' << walker.arrived() << std::endl;
            mNextSample = mElapsed + 0.5f;
        }
        if (mElapsed >= mTimeout)
            return finish("timeout");
        if (walker.isActive())
            return;
        if (!walker.arrived())
            return finish(walker.unreachable() ? "unreachable" : "stopped");
        if (mKind == "point")
            return finish((pos - mTarget).length() <= mTolerance ? "pass" : "outside-tolerance");

        const auto target = env.getWorldModel()->getPtr(mRef);
        if (mKind == "talk")
        {
            if (target.isEmpty() || !target.getClass().isNpc())
                return finish("missing-npc");
            if (Scanner::instance().activateObject(target) != Scanner::ActivationResult::Dispatched)
                return finish("activation-failed");
            mStage = Stage::WaitingForDialogue;
            return;
        }
        finish(!target.isEmpty() && Scanner::isWithinActivationReach(target) ? "pass" : "out-of-reach");
    }
}
