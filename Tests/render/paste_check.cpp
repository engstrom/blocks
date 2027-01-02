// Pastes an oscillator that has modulations, and checks that the copy gets the same ones with the same settings,
// including the modulations of their amounts.

#include "paste_check.h"
#include "player.h"
#include <algorithm>
#include <iostream>
#include <vector>

namespace {

// The synth catches up with one added or removed block per audio block.
constexpr int kSettleBlocks = 8;

constexpr int kBlock = -1;
const char* const kModulators[] = { "lfo", "envelope" };

struct Modulation {
  int modulator;
  // Another modulation, by its place in kModulations, or kBlock.
  int target;
  const char* parameter;
  float amount;
  float bipolar;
};

// None has the settings a new modulation starts with.
const Modulation kModulations[] = {
  { 0, kBlock, "transpose", 0.25f, 1.0f },
  { 1, kBlock, "level", -0.5f, 1.0f },
  { 1, 0, "amount", 0.75f, 1.0f },
  { 0, 1, "amount", -0.25f, 1.0f },
  { 0, 2, "amount", 0.125f, 1.0f },
};
constexpr int kCount = (int)std::size(kModulations);

// The block's own modulation number i of kModulations, or null.
std::shared_ptr<model::Connection> find(PluginProcessor& plugin, const std::shared_ptr<model::Block>& block, int i) {
  const auto& modulation = kModulations[i];
  std::shared_ptr<model::Module> target = block;
  if (modulation.target != kBlock) target = find(plugin, block, modulation.target);
  if (!target) return nullptr;
  return plugin.getModuleManager().getConnection(plugin.getModulator2(modulation.modulator)->id, target->name, modulation.parameter);
}

bool connectAll(PluginProcessor& plugin, const std::shared_ptr<model::Block>& block) {
  for (int i = 0; i < kCount; i++) {
    const auto& modulation = kModulations[i];
    const auto target = modulation.target == kBlock ? block->name : find(plugin, block, modulation.target)->name;
    plugin.editorConnectedModulation(modulation.modulator, target, modulation.parameter);
    if (!find(plugin, block, i)) return false;
  }
  return true;
}

// Compares both the engine's settings, which the editor shows and presets save, and the stored ones, which the engine gets
// again whenever it makes its modulations again.
std::string wrongSetting(PluginProcessor& plugin, const std::shared_ptr<model::Block>& block) {
  for (int i = 0; i < kCount; i++) {
    const auto& expected = kModulations[i];
    const auto label = "modulation " + std::to_string(i + 1) + ", of the " + expected.parameter + ",";
    auto modulation = find(plugin, block, i);
    if (!modulation) return label + " is missing";
    for (auto [setting, value] : { std::pair { "amount", expected.amount }, std::pair { "bipolar", expected.bipolar } }) {
      auto parameter = modulation->parameter_map_[setting];
      const float engine_value = parameter->value_processor->value();
      if (parameter->value != value || engine_value != value)
        return label + " has " + setting + " " + std::to_string(parameter->value) + " stored and "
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
  for (auto modulator : kModulators)
    if (!plugin.editorAddedModulator2(modulator)) return "couldn't add a modulator";
  settle();

  if (!connectAll(plugin, osc)) return "couldn't connect a modulation";
  for (int i = 0; i < kCount; i++) {
    auto modulation = find(plugin, osc, i);
    modulation->parameter_map_["amount"]->set(kModulations[i].amount);
    modulation->parameter_map_["bipolar"]->set(kModulations[i].bipolar);
  }

  std::vector<std::shared_ptr<model::Connection>> removed;
  if (used_before) {
    if (!connectAll(plugin, other)) return "couldn't connect the modulations to remove";
    for (int i = 0; i < kCount; i++) removed.push_back(find(plugin, other, i));
    settle();
    // Disconnecting a modulation also disconnects the ones of its amount.
    for (const auto& modulation : plugin.getModuleManager().getConnectionsOfTarget(other))
      plugin.editorDisconnectedModulation(modulation->source->id, other->name, modulation->parameter_name_);
  }
  if (plugin.getModulations().size() != kCount) return "couldn't set up the modulations to copy";
  settle();

  const auto pasted = plugin.editorPastedIndices({ *osc }, { 1, 0 }).blocks;
  if (pasted.size() != 1) return "couldn't paste";
  for (int i = 0; i < kCount; i++) {
    auto modulation = find(plugin, pasted[0], i);
    if (modulation && (std::find(removed.begin(), removed.end(), modulation) != removed.end()) != used_before) return "the copy didn't get the modulations this case is about";
  }

  // The engine makes every modulation again when it catches up with the new block.
  for (const char* when : { "right after pasting", "after playing" }) {
    if (auto wrong = wrongSetting(plugin, pasted[0]); !wrong.empty()) return std::string("the copy, ") + when + ": " + wrong;
    if (auto wrong = wrongSetting(plugin, osc); !wrong.empty()) return std::string("the original, ") + when + ": " + wrong;
    if (plugin.getModulations().size() != 2 * kCount) return std::string("the wrong number of modulations ") + when;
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
