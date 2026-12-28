// Goes over the synth's limits on modulators of each type and on modulations, and checks that what doesn't fit is left out.

#include "limit_check.h"
#include "player.h"
#include "model/ModelConstants.h"
#include "util/json.hpp"
#include <iostream>
#include <iterator>

namespace {

const char* const kParameters[] = { "transpose", "tune", "level", "pan", "wave", "unison detune" };
constexpr int kParametersAtLimit = model::MAX_MODULATIONS / model::MAX_MODULES_PER_TYPE;
static_assert(kParametersAtLimit * model::MAX_MODULES_PER_TYPE == model::MAX_MODULATIONS && kParametersAtLimit < (int)std::size(kParameters));

bool silent(Player& player) {
  player.playBlock(kChord);
  return player.buffer.getMagnitude(0, kBlockSize) < 0.01f;
}

// Returns what went wrong.
std::string addTooMany(const char* type) {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  auto count = [&] { return (int)plugin.getModulators2().size(); };

  if (!plugin.editorAddedBlock2("osc", { 0, 0 })) return "couldn't add a block";
  for (int i = 0; i < model::MAX_MODULES_PER_TYPE; i++)
    if (!plugin.editorAddedModulator2(type)) return "couldn't add number " + std::to_string(i + 1);
  if (silent(player)) return "silent before adding one over the limit";

  if (plugin.editorAddedModulator2(type)) return "added one over the limit";
  if (count() != model::MAX_MODULES_PER_TYPE) return "the one over the limit is in the list";
  if (silent(player)) return "silent after adding one over the limit";

  // One that failed to be added mustn't use up the place of the next.
  plugin.editorRemovedModulator(0);
  if (!plugin.editorAddedModulator2(type)) return "couldn't add one after removing one";
  if (count() != model::MAX_MODULES_PER_TYPE) return "the wrong number after removing one and adding one";
  if (silent(player)) return "silent after removing one and adding one";
  return player.finite ? "" : "non-finite samples";
}

// Adds every LFO and an oscillator, and connects each LFO to the oscillator's first parameters. Returns the oscillator, or
// null if something couldn't be added.
std::shared_ptr<model::Block> addModulatedOsc(PluginProcessor& plugin, int parameters) {
  auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
  for (int lfo = 0; lfo < model::MAX_MODULES_PER_TYPE; lfo++) {
    if (!plugin.editorAddedModulator2("lfo")) return nullptr;
    for (int i = 0; osc && i < parameters; i++) plugin.editorConnectedModulation(lfo, osc->name, kParameters[i]);
  }
  const bool all_connected = (int)plugin.getModulations().size() == parameters * model::MAX_MODULES_PER_TYPE;
  return all_connected ? osc : nullptr;
}

std::string connectTooMany() {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  auto count = [&] { return (int)plugin.getModulations().size(); };

  auto osc = addModulatedOsc(plugin, kParametersAtLimit);
  if (!osc) return "couldn't connect as many as the limit";
  if (silent(player)) return "silent before connecting one over the limit";

  const char* one_more = kParameters[kParametersAtLimit];
  const auto lfo = plugin.getModulator2(0)->id;
  plugin.editorConnectedModulation(0, osc->name, one_more);
  if (count() != model::MAX_MODULATIONS) return "connected one over the limit";
  if (silent(player)) return "silent after connecting one over the limit";

  // The editor connects a modulator while it's dragged over a knob, and disconnects it when it leaves, connected or not.
  plugin.editorDisconnectedModulation(lfo, osc->name, one_more);
  if (count() != model::MAX_MODULATIONS) return "disconnecting the one over the limit removed another";
  if (silent(player)) return "silent after disconnecting the one over the limit";

  plugin.editorDisconnectedModulation(lfo, osc->name, kParameters[0]);
  plugin.editorConnectedModulation(0, osc->name, one_more);
  if (count() != model::MAX_MODULATIONS || !plugin.getModuleManager().getConnection(lfo, osc->name, one_more)) return "couldn't connect one after disconnecting one";
  if (silent(player)) return "silent after disconnecting one and connecting one";
  return player.finite ? "" : "non-finite samples";
}

std::string pasteTooMany() {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;

  // More than half of the limit, so a copy gets some of them, and a second copy none.
  constexpr int kCopied = 3 * model::MAX_MODULES_PER_TYPE;
  static_assert(kCopied < model::MAX_MODULATIONS && 2 * kCopied > model::MAX_MODULATIONS);
  auto osc = addModulatedOsc(plugin, 3);
  if (!osc) return "couldn't connect the modulations to copy";

  int row = 1;
  for (int expected : { model::MAX_MODULATIONS - kCopied, 0 }) {
    const auto pasted = plugin.editorPastedIndices({ *osc }, { 0, row++ });
    if (pasted.size() != 1) return "couldn't paste";
    const int copied = (int)plugin.getModuleManager().getConnectionsOfTarget(pasted[0]).size();
    if (copied != expected) return "the copy has " + std::to_string(copied) + " modulations instead of " + std::to_string(expected);
    if (silent(player)) return "silent after pasting";
  }
  if ((int)plugin.getModuleManager().getConnectionsOfTarget(osc).size() != kCopied) return "pasting changed the original's modulations";
  return player.finite ? "" : "non-finite samples";
}

std::string loadTooMany() {
  juce::MemoryBlock state;
  {
    Player player({}, 44100.0);
    if (!addModulatedOsc(player.plugin, kParametersAtLimit)) return "couldn't connect as many as the limit";
    player.plugin.getStateInformation(state);
  }
  auto preset = nlohmann::json::parse(state.toString().toStdString());
  auto one_more = preset["modulations"].back();
  one_more["parameter"] = kParameters[kParametersAtLimit];
  one_more["number"] = model::MAX_MODULATIONS + 1;
  preset["modulations"].push_back(one_more);

  Player player(preset.dump(), 44100.0);
  const int count = (int)player.plugin.getModulations().size();
  if (count != model::MAX_MODULATIONS) return "loaded " + std::to_string(count) + " modulations";
  if (silent(player)) return "silent";
  return player.finite ? "" : "non-finite samples";
}

}

int limitCheck() {
  int failed = 0;
  for (auto type : { "lfo", "envelope", "random" }) {
    const auto error = addTooMany(type);
    if (error.empty()) continue;
    std::cout << "limit-check: FAIL, " << type << ": " << error << std::endl;
    failed = 1;
  }
  for (auto [name, check] : { std::pair { "connecting modulations", &connectTooMany }, std::pair { "pasting modulations", &pasteTooMany }, std::pair { "loading modulations", &loadTooMany } }) {
    const auto error = check();
    if (error.empty()) continue;
    std::cout << "limit-check: FAIL, " << name << ": " << error << std::endl;
    failed = 1;
  }
  if (!failed) std::cout << "limit-check: ok\n";
  return failed;
}
