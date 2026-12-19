#pragma once
#include <juce_graphics/juce_graphics.h>

namespace gui {
// Legacy metrics keep text the same size it was before JUCE 8 changed how font heights are measured.
inline juce::Font font(float height, int style = juce::Font::plain) {
  return juce::Font(juce::FontOptions(height, style).withMetricsKind(juce::TypefaceMetricsKind::legacy));
}
}
