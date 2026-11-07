#ifndef MWGUI_CLASS_H
#define MWGUI_CLASS_H

#include <array>
#include <memory>
#include <string_view>

#include <MyGUI_EditBox.h>

#include <components/esm/attr.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadclas.hpp>

#include "accessibility/editfield.hpp"
#include "accessibility/screen.hpp"
#include "widgets.hpp"
#include "windowbase.hpp"

namespace MWGui
{
    void setClassImage(MyGUI::ImageBox* imageBox, const ESM::RefId& classId);

    class InfoBoxDialog : public WindowModal
    {
    public:
        InfoBoxDialog();

        typedef std::vector<std::string> ButtonList;

        void setText(std::string_view str);
        std::string getText() const;
        void setButtons(ButtonList& buttons);

        void onOpen() override;
        void onClose() override;
        void onFrame(float dt) override;

        bool exit() override { return false; }

        // Events
        typedef MyGUI::delegates::MultiDelegate<int> EventHandle_Int;

        /** Event : Button was clicked.\n
            signature : void method(int index)\n
        */
        EventHandle_Int eventButtonSelected;

    protected:
        void onButtonClicked(MyGUI::Widget* sender);
        bool onControllerButtonEvent(const SDL_ControllerButtonEvent& arg) override;

    private:
        void fitToText(MyGUI::TextBox* widget);
        void layoutVertically(MyGUI::Widget* widget, int margin);
        MyGUI::Widget* mTextBox;
        MyGUI::TextBox* mText;
        MyGUI::Widget* mButtonBar;
        std::vector<MyGUI::Button*> mButtons;
        size_t mControllerFocus = 0;

        // Screen-reader controller. Because InfoBoxDialog is the engine's
        // generic "prompt + button list" dialog (the class chooser, the 10
        // class-quiz questions, ...), wiring accessibility here makes every
        // such screen speak for free. Buttons are registered as activatable
        // options in setButtons(); the prompt text is announced on open.
        A11y::Screen mA11y;
        std::string mA11yPrompt;
    };

    // Lets the player choose between 3 ways of creating a class
    class ClassChoiceDialog : public InfoBoxDialog
    {
    public:
        // Corresponds to the buttons that can be clicked
        enum ClassChoice
        {
            Class_Generate = 0,
            Class_Pick = 1,
            Class_Create = 2,
            Class_Back = 3
        };
        ClassChoiceDialog();
    };

    class GenerateClassResultDialog : public WindowModal
    {
    public:
        GenerateClassResultDialog();

        void setClassId(const ESM::RefId& classId);

        void onOpen() override;
        void onClose() override;
        void onFrame(float dt) override;

        bool exit() override { return false; }

        // Events
        typedef MyGUI::delegates::MultiDelegate<> EventHandle_Void;

        /** Event : Back button clicked.\n
            signature : void method()\n
        */
        EventHandle_Void eventBack;

        /** Event : Dialog finished, OK button clicked.\n
            signature : void method()\n
        */
        EventHandle_WindowBase eventDone;

    protected:
        void onOkClicked(MyGUI::Widget* sender);
        void onBackClicked(MyGUI::Widget* sender);
        bool onControllerButtonEvent(const SDL_ControllerButtonEvent& arg) override;
        bool mOkButtonFocus = true;

    private:
        MyGUI::ImageBox* mClassImage;
        MyGUI::TextBox* mClassName;
        MyGUI::Button* mBackButton;
        MyGUI::Button* mOkButton;

        ESM::RefId mCurrentClassId;

        A11y::Screen mA11y;
    };

    class PickClassDialog : public WindowModal
    {
    public:
        PickClassDialog();

        const ESM::RefId& getClassId() const { return mCurrentClassId; }
        void setClassId(const ESM::RefId& classId);

        void setNextButtonShow(bool shown);
        void onOpen() override;
        void onClose() override;
        void onFrame(float dt) override;

        bool exit() override { return false; }

        // Events
        typedef MyGUI::delegates::MultiDelegate<> EventHandle_Void;

        /** Event : Back button clicked.\n
            signature : void method()\n
        */
        EventHandle_Void eventBack;

        /** Event : Dialog finished, OK button clicked.\n
            signature : void method()\n
        */
        EventHandle_WindowBase eventDone;

    protected:
        void onSelectClass(MyGUI::ListBox* sender, size_t index);
        void onAccept(MyGUI::ListBox* sender, size_t index);

        void onOkClicked(MyGUI::Widget* sender);
        void onBackClicked(MyGUI::Widget* sender);

    private:
        void updateClasses();
        void updateStats();

        void setupAccessibility();
        // Spoken summary of the selected class (name + specialization +
        // favourite attributes + major/minor skills), announced as the list
        // option's value on navigation.
        std::string classValue() const;
        // Detailed native-data tooltip lines for the selected class: the
        // specialization, the two favourite attributes (with descriptions),
        // and each major/minor skill (with description + governing attribute).
        std::vector<std::string> classTooltips() const;
        // Move the list selection by keyboard (the ListBox itself is a focus
        // proxy and never receives the arrow keys).
        void changeClass(bool next);

        MyGUI::ImageBox* mClassImage;
        MyGUI::ListBox* mClassList;
        MyGUI::TextBox* mSpecializationName;
        MyGUI::Button* mBackButton;
        MyGUI::Button* mOkButton;
        Widgets::MWAttributePtr mFavoriteAttribute[2];
        Widgets::MWSkillPtr mMajorSkill[5];
        Widgets::MWSkillPtr mMinorSkill[5];

        ESM::RefId mCurrentClassId;

        A11y::Screen mA11y;
        // Invisible widget that holds key focus for the class list option, so
        // the native ListBox never receives the arrow keys we use to navigate.
        MyGUI::Widget* mClassListProxy = nullptr;

        bool onControllerButtonEvent(const SDL_ControllerButtonEvent& arg) override;
    };

    class SelectSpecializationDialog : public WindowModal
    {
    public:
        SelectSpecializationDialog();
        ~SelectSpecializationDialog();

        bool exit() override;

        void onOpen() override;
        void onClose() override;
        void onFrame(float dt) override;

        ESM::Class::Specialization getSpecializationId() const { return mSpecializationId; }

        // Events
        typedef MyGUI::delegates::MultiDelegate<> EventHandle_Void;

        /** Event : Cancel button clicked.\n
            signature : void method()\n
        */
        EventHandle_Void eventCancel;

        /** Event : Dialog finished, specialization selected.\n
            signature : void method()\n
        */
        EventHandle_Void eventItemSelected;

    protected:
        void onSpecializationClicked(MyGUI::Widget* sender);
        void onCancelClicked(MyGUI::Widget* sender);
        bool onControllerButtonEvent(const SDL_ControllerButtonEvent& arg) override;

    private:
        // Build the screen-reader option list (the three specializations + the
        // cancel button).
        void setupAccessibility();
        // Spoken tooltip lines for a specialization: its name + the list of
        // skills it governs (mirrors the on-screen SpecializationToolTip).
        std::vector<std::string> specializationTooltips(ESM::Class::Specialization spec) const;

        MyGUI::TextBox *mSpecialization0, *mSpecialization1, *mSpecialization2;

        ESM::Class::Specialization mSpecializationId;

        A11y::Screen mA11y;
    };

    class SelectAttributeDialog : public WindowModal
    {
    public:
        SelectAttributeDialog();
        ~SelectAttributeDialog() override = default;

        bool exit() override;

        void onOpen() override;
        void onClose() override;
        void onFrame(float dt) override;

        ESM::RefId getAttributeId() const { return mAttributeId; }

        // Events
        typedef MyGUI::delegates::MultiDelegate<> EventHandle_Void;

        /** Event : Cancel button clicked.\n
            signature : void method()\n
        */
        EventHandle_Void eventCancel;

        /** Event : Dialog finished, attribute selected.\n
            signature : void method()\n
        */
        EventHandle_Void eventItemSelected;

    protected:
        void onAttributeClicked(Widgets::MWAttributePtr sender);
        void onCancelClicked(MyGUI::Widget* sender);
        bool onControllerButtonEvent(const SDL_ControllerButtonEvent& arg) override;
        size_t mControllerFocus = 0;
        std::vector<Widgets::MWAttribute*> mAttributeButtons;

    private:
        ESM::RefId mAttributeId;

        A11y::Screen mA11y;
    };

    class SelectSkillDialog : public WindowModal
    {
    public:
        SelectSkillDialog();
        ~SelectSkillDialog();

        bool exit() override;

        void onOpen() override;
        void onClose() override;
        void onFrame(float dt) override;

        ESM::RefId getSkillId() const { return mSkillId; }

        // Events
        typedef MyGUI::delegates::MultiDelegate<> EventHandle_Void;

        /** Event : Cancel button clicked.\n
            signature : void method()\n
        */
        EventHandle_Void eventCancel;

        /** Event : Dialog finished, skill selected.\n
            signature : void method()\n
        */
        EventHandle_Void eventItemSelected;

    protected:
        void onSkillClicked(Widgets::MWSkillPtr sender);
        void onCancelClicked(MyGUI::Widget* sender);
        bool onControllerButtonEvent(const SDL_ControllerButtonEvent& arg) override;
        size_t mControllerFocus = 0;
        std::vector<Widgets::MWSkill*> mSkillButtons;

    private:
        ESM::RefId mSkillId;
        std::array<size_t, 3> mNumSkillsPerSpecialization{};

        void selectNextColumn(int direction);

        // Build the screen-reader option list: every skill button, grouped into
        // Combat / Magic / Stealth sections, plus the cancel button.
        void setupAccessibility();

        A11y::Screen mA11y;
    };

    class DescriptionDialog : public WindowModal
    {
    public:
        DescriptionDialog();
        ~DescriptionDialog();

        std::string getTextInput() const { return mTextEdit->getCaption(); }
        void setTextInput(const std::string& text)
        {
            mTextEdit->setCaption(text);
            mDescField.sync();
        }

        void onOpen() override;
        void onClose() override;
        void onFrame(float dt) override;
        bool exit() override;

        /** Event : Dialog finished, OK button clicked.\n
            signature : void method()\n
        */
        EventHandle_WindowBase eventDone;

        // Fired when the dialog is cancelled (Escape / dismissed without OK).
        typedef MyGUI::delegates::MultiDelegate<> EventHandle_Void;
        EventHandle_Void eventCancel;

    protected:
        void onOkClicked(MyGUI::Widget* sender);
        bool onControllerButtonEvent(const SDL_ControllerButtonEvent& arg) override;

    private:
        MyGUI::EditBox* mTextEdit;

        A11y::Screen mA11y;
        A11y::EditField mDescField;
    };

    class CreateClassDialog : public WindowModal
    {
    public:
        CreateClassDialog();
        virtual ~CreateClassDialog();

        bool exit() override { return false; }

        void onOpen() override;
        void onClose() override;
        void onFrame(float dt) override;

        std::string getName() const;
        std::string getDescription() const;
        ESM::Class::Specialization getSpecializationId() const;
        std::vector<ESM::RefId> getFavoriteAttributes() const;
        std::vector<ESM::RefId> getMajorSkills() const;
        std::vector<ESM::RefId> getMinorSkills() const;

        void setNextButtonShow(bool shown);

        // Events
        typedef MyGUI::delegates::MultiDelegate<> EventHandle_Void;

        /** Event : Back button clicked.\n
            signature : void method()\n
        */
        EventHandle_Void eventBack;

        /** Event : Dialog finished, OK button clicked.\n
            signature : void method()\n
        */
        EventHandle_WindowBase eventDone;

    protected:
        void onOkClicked(MyGUI::Widget* sender);
        void onBackClicked(MyGUI::Widget* sender);

        void onSpecializationClicked(MyGUI::Widget* sender);
        void onSpecializationSelected();
        void onAttributeClicked(Widgets::MWAttributePtr sender);
        void onAttributeSelected();
        void onSkillClicked(Widgets::MWSkillPtr sender);
        void onSkillSelected();
        void onDescriptionClicked(MyGUI::Widget* sender);
        void onDescriptionEntered(WindowBase* parWindow);
        void onDialogCancel();

        void setSpecialization(int id);

        void update();

        void setupAccessibility();
        // Spoken values for the navigable options (read on focus).
        std::string specializationValue() const;
        std::string attributeValue(Widgets::MWAttributePtr attr) const;
        std::string skillValue(Widgets::MWSkillPtr skill) const;
        // Native-data tooltip lines for the corresponding pickers.
        std::vector<std::string> specializationTooltips() const;
        std::vector<std::string> attributeTooltips(Widgets::MWAttributePtr attr) const;
        std::vector<std::string> skillTooltips(Widgets::MWSkillPtr skill) const;

    private:
        MyGUI::EditBox* mEditName;
        MyGUI::TextBox* mSpecializationName;
        std::vector<MyGUI::Button*> mButtons;
        Widgets::MWAttributePtr mFavoriteAttribute0, mFavoriteAttribute1;
        std::array<Widgets::MWSkillPtr, 5> mMajorSkill;
        std::array<Widgets::MWSkillPtr, 5> mMinorSkill;
        std::vector<Widgets::MWSkillPtr> mSkills;
        std::string mDescription;

        std::unique_ptr<SelectSpecializationDialog> mSpecDialog;
        std::unique_ptr<SelectAttributeDialog> mAttribDialog;
        std::unique_ptr<SelectSkillDialog> mSkillDialog;
        std::unique_ptr<DescriptionDialog> mDescDialog;

        ESM::Class::Specialization mSpecializationId;

        Widgets::MWAttributePtr mAffectedAttribute;
        Widgets::MWSkillPtr mAffectedSkill;

        bool onControllerButtonEvent(const SDL_ControllerButtonEvent& arg) override;
        size_t mControllerFocus = 2;

        A11y::Screen mA11y;
        A11y::EditField mNameField;
    };
}
#endif
