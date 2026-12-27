// Edits blocks, modulators and modulations while another thread plays audio. Built with -fsanitize=thread, it reports
// anything the two threads use at the same time. Without that it only notices a crash or a broken sound.

#include "edit_check.h"
#include "player.h"
#include <iostream>
#include <vector>

namespace {

constexpr int kRounds = 40;

// Makes the editor's edits to blocks, modulators and modulations, except loading presets. Returns what went wrong.
std::string editEverything(Player& player, bool wait) {
  auto& plugin = player.plugin;
  // Without waiting, edits land in the middle of the audio thread's rebuild after the edits before them.
  auto next = [&] { if (wait) player.waitForBlocks(2); };

  auto osc = plugin.editorAddedBlock2("osc", { 0, 0 });
  next();
  auto filter = plugin.editorAddedBlock2("filter", { 0, 1 });
  next();
  if (!osc || !filter) return "couldn't add a block";
  // Before anything is modulated, because pasting a modulated block can crash (#33).
  if (plugin.editorPastedIndices({ *osc, *filter }, { 2, 0 }).size() != 2) return "couldn't paste";
  next();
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

  plugin.editorRepositionedBlock({ 0, 1 }, { 1, 2 });
  next();

  juce::MemoryBlock state;
  plugin.getStateInformation(state);

  plugin.editorDisconnectedModulation(lfo->id, osc->name, "transpose");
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

}

int editCheck() {
  Player player({}, 44100.0);
  std::atomic<bool> done { false };
  std::thread audio([&] { while (!done) player.playBlock(kChord); });
  std::string error;
  for (int round = 0; round < kRounds && error.empty(); round++) error = editEverything(player, round % 2 == 0);
  done = true;
  audio.join();

  if (error.empty() && !player.finite) error = "non-finite samples";
  std::cout << "edit-check: " << (error.empty() ? "ok" : "FAIL, " + error) << "\n";
  return error.empty() ? 0 : 1;
}
