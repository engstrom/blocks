#pragma once

#include "blocks_plugin_processor.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

constexpr int kBlockSize = 512;
constexpr int kNoteBlocks = 40;
// One for each of the engine's voices, since every voice has buffers of its own.
constexpr int kChord[] = { 48, 52, 55, 59, 60, 64, 67, 71 };

// Plays the plugin the way a host does. Starts empty if there's no preset.
struct Player {
  Player(const std::string& preset, double sample_rate): owned(createPluginFilter()), plugin(dynamic_cast<PluginProcessor&>(*owned)) {
    plugin.setPlayConfigDetails(0, 2, sample_rate, kBlockSize);
    if (!preset.empty()) plugin.setStateInformation(preset.data(), (int)preset.size());
    plugin.prepareToPlay(sample_rate, kBlockSize);
  }

  // Locks and checks for suspension the way JUCE's plugin wrappers do.
  template<class Notes>
  void playBlock(const Notes& notes) {
    juce::MidiBuffer midi;
    const int position = blocks_played % kNoteBlocks;
    for (int note : notes) {
      if (position == 0) midi.addEvent(juce::MidiMessage::noteOn(1, note, (juce::uint8)100), 0);
      if (position == kNoteBlocks / 2) midi.addEvent(juce::MidiMessage::noteOff(1, note), 0);
    }
    buffer.clear();
    {
      const juce::ScopedLock lock(plugin.getCallbackLock());
      if (!plugin.isSuspended()) plugin.processBlock(buffer, midi);
    }
    for (int channel = 0; channel < buffer.getNumChannels(); channel++) {
      for (int i = 0; i < kBlockSize; i++)
        if (!std::isfinite(buffer.getSample(channel, i))) finite = false;
    }
    blocks_played++;
  }

  void waitForBlocks(int count) const {
    const int target = blocks_played + count;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(2);
    while (blocks_played < target) {
      if (std::chrono::steady_clock::now() > deadline) {
        // The audio thread can't be joined if it's stuck, so there's no way to return from here.
        std::cerr << "FAIL, the audio thread stopped playing" << std::endl;
        std::_Exit(1);
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }

  std::unique_ptr<juce::AudioProcessor> owned;
  PluginProcessor& plugin;
  juce::AudioBuffer<float> buffer { 2, kBlockSize };
  std::atomic<int> blocks_played { 0 };
  std::atomic<bool> finite { true };
};
