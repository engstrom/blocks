#pragma once

#include <string>

// Separate from main.cpp because they need the plugin's own headers.
int modulatableCheck();
int modulatableTarget(const std::string& type);
