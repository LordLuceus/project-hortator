#ifndef OPENMW_MWGUI_ACCESSIBILITY_SETTINGSADAPTATION_H
#define OPENMW_MWGUI_ACCESSIBILITY_SETTINGSADAPTATION_H

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace MWGui::A11y
{
    // Lua content bypasses padding/clipping wrappers and template children.
    // Ordinary MyGUI containers still expose their physical children.
    template <class Extension, class Widget>
    std::vector<Widget*> logicalSettingChildren(Widget* root)
    {
        std::vector<Widget*> result;
        if (auto* ext = dynamic_cast<Extension*>(root))
        {
            for (auto* child : ext->children())
                result.push_back(child->widget());
        }
        else if (root)
        {
            auto it = root->getEnumerator();
            while (it.next())
                result.push_back(it.current());
        }
        return result;
    }

    template <class Widget>
    Widget* settingRowTitle(const std::vector<Widget*>& children)
    {
        return children.empty() ? nullptr : children.front();
    }

    // A row is [title layout, interval, control]. Never read the title or
    // description as its value; empty spacers must not hide the control text.
    template <class Widget, class Caption>
    std::string settingRowValue(const std::vector<Widget*>& children, Caption caption)
    {
        for (std::size_t i = 1; i < children.size(); ++i)
            if (std::string value = caption(children[i]); !value.empty())
                return value;
        return {};
    }

    template <class Widget>
    Widget* findSettingRow(const std::vector<Widget*>& rows, std::string_view key)
    {
        for (Widget* row : rows)
            if (row->getName() == key)
                return row;
        return nullptr;
    }

    // MyGUI positions are zero-based; Integer settings have an inclusive
    // [min, max] range and one position per integer (no interpolation).
    inline int integerSettingValue(int min, std::size_t position)
    {
        return min + static_cast<int>(position);
    }
}

#endif
