#include "versioncommand.hpp"

#include <SDL_events.h>

#include <components/l10n/messagebundles.hpp>
#include <components/version/version.hpp>

namespace MWAccessibility
{
    VersionKeyAction versionKeyAction(const SDL_KeyboardEvent& event, bool typing, bool rebinding)
    {
        const auto mods = event.keysym.mod;
        if (typing || rebinding || event.keysym.scancode != SDL_SCANCODE_V || !(mods & KMOD_CTRL) || !(mods & KMOD_ALT)
            || (mods & (KMOD_SHIFT | KMOD_GUI | KMOD_MODE)))
            return VersionKeyAction::PassThrough;

        return event.repeat ? VersionKeyAction::Consume : VersionKeyAction::Announce;
    }

    std::string versionAnnouncement(const L10n::MessageBundles& messages)
    {
        return messages.formatMessage("HortatorVersion", { "date", "version" },
            { L10n::toUnicode(Version::getHortatorBuildDate()), L10n::toUnicode(Version::getVersion()) });
    }
}
