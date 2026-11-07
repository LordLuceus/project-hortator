#include <gtest/gtest.h>

#include <apps/openmw/mwgui/accessibility/settingsadaptation.hpp>

namespace
{
    namespace A11y = MWGui::A11y;

    struct Widget
    {
        virtual ~Widget() = default;
        std::string mName;
        std::string mCaption;
        std::vector<Widget*> mPhysical;

        struct Enumerator
        {
            const std::vector<Widget*>& mChildren;
            std::size_t mIndex = 0;
            bool next() { return mIndex < mChildren.size() ? (++mIndex, true) : false; }
            Widget* current() { return mChildren[mIndex - 1]; }
        };

        Enumerator getEnumerator() { return { mPhysical }; }
        const std::string& getName() const { return mName; }
    };

    struct LuaWidget : Widget
    {
        std::vector<LuaWidget*> mContent;
        const auto& children() const { return mContent; }
        Widget* widget() { return this; }
    };

    auto children(Widget* widget)
    {
        return A11y::logicalSettingChildren<LuaWidget>(widget);
    }

    std::string caption(Widget* widget)
    {
        if (!widget->mCaption.empty())
            return widget->mCaption;
        for (Widget* child : widget->mPhysical)
            if (std::string text = caption(child); !text.empty())
                return text;
        return {};
    }

    // Physical row: template + wrapper -> title, interval, control.
    // Logical row: title, interval, control. Captions may remain nested in
    // physical control widgets, as they are in LuaTextEdit and checkboxes.
    struct RowTree
    {
        LuaWidget mRow, mTitle, mInterval, mControl;
        Widget mWrapper, mTemplate, mTitleText, mDescription, mValue;

        RowTree()
        {
            mRow.mName = "enabled";
            mTitleText.mCaption = "Enabled";
            mDescription.mCaption = "Enable this feature";
            mValue.mCaption = "Yes";
            mTemplate.mCaption = "Decoration";
            mTitle.mPhysical = { &mTitleText, &mDescription };
            mControl.mPhysical = { &mValue };
            mWrapper.mPhysical = { &mTitle, &mInterval, &mControl };
            mRow.mPhysical = { &mTemplate, &mWrapper };
            mRow.mContent = { &mTitle, &mInterval, &mControl };
        }
    };

    TEST(SettingsAdaptationRows, LogicalContentBypassesWrapperAndTemplate)
    {
        RowTree tree;
        EXPECT_EQ(children(&tree.mRow), (std::vector<Widget*>{ &tree.mTitle, &tree.mInterval, &tree.mControl }));
        EXPECT_EQ(A11y::settingRowTitle(children(&tree.mRow)), &tree.mTitle);
        EXPECT_EQ(caption(A11y::settingRowTitle(children(&tree.mRow))), "Enabled");
        EXPECT_EQ(A11y::settingRowValue(children(&tree.mRow), caption), "Yes");
        tree.mValue.mCaption = "No";
        EXPECT_EQ(A11y::settingRowValue(children(&tree.mRow), caption), "No");
        tree.mValue.mCaption.clear();
        EXPECT_TRUE(A11y::settingRowValue(children(&tree.mRow), caption).empty());
    }

    TEST(SettingsAdaptationRows, NativeContainersUsePhysicalChildrenButEmptyLuaContentDoesNot)
    {
        RowTree tree;
        Widget adapter;
        adapter.mPhysical = { &tree.mRow };
        EXPECT_EQ(children(&adapter), (std::vector<Widget*>{ &tree.mRow }));
        tree.mRow.mContent.clear();
        EXPECT_TRUE(children(&tree.mRow).empty());
        EXPECT_EQ(A11y::settingRowTitle(children(&tree.mRow)), nullptr);
        EXPECT_TRUE(A11y::settingRowValue(children(&tree.mRow), caption).empty());
        EXPECT_TRUE(children(nullptr).empty());
    }

    TEST(SettingsAdaptationRows, TitleOnlyRowHasNoValue)
    {
        RowTree tree;
        tree.mRow.mContent = { &tree.mTitle };
        EXPECT_TRUE(A11y::settingRowValue(children(&tree.mRow), caption).empty());
    }

    TEST(SettingsAdaptationRows, LookupUsesOnlyCurrentLogicalRows)
    {
        LuaWidget settings, separator, otherRow;
        Widget wrapper, decoration;
        RowTree oldTree, replacement;
        settings.mName = "settings";
        decoration.mName = "template";
        otherRow.mName = "other";
        oldTree.mControl.mName = "nested-control";
        settings.mPhysical = { &decoration, &wrapper };
        wrapper.mPhysical = { &oldTree.mRow, &separator, &otherRow };
        settings.mContent = { &oldTree.mRow, &separator, &otherRow };
        EXPECT_EQ(A11y::findSettingRow(children(&settings), "enabled"), &oldTree.mRow);
        EXPECT_EQ(A11y::findSettingRow(children(&settings), "other"), &otherRow);
        for (std::string_view key : { "settings", "template", "nested-control", "missing" })
            EXPECT_EQ(A11y::findSettingRow(children(&settings), key), nullptr) << key;

        // Callbacks re-resolve after Lua replaces a row with the same name.
        settings.mContent = { &replacement.mRow, &separator, &otherRow };
        wrapper.mPhysical.front() = &replacement.mRow;
        EXPECT_EQ(A11y::findSettingRow(children(&settings), "enabled"), &replacement.mRow);
        settings.mContent.clear();
        EXPECT_EQ(A11y::findSettingRow(children(&settings), "enabled"), nullptr);
        EXPECT_EQ(A11y::findSettingRow(children(nullptr), "enabled"), nullptr);
    }

    TEST(SettingsAdaptationRows, IntegerPositionsCoverInclusiveRangeWithOffset)
    {
        struct Range
        {
            int mMin;
            int mMax;
        };
        for (const Range range : { Range{ 0, 10 }, Range{ 8, 64 }, Range{ -100, 100 }, Range{ -8, -2 }, Range{ 5, 5 } })
        {
            const std::size_t scrollRange = static_cast<std::size_t>(range.mMax - range.mMin + 1);
            EXPECT_EQ(A11y::integerSettingValue(range.mMin, 0), range.mMin);
            EXPECT_EQ(A11y::integerSettingValue(range.mMin, scrollRange - 1), range.mMax);
            for (std::size_t position = 0; position < scrollRange; ++position)
            {
                const int value = A11y::integerSettingValue(range.mMin, position);
                EXPECT_GE(value, range.mMin);
                EXPECT_LE(value, range.mMax);
                if (position > 0)
                    EXPECT_EQ(value - A11y::integerSettingValue(range.mMin, position - 1), 1);
            }
        }
        EXPECT_EQ(A11y::integerSettingValue(-100, 75), -25);
        EXPECT_EQ(A11y::integerSettingValue(8, 3), 11);
    }
}
