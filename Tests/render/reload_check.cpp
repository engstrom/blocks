// Loads one state after another with the editor open, as a host does for undo or its preset menu, and checks that the
// editor shows the blocks of the last one and no others. Also loads one while a knob is being turned.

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

std::string makeModulatedState() {
  Player player({}, 44100.0);
  player.plugin.editorAddedBlock2("osc", { 0, 0 });
  player.plugin.editorAddedModulator2("lfo");
  player.plugin.editorAddedModulator2("envelope");
  player.plugin.editorConnectedModulation(0, "osc 1", "level");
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

juce::MouseEvent makeMouseEvent(juce::Component& component) {
  const auto now = juce::Time::getCurrentTime();
  const juce::Point<float> position(1.0f, 1.0f);
  return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), position, juce::ModifierKeys::leftButtonModifier,
    juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component, now, position, now, 1, false);
}

void click(juce::Component& component) {
  const auto event = makeMouseEvent(component);
  component.mouseDown(event);
  component.mouseUp(event);
}

BlocksSlider* findKnob(juce::Component& editor, const std::string& type, const std::string& parameter) {
  return findComponent<BlocksSlider>(editor, [&](auto& slider) { return slider.module_id_.type == type && slider.parameter_name_ == parameter; });
}

struct GestureListener: BlocksSlider::Listener {
  void sliderAdjusted(BlocksSlider*, float) override {}
  void sliderGestureChanged(BlocksSlider*, bool started) override { is_held = started; }
  bool is_held = false;
};

void turn(BlocksSlider& slider) {
  auto& knob = slider.juce_slider_;
  knob.setValue(knob.getValue() == knob.getMinimum() ? knob.getMaximum() : knob.getMinimum(), juce::sendNotificationSync);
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

  // The mouse keeps hold of a knob during a load, so the knob can still change afterwards, even if what it belongs to is gone.
  auto turnDuringLoad = [&](const std::string& from, const std::string& to, const std::string& type, const std::string& parameter) {
    const std::string when = "turning the " + type + "'s " + parameter + " knob during a load";
    load(plugin, *editor, from);
    auto osc = findComponent<BlockComponent>(*editor, [](auto& block) { return block.index.column == 0 && block.index.row == 0; });
    if (osc) click(*osc);
    juce::Component::SafePointer<BlocksSlider> knob = findKnob(*editor, type, parameter);
    if (!knob) return check(when, "the editor doesn't have the knob");
    load(plugin, *editor, to);
    if (!knob) return check(when, "the load deleted the knob");
    const auto module = plugin.getModuleManager().getModule(knob->module_id_);
    const float before = module->getParameter(parameter)->value;
    turn(*knob);
    check(when, compare(plugin, *editor));
    if (!plugin.getModuleManager().isInUse(module) && module->getParameter(parameter)->value != before)
      check(when, "it changed what the load removed");
  };

  const auto modulated = makeModulatedState();
  turnDuringLoad(states[0], states[0], "osc", "wave");
  turnDuringLoad(states[0], states[2], "osc", "wave");
  turnDuringLoad(modulated, states[2], "lfo", "wave");
  turnDuringLoad(modulated, states[2], "envelope", "attack");
  turnDuringLoad(modulated, states[2], "modulation", "amount");

  // The new state's modulator takes the row of the one whose knob is held, which gets new knobs.
  load(plugin, *editor, modulated);
  if (juce::Component::SafePointer<BlocksSlider> held = findKnob(*editor, "lfo", "wave")) {
    GestureListener gesture;
    held->addListener(&gesture);
    held->juce_slider_.mouseDown(makeMouseEvent(held->juce_slider_));
    if (!gesture.is_held) check("holding the lfo's wave knob", "its listeners weren't told");
    load(plugin, *editor, modulated);
    if (held) check("holding the lfo's wave knob during a load", "the load kept the knob");
    if (gesture.is_held) check("holding the lfo's wave knob during a load", "its listeners weren't told that it was let go");
  } else {
    check("holding the lfo's wave knob", "the editor doesn't have the knob");
  }
  load(plugin, *editor, states[2]);

  // The next modulation made is the one that the knob belonged to.
  plugin.editorAddedBlock2("osc", { 0, 0 });
  plugin.editorAddedModulator2("lfo");
  plugin.editorConnectedModulation(0, "osc 1", "level");
  const auto connections = plugin.getModulations();
  if (connections.size() != 1) {
    check("making a modulation after the load", "it wasn't made");
  } else if (auto amount = connections[0]->getParameter("amount"); amount->value != amount->default_value) {
    check("making a modulation after the load", "its amount is " + std::to_string(amount->value) + " instead of " + std::to_string(amount->default_value));
  }

  if (!failed) std::cout << "reload-check: ok\n";
  return failed;
}
