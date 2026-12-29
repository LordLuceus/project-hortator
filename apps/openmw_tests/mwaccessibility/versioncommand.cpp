#include <apps/openmw/mwaccessibility/versioncommand.hpp>

#include <filesystem>
#include <fstream>

#include <SDL_events.h>
#include <gtest/gtest.h>

#include <components/l10n/messagebundles.hpp>
#include <components/version/version.hpp>

namespace MWAccessibility
{
    TEST(MWAccessibilityVersionCommand, AnnouncesOnceWithEitherControlAndAlt)
    {
        SDL_KeyboardEvent event{};
        event.keysym.scancode = SDL_SCANCODE_V;
        for (auto ctrl : { KMOD_LCTRL, KMOD_RCTRL })
        {
            for (auto alt : { KMOD_LALT, KMOD_RALT })
            {
                event.keysym.mod = static_cast<Uint16>(ctrl | alt);
                event.repeat = 0;
                EXPECT_EQ(versionKeyAction(event, false, false), VersionKeyAction::Announce);
                event.keysym.mod |= KMOD_CAPS | KMOD_NUM;
                EXPECT_EQ(versionKeyAction(event, false, false), VersionKeyAction::Announce);
                event.repeat = 1;
                EXPECT_EQ(versionKeyAction(event, false, false), VersionKeyAction::Consume);
            }
        }
    }

    TEST(MWAccessibilityVersionCommand, LeavesEditingRebindingAndOtherShortcutsAlone)
    {
        SDL_KeyboardEvent event{};
        event.keysym.scancode = SDL_SCANCODE_V;
        const int chord = KMOD_LCTRL | KMOD_LALT;
        event.keysym.mod = chord;
        EXPECT_EQ(versionKeyAction(event, true, false), VersionKeyAction::PassThrough);
        EXPECT_EQ(versionKeyAction(event, false, true), VersionKeyAction::PassThrough);
        constexpr Uint16 otherMods[]
            = { 0, KMOD_LCTRL, KMOD_LALT, chord | KMOD_LSHIFT, chord | KMOD_RGUI, chord | KMOD_MODE };
        for (Uint16 mods : otherMods)
        {
            event.keysym.mod = mods;
            EXPECT_EQ(versionKeyAction(event, false, false), VersionKeyAction::PassThrough);
        }
        event.keysym.scancode = SDL_SCANCODE_C;
        event.keysym.mod = chord;
        EXPECT_EQ(versionKeyAction(event, false, false), VersionKeyAction::PassThrough);
    }

    TEST(MWAccessibilityVersionCommand, EnglishAnnouncementUsesTheBuiltVersions)
    {
        const auto path = std::filesystem::path{ OPENMW_PROJECT_SOURCE_DIR } / "files/data/l10n/Interface/en.yaml";
        std::ifstream input(path);
        ASSERT_TRUE(input) << path;
        icu::Locale english("en");
        L10n::MessageBundles messages({ english }, english);
        messages.load(input, english);

        const std::string date(Version::getHortatorBuildDate());
        ASSERT_EQ(date.size(), 10u);
        EXPECT_EQ(date[4], '-');
        EXPECT_EQ(date[7], '-');
        EXPECT_FALSE(Version::getVersion().empty());
        EXPECT_EQ(versionAnnouncement(messages),
            "Project Hortator, Beta " + date + ", based on OpenMW " + std::string(Version::getVersion()) + ".");
    }
}
