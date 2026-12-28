// Adds one modulator more than the synth has of each type, and checks that nothing happens.

#include "limit_check.h"
#include "player.h"
#include "model/ModelConstants.h"
#include <iostream>

namespace {

// Returns what went wrong.
std::string addTooMany(const char* type) {
  Player player({}, 44100.0);
  auto& plugin = player.plugin;
  auto count = [&] { return (int)plugin.getModulators2().size(); };
  auto silent = [&] {
    player.playBlock(kChord);
    return player.buffer.getMagnitude(0, kBlockSize) < 0.01f;
  };

  if (!plugin.editorAddedBlock2("osc", { 0, 0 })) return "couldn't add a block";
  for (int i = 0; i < model::MAX_MODULES_PER_TYPE; i++)
    if (!plugin.editorAddedModulator2(type)) return "couldn't add number " + std::to_string(i + 1);
  if (silent()) return "silent before adding one over the limit";

  if (plugin.editorAddedModulator2(type)) return "added one over the limit";
  if (count() != model::MAX_MODULES_PER_TYPE) return "the one over the limit is in the list";
  if (silent()) return "silent after adding one over the limit";

  // One that failed to be added mustn't use up the place of the next.
  plugin.editorRemovedModulator(0);
  if (!plugin.editorAddedModulator2(type)) return "couldn't add one after removing one";
  if (count() != model::MAX_MODULES_PER_TYPE) return "the wrong number after removing one and adding one";
  if (silent()) return "silent after removing one and adding one";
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
  if (!failed) std::cout << "limit-check: ok\n";
  return failed;
}
