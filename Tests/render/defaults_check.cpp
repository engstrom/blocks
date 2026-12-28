// Adds and removes every type of block and modulator until the engine reuses its first processor for the type, and checks
// that each one added starts with the same settings, all within their ranges.

#include "defaults_check.h"
#include "player.h"
#include "model/ModelConstants.h"
#include <functional>
#include <iostream>
#include <map>

namespace {

using Settings = std::map<std::string, float>;

// What the engine plays, which isn't always what the model has.
Settings settingsOf(const model::Module& module) {
  Settings settings;
  for (auto& [name, parameter] : module.parameter_map_) settings[name] = parameter->value_processor->value();
  return settings;
}

int check(const char* type, const std::function<std::shared_ptr<model::Module>()>& add, const std::function<void()>& remove) {
  auto fail = [&](const std::string& error) {
    std::cout << "defaults-check: FAIL, " << type << ": " << error << std::endl;
    return 1;
  };

  auto module = add();
  if (!module) return fail("couldn't add the first one");
  const auto first = settingsOf(*module);
  const auto first_processor = module->parameters_[0]->value_processor;

  int failed = 0;
  for (auto& [name, parameter] : module->parameter_map_) {
    const float value = first.at(name);
    if (value < parameter->min || value > parameter->max) failed = fail(name + " starts out of range, at " + std::to_string(value));
    if (value != parameter->value) failed = fail(name + " starts at " + std::to_string(value) + " but the model has " + std::to_string(parameter->value));
  }

  for (int i = 0; i < 2 * model::MAX_MODULES_PER_TYPE; i++) {
    // Changed as a player would, so that the next one only matches if removing or adding sets the controls again.
    for (auto& [name, parameter] : module->parameter_map_)
      parameter->set(first.at(name) == parameter->max ? parameter->min : parameter->max);
    remove();
    module = add();
    if (!module) return fail("couldn't add another after removing one");
    for (auto& [name, value] : settingsOf(*module))
      if (value != first.at(name)) failed = fail(name + " starts at " + std::to_string(first.at(name)) + " the first time and " + std::to_string(value) + " after removing " + std::to_string(i + 1));
    if (module->parameters_[0]->value_processor == first_processor) return failed;
  }
  return fail("the engine never reused its first processor");
}

}

int defaultsCheck() {
  int failed = 0;
  for (auto type : { "osc", "filter", "reverb", "delay", "drive", "chorus", "flanger", "phaser", "noise" }) {
    Player player({}, 44100.0);
    const Index index = { 0, 0 };
    failed |= check(type, [&] { return player.plugin.editorAddedBlock2(type, index); }, [&] { player.plugin.editorRemovedBlock(index); });
  }
  for (auto type : { "lfo", "envelope", "random" }) {
    Player player({}, 44100.0);
    failed |= check(type, [&] { return player.plugin.editorAddedModulator2(type); }, [&] { player.plugin.editorRemovedModulator(0); });
  }
  if (!failed) std::cout << "defaults-check: ok\n";
  return failed;
}
