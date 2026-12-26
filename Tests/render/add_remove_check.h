#pragma once

#include <juce_core/juce_core.h>

// Separate from main.cpp because it needs the plugin's own headers.
int addRemoveCheck(const juce::File& preset_file);
