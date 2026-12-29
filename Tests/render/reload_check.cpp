// Loads one state after another with the editor open, as a host does for undo or its preset menu, and checks that the
// editor shows the blocks of the last one and no others. Also loads one while a knob in the inspector is being turned.

#include "reload_check.h"
#include "player.h"
#include "PluginEditor.h"
#include "model/PresetCoder.h"
#include <algorithm>
#include <iostream>
#include <iterator>
#include <utility>
#include <vector>

namespace {

struct Placed {
  const char* type;
  Index index;
};

std::string makeState(const std::vector<Placed>& blocks) {
  Player player({}, 44100.0);
  for (auto& [type, index] : blocks)
    if (!player.plugin.editorAddedBlock2(type, index)) return {};
  juce::MemoryBlock state;
  player.plugin.getStateInformation(state);
  return state.toString().toStdString();
}

using Positions = std::vector<std::pair<int, int>>;

void findBlocks(const juce::Component& component, Positions& found) {
  if (auto block = dynamic_cast<const BlockComponent*>(&component)) found.emplace_back(block->index.column, block->index.row);
  for (auto child : component.getChildren()) findBlocks(*child, found);
}

std::string describe(const Positions& positions) {
  std::string text;
  for (auto [column, row] : positions) text += " (" + std::to_string(column) + ", " + std::to_string(row) + ")";
  return text.empty() ? " none" : text;
}

template<class T, class Matches>
T* findComponent(juce::Component& component, Matches matches) {
  if (auto found = dynamic_cast<T*>(&component); found && matches(*found)) return found;
  for (auto child : component.getChildren())
    if (auto found = findComponent<T>(*child, matches)) return found;
  return nullptr;
}

void click(juce::Component& component) {
  const auto now = juce::Time::getCurrentTime();
  const juce::Point<float> position(1.0f, 1.0f);
  const juce::MouseEvent event(juce::Desktop::getInstance().getMainMouseSource(), position, juce::ModifierKeys::leftButtonModifier,
    juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component, now, position, now, 1, false);
  component.mouseDown(event);
  component.mouseUp(event);
}

// Returns what went wrong.
std::string compare(PluginProcessor& plugin, const juce::Component& editor) {
  Positions shown, loaded;
  findBlocks(editor, shown);
  for (auto& block : plugin.getBlocks()) loaded.emplace_back(block->index.column, block->index.row);
  std::sort(shown.begin(), shown.end());
  std::sort(loaded.begin(), loaded.end());
  return shown == loaded ? "" : "the editor shows blocks at" + describe(shown) + ", the synth has" + describe(loaded);
}

}

int reloadCheck() {
  const std::string states[] = {
    makeState({ { "osc", { 0, 0 } }, { "filter", { 0, 1 } }, { "drive", { 1, 2 } } }),
    makeState({ { "osc", { 0, 0 } }, { "osc", { 2, 0 } } }),
    makeState({}),
    makeState({ { "osc", { 3, 0 } } })
  };
  if (std::any_of(std::begin(states), std::end(states), [](auto& state) { return state.empty(); })) {
    std::cout << "reload-check: FAIL, couldn't make the states" << std::endl;
    return 1;
  }

  int failed = 0;
  auto load = [](PluginProcessor& plugin, juce::AudioProcessorEditor& editor, const std::string& state) {
    plugin.setStateInformation(state.data(), (int)state.size());
    // The plugin does this from the message loop, which doesn't run here.
    dynamic_cast<PluginEditor&>(editor).mainComponent.loadState(*PresetCoder().decode(state));
  };
  auto check = [&](const std::string& when, const std::string& error) {
    if (error.empty()) return;
    std::cout << "reload-check: FAIL, " << when << ": " << error << std::endl;
    failed = 1;
  };

  Player player(states[0], 44100.0);
  auto& plugin = player.plugin;
  std::unique_ptr<juce::AudioProcessorEditor> editor(plugin.createEditorIfNeeded());
  check("opening the editor", compare(plugin, *editor));
  for (int i = 0; i < (int)std::size(states); i++) {
    load(plugin, *editor, states[i]);
    check("loading state " + std::to_string(i + 1), compare(plugin, *editor));
  }

  // The mouse keeps hold of a knob that a load hides, so the knob can still change afterwards.
  load(plugin, *editor, states[0]);
  auto osc = findComponent<BlockComponent>(*editor, [](auto& block) { return block.index.column == 0 && block.index.row == 0; });
  if (osc) click(*osc);
  auto wave = findComponent<BlocksSlider>(*editor, [](auto& slider) { return slider.module_id_.type == "osc" && slider.parameter_name_ == "wave"; });
  if (wave) {
    load(plugin, *editor, states[0]);
    auto& knob = wave->juce_slider_;
    knob.setValue(knob.getValue() == knob.getMinimum() ? knob.getMaximum() : knob.getMinimum(), juce::sendNotificationSync);
    check("turning a knob during a load", compare(plugin, *editor));
  } else {
    check("turning a knob during a load", "the inspector has no wave knob");
  }

  if (!failed) std::cout << "reload-check: ok\n";
  return failed;
}
