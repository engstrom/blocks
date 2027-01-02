// Pastes an oscillator that has modulations, and checks that the copy gets the same ones with the same settings,
// including the modulations of their amounts, whatever happened to the oscillator after it was copied.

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

bool connectAll(PluginProcessor& plugin, const std::shared_ptr<model::Block>& block, bool with_settings = true) {
  for (int i = 0; i < kCount; i++) {
    const auto& modulation = kModulations[i];
    const auto target = modulation.target == kBlock ? block->name : find(plugin, block, modulation.target)->name;
    plugin.editorConnectedModulation(modulation.modulator, target, modulation.parameter);
    auto connected = find(plugin, block, i);
    if (!connected) return false;
    if (!with_settings) continue;
    connected->parameter_map_["amount"]->set(modulation.amount);
    connected->parameter_map_["bipolar"]->set(modulation.bipolar);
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

  std::vector<std::shared_ptr<model::Connection>> removed;
  if (used_before) {
    if (!connectAll(plugin, other, false)) return "couldn't connect the modulations to remove";
    for (int i = 0; i < kCount; i++) removed.push_back(find(plugin, other, i));
    settle();
    // Disconnecting a modulation also disconnects the ones of its amount.
    for (const auto& modulation : plugin.getModuleManager().getConnectionsOfTarget(other))
      plugin.editorDisconnectedModulation(modulation->source->id, other->name, modulation->parameter_name_);
  }
  if (plugin.getModulations().size() != kCount) return "couldn't set up the modulations to copy";
  settle();

  const auto pasted = plugin.editorPastedBlocks(plugin.editorCopiedBlocks({ osc->index }), { 1, 0 }).blocks;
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

// What happens to an oscillator or its modulators between copying and pasting it.
enum class Change { deleted, name_taken, settings, modulator_deleted, modulator_name_taken };
const std::pair<Change, const char*> kChanges[] = {
  { Change::deleted, "a deleted block" },
  { Change::name_taken, "a deleted block whose name was taken" },
  { Change::settings, "a block whose settings were changed" },
  { Change::modulator_deleted, "a block whose modulator was deleted" },
  { Change::modulator_name_taken, "a block whose modulator was deleted and its name taken" },
};

// Returns what differs from the block that was copied.
std::string pasteChanged(Change change) {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  auto settle = [&] { for (int i = 0; i < kSettleBlocks; i++) player.playBlock(kChord); };
  constexpr float kTranspose = 7.0f;

  auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
  if (!osc) return "couldn't add a block";
  for (auto modulator : kModulators)
    if (!plugin.editorAddedModulator2(modulator)) return "couldn't add a modulator";
  settle();
  if (!connectAll(plugin, osc)) return "couldn't connect a modulation";
  osc->parameter_map_["transpose"]->set(kTranspose);
  settle();

  const auto copied = plugin.editorCopiedBlocks({ osc->index });
  const bool changes_modulator = change == Change::modulator_deleted || change == Change::modulator_name_taken;
  if (change == Change::settings) {
    osc->parameter_map_["transpose"]->set(-5.0f);
    find(plugin, osc, 0)->parameter_map_["amount"]->set(0.0f);
    plugin.editorDisconnectedModulation(plugin.getModulator2(1)->id, osc->name, "level");
  } else if (changes_modulator) {
    const auto name = plugin.getModulator2(0)->name;
    plugin.editorRemovedModulator(0);
    if (change == Change::modulator_name_taken) {
      auto other = plugin.editorAddedModulator2(kModulators[0]);
      if (!other || other->name != name) return "the new modulator didn't get the name";
    }
  } else {
    const auto name = osc->name;
    plugin.editorRemovedBlock(osc->index);
    settle();
    if (change == Change::name_taken) {
      auto other = plugin.editorAddedBlock2("osc", { 0, 1 });
      if (!other || other->name != name) return "the new block didn't get the name";
      other->parameter_map_["transpose"]->set(-5.0f);
    }
  }
  settle();

  const auto [pasted, is_complete] = plugin.editorPastedBlocks(copied, { 1, 0 });
  if (pasted.size() != 1) return "couldn't paste";
  if (is_complete == changes_modulator) return is_complete ? "nothing says that a modulation is missing" : "it says that something is missing";
  settle();
  const float transpose = pasted[0]->parameter_map_["transpose"]->value_processor->value();
  if (transpose != kTranspose) return "transpose is " + std::to_string(transpose) + " instead of " + std::to_string(kTranspose);
  if (changes_modulator) {
    // Only the envelope's modulation of the level is left. The ones of its amount and of the transpose were the LFO's.
    const auto modulations = plugin.getModuleManager().getConnectionsOfTarget(pasted[0]);
    if (modulations.size() != 1 || modulations[0]->parameter_name_ != "level") return "it doesn't have just the modulation whose modulator is left";
    if (!plugin.getModuleManager().getConnectionsOfTarget(modulations[0]).empty()) return "the modulation that is left has one of a deleted modulator";
    if (modulations[0]->parameter_map_["amount"]->value != kModulations[1].amount) return "the modulation that is left has the wrong amount";
  } else if (auto wrong = wrongSetting(plugin, pasted[0]); !wrong.empty()) {
    return wrong;
  }
  return player.finite ? "" : "non-finite samples";
}

}

int pasteCheck() {
  int failed = 0;
  for (auto [change, name] : kChanges) {
    const auto error = pasteChanged(change);
    if (error.empty()) continue;
    std::cout << "paste-check: FAIL, " << name << ": " << error << std::endl;
    failed = 1;
  }
  for (bool used_before : { true, false }) {
    const auto error = paste(used_before);
    if (error.empty()) continue;
    std::cout << "paste-check: FAIL, modulations that were " << (used_before ? "" : "not ") << "used before: " << error << std::endl;
    failed = 1;
  }
  if (!failed) std::cout << "paste-check: ok\n";
  return failed;
}
