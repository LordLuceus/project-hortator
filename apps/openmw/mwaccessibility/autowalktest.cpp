#include "autowalktest.hpp"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string_view>

#include <components/debug/debuglog.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/serialization/osgyaml.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/inputmanager.hpp"
#include "../mwbase/luamanager.hpp"
#include "../mwbase/mechanicsmanager.hpp"
#include "../mwbase/statemanager.hpp"
#include "../mwbase/windowmanager.hpp"
#include "../mwbase/world.hpp"
#include "../mwgui/mode.hpp"
#include "../mwinput/actions.hpp"
#include "../mwmechanics/npcstats.hpp"
#include "../mwworld/cellstore.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/datetimemanager.hpp"
#include "../mwworld/worldmodel.hpp"

#include "roadroutes.hpp"
#include "scanner.hpp"
#include "walkcrossing.hpp"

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

    AutoWalkTest::AutoWalkTest(const std::filesystem::path& directory, const std::string& cell, bool replay)
    {
        if (replay)
            mStage = Stage::Settling;
        std::ifstream input(directory / "route.json");
        const auto route = YAML::Load(input);
        mStart = route["start"].as<osg::Vec3f>();
        mTarget = route["target"].as<osg::Vec3f>();
        mKind = route["kind"].as<std::string>();
        mDoorExit = route["doorExit"].as<bool>(false);
        mMeasureReturn = route["measureReturn"].as<bool>(false);
        mRecord = route["record"].as<std::string>("");
        mTimeout = route["timeout"].as<float>(60.f);
        if (route["crossings"])
            mCrossings = route["crossings"].as<std::vector<std::string>>();
        const bool coordinate = waypointKind(mKind).has_value();
        mTolerance = route["tolerance"].as<float>(coordinate ? 64.f : 2.f);
        if (route["cell"].as<std::string>() != cell || !std::isfinite(mStart.length2())
            || !std::isfinite(mTarget.length2()) || !(mTimeout > 0 && mTimeout <= 3600)
            || !(mTolerance > 0 && mTolerance <= 8192)
            || (!coordinate && mKind != "door" && mKind != "object" && mKind != "activate" && mKind != "talk"
                && mKind != "toggle")
            || (coordinate && !mRecord.empty()) || (mDoorExit && mKind != "door")
            || (mMeasureReturn && mKind != "object" && mKind != "door"))
            throw std::runtime_error("Invalid autowalk route");

        mTrace.open(directory / "trace.csv");
        mResult.open(directory / "result.txt");
        if (!mTrace || !mResult)
            throw std::runtime_error("Cannot write autowalk test output");
        mTrace << "seconds,x,y,z,active,arrived,ground,swimming,submerged,health,fatigue,breath,jump,forward,side,yaw,"
                  "run,running,turn,prompt,loading\n"
               << std::fixed << std::setprecision(3);
    }

    void AutoWalkTest::finish(const char* result)
    {
        if (mStage == Stage::ManualReturn && std::string_view(result) != "pass")
            Log(Debug::Info) << "[a11y] autowalk test manual return seconds=" << mElapsed - mReturnStart
                             << " minBreath=" << mReturnBreath << " turns=" << mReturnTurns << " reason=" << result;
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
        if (mStage == Stage::Finished)
            return;
        auto& env = MWBase::Environment::get();
        // Lethal damage can end gameplay between two trace samples. Keep
        // the death screen from hiding the outcome until process timeout.
        const bool ended = env.getStateManager()->getState() == MWBase::StateManager::State_Ended;
        if (ended && mStage == Stage::ManualReturn)
            return finish("death-on-return");
        if (ended && mStage != Stage::Walking && mStage != Stage::CheckingStop && mStage != Stage::ManualFall)
            return finish("invalid-start");
        if (!ended && !Scanner::isGameplayActive())
        {
            // A scripted greeting can open a menu mid-journey. Record
            // the interruption without dismissing it or activating a choice.
            const auto gui = env.getWindowManager();
            if ((mStage == Stage::Walking || mStage == Stage::CheckingStop) && gui->isGuiMode()
                && (mGuiTime += dt) >= 1.f)
            {
                Log(Debug::Info) << std::dec
                                 << "[a11y] autowalk test interrupted mode=" << static_cast<int>(gui->getMode());
                return finish(gui->containsMode(MWGui::GM_Dialogue) ? "dialogue-opened" : "menu-opened");
            }
            return;
        }
        mGuiTime = 0.f;
        MWBase::World* world = env.getWorld();
        const MWWorld::Ptr player = world->getPlayerPtr();
        if (ended && (player.isEmpty() || !player.isInCell()))
            return finish("death");
        if (player.isEmpty() || !player.isInCell())
            return;

        auto& scanner = Scanner::instance();
        AutoWalker& walker = scanner.autoWalker();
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
        if (mStage == Stage::ManualReturn)
        {
            // The arrival trace is complete. Simulate a separate player
            // action in open water, with the walker off for the entire ascent.
            const auto& stats = player.getClass().getNpcStats(player);
            auto* controls = env.getLuaManager()->getActorControls(player);
            if (stats.isDead())
                return finish("death-on-return");
            if (!controls || walker.isActive() || !walker.arrived())
                return finish("return-interrupted");
            const bool submerged = world->isSubmerged(player);
            controls->mMovement = submerged ? 1.f : 0.f;
            controls->mChanged = true;
            mReturnBreath = std::min(mReturnBreath, stats.getTimeToStartDrowning());
            if (!submerged)
            {
                Log(Debug::Info) << "[a11y] autowalk test manual return seconds=" << mElapsed - mReturnStart
                                 << " minBreath=" << mReturnBreath << " turns=" << mReturnTurns
                                 << " health=" << stats.getHealth().getCurrent();
                return finish("pass");
            }
            if (mElapsed >= mTimeout)
                return finish("return-timeout");
            // A creature can get directly overhead. If the upward stroke
            // stalls, try an angled stroke in a new direction, like a player.
            float yaw = player.getRefData().getPosition().rot[2];
            if (mElapsed >= mNextSample)
            {
                mReturnAngled = pos.z() - mReturnHeight < 0.1f * world->getHalfExtents(player).z();
                if (mReturnAngled)
                {
                    ++mReturnTurns;
                    yaw += std::numbers::pi_v<float> / 2.f;
                    Log(Debug::Info) << "[a11y] autowalk test angled stroke at " << pos.x() << "," << pos.y() << ","
                                     << pos.z();
                }
                mReturnHeight = pos.z();
                mNextSample = mElapsed + 0.75f;
            }
            world->rotateObject(player, { mReturnAngled ? -0.5f : -1.55f, 0.f, yaw }, MWBase::RotationFlag_none);
            return;
        }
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
        const bool ground = world->isOnGround(player);
        const bool swimming = world->isSwimming(player);
        const bool submerged = world->isSubmerged(player);
        const auto sample = [&]() {
            if (mStage != Stage::CheckingStop && !walker.isActive()
                && (walker.unreachable() || walker.stoppedForSafety()))
            {
                const auto reason = walker.routeFailure("Test target");
                Log(Debug::Info) << "[a11y] autowalk test refusal " << reason;
            }
            const auto& stats = player.getClass().getNpcStats(player);
            const auto* controls = env.getLuaManager()->getActorControls(player);
            mTrace << mElapsed << ',' << pos.x() << ',' << pos.y() << ',' << pos.z() << ',' << walker.isActive() << ','
                   << walker.arrived() << ',' << ground << ',' << swimming << ',' << submerged << ','
                   << stats.getHealth().getCurrent() << ',' << stats.getFatigue().getCurrent() << ','
                   << stats.getTimeToStartDrowning() << ',' << (controls && controls->mJump) << ','
                   << (controls ? controls->mMovement : 0.f) << ',' << (controls ? controls->mSideMovement : 0.f) << ','
                   << player.getRefData().getPosition().rot[2] << ',' << (controls && controls->mRun) << ','
                   << stats.getStance(MWMechanics::CreatureStats::Stance_Run) << ','
                   << (controls ? controls->mYawChange : 0.f) << ',' << walker.decisionAnnounced() << ','
                   << walker.loadingRoute() << std::endl;
        };
        if (ended || player.getClass().getCreatureStats(player).isDead())
        {
            if (mStage == Stage::Settling)
                return finish("invalid-start");
            sample();
            return finish("death");
        }
        if (mStage == Stage::ManualFall)
        {
            // Releasing the controls after takeoff cannot break a fall.
            // Observe through impact, including the frame that applies damage.
            if (walker.isActive() || mElapsed >= mTimeout)
                return finish("interrupt-failed");
            sample();
            if (world->isOnGround(player) || world->isSwimming(player))
            {
                mStage = Stage::CheckingStop;
                mNextSample = mElapsed + 0.25f;
            }
            return;
        }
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
            // Authored teleport destinations often suspend the actor above
            // the floor. Accept only a short vertical settle at this exit.
            const auto displacement = mStart - pos;
            if (mDoorExit
                && (!world->isOnGround(player) || std::hypot(displacement.x(), displacement.y()) > 32.f
                    || displacement.z() < -16.f || displacement.z() > 256.f))
            {
                Log(Debug::Info) << "[a11y] autowalk test invalid exit drift=" << displacement.x() << ","
                                 << displacement.y() << "," << displacement.z()
                                 << " ground=" << world->isOnGround(player)
                                 << " swimming=" << world->isSwimming(player);
                return finish("invalid-exit");
            }
            if (!mDoorExit && displacement.length() > 64.f)
                return finish("start-drift");
            mStart = pos; // Record displacement from the settled position.

            for (const auto& follower : env.getMechanicsManager()->getActorsFollowing(player))
                Log(Debug::Info) << "[a11y] autowalk test follower " << follower.getCellRef().getRefId().toString();

            const auto direct = [&] {
                ++mChoice;
                return scanner.handleKey(SDL_SCANCODE_RETURN, KMOD_SHIFT | KMOD_ALT) && walker.awaitingCrossing();
            };
            const bool requestDirect = !mCrossings.empty() && mCrossings.front() == "direct";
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
                if (!mCrossings.empty())
                {
                    scanner.mCategory = Category::Waypoints;
                    auto& list = scanner.mLists[static_cast<size_t>(scanner.mCategory)];
                    list.mWaypoints = { { "Test waypoint", mTarget } };
                    list.mWaypoints.front().mKind = *kind;
                    list.mIndex = 0;
                    list.mDirty = false;
                }
                if (!(requestDirect ? direct() : walker.start(mTarget, "Test waypoint", *kind)))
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
                if (!mCrossings.empty())
                {
                    scanner.mCategory = Category::All;
                    auto& list = scanner.mLists[static_cast<size_t>(scanner.mCategory)];
                    list.mObjects = { target };
                    list.mIndex = 0;
                    list.mDirty = false;
                }
                if (!(requestDirect ? direct() : walker.start(target)))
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
        // A one-frame change of stance or heading after the jump input
        // can alter the landing. Record each frame through the runout.
        if (jumping)
            mTraceJumpUntil = mElapsed + 2.f;
        // At a shallow bank the player can swim for just one frame
        // without ever losing ground contact. Record both transitions.
        if (mElapsed >= mNextSample || mElapsed < mTraceJumpUntil || !walker.isActive() || mElapsed >= mTimeout
            || ground != mGround || swimming != mSwimming || submerged != mSubmerged)
        {
            sample();
            mNextSample = mElapsed + (ground ? 0.1f : 0.025f);
            mGround = ground;
            mSwimming = swimming;
            mSubmerged = submerged;
        }
        if (mElapsed >= mTimeout)
            return finish("timeout");
        auto* time = world->getTimeManager();
        if (walker.loadingRoute())
        {
            // The tag takes effect on the next engine frame.
            if (!time->getPausedTags().contains(sRoutePauseTag) || (mMapPausePending && !time->isPaused()))
                return finish("missing-route-pause");
            mMapPausePending = true;
            if (!time->isPaused())
                return;
            if (mChoice < mCrossings.size() && mCrossings[mChoice] == "map-cancel")
            {
                if (!scanner.handleKey(SDL_SCANCODE_ESCAPE, 0) || walker.isActive()
                    || time->getPausedTags().contains(sRoutePauseTag))
                    return finish("cancel-failed");
                sample();
                return finish("cancelled");
            }
            if (mChoice < mCrossings.size() && mCrossings[mChoice] == "map-hud")
            {
                if (!mHudOpen)
                {
                    if (!scanner.handleKey(SDL_SCANCODE_H, 0))
                        return finish("hud-open-failed");
                    mHudOpen = true;
                }
                else if ((mHudTime += dt) >= 2.f)
                {
                    if (!scanner.handleKey(SDL_SCANCODE_DOWN, 0) || !scanner.handleKey(SDL_SCANCODE_H, 0)
                        || !time->getPausedTags().contains(sRoutePauseTag))
                        return finish("hud-close-failed");
                    Log(Debug::Info) << "[a11y] autowalk test closed HUD during map pause";
                    ++mChoice;
                    mHudOpen = false;
                    mHudTime = 0.f;
                }
            }
            return;
        }
        mMapPausePending = false;
        if (!walker.awaitingDecision() && time->getPausedTags().contains(sRoutePauseTag))
            return finish("stale-route-pause");
        if (mChoice < mCrossings.size() && mCrossings[mChoice] == "interrupt" && walker.mCrossing
            && walker.mCrossing->mCommitted)
        {
            const bool falling = walker.mCrossing->mPlan.mDrop > 0.f && !ground
                && player.getClass().getCreatureStats(player).getFallHeight() > 2 * world->getHalfExtents(player).z();
            if (!falling && !(walker.mCrossing->mDiving && world->isSubmerged(player)))
                return;
            const auto key = env.getInputManager()->getActionKeyBinding(MWInput::A_MoveForward);
            scanner.handleKey(key, 0);
            if (walker.isActive() || time->getPausedTags().contains(sCrossingPauseTag))
                return finish("interrupt-failed");
            sample();
            if (!falling)
                return finish("cancelled");
            mStage = Stage::ManualFall;
            return;
        }
        // Open the real accessible HUD long enough to exceed the crossing
        // stall timeout. Both the walk and the pause must survive navigation.
        if (mChoice < mCrossings.size() && mCrossings[mChoice] == "hud" && walker.isActive()
            && !walker.awaitingDecision() && world->isSwimming(player))
        {
            mHudTime += dt;
            if (!mHudOpen && mHudTime >= 3.f)
            {
                if (!scanner.handleKey(SDL_SCANCODE_H, 0))
                    return finish("hud-open-failed");
                mHudOpen = true;
            }
            else if (mHudOpen)
            {
                if (!world->getTimeManager()->isPaused())
                    return finish("hud-pause-failed");
                if (mHudTime >= 6.f)
                {
                    if (!scanner.handleKey(SDL_SCANCODE_DOWN, 0) || !scanner.handleKey(SDL_SCANCODE_H, 0))
                        return finish("hud-close-failed");
                    Log(Debug::Info) << "[a11y] autowalk test closed HUD during swim";
                    ++mChoice;
                    mHudOpen = false;
                    mHudTime = 0.f;
                }
            }
        }
        if (walker.awaitingDecision())
        {
            // Allow the last physics step to settle. Measure the full
            // pause from the frame when the player first hears the offer.
            if (!walker.decisionAnnounced())
                return;
            const auto pauseTag = walker.awaitingCrossing() ? sCrossingPauseTag : sRoutePauseTag;
            const bool advancing = mChoice > 0 && mCrossings[mChoice - 1] == "advance";
            if (!advancing && (!time->isPaused() || !time->getPausedTags().contains(pauseTag)))
                return finish("missing-crossing-pause");
            if ((mPromptTime += dt) < 1.f)
                return;
            mPromptTime = 0.f;
            if (mChoice >= mCrossings.size())
                return finish("confirmation-required");
            const auto& choice = mCrossings[mChoice++];
            if (choice == "confirm" || choice == "delay" || choice == "long-delay")
            {
                if (!scanner.handleKey(SDL_SCANCODE_RETURN, KMOD_SHIFT))
                    return finish("confirm-failed");
                if (choice != "confirm")
                {
                    if (!walker.mCrossing || !walker.mCrossing->mConfirmed || walker.mCrossing->mCommitted)
                        return finish("delay-failed");
                    // Simulate a hold on the dry approach with the spell clock running.
                    walker.mCrossing->mTestDelay = choice == "long-delay" ? 25.f : 10.f;
                }
            }
            else if (choice == "advance")
            {
                // Fault injection for stale-plan tests. Allow timed Lua
                // fixtures to change the world before the next response.
                time->unpause(pauseTag);
            }
            else if (choice == "repeat")
            {
                if (!scanner.handleKey(SDL_SCANCODE_RETURN, KMOD_SHIFT, true) || !walker.awaitingDecision()
                    || !scanner.handleKey(SDL_SCANCODE_HOME, 0) || !walker.awaitingDecision())
                    return finish("repeat-failed");
            }
            else if (choice == "reselect")
            {
                // Changing cells invalidates the list but preserves the
                // selected reference until the next scan. Clear both when
                // simulating a change of target on a long trip.
                auto& list = scanner.mLists[static_cast<size_t>(scanner.mCategory)];
                list.mIndex = -1;
                list.mSelectedRef = {};
                if (!scanner.handleKey(SDL_SCANCODE_RETURN, KMOD_SHIFT) || walker.isActive())
                    return finish("selection-failed");
                return finish("cancelled");
            }
            else if (choice == "move")
            {
                world->moveObject(player, pos + osg::Vec3f(0, -20.f, 0), true);
                scanner.handleKey(SDL_SCANCODE_RETURN, KMOD_SHIFT);
                return finish(walker.isActive() ? "move-failed" : "cancelled");
            }
            else if (choice == "cancel" || choice == "walk-around")
            {
                const bool walkAround = choice == "walk-around";
                if (walkAround && (!walker.mCrossing || !walker.mCrossing->mPlan.mWalkAround))
                    return finish("no-alternative");
                if (!scanner.handleKey(SDL_SCANCODE_ESCAPE, 0) || walker.isActive()
                    || time->getPausedTags().contains(pauseTag))
                    return finish("cancel-failed");
                sample();
                if (!walkAround)
                    return finish("cancelled");
                // Follow the spoken instructions with a fresh walking request.
                if (!scanner.handleKey(SDL_SCANCODE_RETURN, KMOD_SHIFT) || !walker.isActive())
                    return finish("walk-around-failed");
                Log(Debug::Info) << "[a11y] autowalk test requested walking alternative";
            }
            else
                return finish("invalid-choice");
            if (!walker.awaitingDecision() && time->getPausedTags().contains(pauseTag))
                return finish("stale-crossing-pause");
            return;
        }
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
        if (target.isEmpty() || !Scanner::isWithinActivationReach(target))
            return finish("out-of-reach");
        if (!mMeasureReturn)
            return finish("pass");
        if (!world->isSubmerged(player) || !controls || controls->mMovement != 0.f || controls->mSideMovement != 0.f)
            return finish("no-underwater-stop");
        mReturnStart = mElapsed;
        mNextSample = mElapsed + 0.75f;
        mReturnHeight = pos.z();
        mReturnBreath = player.getClass().getNpcStats(player).getTimeToStartDrowning();
        mStage = Stage::ManualReturn;
    }
}
