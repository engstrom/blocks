// Edits blocks, modulators and modulations and turns their knobs while one thread plays audio and another saves, as a
// host's autosave can. Then loads states and prepares for playback while another thread saves. Built with
// -fsanitize=thread, it reports anything two threads use at the same time. Without that it only notices a crash, a broken
// sound, a deadlock or a save of a half loaded state.

#include "edit_check.h"
#include "player.h"
#include <iostream>
#include <vector>

namespace {

constexpr int kRounds = 40;
constexpr int kLoads = 200;

std::string save(PluginProcessor& plugin) {
  juce::MemoryBlock state;
  plugin.getStateInformation(state);
  return state.toString().toStdString();
}

// Turns a knob through each of the plugin's functions for it, though the editor doesn't use them all. Not every knob,
// because each turn waits for the audio thread, which only lets go of its lock between blocks. Goes back to the defaults
// unless changed.
void turnKnobs(PluginProcessor& plugin, bool changed) {
  auto turn = [&](auto& module, std::string name) {
    const auto parameter = module->getParameter(name);
    plugin.editorAdjustedParameter(module->id, name, changed ? parameter->min : parameter->default_value);
  };
  for (auto& block : plugin.getBlocks()) {
    turn(block, block->parameters_[1]->name);
    plugin.editorAdjustedBlock(block->index, 0, changed ? block->parameters_[0]->max : block->parameters_[0]->default_value);
  }
  turn(plugin.getModulators2()[0], "tempo");
  plugin.editorAdjustedModulator("attack", 1, changed ? 1.0f : 0.1495f);

  const auto modulations = plugin.getModulations();
  for (int i = 0; i < (int)modulations.size(); i++) {
    turn(modulations[i], "amount");
    plugin.editorChangedModulationPolarity(i, changed);
  }
  plugin.editorAdjustedColumn("level", 0, changed ? 0.5f : 1.0f);
  plugin.editorAdjustedColumn("pan", 0, changed ? 1.0f : 0.0f);
}

// Makes the editor's edits to blocks, modulators and modulations, except loading presets. Returns what went wrong.
std::string editEverything(Player& player, bool wait, bool turn_knobs) {
  auto& plugin = player.plugin;
  // Without waiting, edits land in the middle of the audio thread's rebuild after the edits before them.
  auto next = [&] { if (wait) player.waitForBlocks(2); };

  auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
  next();
  auto filter = plugin.editorAddedBlock2("filter", { 0, 1 });
  next();
  if (!osc || !filter) return "couldn't add a block";
  auto lfo = plugin.editorAddedModulator2("lfo");
  auto envelope = plugin.editorAddedModulator2("envelope");
  if (!lfo || !envelope) return "couldn't add a modulator";
  next();

  plugin.editorConnectedModulation(0, osc->name, "transpose");
  if (plugin.getModulations().size() != 1) return "couldn't connect a modulation";
  plugin.editorConnectedModulation(1, plugin.getModulations()[0]->name, "amount");
  next();
  plugin.editorConnectedModulation(1, osc->name, "level");
  plugin.editorConnectedModulation(0, filter->name, "cutoff");
  if (plugin.getModulations().size() != 4) return "couldn't connect every modulation";
  next();
  const auto pasted = plugin.editorPastedBlocks(plugin.editorCopiedBlocks({ osc->index, filter->index }), { 2, 0 });
  if (pasted.blocks.size() != 2 || !pasted.is_complete) return "couldn't paste";
  if (plugin.getModulations().size() != 8) return "couldn't paste every modulation";
  if (turn_knobs) turnKnobs(plugin, true);
  next();

  plugin.editorRepositionedBlock({ 0, 1 }, { 1, 2 });
  if (turn_knobs) turnKnobs(plugin, false);
  next();

  plugin.editorDisconnectedModulation(lfo->id, osc->name, "transpose");
  if (turn_knobs) turnKnobs(plugin, true);
  next();
  plugin.editorRemovedBlock({ 0, 0 });
  next();
  plugin.editorRemovedModulator(0);
  next();
  for (auto& block : plugin.getModuleManager().getBlocks()) {
    plugin.editorRemovedBlock(block->index);
    next();
  }
  plugin.editorRemovedModulator(0);
  next();
  if (!plugin.getModulations().empty()) return "a removed modulation is still there";
  return {};
}

// Another thread can hold a lock forever, and then neither can be joined, so there's no way to return from here.
void waitFor(const std::atomic<bool>& done, const std::atomic<int>& progress) {
  auto deadline = [] { return std::chrono::steady_clock::now() + std::chrono::minutes(2); };
  auto give_up = deadline();
  for (int last = progress; !done;) {
    if (progress != last) give_up = deadline();
    last = progress;
    if (std::chrono::steady_clock::now() > give_up) {
      std::cerr << "FAIL, loading or preparing got stuck during a save" << std::endl;
      std::_Exit(1);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

// Without audio, because loading still shares more with the audio thread than edits do.
std::string saveWhileLoading() {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  for (int column = 0; column < 4; column++) plugin.editorAddedBlock2("osc", { 0, column });
  plugin.editorAddedModulator2("lfo");
  plugin.editorAddedModulator2("envelope");
  for (auto& block : plugin.getBlocks()) plugin.editorConnectedModulation(0, block->name, "transpose");
  if (plugin.getModulations().size() != 4) return "couldn't make a state to load";

  const auto state = save(plugin);
  plugin.setStateInformation(state.data(), (int)state.size());
  if (save(plugin) != state) return "a loaded state is saved differently";

  std::atomic<bool> done { false };
  std::atomic<int> saves { 0 };
  std::atomic<int> loads { 0 };
  std::atomic<bool> same { true };
  std::thread host([&] {
    while (!done) {
      if (save(plugin) != state) same = false;
      saves++;
    }
  });
  std::thread loader([&] {
    while (saves == 0) std::this_thread::yield();
    for (; loads < kLoads && same; loads++) {
      plugin.setStateInformation(state.data(), (int)state.size());
      plugin.prepareToPlay(44100.0, kBlockSize);
      // JUCE's AU wrapper holds this lock when the host turns offline rendering on or off.
      const juce::ScopedLock lock(plugin.getCallbackLock());
      plugin.prepareToPlay(44100.0, kBlockSize);
    }
    done = true;
  });
  waitFor(done, loads);
  loader.join();
  host.join();
  return same ? "" : "a save during a load or a prepare isn't the state that's loaded";
}

}

int editCheck() {
  Player player({}, 44100.0);
  std::atomic<bool> done { false };
  std::thread audio([&] { while (!done) player.playBlock(kChord); });
  std::thread host([&] {
    while (!done) {
      save(player.plugin);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  });
  std::string error;
  // Turning knobs waits for the audio thread, so the edits only follow right after each other in the rounds without it.
  for (int round = 0; round < kRounds && error.empty(); round++) error = editEverything(player, round % 2 == 0, round % 4 < 2);
  done = true;
  audio.join();
  host.join();

  if (error.empty() && !player.finite) error = "non-finite samples";
  if (error.empty()) error = saveWhileLoading();
  std::cout << "edit-check: " << (error.empty() ? "ok" : "FAIL, " + error) << "\n";
  return error.empty() ? 0 : 1;
}
