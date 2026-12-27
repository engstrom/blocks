#pragma once

#include <juce_core/juce_core.h>

// Separate from main.cpp because they need the plugin's own headers.
int modulationCheck();
int modulationRender(int index, const juce::String& variant, const juce::File& out_file);
