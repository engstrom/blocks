// Adds and removes effect blocks while another thread plays audio, as a player does from the editor.

#include "add_remove_check.h"
#include "player.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <thread>

// Nested because __GLIBC_PREREQ can't even be parsed where it isn't defined.
#ifdef __GLIBC__
#if __GLIBC_PREREQ(2, 33)
#include <malloc.h>
#define HAS_MALLINFO2 1
#endif
#endif

namespace {

// The reverb's buffers are twice as long at the higher rate.
constexpr double kSampleRates[] = { 44100.0, 96000.0 };
constexpr int kRounds = 10;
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

// Adds the effect to a synth that has already been playing, or doesn't if it's null, then plays the chord one note at a
// time. The synth takes the voice that has been free the longest, so each note gets a different one.
std::vector<float> renderWith(const std::string& preset, double sample_rate, const char* effect, Index index) {
  Player player(preset, sample_rate);
  for (int block = 0; block < kNoteBlocks; block++) player.playBlock(kChord);
  if (effect && !player.plugin.editorAddedBlock2(effect, index)) return {};
  std::vector<float> samples;
  for (int note : kChord) {
    for (int block = 0; block < kNoteBlocks; block++) {
      player.playBlock(std::array { note });
      samples.insert(samples.end(), player.buffer.getReadPointer(0), player.buffer.getReadPointer(0) + kBlockSize);
    }
  }
  return samples;
}

// The peak of the quietest note from renderWith().
float quietestNote(const std::vector<float>& samples) {
  float quietest = std::numeric_limits<float>::max();
  constexpr size_t kNoteSamples = kNoteBlocks * kBlockSize;
  for (size_t start = 0; start < samples.size(); start += kNoteSamples) {
    float peak = 0.0f;
    for (size_t i = start; i < start + kNoteSamples; i++) peak = std::max(peak, std::abs(samples[i]));
    quietest = std::min(quietest, peak);
  }
  return samples.empty() ? 0.0f : quietest;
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

  // A voice whose effect never got its buffers is silent.
  for (double sample_rate : kSampleRates) {
    const std::string at_rate = " at " + std::to_string((int)sample_rate) + " Hz";
    const auto dry = renderWith(preset, sample_rate, nullptr, index);
    for (auto effect : kEffects) {
      const auto wet = renderWith(preset, sample_rate, effect, index);
      if (quietestNote(wet) < 0.01f) fail(effect + (" is silent in a voice" + at_rate));
      else if (wet == dry) fail(effect + (" doesn't change the sound" + at_rate));
    }
  }

  Player player(preset, kSampleRates[0]);
  std::atomic<bool> done { false };
  std::thread audio([&] { while (!done) player.playBlock(kChord); });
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
