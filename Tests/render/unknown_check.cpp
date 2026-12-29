// Loads presets with parameters the synth doesn't have and with modulations of what it can't modulate, as a damaged file or
// one from another version can have, and checks that only those are left out.

#include "unknown_check.h"
#include "player.h"
#include "PluginEditor.h"
#include "model/PresetCoder.h"
#include "util/json.hpp"
#include <functional>
#include <iostream>
#include <vector>

namespace {

using Json = nlohmann::json;

const char* const kUnknown = "no such knob";

Json save(PluginProcessor& plugin) {
  juce::MemoryBlock state;
  plugin.getStateInformation(state);
  return Json::parse(state.toString().toStdString());
}

// Has a module of each kind, all with settings that aren't the defaults. Returns null if something couldn't be added.
Json makePreset() {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
  auto drive = plugin.editorAddedBlock2("drive", { 0, 1 });
  auto lfo = plugin.editorAddedModulator2("lfo");
  auto random = plugin.editorAddedModulator2("random");
  if (!osc || !drive || !lfo || !random) return {};
  osc->parameter_map_["tune"]->set(0.25f);
  drive->parameter_map_["mix"]->set(0.5f);
  lfo->parameter_map_["tempo"]->set(5.0f);
  random->parameter_map_["sync"]->set(0.0f);
  for (auto& column : plugin.getModuleManager().pool.column_controls_) {
    column->parameter_map_["level"]->set(0.5f);
    column->parameter_map_["pan"]->set(0.25f);
  }

  plugin.editorConnectedModulation(0, "osc 1", "pan");
  plugin.editorConnectedModulation(1, "modulation 1", "amount");
  // The editor offers this one as the tempo, and doesn't offer the frequency, which is what gets saved.
  plugin.editorConnectedModulation(0, "random 1", "tempo");
  if (plugin.getModulations().size() != 3 || plugin.getModulations().back()->parameter_name_ != "frequency") return {};
  return save(plugin);
}

void addModulation(Json& preset, const std::string& target, const std::string& parameter) {
  auto modulation = preset["modulations"][0];
  modulation["target"] = target;
  modulation["parameter"] = parameter;
  modulation["number"] = preset["modulations"].size() + 1;
  preset["modulations"].push_back(modulation);
}

// A slider sets the synth to what it shows, but only from the message loop.
bool slidersMatch(const juce::Component& main_component, const Json& loaded) {
  for (auto child : main_component.getChildren()) {
    auto controls = dynamic_cast<ColumnControlsContainer*>(child);
    if (!controls) continue;
    for (int i = 0; i < model::columns; i++) {
      const auto& parameters = loaded["column controls"][i]["parameters"];
      if (!juce::approximatelyEqual((float)controls->level_sliders_[i]->juce_slider_.getValue(), parameters["level"].get<float>())) return false;
      if (!juce::approximatelyEqual((float)controls->pan_sliders_[i]->juce_slider_.getValue(), parameters["pan"].get<float>())) return false;
    }
    return true;
  }
  return false;
}

// Returns what went wrong.
std::string load(const Json& previous, const Json& preset, const Json& expected, bool with_editor) {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  std::unique_ptr<juce::AudioProcessorEditor> editor;
  if (with_editor) editor.reset(plugin.createEditorIfNeeded());
  for (auto json : { &previous, &preset }) {
    const auto state = json->dump();
    plugin.setStateInformation(state.data(), (int)state.size());
    // The plugin does this from the message loop, which doesn't run here.
    if (editor) dynamic_cast<PluginEditor&>(*editor).mainComponent.loadState(*PresetCoder().decode(state));
  }

  const auto loaded = save(plugin);
  if (loaded != expected) return "loaded something else, the differences are " + Json::diff(expected, loaded).dump();
  if (editor && !slidersMatch(dynamic_cast<PluginEditor&>(*editor).mainComponent, loaded)) return "the lanes' sliders don't show what's loaded";
  player.playBlock(kChord);
  if (player.buffer.getMagnitude(0, kBlockSize) < 0.01f) return "silent";
  return player.finite ? "" : "non-finite samples";
}

}

int unknownCheck() {
  const auto preset = makePreset();
  if (preset.is_null()) {
    std::cout << "unknown-check: FAIL, couldn't make the preset" << std::endl;
    return 1;
  }

  struct Case {
    std::string name;
    std::function<void(Json&)> edit;
    std::function<void(Json&)> expect = [](Json&) {};
  };
  std::vector<Case> cases { { "nothing unknown", [](Json&) {} } };
  for (auto list : { "blocks", "modulators", "column controls" })
    cases.push_back({ std::string("unknown parameters in the ") + list, [=](Json& edited) { for (auto& module : edited[list]) module["parameters"][kUnknown] = 0.5f; } });

  // As if the parameter had another name in the version that saved the preset.
  cases.push_back({ "a renamed parameter in the column controls",
    [](Json& edited) { for (auto& column : edited["column controls"]) { column["parameters"].erase("level"); column["parameters"][kUnknown] = 0.5f; } },
    [](Json& expected) { for (auto& column : expected["column controls"]) column["parameters"]["level"] = 1.0f; } });

  const std::pair<const char*, const char*> kCantModulate[] = {
    { "osc 1", kUnknown }, { "lfo 1", kUnknown }, { "column control 1", kUnknown }, { "modulation 1", kUnknown },
    { "drive 1", "type" }, { "lfo 1", "wave" }, { "modulation 1", "bipolar" }
  };
  for (auto [target, parameter] : kCantModulate) {
    cases.push_back({ std::string("a modulation of ") + target + " " + parameter, [=](Json& edited) {
      addModulation(edited, target, parameter);
      addModulation(edited, "modulation " + std::to_string(edited["modulations"].size()), "amount");
    } });
  }

  for (auto source : { "osc 1", "column control 1" }) {
    cases.push_back({ std::string("a modulation by ") + source, [=](Json& edited) {
      addModulation(edited, "osc 1", "tune");
      edited["modulations"].back()["source"] = source;
    } });
  }

  int failed = 0;
  for (auto& [name, edit, expect] : cases) {
    for (bool with_editor : { false, true }) {
      auto edited = preset;
      auto expected = preset;
      edit(edited);
      expect(expected);
      const auto error = load(preset, edited, expected, with_editor);
      if (error.empty()) continue;
      std::cout << "unknown-check: FAIL, " << name << (with_editor ? ", with the editor open" : "") << ": " << error << std::endl;
      failed = 1;
    }
  }
  if (!failed) std::cout << "unknown-check: ok\n";
  return failed;
}
