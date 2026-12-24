// Adds and removes effect blocks while another thread plays audio, as a player does from the editor.

#include "add_remove_check.h"
#include "blocks_plugin_processor.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <optional>
#include <thread>

// Nested because __GLIBC_PREREQ can't even be parsed where it isn't defined.
#ifdef __GLIBC__
#if __GLIBC_PREREQ(2, 33)
#include <malloc.h>
#define HAS_MALLINFO2 1
#endif
#endif

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace {

constexpr double kSampleRate = 44100.0;
constexpr int kBlockSize = 512;
constexpr int kRounds = 10;
constexpr int kNoteBlocks = 40;
constexpr double kMaxGrowthMb = 1.0;
const char* const kEffects[] = { "delay", "reverb", "chorus", "flanger" };

// Heap in use, or nothing where there's no way to ask (sanitizers replace malloc and report zero).
std::optional<double> heapMb() {
#ifdef HAS_MALLINFO2
  const auto info = mallinfo2();
  if (info.uordblks + info.hblkhd > 0) return (info.uordblks + info.hblkhd) / 1e6;
#endif
  return {};
}

struct Player {
  explicit Player(const std::string& preset): owned(createPluginFilter()), plugin(dynamic_cast<PluginProcessor&>(*owned)) {
    plugin.setPlayConfigDetails(0, 2, kSampleRate, kBlockSize);
    plugin.setStateInformation(preset.data(), (int)preset.size());
    plugin.prepareToPlay(kSampleRate, kBlockSize);
  }

  // Locks and checks for suspension the way JUCE's plugin wrappers do.
  void playBlock() {
    juce::MidiBuffer midi;
    const int position = blocks_played % kNoteBlocks;
    if (position == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 48, (juce::uint8)100), 0);
    if (position == kNoteBlocks / 2) midi.addEvent(juce::MidiMessage::noteOff(1, 48), 0);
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
    while (blocks_played < target) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  std::unique_ptr<juce::AudioProcessor> owned;
  PluginProcessor& plugin;
  juce::AudioBuffer<float> buffer { 2, kBlockSize };
  std::atomic<int> blocks_played { 0 };
  std::atomic<bool> finite { true };
};

// A second of notes with the effect added after the engine has started, or without it if effect is null.
std::vector<float> renderWith(const std::string& preset, const char* effect, Index index) {
  Player player(preset);
  if (effect && !player.plugin.editorAddedBlock2(effect, index)) return {};
  std::vector<float> samples;
  for (int block = 0; block < 2 * kNoteBlocks; block++) {
    player.playBlock();
    samples.insert(samples.end(), player.buffer.getReadPointer(0), player.buffer.getReadPointer(0) + kBlockSize);
  }
  return samples;
}

float peak(const std::vector<float>& samples) {
  float largest = 0.0f;
  for (float sample : samples) largest = std::max(largest, std::abs(sample));
  return largest;
}

}

int addRemoveCheck(const juce::File& preset_file) {
  juce::MemoryBlock data;
  if (!preset_file.loadFileAsData(data)) {
    std::cerr << "can't read " << preset_file.getFullPathName() << "\n";
    return 1;
  }
  const std::string preset(static_cast<const char*>(data.getData()), data.getSize());
  // Below the preset's own blocks, so its sound passes through.
  const Index index { 0, model::rows - 1 };
  int failed = 0;
  auto fail = [&](const std::string& why) {
    std::cout << "add-remove-check: FAIL, " << why << "\n";
    failed = 1;
  };

  // An effect whose voices never got their buffers is silent.
  const auto dry = renderWith(preset, nullptr, index);
  for (auto effect : kEffects) {
    const auto wet = renderWith(preset, effect, index);
    if (peak(wet) < 0.01f) fail(std::string(effect) + " is silent");
    else if (wet == dry) fail(std::string(effect) + " doesn't change the sound");
  }

  Player player(preset);
  std::atomic<bool> done { false };
  std::thread audio([&] { while (!done) player.playBlock(); });
  auto addAndRemove = [&](const char* effect) {
    if (!player.plugin.editorAddedBlock2(effect, index)) return fail(std::string("couldn't add ") + effect);
    player.waitForBlocks(3);
    player.plugin.editorRemovedBlock(index);
    player.waitForBlocks(1);
  };

  // The first use of each block grows bookkeeping that stays.
  for (auto effect : kEffects) addAndRemove(effect);
  const auto before = heapMb();
  for (int round = 0; round < kRounds; round++)
    for (auto effect : kEffects) addAndRemove(effect);
  const auto after = heapMb();
  done = true;
  audio.join();

  if (!player.finite) fail("non-finite samples");
  if (before && *after - *before > kMaxGrowthMb)
    fail("removed blocks kept " + std::to_string(*after - *before) + " MB");
  if (!failed) std::cout << "add-remove-check: ok\n";
  return failed;
}
