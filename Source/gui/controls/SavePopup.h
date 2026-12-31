#pragma once
#include "gui/base/BasePopup.h"
#include "gui/controls/LabelButton.h"
#include "gui/fonts.h"
#include "util/PresetNameGenerator.h"

class SavePopup: public BasePopup {
public:
  static constexpr int rowHeight = 37;
  LabelButton saveButton;
  TextEditor textEditor;

  ~SavePopup() override { }

  SavePopup() {
    cornerRadius = 13.0f;
    addAndMakeVisible(saveButton);
    addAndMakeVisible(textEditor);
    saveButton.text.setText("save", dontSendNotification);
  }

  void setVisible(bool shouldBeVisible) override {
    BasePopup::setVisible(shouldBeVisible);
    if (shouldBeVisible) {
      error = {};
      resized();
      textEditor.grabKeyboardFocus();
      textEditor.setText(PresetNameGenerator::generate(), dontSendNotification);
    }
  }

  // Stays open below the name, so that the user can try again.
  void showError(const String& text) {
    error = text;
    setSize(getWidth(), rowHeight + errorHeight);
    repaint();
  }

  const String& getError() const { return error; }

  void paint(Graphics& g) override {
    BasePopup::paint(g);
    if (error.isEmpty()) return;
    auto theme = ThemeManager::shared()->getCurrent();
    g.setColour(theme.dark ? theme.three : theme.two);
    g.setFont(gui::font(13.0f));
    g.drawFittedText(error, getLocalBounds().removeFromBottom(errorHeight).reduced(8, 0).withTrimmedBottom(6), Justification::centredLeft, 1);
  }

  void resized() override {
    auto inset = 8.0f;
    auto buttonWidth = 37.0f;
    textEditor.setBounds(
      inset,
      inset,
      getWidth() - buttonWidth - inset * 3,
      getHeight() - inset * 2 - (error.isEmpty() ? 0 : errorHeight)
    );
    saveButton.setBounds(
      textEditor.getRight(),
      textEditor.getY() - 2,
      getWidth() - textEditor.getRight(),
      textEditor.getHeight()
    );
  };

private:
  static constexpr int errorHeight = 22;
  String error;

  JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SavePopup)
};