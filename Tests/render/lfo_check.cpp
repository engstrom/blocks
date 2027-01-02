// Changes an LFO's wave while only some of the voices play, changes it back, and checks that the next note gets the chosen
// wave. The voices share one drawing of the wave, and the next note can land on one that didn't play in between. Voices only
// stop when a preset is loaded or at an all sounds off message, which hosts can send when playback stops.

#include "lfo_check.h"
#include "player.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <vector>

namespace {

constexpr double kSampleRate = 44100.0;
constexpr const char* kWaves[] = { "sine", "saw down", "saw up", "square", "triangle" };
constexpr int kWaveCount = (int)std::size(kWaves);
// Two cycles while the note is held.
constexpr float kFrequency = 3.1f;
constexpr float kMaxDifference = 0.01f;

struct LfoPlayer {
  LfoPlayer(): player("", kSampleRate) {
    auto& plugin = player.plugin;
    auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
    lfo = plugin.editorAddedModulator2("lfo");
    if (!osc || !lfo || !plugin.editorConnectedModulation(0, osc->name, "transpose")) return;
    lfo->parameter_map_["sync"]->set(0.0f);
    lfo->parameter_map_["frequency"]->set(kFrequency);
    value = plugin.editorRequestsStatusOutput("modulation_source_1");
    // The synth catches up with one added block per audio block.
    playNote(std::array<int, 0>{});
  }

  void setWave(int wave) { lfo->parameter_map_["wave"]->set((float)wave); }

  void stopAllSounds() {
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::allSoundOff(1), 0);
    const juce::ScopedLock lock(player.plugin.getCallbackLock());
    player.buffer.clear();
    player.plugin.processBlock(player.buffer, midi);
  }

  // Returns the LFO's value after each audio block the notes are held for.
  template<class Notes>
  std::vector<float> playNote(const Notes& notes) {
    std::vector<float> values;
    for (int i = 0; i < kNoteBlocks; i++) {
      player.playBlock(notes);
      if (i < kNoteBlocks / 2) values.push_back(value->value()[0]);
    }
    return values;
  }

  Player player;
  std::shared_ptr<model::Module> lfo;
  const vital::StatusOutput* value = nullptr;
};

float largestDifference(const std::vector<float>& a, const std::vector<float>& b) {
  float largest = 0.0f;
  for (size_t i = 0; i < a.size(); i++) largest = std::max(largest, std::abs(a[i] - b[i]));
  return largest;
}

}

int lfoCheck() {
  constexpr std::array<int, 1> kNote { 60 };
  auto fail = [](const std::string& error) {
    std::cout << "lfo-check: FAIL, " << error << std::endl;
    return 1;
  };

  std::vector<float> expected[kWaveCount];
  for (int wave = 0; wave < kWaveCount; wave++) {
    LfoPlayer fresh;
    if (!fresh.value) return fail("couldn't connect an LFO");
    fresh.setWave(wave);
    expected[wave] = fresh.playNote(kNote);
    for (int other = 0; other < wave; other++)
      if (largestDifference(expected[wave], expected[other]) < 0.1f) return fail(std::string(kWaves[wave]) + " and " + kWaves[other] + " look the same");
  }

  LfoPlayer session;
  if (!session.value) return fail("couldn't connect an LFO");
  int failed = 0;
  for (int wave = 0; wave < kWaveCount; wave++) {
    for (int other = 0; other < kWaveCount; other++) {
      if (other == wave) continue;
      // Which voices play the other wave depends on how many notes there are.
      for (int notes = 1; notes <= (int)std::size(kChord); notes++) {
        session.setWave(wave);
        session.playNote(kChord);
        session.stopAllSounds();
        session.setWave(other);
        for (int i = 0; i < notes; i++) session.playNote(kNote);
        session.stopAllSounds();
        session.setWave(wave);
        const auto played = session.playNote(kNote);
        const float difference = largestDifference(played, expected[wave]);
        if (difference <= kMaxDifference) continue;
        std::string error = std::string(kWaves[wave]) + " is off by " + std::to_string(difference) + " after " + std::to_string(notes) + " notes with " + kWaves[other];
        if (largestDifference(played, expected[other]) <= kMaxDifference) error += ", which it still plays";
        failed = fail(error);
      }
    }
  }
  if (!failed) std::cout << "lfo-check: ok" << std::endl;
  return failed;
}
