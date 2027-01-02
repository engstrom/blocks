#pragma once
#include "gui/ThemeManager.h"
#include "gui/fonts.h"
#include <juce_gui_basics/juce_gui_basics.h>

// Says for a moment that something wasn't added because there's no room for it.
class LimitMessage: public juce::Component, private juce::Timer {
public:
  LimitMessage() { setInterceptsMouseClicks(false, false); }

  void show(const juce::String& text) {
    text_ = text;
    setAlpha(1.0f);
    setVisible(true);
    // A menu dims the window, and that's still fading out after something is chosen from it.
    toFront(false);
    repaint();
    startTimer(kShownMilliseconds);
  }

  void hide() {
    stopTimer();
    setVisible(false);
  }

  const juce::String& getText() const { return text_; }

  void paint(juce::Graphics& g) override {
    auto theme = ThemeManager::shared()->getCurrent();
    g.setColour(theme.dark ? theme.three : theme.two);
    g.setFont(gui::font(13.0f));
    g.drawFittedText(text_, getLocalBounds(), juce::Justification::centred, 1);
  }

private:
  static constexpr int kShownMilliseconds = 3000;
  static constexpr int kFadeFrames = 20;
  juce::String text_;

  void timerCallback() override {
    const float alpha = getAlpha() - 1.0f / kFadeFrames;
    if (alpha <= 0.0f) return hide();
    setAlpha(alpha);
    startTimerHz(60);
  }

  JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LimitMessage)
};
