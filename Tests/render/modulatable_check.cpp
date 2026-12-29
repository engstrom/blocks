// Connects every type of modulator to every knob the editor lets a player modulate, plays, and checks that the modulation
// reaches that knob in the engine and that disconnecting it takes it off again.

#include "modulatable_check.h"
#include "player.h"
#include "vital/synthesis/modules/blocks_voice_handler.h"
#include "vital/synthesis/modules/modulation_connection_processor.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace {

const char* const kBlocks[] = { "osc", "filter", "reverb", "delay", "drive", "chorus", "flanger", "phaser", "noise" };
const char* const kModulators[] = { "lfo", "envelope", "random" };
constexpr int kPlayedBlocks = 8;
constexpr std::chrono::seconds kTimeout(120);
const char* const kDone = "done";

template<class List>
bool contains(const List& list, const std::string& type) {
  return std::find(std::begin(list), std::end(list), type) != std::end(list);
}

bool feeds(vital::Processor* modulation, vital::Processor* knob) {
  for (int i = 0; knob && i < knob->numInputs(); i++)
    if (knob->input(i) && knob->input(i)->source->owner == modulation) return true;
  return false;
}

// Returns what went wrong.
std::string modulate(Player& player, int modulator, model::Module& target, const std::string& parameter) {
  auto& plugin = player.plugin;
  auto play = [&](int blocks) { for (int i = 0; i < blocks; i++) player.playBlock(kChord); };

  // These are named differently in the engine.
  std::string name = target.getParameterName(parameter);
  vital::SynthModule* module = plugin.getVoiceHandler()->active_processor_map_[target.name];
  if (target.id.type == "modulation") {
    name = target.name + " " + name;
    module = plugin.getVoiceHandler();
  } else if (target.id.type == "osc" && name == "level" && plugin.getModulator2(modulator)->id.type == "envelope") {
    name = "amp env destination";
  }
  auto mono = module->getMonoModulationDestination(name);
  auto poly = module->getPolyModulationDestination(name);
  if (!mono) return "the engine can't modulate it";

  const auto count = plugin.getModulations().size();
  plugin.editorConnectedModulation(modulator, target.name, parameter);
  if (plugin.getModulations().size() != count + 1) return "couldn't connect";
  auto connection = plugin.getModulations().back();
  auto modulation = connection->vital_connection_->modulation_processor;
  play(kPlayedBlocks);
  if (!feeds(modulation, mono) && !feeds(modulation, poly)) return "the modulation doesn't reach it";

  plugin.disconnect(connection);
  play(kPlayedBlocks);
  if (plugin.getModulations().size() != count) return "couldn't disconnect";
  if (feeds(modulation, mono) || feeds(modulation, poly)) return "the modulation is still there after disconnecting";
  return player.finite ? "" : "non-finite samples";
}

}

// Prints each knob before trying it, so that the last one printed is the one that crashed or hung.
int modulatableTarget(const std::string& type) {
  // The parent can't stop this process while it's reading its output, so it has to stop itself if it hangs.
  std::thread([] {
    std::this_thread::sleep_for(kTimeout);
    std::_Exit(1);
  }).detach();

  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  auto fail = [](const std::string& error) {
    std::cout << "FAIL, " << error << std::endl;
    return 1;
  };

  if (!plugin.editorAddedBlock2("osc", { 0, 0 })) return fail("couldn't add an oscillator");
  if (contains(kBlocks, type) && type != "osc" && !plugin.editorAddedBlock2(type, { 1, 0 })) return fail("couldn't add the block");
  // The first modulator is there to be modulated, or to have its modulation modulated. The others modulate.
  if (!plugin.editorAddedModulator2(contains(kModulators, type) ? type : "lfo")) return fail("couldn't add a modulator");
  for (auto modulator : kModulators)
    if (!plugin.editorAddedModulator2(modulator)) return fail("couldn't add a modulator");
  plugin.editorConnectedModulation(0, "osc 1", "pan");

  auto target = plugin.getModuleManager().getModule(type + " 1");
  if (!target) return fail("there's no " + type + " 1");
  int failed = 0;
  int tried = 0;
  // Some knobs set either of two parameters, depending on whether they're synced.
  for (float sync : { 1.0f, 0.0f }) {
    bool has_sync = false;
    for (auto& parameter : target->parameters_) {
      if (parameter->name.rfind("sync", 0) != 0) continue;
      parameter->set(sync);
      has_sync = true;
    }
    if (sync == 0.0f && !has_sync) break;
    for (int block = 0; block < kPlayedBlocks; block++) player.playBlock(kChord);

    for (auto& parameter : target->parameters_) {
      if (!parameter->modulatable || parameter->hidden) continue;
      for (int i = 0; i < (int)std::size(kModulators); i++) {
        const auto knob = parameter->name + (has_sync ? sync ? ", synced" : ", not synced" : "") + ", from " + kModulators[i];
        std::cout << knob << std::endl;
        tried++;
        const auto error = modulate(player, i + 1, *target, parameter->name);
        if (!error.empty()) failed = fail(knob + ": " + error);
      }
    }
  }
  if (!tried) failed = fail("it has no knobs to modulate");
  std::cout << kDone << std::endl;
  return failed;
}

int modulatableCheck() {
  const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
  std::vector<std::string> types(std::begin(kBlocks), std::end(kBlocks));
  types.insert(types.end(), std::begin(kModulators), std::end(kModulators));
  types.insert(types.end(), { "column control", "modulation" });

  int failed = 0;
  for (auto& type : types) {
    auto fail = [&](const juce::String& error) {
      std::cout << "modulatable-check: FAIL, " << type << ": " << error << std::endl;
      failed = 1;
    };
    // Each in its own process, so that a crash or a hang doesn't stop the rest.
    juce::ChildProcess child;
    if (!child.start(juce::StringArray { self.getFullPathName(), "modulatable-target", juce::String(type) })) {
      fail("couldn't start");
      continue;
    }
    const auto output = child.readAllProcessOutput();
    const bool finished = child.waitForProcessToFinish(120000);
    auto lines = juce::StringArray::fromLines(output);
    lines.removeEmptyStrings();
    for (auto& line : lines)
      if (line.startsWith("FAIL, ")) fail(line.fromFirstOccurrenceOf("FAIL, ", false, false));
    if (!lines.contains(kDone)) fail("crashed or hung, the output ends with:\n" + lines.joinIntoString("\n", juce::jmax(0, lines.size() - 40)));
    else if (!finished || (child.getExitCode() != 0 && !output.contains("FAIL, "))) fail("exited with an error:\n" + output);
  }
  if (!failed) std::cout << "modulatable-check: ok\n";
  return failed;
}
