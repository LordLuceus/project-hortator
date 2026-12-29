#ifndef OPENMW_MWACCESSIBILITY_VERSIONCOMMAND_H
#define OPENMW_MWACCESSIBILITY_VERSIONCOMMAND_H

#include <string>

struct SDL_KeyboardEvent;

namespace L10n
{
    class MessageBundles;
}

namespace MWAccessibility
{
    enum class VersionKeyAction
    {
        PassThrough,
        Consume,
        Announce
    };

    VersionKeyAction versionKeyAction(const SDL_KeyboardEvent& event, bool typing, bool rebinding);
    std::string versionAnnouncement(const L10n::MessageBundles& messages);
}

#endif
