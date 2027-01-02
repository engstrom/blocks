// Goes over the synth's limits on blocks and modulators of each type and on modulations, and off its grid, and checks that
// what doesn't fit is left out. Also checks the colors of modulators, which there are fewer of than modulators.

#include "limit_check.h"
#include "player.h"
#include "PluginEditor.h"
#include "model/ModelConstants.h"
#include "model/PresetCoder.h"
#include "util/json.hpp"
#include <algorithm>
#include <iostream>
#include <iterator>
#include <set>
#include <vector>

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
  if (plugin.editorConnectedModulation(0, osc->name, one_more)) return "it says that it connected one over the limit";
  if (count() != model::MAX_MODULATIONS) return "connected one over the limit";
  if (silent(player)) return "silent after connecting one over the limit";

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
    const auto [pasted, is_complete] = plugin.editorPastedBlocks(plugin.editorCopiedBlocks({ osc->index }), { 0, row++ });
    if (pasted.size() != 1) return "couldn't paste";
    const int copied = (int)plugin.getModuleManager().getConnectionsOfTarget(pasted[0]).size();
    if (is_complete) return "nothing says that the copy doesn't have every modulation";
    if (copied != expected) return "the copy has " + std::to_string(copied) + " modulations instead of " + std::to_string(expected);
    if (silent(player)) return "silent after pasting";
  }
  if ((int)plugin.getModuleManager().getConnectionsOfTarget(osc).size() != kCopied) return "pasting changed the original's modulations";
  return player.finite ? "" : "non-finite samples";
}

// When there's only room for the blocks' own modulations, the copies get those and not the ones of their amounts.
std::string pasteTooManyOfAmounts() {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;

  constexpr int kOfOsc = model::MAX_MODULES_PER_TYPE;
  constexpr int kOfFilter = 2;
  constexpr int kOwn = kOfOsc + kOfFilter;
  auto osc = addModulatedOsc(plugin, 1);
  auto filter = plugin.editorAddedBlock2("filter", { 0, 1 });
  if (!osc || !filter) return "couldn't connect the modulations to copy";
  const auto of_osc = plugin.getModulations();
  for (int i = 0; i < kOfFilter; i++) plugin.editorConnectedModulation(i, filter->name, "cutoff");

  constexpr int kOfAmounts = model::MAX_MODULATIONS - 2 * kOwn;
  static_assert(kOfAmounts > 0 && kOfAmounts <= kOfOsc * model::MAX_MODULES_PER_TYPE);
  for (int i = 0; i < kOfAmounts; i++) plugin.editorConnectedModulation(i / kOfOsc, of_osc[i % kOfOsc]->name, "amount");
  if ((int)plugin.getModulations().size() != kOwn + kOfAmounts) return "couldn't connect the modulations of amounts";

  const auto pasted = plugin.editorPastedBlocks(plugin.editorCopiedBlocks({ osc->index, filter->index }), { 1, 0 }).blocks;
  if (pasted.size() != 2) return "couldn't paste";
  for (auto [block, expected] : { std::pair { pasted[0], kOfOsc }, std::pair { pasted[1], kOfFilter } }) {
    const int copied = (int)plugin.getModuleManager().getConnectionsOfTarget(block).size();
    if (copied != expected) return block->name + " has " + std::to_string(copied) + " modulations of its own instead of " + std::to_string(expected);
  }
  if ((int)plugin.getModulations().size() != model::MAX_MODULATIONS) return "the wrong number of modulations after pasting";
  if (silent(player)) return "silent after pasting";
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

// One that holds any value in its range, unlike those that choose from a list.
std::shared_ptr<vital::ValueDetails> firstModulatable(const model::Module& module) {
  for (auto& parameter : module.parameters_)
    if (parameter->modulatable && parameter->value_scale != ValueScale::kIndexed) return parameter;
  return nullptr;
}

std::vector<std::shared_ptr<model::Module>> modulesOf(PluginProcessor& plugin, const std::string& type, bool blocks) {
  std::vector<std::shared_ptr<model::Module>> modules;
  if (blocks) {
    for (auto& block : plugin.getModuleManager().getBlocks())
      if (block->id.type == type) modules.push_back(block);
  } else {
    for (auto& modulator : plugin.getModulators2())
      if (modulator->id.type == type) modules.push_back(modulator);
  }
  return modules;
}

int countBlockComponents(const juce::Component& component) {
  int count = dynamic_cast<const BlockComponent*>(&component) ? 1 : 0;
  for (auto child : component.getChildren()) count += countBlockComponents(*child);
  return count;
}

// Loads a preset with one block or modulator over the limit, each with a modulation. Each has a setting of its own, and its
// modulation the same amount, to tell which one a modulation ends up on. The one over the limit has a number the synth
// doesn't, so if it's listed first, it takes the place of another, and the rest have to move.
std::string loadTooManyModules(const std::string& type, bool blocks, bool extra_first, bool with_editor) {
  constexpr int kLimit = model::MAX_MODULES_PER_TYPE;
  auto setting = [](int i) { return 0.05f * (i + 1); };
  nlohmann::json preset;
  std::string parameter;
  {
    Player player({}, 44100.0);
    auto& plugin = player.plugin;
    auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
    if (!osc) return "couldn't add a block";
    if (blocks) {
      if (!plugin.editorAddedModulator2("lfo")) return "couldn't add a modulator";
      for (int slot = 0; (int)modulesOf(plugin, type, true).size() < kLimit; slot++)
        if (!plugin.editorAddedBlock2(type, { 1 + slot % 4, slot / 4 })) return "couldn't add as many as the limit";
    } else {
      for (int i = 0; i < kLimit; i++)
        if (!plugin.editorAddedModulator2(type)) return "couldn't add as many as the limit";
    }

    const auto modules = modulesOf(plugin, type, blocks);
    parameter = firstModulatable(*modules[0])->name;
    for (int i = 0; i < kLimit; i++)
      plugin.editorConnectedModulation(blocks ? 0 : i, blocks ? modules[i]->name : osc->name, blocks ? parameter : "pan");
    if ((int)plugin.getModulations().size() != kLimit) return "couldn't connect the modulations";

    juce::MemoryBlock state;
    plugin.getStateInformation(state);
    preset = nlohmann::json::parse(state.toString().toStdString());
  }

  std::vector<nlohmann::json> modules;
  std::vector<nlohmann::json> others;
  for (auto& module : preset[blocks ? "blocks" : "modulators"])
    (module["name"].get<std::string>().rfind(type + " ", 0) == 0 ? modules : others).push_back(module);
  auto extra = modules.back();
  extra["name"] = type + " " + std::to_string(kLimit + 1);
  if (blocks) extra["index"] = { model::columns - 1, model::rows - 1 };
  modules.insert(extra_first ? modules.begin() : modules.end(), extra);

  const auto modulation = preset["modulations"].back();
  preset["modulations"] = nlohmann::json::array();
  for (int i = 0; i < (int)modules.size(); i++) {
    modules[i]["parameters"][parameter] = setting(i);
    auto own = modulation;
    own[blocks ? "target" : "source"] = modules[i]["name"];
    own["amount"] = setting(i);
    own["number"] = i + 1;
    preset["modulations"].push_back(own);
  }
  others.insert(others.end(), modules.begin(), modules.end());
  preset[blocks ? "blocks" : "modulators"] = others;

  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  std::unique_ptr<juce::AudioProcessorEditor> editor;
  if (with_editor) editor.reset(plugin.createEditorIfNeeded());
  const auto state = preset.dump();
  plugin.setStateInformation(state.data(), (int)state.size());
  // The plugin does this from the message loop, which doesn't run here.
  if (editor) dynamic_cast<PluginEditor&>(*editor).mainComponent.loadState(*PresetCoder().decode(state));

  const auto loaded = modulesOf(plugin, type, blocks);
  if ((int)loaded.size() != kLimit) return "loaded " + std::to_string(loaded.size());
  for (int i = 0; i < kLimit; i++)
    if (std::abs(firstModulatable(*loaded[i])->value_processor->value() - setting(i)) > 1e-4f) return "number " + std::to_string(i + 1) + " has the wrong settings";

  const auto modulations = plugin.getModulations();
  if ((int)modulations.size() != kLimit) return "loaded " + std::to_string(modulations.size()) + " modulations";
  for (int i = 0; i < kLimit; i++) {
    const auto& end = blocks ? modulations[i]->target : modulations[i]->source;
    if (end != loaded[i]) return "modulation " + std::to_string(i + 1) + " is on " + end->name + " instead of " + loaded[i]->name;
    if (std::abs(modulations[i]->parameter_map_["amount"]->value - setting(i)) > 1e-4f) return "modulation " + std::to_string(i + 1) + " has the wrong amount";
  }
  if (editor) {
    const int shown = countBlockComponents(*editor);
    const int expected = (int)plugin.getModuleManager().getBlocks().size();
    if (shown != expected) return "the editor shows " + std::to_string(shown) + " blocks instead of " + std::to_string(expected);
  }
  if (silent(player)) return "silent";
  return player.finite ? "" : "non-finite samples";
}

// Loads a preset with a block past each edge of the grid, and two in the same place.
std::string loadMisplaced() {
  nlohmann::json preset;
  {
    Player player({}, 44100.0);
    if (!player.plugin.editorAddedBlock2("osc", { 0, 0 })) return "couldn't add a block";
    juce::MemoryBlock state;
    player.plugin.getStateInformation(state);
    preset = nlohmann::json::parse(state.toString().toStdString());
  }
  auto block = preset["blocks"].back();
  int number = 2;
  for (auto [column, row] : { std::pair { -1, 0 }, std::pair { 0, -1 }, std::pair { model::columns, 0 }, std::pair { 0, model::rows }, std::pair { 0, 0 } }) {
    block["name"] = "osc " + std::to_string(number++);
    block["index"] = { column, row };
    preset["blocks"].push_back(block);
  }

  Player player(preset.dump(), 44100.0);
  const int count = (int)player.plugin.getModuleManager().getBlocks().size();
  if (count != 1) return "loaded " + std::to_string(count) + " blocks instead of 1";
  if (silent(player)) return "silent";
  return player.finite ? "" : "non-finite samples";
}

// Loads a preset with modulations of a block, of the amount of that modulation and of a column, in the order they were made
// and in reverse, and with one of a block that isn't there and one of that one's amount.
std::string loadModulations(bool reverse) {
  nlohmann::json preset;
  {
    Player player({}, 44100.0);
    auto& plugin = player.plugin;
    if (!plugin.editorAddedBlock2("osc", { 0, 0 })) return "couldn't add a block";
    for (int i = 0; i < 2; i++)
      if (!plugin.editorAddedModulator2("lfo")) return "couldn't add a modulator";
    plugin.editorConnectedModulation(0, "osc 1", "transpose");
    juce::MemoryBlock state;
    plugin.getStateInformation(state);
    preset = nlohmann::json::parse(state.toString().toStdString());
  }
  if (preset["modulations"].size() != 1) return "couldn't connect a modulation";

  const auto modulation = preset["modulations"].back();
  auto number = [&](int made) { return reverse ? 6 - made : made; };
  auto name = [&](int made) { return "modulation " + std::to_string(number(made)); };
  const std::vector<std::pair<std::string, std::string>> targets { { "osc 1", "transpose" }, { name(1), "amount" }, { "column control 1", "level" }, { "osc 2", "transpose" }, { name(4), "amount" } };
  std::vector<nlohmann::json> modulations;
  for (int i = 0; i < (int)targets.size(); i++) {
    auto made = modulation;
    made["source"] = i == 1 ? "lfo 2" : "lfo 1";
    made["target"] = targets[i].first;
    made["parameter"] = targets[i].second;
    made["number"] = number(i + 1);
    modulations.push_back(made);
  }
  if (reverse) std::reverse(modulations.begin(), modulations.end());
  preset["modulations"] = modulations;

  Player player(preset.dump(), 44100.0);
  std::vector<std::string> loaded;
  for (auto& connection : player.plugin.getModulations()) loaded.push_back(connection->target->name);
  std::vector<std::string> expected { targets[0].first, targets[1].first, targets[2].first };
  if (reverse) std::reverse(expected.begin(), expected.end());
  if (loaded != expected) {
    std::string list;
    for (auto& target : loaded) list += " [" + target + "]";
    return "loaded modulations of" + list;
  }
  if (silent(player)) return "silent";
  return player.finite ? "" : "non-finite samples";
}

std::string colorsOf(PluginProcessor& plugin, std::vector<int>& ids) {
  ids.clear();
  for (auto& modulator : plugin.getModulators2()) {
    if (!modulator->colour.colour.isOpaque()) return modulator->name + " is transparent";
    ids.push_back(modulator->colour.id);
  }
  return "";
}

int countDifferent(const std::vector<int>& ids) { return (int)std::set<int>(ids.begin(), ids.end()).size(); }

// Adds every modulator, and loads them in another plugin. Modulators only share a color when there are more of them than
// colors, whether the others were added or loaded.
std::string shareColors() {
  constexpr int kColors = ColourPool::kSize;
  constexpr int kModulators = 3 * model::MAX_MODULES_PER_TYPE;
  static_assert(kColors < kModulators);
  auto add = [](PluginProcessor& plugin, int count) {
    for (int i = 0; i < count; i++) {
      bool added = false;
      for (auto type : { "lfo", "envelope", "random" }) added = added || plugin.editorAddedModulator2(type);
      if (!added) return false;
    }
    return true;
  };
  auto clear = [](PluginProcessor& plugin) {
    while (!plugin.getModulators2().empty()) plugin.editorRemovedModulator(0);
  };
  auto load = [](PluginProcessor& plugin, const std::string& state) { plugin.setStateInformation(state.data(), (int)state.size()); };
  auto save = [](PluginProcessor& plugin) {
    juce::MemoryBlock state;
    plugin.getStateInformation(state);
    return state.toString().toStdString();
  };

  Player player({}, 44100.0);
  std::vector<int> added;
  if (!add(player.plugin, kColors - 1)) return "couldn't add as many as there are colors, less one";
  const auto one_left = save(player.plugin);
  if (!add(player.plugin, kModulators - kColors + 1)) return "couldn't add every modulator";
  if (auto error = colorsOf(player.plugin, added); !error.empty()) return error;
  if (countDifferent({ added.begin(), added.begin() + kColors }) != kColors) return "some of the first share a color";
  const auto every = save(player.plugin);

  Player other({}, 44100.0);
  std::vector<int> loaded;
  load(other.plugin, every);
  if (auto error = colorsOf(other.plugin, loaded); !error.empty()) return "loaded, " + error;
  if (loaded != added) return "loaded with other colors";

  // Twice, because a color that went back more often than it was taken would come up again before the others.
  for (int i = 0; i < 2; i++) {
    clear(other.plugin);
    if (!add(other.plugin, kColors)) return "couldn't add any after removing them all";
    if (auto error = colorsOf(other.plugin, loaded); !error.empty()) return "after removing them all, " + error;
    if (countDifferent(loaded) != kColors) return "some share a color after removing them all";
  }

  // Several times, because one that could get any color would sometimes get the only free one.
  for (int i = 0; i < 5; i++) {
    load(other.plugin, one_left);
    if (!add(other.plugin, 1)) return "couldn't add one after loading";
    if (auto error = colorsOf(other.plugin, loaded); !error.empty()) return "added after loading, " + error;
    if (countDifferent(loaded) != kColors) return "one added after loading shares a color";
  }

  auto unknown = nlohmann::json::parse(one_left);
  unknown["modulators"][0]["color"] = kColors;
  unknown["modulators"][1]["color"] = -2;
  load(other.plugin, unknown.dump());
  if (auto error = colorsOf(other.plugin, loaded); !error.empty()) return "loaded with a color that doesn't exist, " + error;
  return "";
}

// Loads a preset with settings for columns that aren't there, with the editor open.
std::string loadMisplacedColumns() {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  if (!plugin.editorAddedBlock2("osc", { 0, 0 })) return "couldn't add a block";
  std::unique_ptr<juce::AudioProcessorEditor> editor(plugin.createEditorIfNeeded());
  juce::MemoryBlock saved;
  plugin.getStateInformation(saved);
  auto preset = nlohmann::json::parse(saved.toString().toStdString());
  auto column = preset["column controls"].back();
  for (int number : { 0, model::columns + 1, 500 }) {
    column["name"] = "column control " + std::to_string(number);
    preset["column controls"].push_back(column);
  }
  const auto state = preset.dump();
  plugin.setStateInformation(state.data(), (int)state.size());
  dynamic_cast<PluginEditor&>(*editor).mainComponent.loadState(*PresetCoder().decode(state));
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
  for (auto [name, check] : { std::pair { "connecting modulations", &connectTooMany }, std::pair { "pasting modulations", &pasteTooMany }, std::pair { "pasting modulations of amounts", &pasteTooManyOfAmounts }, std::pair { "loading modulations", &loadTooMany }, std::pair { "loading misplaced blocks", &loadMisplaced }, std::pair { "loading misplaced columns", &loadMisplacedColumns }, std::pair { "colors of modulators", &shareColors } }) {
    const auto error = check();
    if (error.empty()) continue;
    std::cout << "limit-check: FAIL, " << name << ": " << error << std::endl;
    failed = 1;
  }
  for (bool reverse : { false, true }) {
    const auto error = loadModulations(reverse);
    if (error.empty()) continue;
    std::cout << "limit-check: FAIL, loading modulations of all kinds" << (reverse ? ", in reverse" : "") << ": " << error << std::endl;
    failed = 1;
  }
  auto check_loading = [&](const std::string& type, bool blocks) {
    for (bool extra_first : { false, true }) {
      for (bool with_editor : { false, true }) {
        const auto error = loadTooManyModules(type, blocks, extra_first, with_editor);
        if (error.empty()) continue;
        std::cout << "limit-check: FAIL, loading 9 of " << type << (extra_first ? ", the extra one first" : "") << (with_editor ? ", with the editor open" : "") << ": " << error << std::endl;
        failed = 1;
      }
    }
  };
  for (auto type : { "osc", "filter", "reverb", "delay", "drive", "chorus", "flanger", "phaser", "noise" }) check_loading(type, true);
  for (auto type : { "lfo", "envelope", "random" }) check_loading(type, false);
  if (!failed) std::cout << "limit-check: ok\n";
  return failed;
}
