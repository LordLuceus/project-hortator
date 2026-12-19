#include "class.hpp"

#include <MyGUI_Gui.h>
#include <MyGUI_ImageBox.h>
#include <MyGUI_ListBox.h>
#include <MyGUI_ScrollView.h>
#include <MyGUI_UString.h>

#include "../mwbase/environment.hpp"
#include "../mwbase/windowmanager.hpp"
#include "../mwbase/world.hpp"

#include "../mwmechanics/actorutil.hpp"

#include "../mwworld/esmstore.hpp"

#include "accessibility/speech.hpp"

#include <components/debug/debuglog.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/misc/resourcehelpers.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/settings/values.hpp>
#include <components/vfs/manager.hpp>

#include "tooltips.hpp"

namespace
{

    bool sortClasses(const std::pair<ESM::RefId, std::string>& left, const std::pair<ESM::RefId, std::string>& right)
    {
        return left.second.compare(right.second) < 0;
    }

}

namespace MWGui
{

    /* GenerateClassResultDialog */

    GenerateClassResultDialog::GenerateClassResultDialog()
        : WindowModal("openmw_chargen_generate_class_result.layout")
    {
        setText("ReflectT",
            MWBase::Environment::get().getWindowManager()->getGameSettingString("sMessageQuestionAnswer1", {}));

        getWidget(mClassImage, "ClassImage");
        getWidget(mClassName, "ClassName");

        getWidget(mBackButton, "BackButton");
        mBackButton->setCaptionWithReplacing("#{sMessageQuestionAnswer3}");
        mBackButton->eventMouseButtonClick += MyGUI::newDelegate(this, &GenerateClassResultDialog::onBackClicked);

        getWidget(mOkButton, "OKButton");
        mOkButton->setCaptionWithReplacing("#{sMessageQuestionAnswer2}");
        mOkButton->eventMouseButtonClick += MyGUI::newDelegate(this, &GenerateClassResultDialog::onOkClicked);

        if (Settings::gui().mControllerMenus)
        {
            mOkButton->setStateSelected(true);
            mDisableGamepadCursor = true;
            mControllerButtons.mA = "#{Interface:Select}";
            mControllerButtons.mB = "#{Interface:Back}";
        }

        center();
    }

    void GenerateClassResultDialog::setClassId(const ESM::RefId& classId)
    {
        mCurrentClassId = classId;

        setClassImage(mClassImage, mCurrentClassId);

        mClassName->setCaption(
            MWBase::Environment::get().getESMStore()->get<ESM::Class>().find(mCurrentClassId)->mName);

        center();
    }

    bool GenerateClassResultDialog::onControllerButtonEvent(const SDL_ControllerButtonEvent& arg)
    {
        if (arg.button == SDL_CONTROLLER_BUTTON_A)
        {
            if (mOkButtonFocus)
                onOkClicked(mOkButton);
            else
                onBackClicked(mBackButton);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_B)
        {
            onBackClicked(mBackButton);
        }
        else if ((arg.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT && mOkButtonFocus)
            || (arg.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT && !mOkButtonFocus))
        {
            mOkButtonFocus = !mOkButtonFocus;
            mOkButton->setStateSelected(mOkButtonFocus);
            mBackButton->setStateSelected(!mOkButtonFocus);
        }

        return true;
    }

    // widget controls

    void GenerateClassResultDialog::onOpen()
    {
        WindowModal::onOpen();

        // Register the two buttons as navigable, activatable options.
        mA11y.clear();
        mA11y.add({ .widget = mBackButton,
            .label = mBackButton->getCaption().asUTF8(),
            .activate = [this] { onBackClicked(mBackButton); } });
        mA11y.add({ .widget = mOkButton,
            .label = mOkButton->getCaption().asUTF8(),
            .activate = [this] { onOkClicked(mOkButton); } });

        // Announce the quiz outcome: the reflective flavour line plus the
        // resulting class name. Marked rereadable so R repeats the result
        // (the buttons are re-read by arrowing onto them). Default focus is
        // OK, matching the controller default.
        MyGUI::TextBox* reflect;
        getWidget(reflect, "ReflectT");
        std::string result = reflect->getCaption().asUTF8();
        const std::string className = mClassName->getCaption().asUTF8();
        if (!className.empty())
        {
            if (!result.empty())
                result += ". ";
            result += className;
        }
        A11y::sayRereadable(result);

        mA11y.activate(mOkButton);
    }

    void GenerateClassResultDialog::onClose()
    {
        mA11y.deactivate();
        WindowModal::onClose();
    }

    void GenerateClassResultDialog::onFrame(float dt)
    {
        mA11y.onFrame(dt);
    }

    void GenerateClassResultDialog::onOkClicked(MyGUI::Widget* /*sender*/)
    {
        eventDone(this);
    }

    void GenerateClassResultDialog::onBackClicked(MyGUI::Widget* /*sender*/)
    {
        eventBack();
    }

    /* PickClassDialog */

    PickClassDialog::PickClassDialog()
        : WindowModal("openmw_chargen_class.layout")
    {
        // Centre dialog
        center();

        getWidget(mSpecializationName, "SpecializationName");

        getWidget(mFavoriteAttribute[0], "FavoriteAttribute0");
        getWidget(mFavoriteAttribute[1], "FavoriteAttribute1");

        for (int i = 0; i < 5; i++)
        {
            const char theIndex = static_cast<char>('0' + i);
            getWidget(mMajorSkill[i], std::string("MajorSkill").append(1, theIndex));
            getWidget(mMinorSkill[i], std::string("MinorSkill").append(1, theIndex));
        }

        getWidget(mClassList, "ClassList");
        mClassList->setScrollVisible(true);
        mClassList->eventListSelectAccept += MyGUI::newDelegate(this, &PickClassDialog::onAccept);
        mClassList->eventListChangePosition += MyGUI::newDelegate(this, &PickClassDialog::onSelectClass);

        getWidget(mClassImage, "ClassImage");

        getWidget(mBackButton, "BackButton");
        mBackButton->eventMouseButtonClick += MyGUI::newDelegate(this, &PickClassDialog::onBackClicked);

        getWidget(mOkButton, "OKButton");
        mOkButton->eventMouseButtonClick += MyGUI::newDelegate(this, &PickClassDialog::onOkClicked);

        if (Settings::gui().mControllerMenus)
        {
            mControllerButtons.mLStick = "#{Interface:Mouse}";
            mControllerButtons.mA = "#{Interface:Select}";
            mControllerButtons.mB = "#{Interface:Back}";
        }

        updateClasses();
        updateStats();

        setupAccessibility();
    }

    void PickClassDialog::setupAccessibility()
    {
        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();

        // The class ListBox handles arrow keys itself, so we navigate it through
        // an invisible focus proxy (real-focus mode) just like the Race screen.
        // Up/Down move the list selection, T cycles the class's stat tooltips.
        mClassListProxy
            = mMainWidget->createWidget<MyGUI::Widget>({}, MyGUI::IntCoord(0, 0, 1, 1), MyGUI::Align::Default);

        mA11y.add({ .widget = mClassListProxy,
            .label = std::string(winMgr->getGameSettingString("sClass", "Class")),
            .value = [this] { return classValue(); },
            .change = [this](bool next) { changeClass(next); },
            .tooltips = [this] { return classTooltips(); } });
        mA11y.add({ .widget = mBackButton,
            .label = std::string(winMgr->getGameSettingString("sBack", "Back")),
            .activate = [this] { onBackClicked(mBackButton); } });
        // The OK button caption changes (OK / Next / Done) via
        // setNextButtonShow(), so read it live rather than capturing it once.
        mA11y.add({ .widget = mOkButton,
            .describe = [this] { return mOkButton->getCaption().asUTF8(); },
            .activate = [this] { onOkClicked(mOkButton); } });
    }

    void PickClassDialog::setNextButtonShow(bool shown)
    {
        MyGUI::Button* okButton;
        getWidget(okButton, "OKButton");

        if (shown)
        {
            okButton->setCaption(
                MyGUI::UString(MWBase::Environment::get().getWindowManager()->getGameSettingString("sNext", {})));
            mControllerButtons.mX = "#{Interface:Next}";
        }
        else if (Settings::gui().mControllerMenus)
        {
            okButton->setCaption(
                MyGUI::UString(MWBase::Environment::get().getWindowManager()->getGameSettingString("sDone", {})));
            mControllerButtons.mX = "#{Interface:Done}";
        }
        else
            okButton->setCaption(
                MyGUI::UString(MWBase::Environment::get().getWindowManager()->getGameSettingString("sOK", {})));
    }

    void PickClassDialog::onOpen()
    {
        WindowModal::onOpen();
        updateClasses();
        updateStats();

        // Show the current class by default
        MWWorld::Ptr player = MWMechanics::getPlayer();

        const ESM::RefId& classId = player.get<ESM::NPC>()->mBase->mClass;

        if (!classId.empty())
            setClassId(classId);

        // Hand input to the screen-reader controller, focusing the class list
        // option (the proxy) so the current class is announced immediately.
        mA11y.activate(mClassListProxy);
    }

    void PickClassDialog::onClose()
    {
        mA11y.deactivate();
        WindowModal::onClose();
    }

    void PickClassDialog::onFrame(float dt)
    {
        mA11y.onFrame(dt);
    }

    void PickClassDialog::setClassId(const ESM::RefId& classId)
    {
        mCurrentClassId = classId;
        mClassList->setIndexSelected(MyGUI::ITEM_NONE);
        size_t count = mClassList->getItemCount();
        for (size_t i = 0; i < count; ++i)
        {
            if (*mClassList->getItemDataAt<ESM::RefId>(i) == classId)
            {
                mClassList->setIndexSelected(i);
                break;
            }
        }

        updateStats();
    }

    // widget controls

    void PickClassDialog::onOkClicked(MyGUI::Widget* /*sender*/)
    {
        if (mClassList->getIndexSelected() == MyGUI::ITEM_NONE)
            return;
        eventDone(this);
    }

    void PickClassDialog::onBackClicked(MyGUI::Widget* /*sender*/)
    {
        eventBack();
    }

    void PickClassDialog::onAccept(MyGUI::ListBox* sender, size_t index)
    {
        onSelectClass(sender, index);
        if (mClassList->getIndexSelected() == MyGUI::ITEM_NONE)
            return;
        eventDone(this);
    }

    void PickClassDialog::onSelectClass(MyGUI::ListBox* sender, size_t index)
    {
        if (index == MyGUI::ITEM_NONE)
            return;

        const ESM::RefId& classId = *mClassList->getItemDataAt<ESM::RefId>(index);
        if (mCurrentClassId == classId)
            return;

        mCurrentClassId = classId;
        updateStats();
    }

    // update widget content

    void PickClassDialog::updateClasses()
    {
        mClassList->removeAllItems();

        const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();

        std::vector<std::pair<ESM::RefId, std::string>> items; // class id, class name
        for (const ESM::Class& classInfo : store.get<ESM::Class>())
        {
            if (!classInfo.mData.mIsPlayable) // Only display playable classes
                continue;

            if (store.get<ESM::Class>().isDynamic(classInfo.mId))
                continue; // custom-made class not relevant for this dialog

            items.emplace_back(classInfo.mId, classInfo.mName);
        }
        std::sort(items.begin(), items.end(), sortClasses);

        int index = 0;
        for (auto& itemPair : items)
        {
            const ESM::RefId& id = itemPair.first;
            mClassList->addItem(itemPair.second, id);
            if (mCurrentClassId.empty())
            {
                mCurrentClassId = id;
                mClassList->setIndexSelected(index);
            }
            else if (id == mCurrentClassId)
            {
                mClassList->setIndexSelected(index);
            }
            ++index;
        }
    }

    void PickClassDialog::updateStats()
    {
        if (mCurrentClassId.empty())
            return;
        const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
        const ESM::Class* currentClass = store.get<ESM::Class>().search(mCurrentClassId);
        if (!currentClass)
            return;

        ESM::Class::Specialization specialization
            = static_cast<ESM::Class::Specialization>(currentClass->mData.mSpecialization);

        std::string_view specName = MWBase::Environment::get().getWindowManager()->getGameSettingString(
            ESM::Class::sGmstSpecializationIds[specialization], ESM::Class::sGmstSpecializationIds[specialization]);
        mSpecializationName->setCaption(MyGUI::UString(specName));
        ToolTips::createSpecializationToolTip(mSpecializationName, specName, specialization);

        mFavoriteAttribute[0]->setAttributeId(currentClass->mData.mAttribute[0]);
        mFavoriteAttribute[1]->setAttributeId(currentClass->mData.mAttribute[1]);
        ToolTips::createAttributeToolTip(mFavoriteAttribute[0], mFavoriteAttribute[0]->getAttributeId());
        ToolTips::createAttributeToolTip(mFavoriteAttribute[1], mFavoriteAttribute[1]->getAttributeId());

        for (size_t i = 0; i < currentClass->mData.mMinorSkills.size(); ++i)
        {
            const ESM::RefId& minor = currentClass->mData.mMinorSkills[i];
            mMinorSkill[i]->setSkillId(minor);
            ToolTips::createSkillToolTip(mMinorSkill[i], minor);
        }
        for (size_t i = 0; i < currentClass->mData.mMajorSkills.size(); ++i)
        {
            const ESM::RefId& major = currentClass->mData.mMajorSkills[i];
            mMajorSkill[i]->setSkillId(major);
            ToolTips::createSkillToolTip(mMajorSkill[i], major);
        }

        setClassImage(mClassImage, mCurrentClassId);
    }

    void PickClassDialog::changeClass(bool next)
    {
        const size_t count = mClassList->getItemCount();
        if (count == 0)
            return;
        size_t cur = mClassList->getIndexSelected();
        if (cur == MyGUI::ITEM_NONE)
            cur = 0;
        const size_t nextIdx = next ? (cur + 1) % count : (cur + count - 1) % count;
        mClassList->setIndexSelected(nextIdx);
        mClassList->beginToItemAt(nextIdx); // keep selection visible
        // setIndexSelected doesn't fire eventListChangePosition.
        onSelectClass(mClassList, nextIdx);
    }

    std::string PickClassDialog::classValue() const
    {
        const size_t idx = mClassList->getIndexSelected();
        if (idx == MyGUI::ITEM_NONE)
            return {};
        std::string out = mClassList->getItemNameAt(idx).asUTF8();

        const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
        const ESM::Class* currentClass = store.get<ESM::Class>().search(mCurrentClassId);
        if (!currentClass)
            return out;

        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();

        // Specialization.
        const auto specialization = static_cast<ESM::Class::Specialization>(currentClass->mData.mSpecialization);
        const std::string_view specName = winMgr->getGameSettingString(
            ESM::Class::sGmstSpecializationIds[specialization], ESM::Class::sGmstSpecializationIds[specialization]);
        out += ". " + std::string(winMgr->getGameSettingString("sChooseClassMenu1", "Specialization")) + ": "
            + std::string(specName);

        // Favourite attributes.
        std::string attrs;
        for (const ESM::RefId& attr : currentClass->mData.mAttribute)
        {
            const ESM::Attribute* attribute = store.get<ESM::Attribute>().search(attr);
            if (!attribute)
                continue;
            if (!attrs.empty())
                attrs += ", ";
            attrs += attribute->mName;
        }
        if (!attrs.empty())
            out += ". " + std::string(winMgr->getGameSettingString("sChooseClassMenu2", "Favorite Attributes"))
                + " " + attrs;

        // Major / minor skills.
        std::string major, minor;
        for (const ESM::RefId& skillId : currentClass->mData.mMajorSkills)
        {
            if (const ESM::Skill* skill = store.get<ESM::Skill>().search(skillId))
                major += (major.empty() ? "" : ", ") + skill->mName;
        }
        for (const ESM::RefId& skillId : currentClass->mData.mMinorSkills)
        {
            if (const ESM::Skill* skill = store.get<ESM::Skill>().search(skillId))
                minor += (minor.empty() ? "" : ", ") + skill->mName;
        }
        if (!major.empty())
            out += ". " + std::string(winMgr->getGameSettingString("sChooseClassMenu3", "Major Skills")) + ": "
                + major;
        if (!minor.empty())
            out += ". " + std::string(winMgr->getGameSettingString("sChooseClassMenu4", "Minor Skills")) + ": "
                + minor;

        return out;
    }

    std::vector<std::string> PickClassDialog::classTooltips() const
    {
        std::vector<std::string> lines;
        const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
        const ESM::Class* currentClass = store.get<ESM::Class>().search(mCurrentClassId);
        if (!currentClass)
            return lines;

        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();

        // Class name + flavour description.
        std::string intro = currentClass->mName;
        if (!currentClass->mDescription.empty())
            intro += ". " + currentClass->mDescription;
        lines.push_back(intro);

        // Favourite attributes with their descriptions.
        for (const ESM::RefId& attr : currentClass->mData.mAttribute)
        {
            const ESM::Attribute* attribute = store.get<ESM::Attribute>().search(attr);
            if (!attribute)
                continue;
            std::string line = attribute->mName;
            if (!attribute->mDescription.empty())
                line += ". " + attribute->mDescription;
            lines.push_back(line);
        }

        // Each skill with its description and governing attribute, matching the
        // on-screen skill tooltip.
        const std::string majorLabel(winMgr->getGameSettingString("sSkillClassMajor", "Major Skill"));
        const std::string minorLabel(winMgr->getGameSettingString("sSkillClassMinor", "Minor Skill"));
        auto addSkill = [&](const ESM::RefId& skillId, const std::string& kind) {
            const ESM::Skill* skill = store.get<ESM::Skill>().search(skillId);
            if (!skill)
                return;
            std::string line = skill->mName + " (" + kind + ")";
            const ESM::Attribute* governing
                = store.get<ESM::Attribute>().search(skill->mData.mAttribute);
            if (governing)
                line += ". " + std::string(winMgr->getGameSettingString("sGoverningAttribute", "Governing Attribute"))
                    + ": " + governing->mName;
            if (!skill->mDescription.empty())
                line += ". " + skill->mDescription;
            lines.push_back(line);
        };
        for (const ESM::RefId& skillId : currentClass->mData.mMajorSkills)
            addSkill(skillId, majorLabel);
        for (const ESM::RefId& skillId : currentClass->mData.mMinorSkills)
            addSkill(skillId, minorLabel);

        return lines;
    }

    bool PickClassDialog::onControllerButtonEvent(const SDL_ControllerButtonEvent& arg)
    {
        if (arg.button == SDL_CONTROLLER_BUTTON_B)
        {
            onBackClicked(mBackButton);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_X)
        {
            onOkClicked(mOkButton);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_UP)
        {
            MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();
            winMgr->setKeyFocusWidget(mClassList);
            winMgr->injectKeyPress(MyGUI::KeyCode::ArrowUp, 0, false);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN)
        {
            MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();
            winMgr->setKeyFocusWidget(mClassList);
            winMgr->injectKeyPress(MyGUI::KeyCode::ArrowDown, 0, false);
        }

        return true;
    }

    /* InfoBoxDialog */

    void InfoBoxDialog::fitToText(MyGUI::TextBox* widget)
    {
        MyGUI::IntCoord inner = widget->getTextRegion();
        MyGUI::IntCoord outer = widget->getCoord();
        MyGUI::IntSize size = widget->getTextSize();
        size.width += outer.width - inner.width;
        size.height += outer.height - inner.height;
        widget->setSize(size);
    }

    void InfoBoxDialog::layoutVertically(MyGUI::Widget* widget, int margin)
    {
        size_t count = widget->getChildCount();
        int pos = 0;
        pos += margin;
        int width = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            MyGUI::Widget* child = widget->getChildAt(i);
            if (!child->getVisible())
                continue;

            child->setPosition(child->getLeft(), pos);
            width = std::max(width, child->getWidth());
            pos += child->getHeight() + margin;
        }
        width += margin * 2;
        widget->setSize(width, pos);
    }

    InfoBoxDialog::InfoBoxDialog()
        : WindowModal("openmw_infobox.layout")
    {
        getWidget(mTextBox, "TextBox");
        getWidget(mText, "Text");
        mText->getSubWidgetText()->setWordWrap(true);
        getWidget(mButtonBar, "ButtonBar");

        center();

        mDisableGamepadCursor = Settings::gui().mControllerMenus;
        mControllerButtons.mA = "#{Interface:Select}";
    }

    void InfoBoxDialog::setText(std::string_view str)
    {
        mText->setCaption(MyGUI::UString(str));
        mTextBox->setVisible(!str.empty());
        fitToText(mText);
        // Remember the prompt so we can speak it when the dialog opens.
        mA11yPrompt = str;
    }

    std::string InfoBoxDialog::getText() const
    {
        return mText->getCaption();
    }

    void InfoBoxDialog::setButtons(ButtonList& buttons)
    {
        for (MyGUI::Button* button : this->mButtons)
        {
            MyGUI::Gui::getInstance().destroyWidget(button);
        }
        this->mButtons.clear();

        // TODO: The buttons should be generated from a template in the layout file, ie. cloning an existing widget
        MyGUI::Button* button;
        MyGUI::IntCoord coord = MyGUI::IntCoord(0, 0, mButtonBar->getWidth(), 10);
        for (const std::string& text : buttons)
        {
            button = mButtonBar->createWidget<MyGUI::Button>(
                "MW_Button", coord, MyGUI::Align::Top | MyGUI::Align::HCenter, {});
            button->getSubWidgetText()->setWordWrap(true);
            button->setCaption(text);
            fitToText(button);
            button->eventMouseButtonClick += MyGUI::newDelegate(this, &InfoBoxDialog::onButtonClicked);
            coord.top += button->getHeight();

            if (Settings::gui().mControllerMenus && buttons.size() > 1 && this->mButtons.empty())
            {
                // First button is selected by default
                button->setStateSelected(true);
            }

            this->mButtons.push_back(button);
        }

        // Register each button with the screen-reader controller so it is
        // announced on focus and activatable with Enter/Space. Rebuild the
        // element list from scratch since setButtons() may be called again.
        mA11y.clear();
        for (MyGUI::Button* button : this->mButtons)
        {
            mA11y.add({ .widget = button,
                .label = button->getCaption().asUTF8(),
                .activate = [this, button] { onButtonClicked(button); } });
        }
    }

    void InfoBoxDialog::onOpen()
    {
        WindowModal::onOpen();
        // Fix layout
        layoutVertically(mTextBox, 4);
        layoutVertically(mButtonBar, 6);
        layoutVertically(mMainWidget, 4 + 6);

        center();

        // Speak the prompt (e.g. a class-quiz question), then hand input to the
        // screen-reader controller, which focuses + announces the first button.
        // The prompt is marked rereadable so R repeats the question (the answers
        // are re-read by arrowing onto them).
        if (!mA11yPrompt.empty())
            A11y::sayRereadable(mA11yPrompt);
        mA11y.activate();
    }

    void InfoBoxDialog::onClose()
    {
        mA11y.deactivate();
        WindowModal::onClose();
    }

    void InfoBoxDialog::onFrame(float dt)
    {
        mA11y.onFrame(dt);
    }

    void InfoBoxDialog::onButtonClicked(MyGUI::Widget* sender)
    {
        int i = 0;
        for (MyGUI::Button* button : mButtons)
        {
            if (button == sender)
            {
                eventButtonSelected(i);
                return;
            }
            ++i;
        }
    }

    bool InfoBoxDialog::onControllerButtonEvent(const SDL_ControllerButtonEvent& arg)
    {
        if (arg.button == SDL_CONTROLLER_BUTTON_A)
        {
            if (mControllerFocus < mButtons.size())
                onButtonClicked(mButtons[mControllerFocus]);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_B)
        {
            if (mButtons.size() == 1)
                onButtonClicked(mButtons[0]);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_UP)
        {
            if (mButtons.size() <= 1)
                return true;
            if (mButtons.size() == 2 && mControllerFocus == 0)
                return true;

            setControllerFocus(mButtons, mControllerFocus, false);
            mControllerFocus = wrap(mControllerFocus, mButtons.size(), -1);
            setControllerFocus(mButtons, mControllerFocus, true);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN)
        {
            if (mButtons.size() <= 1)
                return true;
            if (mButtons.size() == 2 && mControllerFocus == 1)
                return true;

            setControllerFocus(mButtons, mControllerFocus, false);
            mControllerFocus = wrap(mControllerFocus, mButtons.size(), 1);
            setControllerFocus(mButtons, mControllerFocus, true);
        }

        return true;
    }

    /* ClassChoiceDialog */

    ClassChoiceDialog::ClassChoiceDialog()
        : InfoBoxDialog()
    {
        setText({});
        ButtonList buttons;
        buttons.emplace_back(
            MWBase::Environment::get().getWindowManager()->getGameSettingString("sClassChoiceMenu1", {}));
        buttons.emplace_back(
            MWBase::Environment::get().getWindowManager()->getGameSettingString("sClassChoiceMenu2", {}));
        buttons.emplace_back(
            MWBase::Environment::get().getWindowManager()->getGameSettingString("sClassChoiceMenu3", {}));
        buttons.emplace_back(MWBase::Environment::get().getWindowManager()->getGameSettingString("sBack", {}));
        setButtons(buttons);
    }

    /* CreateClassDialog */

    CreateClassDialog::CreateClassDialog()
        : WindowModal("openmw_chargen_create_class.layout")
        , mAffectedAttribute(nullptr)
        , mAffectedSkill(nullptr)
    {
        // Centre dialog
        center();

        setText("SpecializationT",
            MWBase::Environment::get().getWindowManager()->getGameSettingString("sChooseClassMenu1", "Specialization"));
        getWidget(mSpecializationName, "SpecializationName");
        mSpecializationName->eventMouseButtonClick
            += MyGUI::newDelegate(this, &CreateClassDialog::onSpecializationClicked);

        setText("FavoriteAttributesT",
            MWBase::Environment::get().getWindowManager()->getGameSettingString(
                "sChooseClassMenu2", "Favorite Attributes:"));
        getWidget(mFavoriteAttribute0, "FavoriteAttribute0");
        getWidget(mFavoriteAttribute1, "FavoriteAttribute1");
        mFavoriteAttribute0->eventClicked += MyGUI::newDelegate(this, &CreateClassDialog::onAttributeClicked);
        mFavoriteAttribute1->eventClicked += MyGUI::newDelegate(this, &CreateClassDialog::onAttributeClicked);

        setText(
            "MajorSkillT", MWBase::Environment::get().getWindowManager()->getGameSettingString("sSkillClassMajor", {}));
        setText(
            "MinorSkillT", MWBase::Environment::get().getWindowManager()->getGameSettingString("sSkillClassMinor", {}));
        for (char i = 0; i < 5; i++)
        {
            char theIndex = '0' + i;
            getWidget(mMajorSkill[i], std::string("MajorSkill").append(1, theIndex));
            getWidget(mMinorSkill[i], std::string("MinorSkill").append(1, theIndex));
            mSkills.push_back(mMajorSkill[i]);
            mSkills.push_back(mMinorSkill[i]);
        }

        for (Widgets::MWSkillPtr& skill : mSkills)
        {
            skill->eventClicked += MyGUI::newDelegate(this, &CreateClassDialog::onSkillClicked);
        }

        setText("LabelT", MWBase::Environment::get().getWindowManager()->getGameSettingString("sName", {}));
        getWidget(mEditName, "EditName");

        // Make sure the edit box has focus
        MWBase::Environment::get().getWindowManager()->setKeyFocusWidget(mEditName);

        MyGUI::Button* descriptionButton;
        getWidget(descriptionButton, "DescriptionButton");
        descriptionButton->eventMouseButtonClick += MyGUI::newDelegate(this, &CreateClassDialog::onDescriptionClicked);
        mButtons.push_back(descriptionButton);

        MyGUI::Button* backButton;
        getWidget(backButton, "BackButton");
        backButton->eventMouseButtonClick += MyGUI::newDelegate(this, &CreateClassDialog::onBackClicked);
        mButtons.push_back(backButton);

        MyGUI::Button* okButton;
        getWidget(okButton, "OKButton");
        okButton->eventMouseButtonClick += MyGUI::newDelegate(this, &CreateClassDialog::onOkClicked);
        mButtons.push_back(okButton);

        if (Settings::gui().mControllerMenus)
        {
            okButton->setStateSelected(true);
            mControllerButtons.mLStick = "#{Interface:Mouse}";
            mControllerButtons.mA = "#{Interface:Select}";
            mControllerButtons.mB = "#{Interface:Back}";
        }

        // Set default skills, attributes

        mFavoriteAttribute0->setAttributeId(ESM::Attribute::Strength);
        mFavoriteAttribute1->setAttributeId(ESM::Attribute::Agility);

        mMajorSkill[0]->setSkillId(ESM::Skill::Block);
        mMajorSkill[1]->setSkillId(ESM::Skill::Armorer);
        mMajorSkill[2]->setSkillId(ESM::Skill::MediumArmor);
        mMajorSkill[3]->setSkillId(ESM::Skill::HeavyArmor);
        mMajorSkill[4]->setSkillId(ESM::Skill::BluntWeapon);

        mMinorSkill[0]->setSkillId(ESM::Skill::LongBlade);
        mMinorSkill[1]->setSkillId(ESM::Skill::Axe);
        mMinorSkill[2]->setSkillId(ESM::Skill::Spear);
        mMinorSkill[3]->setSkillId(ESM::Skill::Athletics);
        mMinorSkill[4]->setSkillId(ESM::Skill::Enchant);

        setSpecialization(0);
        update();

        mNameField.attach(mEditName);
        setupAccessibility();
    }

    CreateClassDialog::~CreateClassDialog() = default;

    void CreateClassDialog::setupAccessibility()
    {
        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();

        // Name: an editable text field. Enter toggles edit mode (all keys go to
        // the field); navigation reads the current contents as the value.
        mNameField.setActive(false);
        mA11y.add({ .widget = mEditName,
            .label = std::string(winMgr->getGameSettingString("sName", "Name")),
            .value =
                [this] {
                    const std::string name = mEditName->getOnlyText().asUTF8();
                    return name.empty() ? std::string("blank") : name;
                },
            .edit = &mNameField });

        // Specialization (opens the specialization picker).
        mA11y.add({ .widget = mSpecializationName,
            .label = std::string(winMgr->getGameSettingString("sChooseClassMenu1", "Specialization")),
            .value = [this] { return specializationValue(); },
            .tooltips = [this] { return specializationTooltips(); },
            .activate = [this] { onSpecializationClicked(mSpecializationName); } });

        // Favourite attributes (each opens the attribute picker).
        const std::string favLabel(winMgr->getGameSettingString("sChooseClassMenu2", "Favorite Attributes"));
        for (Widgets::MWAttributePtr attr : { mFavoriteAttribute0, mFavoriteAttribute1 })
        {
            mA11y.add({ .widget = attr,
                .label = favLabel,
                .value = [this, attr] { return attributeValue(attr); },
                .tooltips = [this, attr] { return attributeTooltips(attr); },
                .activate = [this, attr] { onAttributeClicked(attr); } });
        }

        // Major / minor skills (each opens the skill picker), grouped into
        // sections so crossing between them is announced.
        const std::string majorLabel(winMgr->getGameSettingString("sSkillClassMajor", "Major Skill"));
        const std::string minorLabel(winMgr->getGameSettingString("sSkillClassMinor", "Minor Skill"));
        auto addSkill = [&](Widgets::MWSkillPtr skill, const std::string& section) {
            mA11y.add({ .widget = skill,
                .section = section,
                .value = [this, skill] { return skillValue(skill); },
                .tooltips = [this, skill] { return skillTooltips(skill); },
                .activate = [this, skill] { onSkillClicked(skill); } });
        };
        for (Widgets::MWSkillPtr skill : mMajorSkill)
            addSkill(skill, majorLabel);
        for (Widgets::MWSkillPtr skill : mMinorSkill)
            addSkill(skill, minorLabel);

        // Dialog buttons.
        mA11y.add({ .widget = mButtons[0], // Description
            .label = std::string(winMgr->getGameSettingString("sCreateClassMenu1", "Class Description")),
            .activate = [this] { onDescriptionClicked(mButtons[0]); } });
        mA11y.add({ .widget = mButtons[1], // Back
            .label = std::string(winMgr->getGameSettingString("sBack", "Back")),
            .activate = [this] { onBackClicked(mButtons[1]); } });
        mA11y.add({ .widget = mButtons[2], // OK / Next / Done (caption changes)
            .describe = [this] { return mButtons[2]->getCaption().asUTF8(); },
            .activate = [this] { onOkClicked(mButtons[2]); } });
    }

    void CreateClassDialog::update()
    {
        for (int i = 0; i < 5; ++i)
        {
            ToolTips::createSkillToolTip(mMajorSkill[i], mMajorSkill[i]->getSkillId());
            ToolTips::createSkillToolTip(mMinorSkill[i], mMinorSkill[i]->getSkillId());
        }

        ToolTips::createAttributeToolTip(mFavoriteAttribute0, mFavoriteAttribute0->getAttributeId());
        ToolTips::createAttributeToolTip(mFavoriteAttribute1, mFavoriteAttribute1->getAttributeId());
    }

    std::string CreateClassDialog::getName() const
    {
        return mEditName->getCaption();
    }

    std::string CreateClassDialog::getDescription() const
    {
        return mDescription;
    }

    ESM::Class::Specialization CreateClassDialog::getSpecializationId() const
    {
        return mSpecializationId;
    }

    std::vector<ESM::RefId> CreateClassDialog::getFavoriteAttributes() const
    {
        std::vector<ESM::RefId> v;
        v.push_back(mFavoriteAttribute0->getAttributeId());
        v.push_back(mFavoriteAttribute1->getAttributeId());
        return v;
    }

    std::vector<ESM::RefId> CreateClassDialog::getMajorSkills() const
    {
        std::vector<ESM::RefId> v;
        v.reserve(mMajorSkill.size());
        for (const auto& widget : mMajorSkill)
        {
            v.push_back(widget->getSkillId());
        }
        return v;
    }

    std::vector<ESM::RefId> CreateClassDialog::getMinorSkills() const
    {
        std::vector<ESM::RefId> v;
        v.reserve(mMinorSkill.size());
        for (const auto& widget : mMinorSkill)
        {
            v.push_back(widget->getSkillId());
        }
        return v;
    }

    void CreateClassDialog::setNextButtonShow(bool shown)
    {
        MyGUI::Button* okButton;
        getWidget(okButton, "OKButton");

        if (shown)
        {
            okButton->setCaption(
                MyGUI::UString(MWBase::Environment::get().getWindowManager()->getGameSettingString("sNext", {})));
            mControllerButtons.mX = "#{Interface:Next}";
        }
        else if (Settings::gui().mControllerMenus)
        {
            okButton->setCaption(
                MyGUI::UString(MWBase::Environment::get().getWindowManager()->getGameSettingString("sDone", {})));
            mControllerButtons.mX = "#{Interface:Done}";
        }
        else
            okButton->setCaption(
                MyGUI::UString(MWBase::Environment::get().getWindowManager()->getGameSettingString("sOK", {})));
    }

    bool CreateClassDialog::onControllerButtonEvent(const SDL_ControllerButtonEvent& arg)
    {
        if (arg.button == SDL_CONTROLLER_BUTTON_A)
        {
            if (mControllerFocus == 0)
                onDescriptionClicked(mButtons[0]);
            else if (mControllerFocus == 1)
                onBackClicked(mButtons[1]);
            else
                onOkClicked(mButtons[2]);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_B)
        {
            onBackClicked(mButtons[1]);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_X)
        {
            onOkClicked(mButtons[2]);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT)
        {
            setControllerFocus(mButtons, mControllerFocus, false);
            mControllerFocus = wrap(mControllerFocus, mButtons.size(), -1);
            setControllerFocus(mButtons, mControllerFocus, true);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
        {
            setControllerFocus(mButtons, mControllerFocus, false);
            mControllerFocus = wrap(mControllerFocus, mButtons.size(), 1);
            setControllerFocus(mButtons, mControllerFocus, true);
        }
        return true;
    }

    // widget controls

    void CreateClassDialog::onDialogCancel()
    {
        MWBase::Environment::get().getWindowManager()->removeDialog(std::move(mSpecDialog));
        MWBase::Environment::get().getWindowManager()->removeDialog(std::move(mAttribDialog));
        MWBase::Environment::get().getWindowManager()->removeDialog(std::move(mSkillDialog));
        MWBase::Environment::get().getWindowManager()->removeDialog(std::move(mDescDialog));
        // The picker stole active status when it opened; reclaim it, re-focusing
        // (and re-announcing) the option the player came from.
        mA11y.activate(mA11y.currentWidget());
    }

    void CreateClassDialog::onSpecializationClicked(MyGUI::Widget* /*sender*/)
    {
        mSpecDialog = std::make_unique<SelectSpecializationDialog>();
        mSpecDialog->eventCancel += MyGUI::newDelegate(this, &CreateClassDialog::onDialogCancel);
        mSpecDialog->eventItemSelected += MyGUI::newDelegate(this, &CreateClassDialog::onSpecializationSelected);
        mSpecDialog->setVisible(true);
    }

    void CreateClassDialog::onSpecializationSelected()
    {
        mSpecializationId = mSpecDialog->getSpecializationId();
        setSpecialization(mSpecializationId);

        MWBase::Environment::get().getWindowManager()->removeDialog(std::move(mSpecDialog));
        // Reclaim input and re-announce the option (now with its new value).
        mA11y.activate(mA11y.currentWidget());
    }

    void CreateClassDialog::setSpecialization(int id)
    {
        mSpecializationId = ESM::Class::Specialization(id);
        std::string specName{ MWBase::Environment::get().getWindowManager()->getGameSettingString(
            ESM::Class::sGmstSpecializationIds[mSpecializationId],
            ESM::Class::sGmstSpecializationIds[mSpecializationId]) };
        mSpecializationName->setCaption(specName);
        ToolTips::createSpecializationToolTip(mSpecializationName, specName, mSpecializationId);
    }

    void CreateClassDialog::onAttributeClicked(Widgets::MWAttributePtr sender)
    {
        mAttribDialog = std::make_unique<SelectAttributeDialog>();
        mAffectedAttribute = sender;
        mAttribDialog->eventCancel += MyGUI::newDelegate(this, &CreateClassDialog::onDialogCancel);
        mAttribDialog->eventItemSelected += MyGUI::newDelegate(this, &CreateClassDialog::onAttributeSelected);
        mAttribDialog->setVisible(true);
    }

    void CreateClassDialog::onAttributeSelected()
    {
        ESM::RefId id = mAttribDialog->getAttributeId();
        if (mAffectedAttribute == mFavoriteAttribute0)
        {
            if (mFavoriteAttribute1->getAttributeId() == id)
                mFavoriteAttribute1->setAttributeId(mFavoriteAttribute0->getAttributeId());
        }
        else if (mAffectedAttribute == mFavoriteAttribute1)
        {
            if (mFavoriteAttribute0->getAttributeId() == id)
                mFavoriteAttribute0->setAttributeId(mFavoriteAttribute1->getAttributeId());
        }
        mAffectedAttribute->setAttributeId(id);
        MWBase::Environment::get().getWindowManager()->removeDialog(std::move(mAttribDialog));

        update();
        mA11y.activate(mA11y.currentWidget());
    }

    void CreateClassDialog::onSkillClicked(Widgets::MWSkillPtr sender)
    {
        mSkillDialog = std::make_unique<SelectSkillDialog>();
        mAffectedSkill = sender;
        mSkillDialog->eventCancel += MyGUI::newDelegate(this, &CreateClassDialog::onDialogCancel);
        mSkillDialog->eventItemSelected += MyGUI::newDelegate(this, &CreateClassDialog::onSkillSelected);
        mSkillDialog->setVisible(true);
    }

    void CreateClassDialog::onSkillSelected()
    {
        ESM::RefId id = mSkillDialog->getSkillId();

        // Avoid duplicate skills by swapping any skill field that matches the selected one
        for (Widgets::MWSkillPtr& skill : mSkills)
        {
            if (skill == mAffectedSkill)
                continue;
            if (skill->getSkillId() == id)
            {
                skill->setSkillId(mAffectedSkill->getSkillId());
                break;
            }
        }

        mAffectedSkill->setSkillId(mSkillDialog->getSkillId());
        MWBase::Environment::get().getWindowManager()->removeDialog(std::move(mSkillDialog));
        update();
        mA11y.activate(mA11y.currentWidget());
    }

    void CreateClassDialog::onDescriptionClicked(MyGUI::Widget* /*sender*/)
    {
        mDescDialog = std::make_unique<DescriptionDialog>();
        mDescDialog->setTextInput(mDescription);
        mDescDialog->eventDone += MyGUI::newDelegate(this, &CreateClassDialog::onDescriptionEntered);
        mDescDialog->eventCancel += MyGUI::newDelegate(this, &CreateClassDialog::onDialogCancel);
        mDescDialog->setVisible(true);
    }

    void CreateClassDialog::onDescriptionEntered(WindowBase* parWindow)
    {
        mDescription = mDescDialog->getTextInput();
        MWBase::Environment::get().getWindowManager()->removeDialog(std::move(mDescDialog));
        mA11y.activate(mA11y.currentWidget());
    }

    void CreateClassDialog::onOkClicked(MyGUI::Widget* /*sender*/)
    {
        if (getName().size() <= 0)
            return;
        eventDone(this);
    }

    void CreateClassDialog::onBackClicked(MyGUI::Widget* /*sender*/)
    {
        eventBack();
    }

    void CreateClassDialog::onOpen()
    {
        WindowModal::onOpen();
        // Hand input to the screen-reader controller. Focus the name field so
        // the player is told what to fill in first; it stays in navigation mode
        // (Enter begins editing).
        mA11y.activate(mEditName);
    }

    void CreateClassDialog::onClose()
    {
        mA11y.deactivate();
        WindowModal::onClose();
    }

    void CreateClassDialog::onFrame(float dt)
    {
        // Drive the text-editing feedback (only speaks while in edit mode) and
        // the screen-reader controller's delayed hint.
        mNameField.onFrame();
        mA11y.onFrame(dt);
    }

    std::string CreateClassDialog::specializationValue() const
    {
        return std::string(MWBase::Environment::get().getWindowManager()->getGameSettingString(
            ESM::Class::sGmstSpecializationIds[mSpecializationId], {}));
    }

    std::string CreateClassDialog::attributeValue(Widgets::MWAttributePtr attr) const
    {
        const ESM::Attribute* attribute
            = MWBase::Environment::get().getESMStore()->get<ESM::Attribute>().search(attr->getAttributeId());
        return attribute ? attribute->mName : std::string();
    }

    std::string CreateClassDialog::skillValue(Widgets::MWSkillPtr skill) const
    {
        const ESM::Skill* s = MWBase::Environment::get().getESMStore()->get<ESM::Skill>().search(skill->getSkillId());
        return s ? s->mName : std::string();
    }

    std::vector<std::string> CreateClassDialog::specializationTooltips() const
    {
        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();
        std::vector<std::string> lines;
        // Name + the skills this specialization governs (mirrors the on-screen
        // SpecializationToolTip).
        std::string line = specializationValue();
        std::string skills;
        for (const ESM::Skill& skill : MWBase::Environment::get().getESMStore()->get<ESM::Skill>())
        {
            if (skill.mData.mSpecialization != mSpecializationId)
                continue;
            if (!skills.empty())
                skills += ", ";
            skills += skill.mName;
        }
        if (!skills.empty())
            line += ". " + skills;
        lines.push_back(line);
        return lines;
    }

    std::vector<std::string> CreateClassDialog::attributeTooltips(Widgets::MWAttributePtr attr) const
    {
        std::vector<std::string> lines;
        const ESM::Attribute* attribute
            = MWBase::Environment::get().getESMStore()->get<ESM::Attribute>().search(attr->getAttributeId());
        if (attribute)
        {
            std::string line = attribute->mName;
            if (!attribute->mDescription.empty())
                line += ". " + attribute->mDescription;
            lines.push_back(line);
        }
        return lines;
    }

    std::vector<std::string> CreateClassDialog::skillTooltips(Widgets::MWSkillPtr skill) const
    {
        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();
        const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
        std::vector<std::string> lines;
        const ESM::Skill* s = store.get<ESM::Skill>().search(skill->getSkillId());
        if (!s)
            return lines;
        std::string line = s->mName;
        const ESM::Attribute* governing
            = store.get<ESM::Attribute>().search(s->mData.mAttribute);
        if (governing)
            line += ". " + std::string(winMgr->getGameSettingString("sGoverningAttribute", "Governing Attribute"))
                + ": " + governing->mName;
        if (!s->mDescription.empty())
            line += ". " + s->mDescription;
        lines.push_back(line);
        return lines;
    }

    /* SelectSpecializationDialog */

    SelectSpecializationDialog::SelectSpecializationDialog()
        : WindowModal("openmw_chargen_select_specialization.layout")
    {
        // Centre dialog
        center();

        getWidget(mSpecialization0, "Specialization0");
        getWidget(mSpecialization1, "Specialization1");
        getWidget(mSpecialization2, "Specialization2");
        std::string combat{ MWBase::Environment::get().getWindowManager()->getGameSettingString(
            ESM::Class::sGmstSpecializationIds[ESM::Class::Combat], {}) };
        std::string magic{ MWBase::Environment::get().getWindowManager()->getGameSettingString(
            ESM::Class::sGmstSpecializationIds[ESM::Class::Magic], {}) };
        std::string stealth{ MWBase::Environment::get().getWindowManager()->getGameSettingString(
            ESM::Class::sGmstSpecializationIds[ESM::Class::Stealth], {}) };

        mSpecialization0->setCaption(combat);
        mSpecialization0->eventMouseButtonClick
            += MyGUI::newDelegate(this, &SelectSpecializationDialog::onSpecializationClicked);
        mSpecialization1->setCaption(magic);
        mSpecialization1->eventMouseButtonClick
            += MyGUI::newDelegate(this, &SelectSpecializationDialog::onSpecializationClicked);
        mSpecialization2->setCaption(stealth);
        mSpecialization2->eventMouseButtonClick
            += MyGUI::newDelegate(this, &SelectSpecializationDialog::onSpecializationClicked);
        mSpecializationId = ESM::Class::Combat;

        ToolTips::createSpecializationToolTip(mSpecialization0, combat, ESM::Class::Combat);
        ToolTips::createSpecializationToolTip(mSpecialization1, magic, ESM::Class::Magic);
        ToolTips::createSpecializationToolTip(mSpecialization2, stealth, ESM::Class::Stealth);

        MyGUI::Button* cancelButton;
        getWidget(cancelButton, "CancelButton");
        cancelButton->eventMouseButtonClick += MyGUI::newDelegate(this, &SelectSpecializationDialog::onCancelClicked);

        mControllerButtons.mA = "#{Interface:Select}";
        mControllerButtons.mB = "#{Interface:Cancel}";

        setupAccessibility();
    }

    SelectSpecializationDialog::~SelectSpecializationDialog() {}

    void SelectSpecializationDialog::setupAccessibility()
    {
        struct
        {
            MyGUI::TextBox* widget;
            ESM::Class::Specialization spec;
        } specs[] = {
            { mSpecialization0, ESM::Class::Combat },
            { mSpecialization1, ESM::Class::Magic },
            { mSpecialization2, ESM::Class::Stealth },
        };
        for (const auto& s : specs)
        {
            mA11y.add({ .widget = s.widget,
                .describe = [w = s.widget] { return w->getCaption().asUTF8(); },
                .tooltips = [this, spec = s.spec] { return specializationTooltips(spec); },
                .activate = [this, w = s.widget] { onSpecializationClicked(w); } });
        }

        MyGUI::Button* cancelButton;
        getWidget(cancelButton, "CancelButton");
        mA11y.add({ .widget = cancelButton,
            .label = std::string(MWBase::Environment::get().getWindowManager()->getGameSettingString("sCancel", "Cancel")),
            .activate = [this] { onCancelClicked(nullptr); } });
    }

    std::vector<std::string> SelectSpecializationDialog::specializationTooltips(ESM::Class::Specialization spec) const
    {
        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();
        std::vector<std::string> lines;
        std::string line(winMgr->getGameSettingString(ESM::Class::sGmstSpecializationIds[spec], {}));
        std::string skills;
        for (const ESM::Skill& skill : MWBase::Environment::get().getESMStore()->get<ESM::Skill>())
        {
            if (skill.mData.mSpecialization != spec)
                continue;
            if (!skills.empty())
                skills += ", ";
            skills += skill.mName;
        }
        if (!skills.empty())
            line += ". " + skills;
        lines.push_back(line);
        return lines;
    }

    void SelectSpecializationDialog::onOpen()
    {
        WindowModal::onOpen();
        mA11y.activate();
    }

    void SelectSpecializationDialog::onClose()
    {
        mA11y.deactivate();
        WindowModal::onClose();
    }

    void SelectSpecializationDialog::onFrame(float dt)
    {
        mA11y.onFrame(dt);
    }

    // widget controls

    void SelectSpecializationDialog::onSpecializationClicked(MyGUI::Widget* sender)
    {
        if (sender == mSpecialization0)
            mSpecializationId = ESM::Class::Combat;
        else if (sender == mSpecialization1)
            mSpecializationId = ESM::Class::Magic;
        else if (sender == mSpecialization2)
            mSpecializationId = ESM::Class::Stealth;
        else
            return;

        eventItemSelected();
    }

    void SelectSpecializationDialog::onCancelClicked(MyGUI::Widget* /*sender*/)
    {
        exit();
    }

    bool SelectSpecializationDialog::exit()
    {
        eventCancel();
        return true;
    }

    bool SelectSpecializationDialog::onControllerButtonEvent(const SDL_ControllerButtonEvent& arg)
    {
        if (arg.button == SDL_CONTROLLER_BUTTON_B)
        {
            onCancelClicked(nullptr);
            return true;
        }
        return false;
    }

    /* SelectAttributeDialog */

    SelectAttributeDialog::SelectAttributeDialog()
        : WindowModal("openmw_chargen_select_attribute.layout")
        , mAttributeId(ESM::Attribute::Strength)
    {
        // Centre dialog
        center();

        const auto& store = MWBase::Environment::get().getWorld()->getStore().get<ESM::Attribute>();
        MyGUI::ScrollView* attributes;
        getWidget(attributes, "Attributes");
        MyGUI::IntCoord coord{ 0, 0, attributes->getWidth(), 18 };
        for (const ESM::Attribute& attribute : store)
        {
            auto* widget
                = attributes->createWidget<Widgets::MWAttribute>("MW_StatNameButtonC", coord, MyGUI::Align::Default);
            coord.top += coord.height;
            widget->setAttributeId(attribute.mId);
            widget->eventClicked += MyGUI::newDelegate(this, &SelectAttributeDialog::onAttributeClicked);
            ToolTips::createAttributeToolTip(widget, attribute.mId);
            mAttributeButtons.emplace_back(widget);
        }

        attributes->setVisibleVScroll(false);
        attributes->setCanvasSize(MyGUI::IntSize(attributes->getWidth(), std::max(attributes->getHeight(), coord.top)));
        attributes->setVisibleVScroll(true);
        attributes->setViewOffset(MyGUI::IntPoint());

        MyGUI::Button* cancelButton;
        getWidget(cancelButton, "CancelButton");
        cancelButton->eventMouseButtonClick += MyGUI::newDelegate(this, &SelectAttributeDialog::onCancelClicked);

        if (Settings::gui().mControllerMenus)
        {
            if (mAttributeButtons.size() > 0)
                mAttributeButtons[0]->setStateSelected(true);

            mControllerButtons.mA = "#{Interface:Select}";
            mControllerButtons.mB = "#{Interface:Cancel}";
        }

        // Register each attribute button + the cancel button with the screen
        // reader. Each option reads the attribute name and cycles its native
        // tooltip (name + description) with T.
        const MWWorld::ESMStore& esmStore = *MWBase::Environment::get().getESMStore();
        for (Widgets::MWAttribute* widget : mAttributeButtons)
        {
            const ESM::RefId id = widget->getAttributeId();
            const ESM::Attribute* attribute = esmStore.get<ESM::Attribute>().search(id);
            std::string name = attribute ? attribute->mName : std::string();
            std::string description = attribute ? attribute->mDescription : std::string();
            mA11y.add({ .widget = widget,
                .label = name,
                .tooltips =
                    [name, description]() -> std::vector<std::string> {
                        std::string line = name;
                        if (!description.empty())
                            line += ". " + description;
                        return { line };
                    },
                .activate = [this, widget] { onAttributeClicked(widget); } });
        }
        mA11y.add({ .widget = cancelButton,
            .label = std::string(MWBase::Environment::get().getWindowManager()->getGameSettingString("sCancel", "Cancel")),
            .activate = [this] { onCancelClicked(nullptr); } });
    }

    void SelectAttributeDialog::onOpen()
    {
        WindowModal::onOpen();
        mA11y.activate();
    }

    void SelectAttributeDialog::onClose()
    {
        mA11y.deactivate();
        WindowModal::onClose();
    }

    void SelectAttributeDialog::onFrame(float dt)
    {
        mA11y.onFrame(dt);
    }

    // widget controls

    void SelectAttributeDialog::onAttributeClicked(Widgets::MWAttributePtr sender)
    {
        mAttributeId = sender->getAttributeId();
        eventItemSelected();
    }

    void SelectAttributeDialog::onCancelClicked(MyGUI::Widget* /*sender*/)
    {
        exit();
    }

    bool SelectAttributeDialog::exit()
    {
        eventCancel();
        return true;
    }

    bool SelectAttributeDialog::onControllerButtonEvent(const SDL_ControllerButtonEvent& arg)
    {
        if (arg.button == SDL_CONTROLLER_BUTTON_A)
        {
            if (mControllerFocus < mAttributeButtons.size())
                onAttributeClicked(mAttributeButtons[mControllerFocus]);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_B)
        {
            onCancelClicked(nullptr);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_UP)
        {
            mAttributeButtons[mControllerFocus]->setStateSelected(false);
            mControllerFocus = wrap(mControllerFocus, mAttributeButtons.size(), -1);
            mAttributeButtons[mControllerFocus]->setStateSelected(true);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN)
        {
            mAttributeButtons[mControllerFocus]->setStateSelected(false);
            mControllerFocus = wrap(mControllerFocus, mAttributeButtons.size(), 1);
            mAttributeButtons[mControllerFocus]->setStateSelected(true);
        }

        return true;
    }

    /* SelectSkillDialog */

    SelectSkillDialog::SelectSkillDialog()
        : WindowModal("openmw_chargen_select_skill.layout")
        , mSkillId(ESM::Skill::Block)
    {
        // Centre dialog
        center();

        std::array<std::pair<MyGUI::ScrollView*, MyGUI::IntCoord>, 3> specializations;
        getWidget(specializations[ESM::Class::Combat].first, "CombatSkills");
        getWidget(specializations[ESM::Class::Magic].first, "MagicSkills");
        getWidget(specializations[ESM::Class::Stealth].first, "StealthSkills");
        for (auto& [widget, coord] : specializations)
        {
            coord.width = widget->getCoord().width;
            coord.height = 18;
            while (widget->getChildCount() > 0)
                MyGUI::Gui::getInstance().destroyWidget(widget->getChildAt(0));
        }
        for (const ESM::Skill& skill : MWBase::Environment::get().getESMStore()->get<ESM::Skill>())
        {
            auto& [widget, coord] = specializations[skill.mData.mSpecialization];
            auto* skillWidget
                = widget->createWidget<Widgets::MWSkill>("MW_StatNameButton", coord, MyGUI::Align::Default);
            coord.top += coord.height;
            skillWidget->setSkillId(skill.mId);
            skillWidget->eventClicked += MyGUI::newDelegate(this, &SelectSkillDialog::onSkillClicked);
            ToolTips::createSkillToolTip(skillWidget, skill.mId);
            mSkillButtons.emplace_back(skillWidget);
            mNumSkillsPerSpecialization[skill.mData.mSpecialization]++;
        }
        for (const auto& [widget, coord] : specializations)
        {
            widget->setVisibleVScroll(false);
            widget->setCanvasSize(MyGUI::IntSize(widget->getWidth(), std::max(widget->getHeight(), coord.top)));
            widget->setVisibleVScroll(true);
            widget->setViewOffset(MyGUI::IntPoint());
        }

        MyGUI::Button* cancelButton;
        getWidget(cancelButton, "CancelButton");
        cancelButton->eventMouseButtonClick += MyGUI::newDelegate(this, &SelectSkillDialog::onCancelClicked);

        if (Settings::gui().mControllerMenus)
        {
            if (mSkillButtons.size() > 0)
                mSkillButtons[0]->setStateSelected(true);

            mControllerButtons.mA = "#{Interface:Select}";
            mControllerButtons.mB = "#{Interface:Cancel}";
        }

        setupAccessibility();
    }

    SelectSkillDialog::~SelectSkillDialog() {}

    void SelectSkillDialog::setupAccessibility()
    {
        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();
        const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();

        // The three specialization columns, each becoming a navigable section.
        // We add skills grouped by specialization (so crossing a column edge
        // announces the new section), reading the column's GMST header name.
        const std::array<std::pair<ESM::Class::Specialization, const char*>, 3> columns = { {
            { ESM::Class::Combat, "sSpecializationCombat" },
            { ESM::Class::Magic, "sSpecializationMagic" },
            { ESM::Class::Stealth, "sSpecializationStealth" },
        } };

        for (const auto& [spec, headerKey] : columns)
        {
            const std::string section(winMgr->getGameSettingString(headerKey, {}));
            for (Widgets::MWSkill* widget : mSkillButtons)
            {
                const ESM::Skill* skill = store.get<ESM::Skill>().search(widget->getSkillId());
                if (!skill || skill->mData.mSpecialization != spec)
                    continue;
                std::string name = skill->mName;
                std::string description = skill->mDescription;
                const ESM::Attribute* governing
                    = store.get<ESM::Attribute>().search(skill->mData.mAttribute);
                std::string governingName = governing ? governing->mName : std::string();
                std::string governingLabel(winMgr->getGameSettingString("sGoverningAttribute", "Governing Attribute"));
                mA11y.add({ .widget = widget,
                    .label = name,
                    .section = section,
                    .tooltips =
                        [name, description, governingLabel, governingName]() -> std::vector<std::string> {
                            std::string line = name;
                            if (!governingName.empty())
                                line += ". " + governingLabel + ": " + governingName;
                            if (!description.empty())
                                line += ". " + description;
                            return { line };
                        },
                    .activate = [this, widget] { onSkillClicked(widget); } });
            }
        }

        MyGUI::Button* cancelButton;
        getWidget(cancelButton, "CancelButton");
        mA11y.add({ .widget = cancelButton,
            .label = std::string(winMgr->getGameSettingString("sCancel", "Cancel")),
            .activate = [this] { onCancelClicked(nullptr); } });
    }

    void SelectSkillDialog::onOpen()
    {
        WindowModal::onOpen();
        mA11y.activate();
    }

    void SelectSkillDialog::onClose()
    {
        mA11y.deactivate();
        WindowModal::onClose();
    }

    void SelectSkillDialog::onFrame(float dt)
    {
        mA11y.onFrame(dt);
    }

    // widget controls

    void SelectSkillDialog::onSkillClicked(Widgets::MWSkillPtr sender)
    {
        mSkillId = sender->getSkillId();
        eventItemSelected();
    }

    void SelectSkillDialog::onCancelClicked(MyGUI::Widget* /*sender*/)
    {
        exit();
    }

    bool SelectSkillDialog::exit()
    {
        eventCancel();
        return true;
    }

    bool SelectSkillDialog::onControllerButtonEvent(const SDL_ControllerButtonEvent& arg)
    {
        if (arg.button == SDL_CONTROLLER_BUTTON_A)
        {
            if (mControllerFocus < mSkillButtons.size())
                onSkillClicked(mSkillButtons[mControllerFocus]);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_B)
        {
            onCancelClicked(nullptr);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_UP)
        {
            mSkillButtons[mControllerFocus]->setStateSelected(false);
            mControllerFocus = wrap(mControllerFocus, mSkillButtons.size(), -1);
            mSkillButtons[mControllerFocus]->setStateSelected(true);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN)
        {
            mSkillButtons[mControllerFocus]->setStateSelected(false);
            mControllerFocus = wrap(mControllerFocus, mSkillButtons.size(), 1);
            mSkillButtons[mControllerFocus]->setStateSelected(true);
        }
        else if (arg.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT || arg.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
        {
            mSkillButtons[mControllerFocus]->setStateSelected(false);
            selectNextColumn(arg.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT ? -1 : 1);
            mSkillButtons[mControllerFocus]->setStateSelected(true);
        }

        return true;
    }

    void SelectSkillDialog::selectNextColumn(int direction)
    {
        // Find which column (specialization) the current index is in.
        size_t specialization = 0;
        size_t nextSpecializationIndex = 0;
        for (; specialization < mNumSkillsPerSpecialization.size(); ++specialization)
        {
            nextSpecializationIndex += mNumSkillsPerSpecialization[specialization];
            if (mControllerFocus < nextSpecializationIndex)
                break;
        }

        if (direction < 0)
        {
            if (mControllerFocus < mNumSkillsPerSpecialization[0])
            {
                // Wrap around to the right column
                for (size_t i = 0; i < mNumSkillsPerSpecialization.size() - 1; ++i)
                    mControllerFocus += mNumSkillsPerSpecialization[i];
            }
            else
                mControllerFocus -= mNumSkillsPerSpecialization[specialization];
        }
        else
        {
            if (mControllerFocus + mNumSkillsPerSpecialization.back() >= mSkillButtons.size())
            {
                // Wrap around to the left column
                for (size_t i = 0; i < mNumSkillsPerSpecialization.size() - 1; ++i)
                    mControllerFocus -= mNumSkillsPerSpecialization[i];
            }
            else
                mControllerFocus += mNumSkillsPerSpecialization[specialization];
        }
    }

    /* DescriptionDialog */

    DescriptionDialog::DescriptionDialog()
        : WindowModal("openmw_chargen_class_description.layout")
    {
        // Centre dialog
        center();

        getWidget(mTextEdit, "TextEdit");

        MyGUI::Button* okButton;
        getWidget(okButton, "OKButton");
        okButton->eventMouseButtonClick += MyGUI::newDelegate(this, &DescriptionDialog::onOkClicked);
        okButton->setCaption(
            MyGUI::UString(MWBase::Environment::get().getWindowManager()->getGameSettingString("sInputMenu1", {})));

        // Make sure the edit box has focus
        MWBase::Environment::get().getWindowManager()->setKeyFocusWidget(mTextEdit);

        mControllerButtons.mA = "#{Interface:OK}";

        // The multi-line description box is an editable text field; an OK option
        // sits after it so the player can finish (Enter inserts a newline in the
        // box, so it can't double as submit). Up/Down move between the two.
        MWBase::WindowManager* winMgr = MWBase::Environment::get().getWindowManager();
        mDescField.attach(mTextEdit);
        mDescField.setActive(false);
        mA11y.add({ .widget = mTextEdit,
            .label = std::string(winMgr->getGameSettingString("sCreateClassMenu1", "Class Description")),
            .value =
                [this] {
                    const std::string text = mTextEdit->getOnlyText().asUTF8();
                    return text.empty() ? std::string("blank") : text;
                },
            .edit = &mDescField });
        mA11y.add({ .widget = okButton,
            .label = okButton->getCaption().asUTF8(),
            .activate = [this, okButton] { onOkClicked(okButton); } });
    }

    DescriptionDialog::~DescriptionDialog() {}

    // widget controls

    void DescriptionDialog::onOkClicked(MyGUI::Widget* /*sender*/)
    {
        eventDone(this);
    }

    void DescriptionDialog::onOpen()
    {
        WindowModal::onOpen();
        mA11y.activate(mTextEdit);
        // This dialog exists solely to type a description, so drop straight into
        // text-edit mode: the user can type immediately. Escape leaves editing
        // (back to navigating between the field and OK); a second Escape cancels.
        mA11y.beginEditing();
    }

    void DescriptionDialog::onClose()
    {
        mA11y.deactivate();
        WindowModal::onClose();
    }

    void DescriptionDialog::onFrame(float dt)
    {
        mDescField.onFrame();
        mA11y.onFrame(dt);
    }

    bool DescriptionDialog::exit()
    {
        // The Escape that leaves text-edit mode must not also close the dialog
        // (otherwise the description box couldn't be edited without dismissing
        // the screen, and OK would be unreachable). Swallow exactly that Escape;
        // an Escape pressed while merely navigating still cancels as usual.
        // Guard both the case where our key handler saw the Escape (latch set)
        // and the case where the EditBox swallowed it before we did but we're
        // still flagged as editing.
        if (mA11y.inEditMode() || mA11y.consumeEditModeEscape())
            return false;
        // Otherwise this is a genuine cancel. Notify the parent so it can remove
        // this dialog and reclaim screen-reader input (mirrors the pickers'
        // eventCancel -> onDialogCancel path); without this the parent screen is
        // never reactivated and all navigation appears to break.
        eventCancel();
        return true;
    }

    void setClassImage(MyGUI::ImageBox* imageBox, const ESM::RefId& classId)
    {
        std::string_view fallback = "textures\\levelup\\warrior.dds";
        std::string classImage;
        if (const auto* id = classId.getIf<ESM::StringRefId>())
        {
            const VFS::Manager* const vfs = MWBase::Environment::get().getResourceSystem()->getVFS();
            classImage = Misc::ResourceHelpers::correctTexturePath(
                VFS::Path::toNormalized("textures\\levelup\\" + id->getValue() + ".dds"), *vfs);
            if (!vfs->exists(classImage))
            {
                Log(Debug::Warning) << "No class image for " << classId << ", falling back to default";
                classImage = fallback;
            }
        }
        else
            classImage = fallback;
        imageBox->setImageTexture(classImage);
    }

    bool DescriptionDialog::onControllerButtonEvent(const SDL_ControllerButtonEvent& arg)
    {
        if (arg.button == SDL_CONTROLLER_BUTTON_A || arg.button == SDL_CONTROLLER_BUTTON_B)
        {
            onOkClicked(nullptr);
            return true;
        }
        return false;
    }
}
