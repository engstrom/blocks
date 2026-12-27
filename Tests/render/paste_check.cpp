// Pastes an oscillator that has modulations, and checks that the copy gets the same ones with the same settings.

#include "paste_check.h"
#include "player.h"
#include <algorithm>
#include <iostream>
#include <vector>

namespace {

// The synth catches up with one added or removed block per audio block.
constexpr int kSettleBlocks = 8;

struct Modulation {
  const char* modulator;
  const char* parameter;
  float amount;
  float bipolar;
};

// Neither has the settings a new modulation starts with.
const Modulation kModulations[] = {
  { "lfo", "transpose", 0.25f, 1.0f },
  { "envelope", "level", -0.5f, 1.0f },
};

// Compares both the engine's settings, which the editor shows and presets save, and the stored ones, which the engine gets
// again whenever it makes its modulations again.
std::string wrongSetting(PluginProcessor& plugin, const std::shared_ptr<model::Block>& block) {
  if (plugin.getModuleManager().getConnectionsOfTarget(block).size() != std::size(kModulations)) return "the wrong number of modulations";
  for (int i = 0; i < (int)std::size(kModulations); i++) {
    const auto& expected = kModulations[i];
    auto modulation = plugin.getModuleManager().getConnection(plugin.getModulator2(i)->id, block->name, expected.parameter);
    if (!modulation) return std::string("no modulation of the ") + expected.parameter;
    for (auto [setting, value] : { std::pair { "amount", expected.amount }, std::pair { "bipolar", expected.bipolar } }) {
      auto parameter = modulation->parameter_map_[setting];
      const float engine_value = parameter->value_processor->value();
      if (parameter->value != value || engine_value != value)
        return std::string(expected.parameter) + " modulation's " + setting + " is " + std::to_string(parameter->value) + " stored and "
             + std::to_string(engine_value) + " in the engine instead of " + std::to_string(value);
    }
  }
  return {};
}

// With used_before, the copy gets modulations that another block had before. Returns what went wrong.
std::string paste(bool used_before) {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  auto settle = [&] { for (int i = 0; i < kSettleBlocks; i++) player.playBlock(kChord); };

  auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
  auto other = plugin.editorAddedBlock2("osc", { 0, 1 });
  if (!osc || !other) return "couldn't add a block";
  for (const auto& modulation : kModulations)
    if (!plugin.editorAddedModulator2(modulation.modulator)) return "couldn't add a modulator";
  settle();

  for (int i = 0; i < (int)std::size(kModulations); i++) {
    plugin.editorConnectedModulation(i, osc->name, kModulations[i].parameter);
    if ((int)plugin.getModulations().size() != i + 1) return "couldn't connect a modulation";
    plugin.getModulations()[i]->parameter_map_["amount"]->set(kModulations[i].amount);
    plugin.getModulations()[i]->parameter_map_["bipolar"]->set(kModulations[i].bipolar);
  }

  std::vector<std::shared_ptr<model::Connection>> removed;
  if (used_before) {
    for (int i = 0; i < (int)std::size(kModulations); i++) plugin.editorConnectedModulation(i, other->name, kModulations[i].parameter);
    removed = plugin.getModuleManager().getConnectionsOfTarget(other);
    if (removed.size() != std::size(kModulations)) return "couldn't connect the modulations to remove";
    settle();
    for (const auto& modulation : removed) plugin.editorDisconnectedModulation(modulation->source->id, other->name, modulation->parameter_name_);
  }
  settle();

  const auto pasted = plugin.editorPastedIndices({ *osc }, { 1, 0 });
  if (pasted.size() != 1) return "couldn't paste";
  for (const auto& modulation : plugin.getModuleManager().getConnectionsOfTarget(pasted[0]))
    if ((std::find(removed.begin(), removed.end(), modulation) != removed.end()) != used_before) return "the copy didn't get the modulations this case is about";

  // The engine makes every modulation again when it catches up with the new block.
  for (const char* when : { "right after pasting", "after playing" }) {
    if (auto wrong = wrongSetting(plugin, pasted[0]); !wrong.empty()) return std::string("the copy, ") + when + ": " + wrong;
    if (auto wrong = wrongSetting(plugin, osc); !wrong.empty()) return std::string("the original, ") + when + ": " + wrong;
    settle();
  }
  return player.finite ? "" : "non-finite samples";
}

}

int pasteCheck() {
  int failed = 0;
  for (bool used_before : { true, false }) {
    const auto error = paste(used_before);
    if (error.empty()) continue;
    std::cout << "paste-check: FAIL, modulations that were " << (used_before ? "" : "not ") << "used before: " << error << std::endl;
    failed = 1;
  }
  if (!failed) std::cout << "paste-check: ok\n";
  return failed;
}
