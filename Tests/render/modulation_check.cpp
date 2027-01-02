// Deletes an oscillator that has a modulation, brings its processor back as a new oscillator, and checks that nothing of
// the modulation is left in the sound. Also removes a modulation whose amount is modulated, and checks that the next
// modulation, which gets the same name, starts without that. Also checks that every modulation runs in the engine slot with
// its own number, because modulating its amount reaches the slot with that number, and that removing one of an envelope's
// modulations leaves the others as they were.

#include "modulation_check.h"
#include "blocks_plugin_processor.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace {

constexpr double kSampleRate = 44100.0;
constexpr int kBlockSize = 512;
constexpr int kNoteBlocks = 40;
// The synth catches up with one added or removed block per audio block.
constexpr int kSettleBlocks = 8;
constexpr int kModulationLeft = 3;

struct Case {
  const char* name;
  const char* modulator;
  const char* parameter;
  bool audio_after_delete;
  bool disconnect_first;
  bool connect_on_other_thread;
};

// Hosts can stop calling the plugin while its editor is open, so edits can also pile up between two audio blocks.
const Case kCases[] = {
  { "envelope on level", "envelope", "level", true, false, false },
  { "envelope on level, replaced between audio blocks", "envelope", "level", false, false, false },
  { "lfo on transpose", "lfo", "transpose", true, false, false },
  { "lfo on transpose, replaced between audio blocks", "lfo", "transpose", false, false, false },
  { "lfo disconnected and block deleted between audio blocks", "lfo", "transpose", false, true, false },
  { "lfo connected by another thread and block deleted between audio blocks", "lfo", "transpose", false, false, true },
};

enum class Remove { kConnection, kConnectionByName, kBlock, kModulator };

struct AmountCase {
  const char* name;
  Remove remove;
  // Which modulator goes to the amount. 0 is the one that also has the modulation being removed.
  int amount_modulator;
  bool chained;
};

const AmountCase kAmountCases[] = {
  { "amount of a disconnected modulation", Remove::kConnection, 1, false },
  { "amount of a modulation disconnected by name", Remove::kConnectionByName, 1, false },
  { "amount of a deleted block's modulation", Remove::kBlock, 1, false },
  { "amount of a deleted modulator's modulation", Remove::kModulator, 1, false },
  { "amount of a deleted modulator's modulation, from the same modulator", Remove::kModulator, 0, false },
  { "amount of an amount of a disconnected modulation", Remove::kConnection, 1, true },
};

constexpr const char* kSharedEnvelope = "one of two modulations from the same envelope";
constexpr int kSharedEnvelopeCase = (int)std::size(kCases) + (int)std::size(kAmountCases);
constexpr int kCaseCount = kSharedEnvelopeCase + 1;

const char* caseName(int index) {
  if (index == kSharedEnvelopeCase) return kSharedEnvelope;
  return index < (int)std::size(kCases) ? kCases[index].name : kAmountCases[index - std::size(kCases)].name;
}

struct Session {
  Session(): owned(createPluginFilter()), plugin(dynamic_cast<PluginProcessor&>(*owned)) {
    plugin.setPlayConfigDetails(0, 2, kSampleRate, kBlockSize);
    plugin.prepareToPlay(kSampleRate, kBlockSize);
  }

  void play(int blocks, const juce::MidiMessage* first = nullptr) {
    for (int block = 0; block < blocks; block++) {
      juce::MidiBuffer midi;
      if (first && block == 0) midi.addEvent(*first, 0);
      buffer.clear();
      plugin.processBlock(buffer, midi);
      samples.insert(samples.end(), buffer.getReadPointer(0), buffer.getReadPointer(0) + kBlockSize);
    }
  }

  bool hasModulationLeft() {
    auto& bank = plugin.getModulationBank();
    for (int i = 0; i < (int)bank.numConnections(); i++)
      if (!bank.atIndex(i)->source_name.empty() || !bank.atIndex(i)->destination_name.empty()) return true;
    return !plugin.getModulations().empty();
  }

  bool renderNote(const juce::File& out_file) {
    samples.clear();
    const auto on = juce::MidiMessage::noteOn(1, 60, (juce::uint8)100);
    const auto off = juce::MidiMessage::noteOff(1, 60);
    play(kNoteBlocks, &on);
    play(kNoteBlocks, &off);
    return out_file.replaceWithData(samples.data(), samples.size() * sizeof(float));
  }

  // Returns what's wrong with the slots, if anything.
  std::string findWrongSlot() {
    auto& bank = plugin.getModulationBank();
    size_t used = 0;
    for (int i = 0; i < (int)bank.numConnections(); i++) used += !bank.atIndex(i)->source_name.empty();
    const auto modulations = plugin.getModulations();
    if (used != modulations.size()) return std::to_string(used) + " slots are used by " + std::to_string(modulations.size()) + " modulations";
    for (auto& modulation : modulations) {
      auto slot = bank.atIndex(modulation->id.number - 1);
      const bool of_amount = modulation->target->id.type == "modulation";
      const auto parameter = of_amount ? modulation->target->name + " amount" : modulation->parameter_name_;
      if (slot->source_name != modulation->source->name || slot->destination_name != modulation->target->name || slot->parameter_name != parameter)
        return modulation->name + " isn't in its own slot, which has \"" + slot->source_name + " -> " + slot->destination_name + " " + slot->parameter_name + "\"";
      if (modulation->vital_connection_ != slot) return modulation->name + "'s knobs belong to another slot";
    }
    return "";
  }

  std::unique_ptr<juce::AudioProcessor> owned;
  PluginProcessor& plugin;
  juce::AudioBuffer<float> buffer { 2, kBlockSize };
  std::vector<float> samples;
};

float peak(const std::vector<float>& samples) {
  float result = 0.0f;
  for (float sample : samples) result = std::max(result, std::abs(sample));
  return result;
}

// Every variant modulates the transpose, removes that modulation and makes it again. "plain" never modulates its amount,
// "deleted" does before the removal, and "modulated" does after making it again.
int amountRender(const AmountCase& test, const juce::String& variant, const juce::File& out_file) {
  const Index position { 0, 0 };
  Session session;
  auto& plugin = session.plugin;

  auto osc = plugin.editorAddedBlock2("osc", position);
  if (!osc) return 2;
  for (int i = 0; i < 3; i++)
    if (!plugin.editorAddedModulator2("lfo")) return 2;
  session.play(kSettleBlocks);

  plugin.editorConnectedModulation(0, osc->name, "transpose");
  if (plugin.getModulations().size() != 1) return 2;
  const auto name = plugin.getModulations()[0]->name;
  if (variant == "deleted") {
    plugin.editorConnectedModulation(test.amount_modulator, name, "amount");
    if (plugin.getModulations().size() != 2) return 2;
    if (test.chained) {
      plugin.editorConnectedModulation(2, plugin.getModulations()[1]->name, "amount");
      if (plugin.getModulations().size() != 3) return 2;
    }
  }
  session.play(kSettleBlocks);

  int modulator = 0;
  if (test.remove == Remove::kConnection) {
    plugin.editorDisconnectedModulation(0);
  } else if (test.remove == Remove::kConnectionByName) {
    plugin.editorDisconnectedModulation(plugin.getModulator2(0)->id, osc->name, "transpose");
  } else if (test.remove == Remove::kBlock) {
    plugin.editorRemovedBlock(position);
    osc = plugin.editorAddedBlock2("osc", position);
  } else {
    plugin.editorRemovedModulator(0);
    if (!plugin.editorAddedModulator2("lfo")) return 2;
    modulator = 2;
  }
  if (!osc) return 2;
  session.play(kSettleBlocks);
  if (session.hasModulationLeft()) return kModulationLeft;

  plugin.editorConnectedModulation(modulator, osc->name, "transpose");
  if (plugin.getModulations().size() != 1 || plugin.getModulations()[0]->name != name) return 2;
  // The default is the maximum, which modulating it can't raise.
  plugin.getModulations()[0]->parameter_map_["amount"]->set(0.25f);
  if (variant == "modulated") plugin.editorConnectedModulation(1, name, "amount");
  session.play(kSettleBlocks);
  return session.renderNote(out_file) ? 0 : 2;
}

// An envelope only runs at audio rate while something needs it to. "plain" has just the modulation that stays, "deleted" had
// another one, and "modulated" still has it.
int sharedEnvelopeRender(const juce::String& variant, const juce::File& out_file) {
  Session session;
  auto& plugin = session.plugin;
  auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
  auto envelope = plugin.editorAddedModulator2("envelope");
  if (!osc || !envelope || !plugin.editorAddedModulator2("lfo")) return 2;
  envelope->parameter_map_["attack"]->set(1.0f);
  session.play(kSettleBlocks);

  // The first two take the first slots.
  plugin.editorConnectedModulation(1, osc->name, "pan");
  plugin.editorConnectedModulation(1, osc->name, "unison detune");
  plugin.editorConnectedModulation(0, osc->name, "transpose");
  if (plugin.getModulations().size() != 3) return 2;
  session.play(kSettleBlocks);
  if (variant != "plain") {
    plugin.editorConnectedModulation(0, osc->name, "tune");
    if (plugin.getModulations().size() != 4) return 2;
  }
  session.play(kSettleBlocks);
  if (variant == "deleted") plugin.editorDisconnectedModulation(3);
  session.play(kSettleBlocks);
  return session.renderNote(out_file) ? 0 : 2;
}

// Returns what went wrong.
std::string checkSlots() {
  Session session;
  auto& plugin = session.plugin;
  auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
  for (int i = 0; i < 3; i++)
    if (!plugin.editorAddedModulator2("lfo")) return "couldn't add an lfo";
  if (!osc) return "couldn't add an oscillator";
  session.play(kSettleBlocks);

  plugin.editorConnectedModulation(0, osc->name, "transpose");
  plugin.editorConnectedModulation(1, osc->name, "tune");
  plugin.editorDisconnectedModulation(0);
  if (!plugin.editorAddedBlock2("filter", { 1, 0 })) return "couldn't add a filter";
  session.play(kSettleBlocks);
  if (auto error = session.findWrongSlot(); !error.empty()) return "after adding a block, " + error;

  const auto tune = plugin.getModulations()[0];
  if (tune->name != "modulation 2") return "the modulation that was left is now " + tune->name;
  plugin.editorConnectedModulation(2, tune->name, "amount");
  session.play(kSettleBlocks);
  if (plugin.getModulations().size() != 2) return "couldn't modulate the amount";
  if (auto error = session.findWrongSlot(); !error.empty()) return "after modulating an amount, " + error;

  // Leaves out the first number again, so the preset and the copies start with a gap.
  plugin.editorDisconnectedModulation(1);
  plugin.editorConnectedModulation(0, osc->name, "pan");
  plugin.editorConnectedModulation(2, tune->name, "amount");
  for (int i = 0; i < (int)plugin.getModulations().size(); i++)
    if (plugin.getModulations()[i]->name == "modulation 1") plugin.editorDisconnectedModulation(i);
  if (plugin.getModulations().size() != 2) return "couldn't make a gap";

  juce::MemoryBlock state;
  plugin.getStateInformation(state);
  Session loaded;
  loaded.plugin.setStateInformation(state.getData(), (int)state.getSize());
  if (auto error = loaded.findWrongSlot(); !error.empty()) return "after loading a preset, " + error;
  loaded.play(kSettleBlocks);
  if (loaded.plugin.getModulations().size() != 2) return "the preset didn't load every modulation";
  if (auto error = loaded.findWrongSlot(); !error.empty()) return "after playing a loaded preset, " + error;

  plugin.editorPastedBlocks(plugin.editorCopiedBlocks({ osc->index }), { 0, 1 });
  if (plugin.getModulations().size() != 4) return "pasting didn't copy every modulation";
  if (auto error = session.findWrongSlot(); !error.empty()) return "after pasting, " + error;
  session.play(kSettleBlocks);
  if (auto error = session.findWrongSlot(); !error.empty()) return "after playing what was pasted, " + error;
  return "";
}

}

// Every variant makes the same edits apart from the modulation. "plain" never connects it, "deleted" connects it to the
// oscillator that is about to be deleted, and "modulated" connects it to the one that is played.
int modulationRender(int index, const juce::String& variant, const juce::File& out_file) {
  if (index < 0 || index >= kCaseCount) return 2;
  if (index == kSharedEnvelopeCase) return sharedEnvelopeRender(variant, out_file);
  if (index >= (int)std::size(kCases)) return amountRender(kAmountCases[index - std::size(kCases)], variant, out_file);
  const auto& test = kCases[index];
  const Index position { 0, 0 };
  Session session;
  auto& plugin = session.plugin;

  auto osc = plugin.editorAddedBlock2("osc", position);
  auto modulator = plugin.editorAddedModulator2(test.modulator);
  if (!osc || !modulator) return 2;
  // The default envelope is close to the one every oscillator has when nothing modulates its level.
  if (modulator->id.type == "envelope") modulator->parameter_map_["attack"]->set(1.0f);
  session.play(2);

  // Hosts can load a preset on a thread of their own. This one lives until the end, because the queue of modulation changes
  // only returns them out of order while both threads exist.
  juce::ThreadPool other_thread(1);
  if (variant == "deleted") {
    auto connect = [&] { plugin.editorConnectedModulation(0, osc->name, test.parameter); };
    if (test.connect_on_other_thread) {
      juce::WaitableEvent done;
      other_thread.addJob([&] {
        connect();
        done.signal();
      });
      done.wait();
    } else {
      connect();
    }
    if (plugin.getModulations().size() != 1) return 2;
  }
  if (!test.connect_on_other_thread) session.play(2);
  if (variant == "deleted" && test.disconnect_first) plugin.editorDisconnectedModulation(0);

  // Processors are reused in the order they were freed, so the first one comes back after all the others.
  for (int i = 0; i < model::MAX_MODULES_PER_TYPE; i++) {
    plugin.editorRemovedBlock(position);
    if (i > 0 || test.audio_after_delete) session.play(2);
    osc = plugin.editorAddedBlock2("osc", position);
    if (!osc) return 2;
    session.play(2);
  }

  if (variant == "modulated") {
    plugin.editorConnectedModulation(0, osc->name, test.parameter);
    if (plugin.getModulations().size() != 1) return 2;
  }
  session.play(kSettleBlocks);

  if (variant == "deleted" && session.hasModulationLeft()) return kModulationLeft;

  // Takes the slot the deleted modulation had, so anything that slot still reaches would be modulated too.
  auto other = plugin.editorAddedBlock2("osc", { 0, 1 });
  if (!other) return 2;
  session.play(2);
  plugin.editorConnectedModulation(0, other->name, test.parameter);
  session.play(kSettleBlocks);

  return session.renderNote(out_file) ? 0 : 2;
}

int modulationCheck() {
  const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
  const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("blocks-modulation-check", "", false);
  dir.createDirectory();
  int failed = 0;

  if (const auto error = checkSlots(); !error.empty()) {
    std::cout << "modulation-check: FAIL, " << error << "\n";
    failed = 1;
  }

  for (int i = 0; i < kCaseCount; i++) {
    auto fail = [&](const std::string& why) {
      std::cout << "modulation-check: FAIL, " << caseName(i) << ": " << why << "\n";
      failed = 1;
    };
    // Each in its own process, because a second processor in the same process gets other random numbers than the first.
    auto renderVariant = [&](const char* variant) {
      const auto out = dir.getChildFile(juce::String(i) + variant);
      juce::ChildProcess child;
      juce::MemoryBlock data;
      std::vector<float> samples;
      if (!child.start(juce::StringArray { self.getFullPathName(), "modulation-render", juce::String(i), variant, out.getFullPathName() }, 0)
          || !child.waitForProcessToFinish(120000) || (child.getExitCode() != 0 && child.getExitCode() != kModulationLeft))
        fail(std::string(variant) + " render crashed or exited with an error");
      else if (child.getExitCode() == kModulationLeft)
        fail("a removed modulation is still there");
      else if (!out.loadFileAsData(data) || data.isEmpty())
        fail(std::string(variant) + " render can't be read");
      else {
        const auto* first = static_cast<const float*>(data.getData());
        samples.assign(first, first + data.getSize() / sizeof(float));
      }
      return samples;
    };

    const auto plain = renderVariant("plain");
    const auto modulated = renderVariant("modulated");
    const auto deleted = renderVariant("deleted");
    if (plain.empty() || modulated.empty() || deleted.empty()) continue;
    if (!(peak(plain) > 0.01f)) fail("the oscillator is silent");
    if (modulated == plain) fail("the modulation doesn't change the sound");
    if (deleted != plain) {
      float difference = 0.0f;
      for (size_t s = 0; s < std::min(plain.size(), deleted.size()); s++) difference = std::max(difference, std::abs(plain[s] - deleted[s]));
      fail("the removed modulation still changes the sound by up to " + std::to_string(difference));
    }
  }
  dir.deleteRecursively();
  if (!failed) std::cout << "modulation-check: ok\n";
  return failed;
}
