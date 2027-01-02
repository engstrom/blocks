// Loads one state after another with the editor open, as a host does for undo or its preset menu, and checks that the
// editor shows the blocks of the last one and no others. Also loads one while the mouse holds a knob, a block or a row of
// a list, while a menu is open, or just before the new preset button is pressed. Also checks the preset's name, what
// the preset arrows choose, saving a preset, loads before playback is prepared, and dragging a modulator over a knob that it
// already modulates, and the message about something that there was no room to add.

#include "reload_check.h"
#include "player.h"
#include "PluginEditor.h"
#include "gui/ModulatorComponent.h"
#include "gui/ConnectionComponent.h"
#include "gui/ModulatorsSideMenu.h"
#include "gui/LimitMessage.h"
#include "model/ModelConstants.h"
#include "vital/synth_strings.h"
#include <algorithm>
#include <functional>
#include <iostream>
#include <iterator>
#include <tuple>
#include <utility>
#include <vector>

namespace {

struct Placed {
  const char* type;
  Index index;
};

std::string getState(PluginProcessor& plugin) {
  juce::MemoryBlock state;
  plugin.getStateInformation(state);
  return state.toString().toStdString();
}

std::string makeState(const std::vector<Placed>& blocks) {
  Player player({}, 44100.0);
  for (auto& [type, index] : blocks)
    if (!player.plugin.editorAddedBlock2(type, index)) return {};
  return getState(player.plugin);
}

std::string makeModulatedState(const std::string& target, const std::string& parameter) {
  Player player({}, 44100.0);
  player.plugin.editorAddedBlock2("osc", { 0, 0 });
  player.plugin.editorAddedModulator2("lfo");
  player.plugin.editorAddedModulator2("envelope");
  player.plugin.editorConnectedModulation(0, target, parameter);
  return getState(player.plugin);
}

std::string makeNamedState(int preset = 0) {
  Player player({}, 44100.0);
  player.plugin.editorChangedPreset(preset);
  return getState(player.plugin);
}

// More rows in each list than the editor has room for.
std::string makeLongState() {
  Player player({}, 44100.0);
  player.plugin.editorAddedBlock2("osc", { 0, 0 });
  for (int i = 0; i < 16; i++) {
    player.plugin.editorAddedModulator2(i % 2 ? "envelope" : "lfo");
    player.plugin.editorConnectedModulation(i, "osc 1", "level");
  }
  return getState(player.plugin);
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

// No message loop runs here, so nothing else would call the timers that animations use.
void finishAnimations() {
  const auto end = juce::Time::getMillisecondCounter() + 500;
  while (juce::Time::getMillisecondCounter() < end) {
    juce::Thread::sleep(10);
    juce::Timer::callPendingTimersSynchronously();
  }
}

juce::MouseEvent makeDragEvent(juce::Component& component, juce::Point<float> from, juce::Point<float> to, juce::ModifierKeys button = juce::ModifierKeys::leftButtonModifier) {
  const auto now = juce::Time::getCurrentTime();
  return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), to, button,
    juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component, now, from, now, 1, false);
}

juce::MouseEvent makeMouseEvent(juce::Component& component, juce::Point<float> position = { 1.0f, 1.0f }) {
  return makeDragEvent(component, position, position);
}

void click(juce::Component& component) {
  const auto event = makeMouseEvent(component);
  component.mouseDown(event);
  component.mouseUp(event);
}

BlocksSlider* findKnob(juce::Component& editor, const std::string& type, const std::string& parameter) {
  return findComponent<BlocksSlider>(editor, [&](auto& slider) { return slider.module_id_.type == type && slider.parameter_name_ == parameter; });
}

// What the mouse holds while it drags a modulator.
juce::Component* findHandle(juce::Component& editor, const std::string& type) {
  auto row = findComponent<ModulatorComponent>(editor, [&](auto& modulator) { return modulator.model_id_.type == type; });
  if (!row) return nullptr;
  return findComponent<juce::Component>(*row, [](auto& component) { return component.getName() == ModulatorComponent::dragComponentIdentifier; });
}

// The row listens to its handle's mouse events.
ModulatorComponent& getRow(juce::Component& handle) { return *handle.findParentComponentOfClass<ModulatorComponent>(); }

void dragOver(juce::Component& handle, juce::Component& target) {
  const auto position = handle.getLocalPoint(&target, target.getLocalBounds().getCentre());
  getRow(handle).mouseDrag(makeMouseEvent(handle, position.toFloat()));
}

BlockComponent* findBlock(juce::Component& editor, Index index) {
  return findComponent<BlockComponent>(editor, [&](auto& block) { return block.index == index; });
}

BlockGridComponent& getGrid(juce::Component& editor) { return *findComponent<BlockGridComponent>(editor, [](auto&) { return true; }); }

juce::Point<float> getCentre(BlockGridComponent& grid, Index index) {
  return (grid.pointForIndex(index) + grid.getModuleBounds().getCentre()).toFloat();
}

// Takes a component because a block's mouse functions aren't public.
void dragBlock(juce::Component& block, juce::Point<int> distance) {
  const juce::Point<float> start(1.0f, 1.0f);
  block.mouseDrag(makeDragEvent(block, start, start + distance.toFloat()));
}

juce::Point<int> getDistance(BlockGridComponent& grid, Index from, Index to) { return grid.pointForIndex(to) - grid.pointForIndex(from); }

void rightClick(juce::Component& block) {
  block.mouseUp(makeDragEvent(block, { 1.0f, 1.0f }, { 1.0f, 1.0f }, juce::ModifierKeys::rightButtonModifier));
}

// A click on the grid only counts inside a window, and a real one needs a display.
struct FakePeer: juce::ComponentPeer {
  explicit FakePeer(juce::Component& component): ComponentPeer(component, 0) {}
  void* getNativeHandle() const override { return nullptr; }
  void setVisible(bool) override {}
  void setTitle(const juce::String&) override {}
  void setBounds(const juce::Rectangle<int>&, bool) override {}
  juce::Rectangle<int> getBounds() const override { return component.getLocalBounds(); }
  juce::Point<float> localToGlobal(juce::Point<float> position) override { return position; }
  juce::Point<float> globalToLocal(juce::Point<float> position) override { return position; }
  void setMinimised(bool) override {}
  bool isMinimised() const override { return false; }
  bool isShowing() const override { return true; }
  void setFullScreen(bool) override {}
  bool isFullScreen() const override { return false; }
  void setIcon(const juce::Image&) override {}
  bool contains(juce::Point<int> position, bool) const override { return component.getLocalBounds().contains(position); }
  OptionalBorderSize getFrameSizeIfPresent() const override { return {}; }
  juce::BorderSize<int> getFrameSize() const override { return {}; }
  bool setAlwaysOnTop(bool) override { return true; }
  void toFront(bool) override {}
  void toBehind(ComponentPeer*) override {}
  bool isFocused() const override { return false; }
  void grabFocus() override {}
  void repaint(const juce::Rectangle<int>&) override {}
  void performAnyPendingRepaintsNow() override {}
  void setAlpha(float) override {}
  juce::StringArray getAvailableRenderingEngines() override { return {}; }
  void textInputRequired(juce::Point<int>, juce::TextInputTarget&) override {}
};

struct FakeWindow: juce::Component {
  explicit FakeWindow(juce::Component& content) {
    setSize(content.getWidth(), content.getHeight());
    addAndMakeVisible(content);
    addToDesktop(0);
  }
  juce::ComponentPeer* createNewPeer(int, void*) override { return new FakePeer(*this); }
};

struct GestureListener: BlocksSlider::Listener {
  void sliderAdjusted(BlocksSlider*, float) override {}
  void sliderGestureChanged(BlocksSlider*, bool started) override { is_held = started; }
  bool is_held = false;
};

void turn(BlocksSlider& slider) {
  auto& knob = slider.juce_slider_;
  knob.setValue(knob.getValue() == knob.getMinimum() ? knob.getMaximum() : knob.getMinimum(), juce::sendNotificationSync);
}

juce::String getShownName(juce::Component& editor) {
  return findComponent<UILayer>(editor, [](auto&) { return true; })->preset_button_.content.label.getText();
}

// The plugin does this from the message loop, which doesn't run here. It inherits AsyncUpdater privately, which only a C cast ignores.
void reloadEditor(PluginProcessor& plugin) { ((juce::AsyncUpdater&)plugin).handleUpdateNowIfNeeded(); }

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
  auto load = [](PluginProcessor& plugin, const std::string& state) {
    plugin.setStateInformation(state.data(), (int)state.size());
    reloadEditor(plugin);
  };
  auto check = [&](const std::string& when, const std::string& error) {
    if (error.empty()) return;
    std::cout << "reload-check: FAIL, " << when << ": " << error << std::endl;
    failed = 1;
  };

  auto checkName = [&](const std::string& when, juce::Component& editor, const juce::String& expected) {
    const auto shown = getShownName(editor);
    if (shown != expected) check(when, "the preset's name is \"" + shown.toStdString() + "\" instead of \"" + expected.toStdString() + "\"");
  };

  Player player(states[0], 44100.0);
  auto& plugin = player.plugin;
  std::unique_ptr<juce::AudioProcessorEditor> editor(plugin.createEditorIfNeeded());
  check("opening the editor", compare(plugin, *editor));
  for (int i = 0; i < (int)std::size(states); i++) {
    load(plugin, states[i]);
    check("loading state " + std::to_string(i + 1), compare(plugin, *editor));
  }

  // The mouse keeps hold of a knob during a load, so the knob can still change afterwards, even if what it belongs to is
  // gone. Also turns it before the editor has caught up with the synth, because a host's load only queues that.
  auto turnDuringLoad = [&](const std::string& from, const std::string& to, const std::string& type, const std::string& parameter) {
    for (bool editor_is_reloaded : { false, true }) {
      const std::string when = "turning the " + type + "'s " + parameter + " knob" + (editor_is_reloaded ? " after a load" : " before the editor shows a load");
      load(plugin, from);
      auto osc = findComponent<BlockComponent>(*editor, [](auto& block) { return block.index.column == 0 && block.index.row == 0; });
      if (osc) click(*osc);
      juce::Component::SafePointer<BlocksSlider> knob = findKnob(*editor, type, parameter);
      if (!knob) return check(when, "the editor doesn't have the knob");
      plugin.setStateInformation(to.data(), (int)to.size());
      const auto loaded = getState(plugin);
      if (editor_is_reloaded) reloadEditor(plugin);
      // A load deletes the rows of the lists along with their knobs, and then the mouse holds nothing.
      if (!knob && type == "osc") check(when, "the load deleted the knob");
      if (knob) {
        const auto module = plugin.getModuleManager().getModule(knob->module_id_);
        const float before = module->getParameter(parameter)->value;
        turn(*knob);
        if (!plugin.getModuleManager().isInUse(module) && module->getParameter(parameter)->value != before)
          check(when, "it changed what the load removed");
      }
      if (!editor_is_reloaded && getState(plugin) != loaded) check(when, "it changed the state that was loaded");
      reloadEditor(plugin);
      check(when, compare(plugin, *editor));
    }
  };

  const auto modulated = makeModulatedState("osc 1", "level");
  turnDuringLoad(states[0], states[0], "osc", "wave");
  turnDuringLoad(states[0], states[2], "osc", "wave");
  turnDuringLoad(modulated, modulated, "lfo", "wave");
  turnDuringLoad(modulated, modulated, "modulation", "amount");
  turnDuringLoad(modulated, states[2], "lfo", "wave");
  turnDuringLoad(modulated, states[2], "envelope", "attack");
  turnDuringLoad(modulated, states[2], "modulation", "amount");

  const auto long_state = makeLongState();
  load(plugin, long_state);
  for (bool is_modulators : { false, true }) {
    const std::string when = is_modulators ? "loading a state with the modulators scrolled" : "loading a state with the modulations scrolled";
    auto menu = findComponent<SideMenu>(*editor, [&](auto& menu) { return (dynamic_cast<ModulatorsSideMenu*>(&menu) != nullptr) == is_modulators; });
    if (!menu) {
      check(when, "the editor doesn't have the list");
      continue;
    }
    auto viewport = menu->listBox.getViewport();
    viewport->setViewPosition(0, 100);
    if (viewport->getViewPositionY() != 100) check(when, "the list didn't scroll");
    load(plugin, long_state);
    if (viewport->getViewPositionY() != 100) check(when, "the list moved to " + std::to_string(viewport->getViewPositionY()) + " from 100");
  }

  // The new state's modulator takes the row of the one whose knob is held, which gets new knobs.
  load(plugin, modulated);
  if (juce::Component::SafePointer<BlocksSlider> held = findKnob(*editor, "lfo", "wave")) {
    GestureListener gesture;
    held->addListener(&gesture);
    held->juce_slider_.mouseDown(makeMouseEvent(held->juce_slider_));
    if (!gesture.is_held) check("holding the lfo's wave knob", "its listeners weren't told");
    load(plugin, modulated);
    if (held) check("holding the lfo's wave knob during a load", "the load kept the knob");
    if (gesture.is_held) check("holding the lfo's wave knob during a load", "its listeners weren't told that it was let go");
  } else {
    check("holding the lfo's wave knob", "the editor doesn't have the knob");
  }
  load(plugin, states[2]);

  // Also lets go before the editor has caught up with the synth.
  using Action = std::function<void(juce::Component&)>;
  auto holdDuringLoad = [&](const std::string& what, const std::string& to, const std::function<juce::Component*()>& find, const Action& press, const Action& release) {
    for (bool editor_is_reloaded : { false, true }) {
      const std::string when = what + (editor_is_reloaded ? " after a load" : " before the editor shows a load");
      load(plugin, modulated);
      juce::Component::SafePointer<juce::Component> held = find();
      if (!held) return check(when, "the editor doesn't have it");
      press(*held);
      plugin.setStateInformation(to.data(), (int)to.size());
      const auto loaded = getState(plugin);
      if (editor_is_reloaded) reloadEditor(plugin);
      if (held) release(*held);
      reloadEditor(plugin);
      check(when, compare(plugin, *editor));
      if (getState(plugin) != loaded) check(when, "it changed the state that was loaded");
      if (findComponent<Cursor>(*editor, [](auto& cursor) { return cursor.isVisible(); })) check(when, "the editor still shows a drag");
    }
  };

  auto find_level = [&]() -> juce::Component& { return findKnob(*editor, "column control", "level")->juce_slider_; };
  auto find_tempo = [&]() -> juce::Component& { return findKnob(*editor, "lfo", "tempo")->juce_slider_; };
  auto find_connection = [&] { return findComponent<ConnectionComponent>(*editor, [](auto& row) { return row.row == 0; }); };
  const Action mouse_down = [](auto& component) { component.mouseDown(makeMouseEvent(component)); };
  const Action mouse_up = [](auto& component) { component.mouseUp(makeMouseEvent(component)); };
  const Action start_drag = [](auto& handle) { getRow(handle).mouseDown(makeMouseEvent(handle)); };
  const Action end_drag = [](auto& handle) { getRow(handle).mouseUp(makeMouseEvent(handle)); };
  const auto find_lfo = [&] { return findHandle(*editor, "lfo"); };
  const auto find_envelope = [&] { return findHandle(*editor, "envelope"); };
  const auto level_modulated = makeModulatedState("column control 1", "level");

  // First without a load, since a press that does nothing would pass everything below.
  load(plugin, modulated);
  if (auto handle = find_envelope()) {
    start_drag(*handle);
    dragOver(*handle, find_level());
    end_drag(*handle);
  }
  if (plugin.getModulations().size() != 2) check("dragging a modulator onto a knob", "it didn't modulate the knob");

  // The time of these is one of two parameters, depending on sync, and both have the same knob. The drag only finds a knob
  // that can be seen, and the list of modulators starts out closed.
  auto& modulators_menu = *findComponent<ModulatorsSideMenu>(*editor, [](auto&) { return true; });
  modulators_menu.setVisible(true);
  for (const std::string type : { "lfo", "random" }) {
    for (bool is_synced : { true, false }) {
      const std::string when = "dragging a modulator over the " + type + "'s " + (is_synced ? "synced" : "unsynced") + " time, which it already modulates";
      const std::string time = is_synced ? "tempo" : "frequency";
      load(plugin, states[2]);
      plugin.editorAddedModulator2(type);
      plugin.editorAddedModulator2("envelope");
      // Starts with the other one, so that the editor has to switch.
      plugin.editorAdjustedModulator("sync", 0, is_synced ? 0.0f : 1.0f);
      load(plugin, getState(plugin));
      auto sync = findKnob(*editor, type, "sync");
      if (!sync) {
        check(when, "the editor doesn't have the sync knob");
        continue;
      }
      sync->juce_slider_.setValue(is_synced ? 1.0 : 0.0, juce::sendNotificationSync);
      plugin.editorConnectedModulation(1, type + " 1", "tempo");

      auto handle = findHandle(*editor, "envelope");
      auto knob = findKnob(*editor, type, time);
      if (!knob) {
        check(when, "the knob isn't the one for the " + time);
        knob = findKnob(*editor, type, "tempo");
      }
      if (!handle || !knob) {
        check(when, "the editor doesn't have the knob or the modulator");
        continue;
      }
      auto parameter = plugin.getModulators2()[0]->getParameter(time);
      if (knob->juce_slider_.getValue() != parameter->value_processor->value()) check(when, "the knob doesn't show the " + time);

      auto isConnected = [&] {
        const auto modulations = plugin.getModulations();
        return modulations.size() == 1 && modulations[0]->source && modulations[0]->source->id.type == "envelope"
          && modulations[0]->target->id.type == type && modulations[0]->parameter_name_ == time;
      };
      if (!isConnected()) check(when, "it doesn't modulate it");
      start_drag(*handle);
      dragOver(*handle, knob->juce_slider_);
      if (!isConnected()) check(when, "the drag changed the modulation");
      dragOver(*handle, *editor);
      if (!isConnected()) check(when, "moving off the knob removed the modulation");
      dragOver(*handle, find_level());
      if (plugin.getModulations().size() != 2) check(when, "the next knob of the drag isn't modulated");
      dragOver(*handle, *editor);
      end_drag(*handle);
      if (!isConnected()) check(when, "the modulation isn't there after the drag");
    }
  }

  // Saved when the knob wasn't limited to the steps. The engine rounds these up from 0.2.
  const std::pair<float, int> saved_tempos[] = { { -3.0f, 0 }, { 2.759f, 3 }, { 6.382f, 7 }, { 7.1f, 7 }, { 12.0f, 12 } };
  for (auto [tempo, step] : saved_tempos) {
    const std::string when = "loading a random modulator with a tempo of " + std::to_string(tempo);
    load(plugin, states[2]);
    plugin.editorAddedModulator2("random");
    plugin.editorAdjustedModulator("tempo", 0, tempo);
    load(plugin, getState(plugin));
    auto knob = findKnob(*editor, "random", "tempo");
    if (!knob) {
      check(when, "the editor doesn't have the knob");
      continue;
    }
    const auto shown = knob->value_label_.getText().toStdString();
    if (knob->juce_slider_.getValue() != step) check(when, "the knob is at " + std::to_string(knob->juce_slider_.getValue()) + " instead of " + std::to_string(step));
    if (shown != strings::kSyncedFrequencyNames[step]) check(when, "it shows " + shown + " instead of " + strings::kSyncedFrequencyNames[step]);
    if (plugin.getModulators2()[0]->getParameter("tempo")->value_processor->value() != tempo) check(when, "showing it changed it");
  }

  // The new state has as many rows as the old one, or a modulation that the drag also makes, or no rows.
  for (auto& to : { modulated, level_modulated, states[2] }) {
    holdDuringLoad("dragging a modulator onto a knob", to, find_envelope, start_drag, [&](auto& handle) {
      dragOver(handle, find_level());
      end_drag(handle);
    });
    holdDuringLoad("dragging a modulator off a knob", to, find_lfo, [&](auto& handle) {
      start_drag(handle);
      dragOver(handle, find_level());
    }, [&](auto& handle) {
      dragOver(handle, *editor);
      end_drag(handle);
    });
    holdDuringLoad("dragging a modulator off a knob that the load deletes", to, find_envelope, [&](auto& handle) {
      start_drag(handle);
      dragOver(handle, find_tempo());
      if (plugin.getModulations().size() != 2) check("dragging a modulator onto a knob that a load deletes", "it didn't modulate the knob");
    }, [&](auto& handle) {
      dragOver(handle, find_level());
      end_drag(handle);
    });
    holdDuringLoad("clicking a modulator's remove button", to, [&]() -> juce::Component* {
      return findComponent<ExitButton>(*editor, [](auto& button) { return button.template findParentComponentOfClass<ModulatorComponent>()->row == 1; });
    }, mouse_down, mouse_up);
    holdDuringLoad("clicking a modulation's remove button", to, [&]() -> juce::Component* {
      auto row = find_connection();
      return row ? &row->exit_button_ : nullptr;
    }, mouse_down, mouse_up);
    holdDuringLoad("clicking a modulation's bipolar button", to, [&]() -> juce::Component* {
      auto row = find_connection();
      return row ? &row->bipolarButton : nullptr;
    }, mouse_down, mouse_up);
  }

  modulators_menu.setVisible(false);

  FakeWindow window(*editor);
  auto& grid = getGrid(*editor);
  juce::Component& main = *findComponent<gui::MainComponent>(*editor, [](auto&) { return true; });
  const auto find_osc = [&] { return findBlock(*editor, { 0, 0 }); };
  const auto find_grid = [&] { return &grid; };
  const auto down = getDistance(grid, { 0, 0 }, { 0, 1 });
  const juce::Point<int> outside(0, -2 * down.y);
  const Action move_down = [&](auto& block) {
    dragBlock(block, down);
    mouse_up(block);
  };
  const Action move_outside = [&](auto& block) {
    dragBlock(block, outside);
    mouse_up(block);
  };
  // Around the first block only.
  const Action start_selection = [&](auto& component) { main.mouseDrag(makeDragEvent(component, { 1.0f, 1.0f }, getCentre(grid, { 0, 0 }))); };
  const Action end_selection = [&](auto& component) { main.mouseUp(makeDragEvent(component, { 1.0f, 1.0f }, getCentre(grid, { 0, 0 }))); };

  struct Menu {
    std::string what;
    int lists, rows;
    std::function<void()> open;
    Index choice;
    bool changes_state;
  };
  const auto open_block_menu = [&] { rightClick(*find_osc()); };
  const auto clickGrid = [&](juce::ModifierKeys button) {
    const auto position = getCentre(grid, { 2, 1 });
    main.mouseUp(makeDragEvent(grid, position, position, button));
  };
  auto take_choice = [&](int lists, int rows) -> std::function<void(Index)> {
    auto popup = findComponent<ButtonGrid>(*editor, [&](auto& popup) {
      return popup.onClick && (int)popup.listBoxes.size() == lists && (rows == 0 || popup.getNumberOfRows() == rows);
    });
    if (!popup) return nullptr;
    // Hiding is animated, which needs the message loop, and a click on the grid only closes a menu that is still shown.
    popup->getParentComponent()->Component::setVisible(false);
    // Taken, so that the next menu isn't mistaken for this one.
    return std::exchange(popup->onClick, nullptr);
  };
  const Menu menus[] = {
    { "deleting a block from its menu", 1, 2, open_block_menu, { 0, 1 }, true },
    { "copying a block from its menu", 1, 2, open_block_menu, { 0, 0 }, false },
    { "adding a block", 2, 0, [&] { clickGrid(juce::ModifierKeys::leftButtonModifier); }, { 0, 0 }, true },
    { "pasting a block", 1, 1, [&] {
      open_block_menu();
      if (auto copy = take_choice(1, 2)) copy({ 0, 0 });
      clickGrid(juce::ModifierKeys::rightButtonModifier);
    }, { 0, 0 }, true }
  };
  auto open_menu = [&](const Menu& menu) {
    load(plugin, modulated);
    menu.open();
    return take_choice(menu.lists, menu.rows);
  };

  // First without a load here too.
  auto use = [&](const std::string& what, const std::function<juce::Component*()>& find, const Action& press, const Action& release, const std::function<bool()>& worked) {
    load(plugin, modulated);
    auto held = find();
    if (!held) return check(what, "the editor doesn't have it");
    press(*held);
    release(*held);
    if (!worked()) check(what, "nothing happened");
    check(what, compare(plugin, *editor));
  };
  use("moving a block", find_osc, mouse_down, move_down, [&] { return plugin.getBlock2({ 0, 1 }) != nullptr; });
  use("dragging a block off the grid", find_osc, mouse_down, move_outside, [&] { return plugin.getBlocks().empty(); });
  use("clicking a block", find_osc, mouse_down, mouse_up, [&] { return find_osc()->isSelected; });
  use("selecting a block by dragging around it", find_grid, start_selection, end_selection, [&] { return find_osc()->isSelected; });

  for (auto& menu : menus) {
    auto choose = open_menu(menu);
    if (!choose) {
      check(menu.what, "the menu didn't open");
      continue;
    }
    const auto before = getState(plugin);
    choose(menu.choice);
    if ((getState(plugin) != before) != menu.changes_state) check(menu.what, menu.changes_state ? "nothing happened" : "it changed the state");
    check(menu.what, compare(plugin, *editor));
  }

  const auto add_modulator = [&] { findComponent<ModulatorsSideMenu>(*editor, [](auto&) { return true; })->on_added_modulator_(0); };
  load(plugin, modulated);
  const auto modulators = plugin.getModulators2().size();
  add_modulator();
  if (plugin.getModulators2().size() != modulators + 1) check("adding a modulator", "nothing happened");

  // What can't be added for lack of room gets a message, and nothing else does.
  auto& message = *findComponent<LimitMessage>(*editor, [](auto&) { return true; });
  auto checkMessage = [&](const std::string& when, const juce::String& expected) {
    const auto shown = message.isVisible() ? message.getText() : juce::String();
    if (shown != expected) check(when, "the message is \"" + shown.toStdString() + "\" instead of \"" + expected.toStdString() + "\"");
  };
  const juce::String no_message;
  auto find_pan = [&]() -> BlocksSlider& { return *findKnob(*editor, "column control", "pan"); };
  const auto find_cursor = [&]() -> Cursor& { return *findComponent<Cursor>(*editor, [](auto&) { return true; }); };
  // The knob fades out to show that it's being modulated.
  auto isAnimated = [](BlocksSlider& knob) { return knob.juce_slider_.getAlpha() < 0.5f; };

  load(plugin, states[2]);
  plugin.editorAddedBlock2("osc", { 0, 0 });
  for (int i = 0; i < model::MAX_MODULES_PER_TYPE; i++) {
    plugin.editorAddedModulator2("lfo");
    for (auto parameter : { "transpose", "tune", "level", "pan" }) plugin.editorConnectedModulation(i, "osc 1", parameter);
    plugin.editorConnectedModulation(i, "column control 1", "level");
  }
  const auto full = getState(plugin);
  if (plugin.getModulations().size() != model::MAX_MODULATIONS) check("making as many modulations as there's room for", "there are " + std::to_string(plugin.getModulations().size()));
  load(plugin, full);
  checkMessage("loading a state with every modulation in use", no_message);
  modulators_menu.setVisible(true);
  // The last menu's dimming is still in front of the knobs.
  finishAnimations();
  const juce::String all_modulations = "All 40 modulations are in use";
  if (auto handle = find_lfo()) {
    const std::string when = "dragging a modulator onto a knob with every modulation in use";
    start_drag(*handle);
    dragOver(*handle, find_level());
    checkMessage("dragging a modulator onto a knob that it already modulates", no_message);
    dragOver(*handle, find_pan().juce_slider_);
    if (getState(plugin) != full) check(when, "the state changed");
    checkMessage(when, all_modulations);
    if (isAnimated(find_pan())) check(when, "the knob looks modulated");
    if (find_cursor().is_selecting_) check(when, "the cursor looks like it's modulating");
    dragOver(*handle, *editor);
    end_drag(*handle);
    if (getState(plugin) != full) check(when, "the state changed after the drag");
  } else {
    check("dragging a modulator with every modulation in use", "the editor doesn't have it");
  }

  const auto hit = editor->getComponentAt(editor->getLocalPoint(&message, message.getLocalBounds().getCentre()));
  if (message.getBounds().isEmpty() || !hit || hit == &message) check("clicking the message", "it's in the way, or isn't in the window");
  finishAnimations();
  checkMessage("half a second after the message appears", all_modulations);
  const auto appeared = juce::Time::getMillisecondCounter();
  while (message.isVisible() && juce::Time::getMillisecondCounter() - appeared < 10000) finishAnimations();
  checkMessage("waiting for the message to go", no_message);

  plugin.editorDisconnectedModulation(0);
  load(plugin, getState(plugin));
  if (auto handle = find_lfo()) {
    const std::string when = "dragging a modulator onto a knob with one modulation left";
    start_drag(*handle);
    dragOver(*handle, find_pan().juce_slider_);
    if (plugin.getModulations().size() != model::MAX_MODULATIONS) check(when, "it didn't modulate the knob");
    checkMessage(when, no_message);
    if (!isAnimated(find_pan())) check(when, "the knob doesn't look modulated");
    if (!find_cursor().is_selecting_) check(when, "the cursor doesn't look like it's modulating");
    dragOver(*handle, *editor);
    if (isAnimated(find_pan())) check(when, "the knob still looks modulated after the drag left it");
    end_drag(*handle);
  }
  modulators_menu.setVisible(false);

  const char* modulator_messages[] = { "All 8 LFOs are in use", "All 8 envelopes are in use", "All 8 random modulators are in use" };
  for (int type = 0; type < (int)std::size(modulator_messages); type++) {
    const std::string when = "adding a modulator, type " + std::to_string(type);
    load(plugin, states[2]);
    for (int i = 0; i < model::MAX_MODULES_PER_TYPE; i++) modulators_menu.on_added_modulator_(type);
    checkMessage(when + ", with room for it", no_message);
    modulators_menu.on_added_modulator_(type);
    checkMessage(when + ", without room for it", modulator_messages[type]);
    if (plugin.getModulators2().size() != model::MAX_MODULES_PER_TYPE) check(when, "the wrong number were added");
  }
  load(plugin, states[2]);
  checkMessage("loading a state while the message shows", no_message);

  const std::pair<Index, const char*> block_messages[] = {
    { { 0, 0 }, "All 8 oscillators are in use" }, { { 0, 1 }, "All 8 noise blocks are in use" }, { { 0, 2 }, "All 8 filters are in use" },
    { { 0, 3 }, "All 8 drives are in use" }, { { 0, 4 }, "All 8 flangers are in use" }, { { 1, 0 }, "All 8 reverbs are in use" },
    { { 1, 1 }, "All 8 delays are in use" }, { { 1, 2 }, "All 8 choruses are in use" }, { { 1, 3 }, "All 8 phasers are in use" }
  };
  for (auto& [choice, expected] : block_messages) {
    const auto type = (choice.column == 0 ? model::block_popup_column_one : model::block_popup_column_two)[choice.row].toStdString();
    for (bool has_room : { true, false }) {
      const std::string when = "adding a " + type + (has_room ? " with room for it" : " without room for it");
      std::vector<Placed> placed;
      for (int i = 0; i < model::MAX_MODULES_PER_TYPE - (has_room ? 1 : 0); i++) placed.push_back({ type.c_str(), { 3 + i / 4, i % 4 } });
      load(plugin, makeState(placed));
      clickGrid(juce::ModifierKeys::leftButtonModifier);
      auto choose = take_choice(2, 0);
      if (!choose) {
        check(when, "the menu didn't open");
        continue;
      }
      choose(choice);
      checkMessage(when, has_room ? no_message : juce::String(expected));
      if (plugin.getBlocks().size() != model::MAX_MODULES_PER_TYPE) check(when, "the wrong number were added");
      check(when, compare(plugin, *editor));
    }
  }

  const std::vector<Placed> every_osc = { { "osc", { 0, 0 } }, { "osc", { 0, 1 } }, { "osc", { 0, 2 } }, { "osc", { 0, 3 } },
    { "osc", { 1, 0 } }, { "osc", { 1, 1 } }, { "osc", { 1, 2 } }, { "osc", { 1, 3 } } };
  const juce::String not_everything = "Not everything could be pasted";
  for (auto& [what, state, expected] : { std::tuple { "pasting a block", modulated, no_message },
      std::tuple { "pasting a block without room for its modulations", full, not_everything },
      std::tuple { "pasting a block without room for it", makeState(every_osc), not_everything } }) {
    load(plugin, state);
    menus[3].open();
    auto paste = take_choice(1, 1);
    if (!paste) {
      check(what, "the menu didn't open");
      continue;
    }
    paste({ 0, 0 });
    checkMessage(what, expected);
    check(what, compare(plugin, *editor));
  }

  {
    const auto what = "pasting a deleted block";
    load(plugin, modulated);
    const auto count = plugin.getBlocks().size();
    const auto modulations = plugin.getModulations().size();
    for (int choice : { 0, 1 }) {
      open_block_menu();
      if (auto choose = take_choice(1, 2)) choose({ 0, choice });
    }
    if (plugin.getBlocks().size() != count - 1) check(what, "it wasn't deleted");
    clickGrid(juce::ModifierKeys::rightButtonModifier);
    if (auto paste = take_choice(1, 1)) paste({ 0, 0 });
    checkMessage(what, no_message);
    if (plugin.getBlocks().size() != count) check(what, "it wasn't pasted");
    if (plugin.getModulations().size() != modulations) check(what, "it has the wrong number of modulations");
    check(what, compare(plugin, *editor));
  }

  // The new state has the same blocks, or one where the block moves to, or none.
  for (auto& to : { modulated, states[0], states[2] }) {
    holdDuringLoad("moving a block", to, find_osc, mouse_down, move_down);
    holdDuringLoad("dropping a block", to, find_osc, [&](auto& block) {
      mouse_down(block);
      dragBlock(block, down);
    }, mouse_up);
    holdDuringLoad("dragging a block off the grid", to, find_osc, mouse_down, move_outside);
    holdDuringLoad("clicking a block", to, find_osc, mouse_down, mouse_up);
    // This also selects it.
    holdDuringLoad("right-clicking a block", to, find_osc, mouse_down, rightClick);
    holdDuringLoad("selecting a block by dragging around it", to, find_grid, start_selection, end_selection);

    // Only before the editor has caught up. Then it closes the menu.
    for (auto& menu : menus) {
      const std::string when = menu.what + " before the editor shows a load";
      auto choose = open_menu(menu);
      if (!choose) {
        check(when, "the menu didn't open");
        continue;
      }
      plugin.setStateInformation(to.data(), (int)to.size());
      const auto loaded = getState(plugin);
      choose(menu.choice);
      reloadEditor(plugin);
      check(when, compare(plugin, *editor));
      if (getState(plugin) != loaded) check(when, "it changed the state that was loaded");
    }

    const std::string adding = "adding a modulator before the editor shows a load";
    load(plugin, modulated);
    plugin.setStateInformation(to.data(), (int)to.size());
    const auto loaded = getState(plugin);
    add_modulator();
    reloadEditor(plugin);
    if (getState(plugin) != loaded) check(adding, "it changed the state that was loaded");
  }

  // The synth has the load already, and the editor has it or not.
  auto& layer = *findComponent<UILayer>(*editor, [](auto&) { return true; });
  const auto named = makeNamedState();
  for (bool editor_is_reloaded : { false, true }) {
    const std::string when = std::string("pressing the new preset button ") + (editor_is_reloaded ? "after a load" : "before the editor shows a load");
    load(plugin, modulated);
    plugin.setStateInformation(named.data(), (int)named.size());
    if (editor_is_reloaded) reloadEditor(plugin);
    layer.newPresetButton.on_click_();
    if (!plugin.getBlocks().empty() || !plugin.getModulators2().empty() || !plugin.getModulations().empty()) check(when, "the synth isn't empty");
    check(when, compare(plugin, *editor));
    if (findHandle(*editor, "lfo") || findHandle(*editor, "envelope")) check(when, "the editor still shows a modulator");
    // The editor ignores this until it's up to date.
    add_modulator();
    if (plugin.getModulators2().size() != 1) check(when, "a modulator can't be added");
    checkName(when, *editor, "empty");
    reloadEditor(plugin);
    check(when, compare(plugin, *editor));
    checkName(when + ", once the editor caught up", *editor, "empty");
    load(plugin, getState(plugin));
    checkName(when + " and loading the state saved after it", *editor, "empty");
  }

  {
    Player named_player({}, 44100.0);
    auto& named_plugin = named_player.plugin;
    std::unique_ptr<juce::AudioProcessorEditor> named_editor(named_plugin.createEditorIfNeeded());
    checkName("opening the editor without a preset", *named_editor, "empty");
    findComponent<UILayer>(*named_editor, [](auto&) { return true; })->preset_button_.on_arrow_click_(true);
    const auto name = getShownName(*named_editor);
    if (name.isEmpty() || name == "empty") check("choosing a preset", "the editor doesn't show its name");

    const auto before = getState(named_plugin);
    named_plugin.editorAdjustedColumn("level", 0, 0.25f);
    if (getState(named_plugin) == before) check("changing a preset", "the state didn't change");
    load(named_plugin, before);
    checkName("undoing a change to a preset", *named_editor, name);
    named_plugin.prepareToPlay(44100.0, kBlockSize);
    reloadEditor(named_plugin);
    checkName("preparing the plugin again", *named_editor, name);
    // As the plugin wrappers do when a host closes the window.
    named_plugin.editorBeingDeleted(named_editor.get());
    named_editor.reset();
    named_editor.reset(named_plugin.createEditorIfNeeded());
    checkName("opening the editor again", *named_editor, name);

    // As a host opens a project.
    Player restored(before, 44100.0);
    std::unique_ptr<juce::AudioProcessorEditor> restored_editor(restored.plugin.createEditorIfNeeded());
    checkName("opening the editor after restoring a state", *restored_editor, name);
    load(restored.plugin, states[0]);
    checkName("loading a state without a name", *restored_editor, "empty");
  }
  load(plugin, states[2]);

  // The arrows move from the preset that's loaded, however it was chosen.
  const auto names = plugin.editorRequestsPresetNames();
  const int last = names.size() - 1;
  auto choosePreset = [&](int index) {
    layer.preset_button_.on_click_();
    auto choose = take_choice(1, names.size());
    if (!choose) return check("choosing a preset from the menu", "the menu didn't open");
    choose({ 0, index });
    checkName("choosing a preset from the menu", *editor, names[index]);
  };
  auto pressArrow = [&](const std::string& when, bool right, int expected) {
    layer.preset_button_.on_arrow_click_(right);
    const std::string arrow = right ? "pressing the right arrow " : "pressing the left arrow ";
    checkName(arrow + when, *editor, names[expected]);
    check(arrow + when, compare(plugin, *editor));
  };
  if (last < 10) {
    check("counting the presets", "there are too few");
  } else {
    // The arrows can only go by the name of what a host loads, and saved presets can have the names of built-in ones.
    int hosted = 1;
    while (hosted < last - 1 && std::count(names.begin(), names.end(), names[hosted]) > 1) hosted++;
    for (bool right : { false, true }) {
      const int first = right ? 0 : last;
      choosePreset(9);
      pressArrow("after choosing a preset from the menu", right, right ? 10 : 8);
      choosePreset(right ? last : 0);
      pressArrow("at the end of the presets", right, first);
      choosePreset(9);
      load(plugin, makeNamedState(hosted));
      pressArrow("after a host's load", right, right ? hosted + 1 : hosted - 1);
      choosePreset(9);
      load(plugin, modulated);
      pressArrow("after loading a state without a name", right, first);
      choosePreset(9);
      layer.newPresetButton.on_click_();
      pressArrow("after starting a new preset", right, first);
    }
    choosePreset(0);
    for (int i = 1; i <= last; i++) pressArrow("to go through the presets", true, i);
  }
  load(plugin, states[2]);

  // In a folder of its own, because the user's presets are in the usual one.
  {
    const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("blocks reload check " + juce::Uuid().toString());
    const auto folder = root.getChildFile("Presets");
    {
      PluginProcessor saving(folder);
      saving.setStateInformation(named.data(), (int)named.size());
      std::unique_ptr<juce::AudioProcessorEditor> its_editor(saving.createEditorIfNeeded());
      FakeWindow its_window(*its_editor);
      auto& popup = *findComponent<SavePopup>(*its_editor, [](auto&) { return true; });
      auto& its_layer = *findComponent<UILayer>(*its_editor, [](auto&) { return true; });
      auto save = [&](const juce::String& name) {
        popup.textEditor.setText(name, juce::dontSendNotification);
        popup.saveButton.on_click_();
      };
      auto isOpen = [&] {
        bool takes_clicks = false, children_take_clicks = false;
        popup.getInterceptsMouseClicks(takes_clicks, children_take_clicks);
        return children_take_clicks;
      };
      auto canClick = [&](juce::Component& component) {
        auto hit = its_editor->getComponentAt(its_editor->getLocalPoint(&component, component.getLocalBounds().getCentre()));
        return hit == &component || component.isParentOf(hit);
      };
      const auto shown = getShownName(*its_editor);
      const auto before = getState(saving);
      const auto list = saving.editorRequestsPresetNames();

      // There can't be a folder where there's a file.
      root.create();
      if (!canClick(its_layer.saveButton)) check("before saving", "the save button can't be clicked");
      its_layer.saveButton.on_click_();
      finishAnimations();
      if (canClick(its_layer.saveButton)) check("opening the save popup", "the window behind it still takes clicks");
      save("mine");
      finishAnimations();
      checkName("a save that failed", *its_editor, shown);
      if (popup.getError().isEmpty()) check("a save that failed", "nothing says so");
      if (!isOpen()) check("a save that failed", "the popup closed");
      if (canClick(its_layer.saveButton)) check("a save that failed", "the window behind the popup takes clicks again");
      if (popup.textEditor.getText() != "mine") check("a save that failed", "the typed name is gone");
      if (popup.textEditor.getHeight() <= 0 || popup.textEditor.getBottom() > SavePopup::rowHeight || popup.getHeight() <= SavePopup::rowHeight)
        check("a save that failed", "there's no room for the message below the name");
      if (getState(saving) != before) check("a save that failed", "the state changed");
      if (saving.editorRequestsPresetNames() != list) check("a save that failed", "the list of presets changed");

      root.deleteFile();
      save("mine");
      finishAnimations();
      checkName("saving again", *its_editor, "mine");
      if (!canClick(its_layer.saveButton)) check("saving again", "the window is still dimmed and takes the next click");
      if (isOpen()) check("saving again", "the popup is still open");
      if (!folder.getChildFile("mine.blocks").existsAsFile()) check("saving again", "there's no file");
      if (saving.editorRequestsPresetNames().size() != list.size() + 1) check("saving again", "the preset isn't in the list");
      its_layer.saveButton.on_click_();
      if (popup.getError().isNotEmpty()) check("opening the save popup again", "it still shows the error");
      if (popup.textEditor.getHeight() <= 0 || popup.saveButton.getHeight() <= 0) check("opening the save popup again", "there's no room for the name or the button");

      juce::Component& its_main = *findComponent<gui::MainComponent>(*its_editor, [](auto&) { return true; });
      auto& its_grid = getGrid(*its_editor);
      auto findOpen = [&] { return findComponent<BasePopup>(*its_editor, [](auto& popup) { return popup.isVisible(); }); };
      auto clickItsGrid = [&](juce::ModifierKeys button) {
        const auto position = getCentre(its_grid, { 2, 1 });
        its_main.mouseUp(makeDragEvent(its_grid, position, position, button));
      };
      auto openBlockMenu = [&] { rightClick(*findBlock(*its_editor, { 0, 0 })); };
      const std::pair<std::string, std::function<void()>> popups[] = {
        { "the save popup", [&] { its_layer.saveButton.on_click_(); } },
        { "the list of presets", [&] { its_layer.preset_button_.on_click_(); } },
        { "the list of modulators", [&] { its_layer.modulators_.plus_button_.on_click_(); } },
        { "the list of blocks", [&] { clickItsGrid(juce::ModifierKeys::leftButtonModifier); } },
        { "a block's menu", openBlockMenu },
        { "the paste menu", [&] {
          openBlockMenu();
          finishAnimations();
          if (auto menu = findOpen()) findComponent<ButtonGrid>(*menu, [](auto&) { return true; })->onClick({ 0, 0 });
          finishAnimations();
          clickItsGrid(juce::ModifierKeys::rightButtonModifier);
        } }
      };
      for (auto& [name_of_popup, open] : popups) {
        const auto when = "loading a state while " + name_of_popup + " is open";
        load(saving, modulated);
        finishAnimations();
        open();
        finishAnimations();
        if (!findOpen() || canClick(its_layer.saveButton)) check(when, "it didn't open");
        load(saving, modulated);
        finishAnimations();
        if (findOpen()) check(when, "it's still open");
        if (!canClick(its_layer.saveButton)) check(when, "the window is still dimmed");
        if (!canClick(*findBlock(*its_editor, { 0, 0 }))) check(when, "the block can't be clicked");
      }
      saving.editorBeingDeleted(its_editor.get());
    }
    root.deleteRecursively();
  }

  // A host can restore a project, open the editor and save again without ever playing it.
  for (auto& state : { modulated, named }) {
    const std::string when = "restoring a state before playback is prepared";
    Player prepared(state, 44100.0);
    const auto expected = getState(prepared.plugin);
    std::unique_ptr<juce::AudioProcessor> owned(createPluginFilter());
    auto& unprepared = dynamic_cast<PluginProcessor&>(*owned);
    unprepared.setStateInformation(state.data(), (int)state.size());
    if (getState(unprepared) != expected) check(when, "saving again gives another state");
    std::unique_ptr<juce::AudioProcessorEditor> its_editor(unprepared.createEditorIfNeeded());
    if (unprepared.getBlocks().empty()) check(when, "the synth is empty");
    check(when, compare(unprepared, *its_editor));

    unprepared.editorAdjustedColumn("level", 0, 0.25f);
    const auto changed = getState(unprepared);
    if (changed == expected) check(when, "changing it did nothing");
    unprepared.prepareToPlay(44100.0, kBlockSize);
    reloadEditor(unprepared);
    if (getState(unprepared) != changed) check(when, "preparing playback lost a change");
    check(when + " and then preparing it", compare(unprepared, *its_editor));
  }

  for (int preset : { -1, 0 }) {
    const std::string when = preset < 0 ? "starting a new preset before playback is prepared" : "choosing a preset before playback is prepared";
    std::unique_ptr<juce::AudioProcessor> owned(createPluginFilter());
    auto& unprepared = dynamic_cast<PluginProcessor&>(*owned);
    unprepared.setStateInformation(modulated.data(), (int)modulated.size());
    unprepared.editorChangedPreset(preset);
    const auto chosen = getState(unprepared);
    unprepared.prepareToPlay(44100.0, kBlockSize);
    if (getState(unprepared) != chosen) check(when, "preparing it brought back the host's state");
  }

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
