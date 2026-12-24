#include "autowalktest.hpp"

#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <optional>
#include <stdexcept>
#include <string_view>

#include <components/debug/debuglog.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/serialization/osgyaml.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/luamanager.hpp"
#include "../mwbase/mechanicsmanager.hpp"
#include "../mwbase/statemanager.hpp"
#include "../mwbase/windowmanager.hpp"
#include "../mwbase/world.hpp"
#include "../mwgui/mode.hpp"
#include "../mwmechanics/npcstats.hpp"
#include "../mwworld/cellstore.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/worldmodel.hpp"

#include "roadroutes.hpp"
#include "scanner.hpp"

namespace MWAccessibility
{
    namespace
    {
        std::optional<WaypointKind> waypointKind(std::string_view kind)
        {
            if (kind == "point")
                return WaypointKind::Exact;
            if (kind == "nearby")
                return WaypointKind::Nearby;
            if (kind == "map")
                return WaypointKind::Map;
            if (kind == "road")
                return WaypointKind::Road;
            return std::nullopt;
        }
    }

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
        const bool coordinate = waypointKind(mKind).has_value();
        mTolerance = route["tolerance"].as<float>(coordinate ? 64.f : 2.f);
        if (route["cell"].as<std::string>() != cell || !std::isfinite(mStart.length2())
            || !std::isfinite(mTarget.length2()) || !(mTimeout > 0 && mTimeout <= 3600)
            || !(mTolerance > 0 && mTolerance <= 8192)
            || (!coordinate && mKind != "door" && mKind != "object" && mKind != "activate" && mKind != "talk"
                && mKind != "toggle")
            || (coordinate && !mRecord.empty()))
            throw std::runtime_error("Invalid autowalk route");

        mTrace.open(directory / "trace.csv");
        mResult.open(directory / "result.txt");
        if (!mTrace || !mResult)
            throw std::runtime_error("Cannot write autowalk test output");
        mTrace << "seconds,x,y,z,active,arrived,ground,swimming,submerged,health,fatigue,breath,jump,forward,side,yaw,"
                  "run,running,turn\n"
               << std::fixed << std::setprecision(3);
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
        const auto sample = [&]() {
            if (mStage != Stage::CheckingStop && !walker.isActive()
                && (walker.unreachable() || walker.stoppedForSafety()))
                Log(Debug::Info) << "[a11y] autowalk test refusal " << walker.routeFailure("Test target");
            const auto& stats = player.getClass().getNpcStats(player);
            const auto* controls = env.getLuaManager()->getActorControls(player);
            mTrace << mElapsed << ',' << pos.x() << ',' << pos.y() << ',' << pos.z() << ',' << walker.isActive() << ','
                   << walker.arrived() << ',' << world->isOnGround(player) << ',' << world->isSwimming(player) << ','
                   << world->isSubmerged(player) << ',' << stats.getHealth().getCurrent() << ','
                   << stats.getFatigue().getCurrent() << ',' << stats.getTimeToStartDrowning() << ','
                   << (controls && controls->mJump) << ',' << (controls ? controls->mMovement : 0.f) << ','
                   << (controls ? controls->mSideMovement : 0.f) << ',' << player.getRefData().getPosition().rot[2]
                   << ',' << (controls && controls->mRun) << ','
                   << stats.getStance(MWMechanics::CreatureStats::Stance_Run) << ','
                   << (controls ? controls->mYawChange : 0.f) << std::endl;
        };
        if (mStage == Stage::CheckingStop)
        {
            // Let physics settle after a safety stop so a test can verify
            // actual ground contact and position after a hazard arrest.
            if (mElapsed >= mNextSample)
            {
                sample();
                return finish("safe-stop");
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
            mStart = pos; // Record displacement from the settled position.

            for (const auto& follower : env.getMechanicsManager()->getActorsFollowing(player))
                Log(Debug::Info) << "[a11y] autowalk test follower " << follower.getCellRef().getRefId().toString();

            if (const auto kind = waypointKind(mKind))
            {
                // Map notes store only XY. A road leg aims at the terrain
                // height of the tile centre and accepts a nearby approach.
                if (mKind == "map")
                    mTarget.z() = pos.z();
                if (mKind == "road")
                {
                    const osg::Vec2f centre(mTarget.x(), mTarget.y());
                    if (!player.getCell()->isExterior() || roadTileCentre(roadTileAt(centre)) != centre)
                        return finish("invalid-road-centre");
                    mTarget.z() = world->getTerrainHeightAt(mTarget, ESM::Cell::sDefaultWorldspaceId);
                }
                if (!walker.start(mTarget, "Test waypoint", *kind))
                {
                    sample();
                    return finish(walker.unreachable() ? "unreachable" : "start-failed");
                }
                if (mKind == "road")
                    walker.setSilentArrival(true);
            }
            else
            {
                // Use the authored position, so a moving NPC or swinging door
                // still resolves to the same reference on every run.
                MWWorld::Ptr target;
                const auto record = ESM::RefId::stringRefId(mRecord);
                bool ambiguous = false;
                const auto match = [&](const MWWorld::Ptr& ptr) {
                    const auto& ref = ptr.getCellRef();
                    if (ptr == player || ref.getCount() <= 0 || !ptr.getRefData().isEnabled()
                        || (mKind == "door" && !ptr.getClass().isDoor())
                        || (ref.getPosition().asVec3() - mTarget).length() > mTolerance
                        || (!mRecord.empty() && ref.getRefId() != record))
                        return true;
                    ambiguous = !target.isEmpty();
                    target = ptr;
                    return !ambiguous;
                };
                // An exterior target can be in a neighboring loaded cell. Keep interiors isolated.
                if (player.getCell()->isExterior())
                {
                    for (auto* cell : world->getActiveCells())
                    {
                        if (cell->isExterior())
                            cell->forEach(match);
                        if (ambiguous)
                            break;
                    }
                }
                else
                    player.getCell()->forEach(match);
                if (ambiguous)
                    return finish("ambiguous-target");
                if (target.isEmpty())
                    return finish("missing-target");
                if (mKind == "activate" || mKind == "toggle")
                {
                    if (mKind == "toggle" && Scanner::scriptedDoorState(target) != Scanner::ScriptedDoorState::Closed)
                        return finish("not-initially-closed");
                    sample();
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
                {
                    sample();
                    return finish(walker.unreachable() ? "unreachable" : "start-failed");
                }
            }
            mStage = Stage::Walking;
        }

        const auto* controls = env.getLuaManager()->getActorControls(player);
        if ((pos - mStart).length2() > 1.f)
            mMoved = true;
        const bool jumping = controls && controls->mJump;
        const bool ground = world->isOnGround(player);
        // A one-frame change of stance or heading after the jump input
        // can alter the landing. Record each frame through the runout.
        if (jumping)
            mTraceJumpUntil = mElapsed + 2.f;
        if (mElapsed >= mNextSample || mElapsed < mTraceJumpUntil || !walker.isActive() || mElapsed >= mTimeout
            || ground != mGround)
        {
            sample();
            mNextSample = mElapsed + (ground ? 0.1f : 0.025f);
            mGround = ground;
        }
        if (mElapsed >= mTimeout)
            return finish("timeout");
        if (walker.isActive())
            return;
        if (!walker.arrived())
        {
            if (walker.stoppedForSafety())
            {
                mStage = Stage::CheckingStop;
                mNextSample = mElapsed + 0.25f;
                return;
            }
            if (mMoved && walker.unreachable())
                return finish("safe-stop");
            return finish(walker.unreachable() ? "unreachable" : "stopped");
        }
        if (mKind == "point")
            return finish((pos - mTarget).length() <= mTolerance ? "pass" : "outside-tolerance");
        // An offset approach may be valid for Mark and Back. Check the
        // stored height independently even when the route allows extra XY room.
        if (mKind == "nearby" && std::abs(pos.z() - mTarget.z()) > 48.f)
            return finish("wrong-level");
        if (mKind == "map" || mKind == "nearby")
            return finish(
                std::hypot(pos.x() - mTarget.x(), pos.y() - mTarget.y()) <= mTolerance ? "pass" : "outside-tolerance");
        if (mKind == "road")
        {
            const auto tile = roadTileAt({ mTarget.x(), mTarget.y() });
            return finish(roadCheckpointReached(tile, { pos.x(), pos.y() }) ? "pass" : "outside-tolerance");
        }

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
