// Saves presets with names that are hard to turn into file names, and checks that each one is still there after a restart.
// Uses a temporary folder, so it neither reads nor changes the user's presets.

#include "preset_file_check.h"
#include "model/PresetManager.h"
#include <algorithm>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {

struct TemporaryFolder {
  // The presets go one level down, where a file saved outside their folder can be seen.
  const juce::File root = juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("blocks preset check", "");
  const juce::File presets = root.getChildFile("Music").getChildFile("Presets");
  ~TemporaryFolder() { root.deleteRecursively(); }

  int countFiles() const { return root.getNumberOfChildFiles(juce::File::findFiles) + presets.getParentDirectory().getNumberOfChildFiles(juce::File::findFiles) + presets.getNumberOfChildFiles(juce::File::findFiles); }
};

Preset makePreset(const std::string& name, int length) {
  Preset preset;
  preset.name = name;
  Preset::Block block;
  block.id = { "osc", 1 };
  block.index = { 0, 0 };
  block.length = length;
  preset.blocks.push_back(block);
  return preset;
}

// The lengths of the block in every preset with this name, as a new instance reads them.
std::vector<int> readLengths(const juce::File& folder, const std::string& name) {
  std::vector<int> lengths;
  for (auto& preset : PresetManager(folder).presets)
    if (preset.name == name) lengths.push_back(preset.blocks.empty() ? 0 : preset.blocks[0].length);
  return lengths;
}

// Returns what went wrong.
std::string checkPresets(const juce::File& folder, const std::map<std::string, int>& expected) {
  std::string wrong;
  for (auto& [name, length] : expected) {
    auto lengths = readLengths(folder, name);
    if (lengths == std::vector<int> { length }) continue;
    wrong += "\n  \"" + name.substr(0, 40) + "\" ";
    if (lengths.empty()) wrong += "is gone";
    else if (lengths.size() > 1) wrong += "is there " + std::to_string(lengths.size()) + " times";
    else wrong += "has the contents of another save";
  }
  return wrong;
}

std::string checkNames(const std::vector<std::string>& names) {
  TemporaryFolder folder;
  std::map<std::string, int> expected;
  int length = 0;

  // The second round saves over the first. Each save is from a new instance, which knows only what's in the folder.
  for (int round = 0; round < 2; round++) {
    for (auto& name : names) {
      PresetManager(folder.presets).save(makePreset(name, ++length));
      expected[name] = length;
    }
    auto wrong = checkPresets(folder.presets, expected);
    if (!wrong.empty()) return (round ? "after saving over them:" : "after saving them:") + wrong;
    if (folder.countFiles() != (int)names.size()) return "there are " + std::to_string(folder.countFiles()) + " files for " + std::to_string(names.size()) + " presets";
  }
  return {};
}

// Before names with a dot had files of their own, "bass 1.2" was saved as "bass 1.blocks".
std::string checkOldFile() {
  TemporaryFolder folder;
  PresetManager manager(folder.presets);
  auto old_file = folder.presets.getChildFile("bass 1.blocks");
  old_file.create();
  old_file.appendText(manager.presetToString(makePreset("bass 1.2", 1)));

  PresetManager(folder.presets).save(makePreset("bass 1", 2));
  auto wrong = checkPresets(folder.presets, { { "bass 1.2", 1 }, { "bass 1", 2 } });
  if (!wrong.empty()) return "after saving \"bass 1\":" + wrong;

  PresetManager(folder.presets).save(makePreset("bass 1.2", 3));
  wrong = checkPresets(folder.presets, { { "bass 1.2", 3 }, { "bass 1", 2 } });
  if (!wrong.empty()) return "after saving \"bass 1.2\":" + wrong;
  return {};
}

// Two instances are open, and each saves without having seen the other's presets.
std::string checkTwoInstances() {
  TemporaryFolder folder;
  PresetManager first(folder.presets), second(folder.presets);
  first.save(makePreset("bass", 1));
  second.save(makePreset("bass", 2));
  first.save(makePreset("lead", 3));
  return checkPresets(folder.presets, { { "bass", 2 }, { "lead", 3 } });
}

// What can't be read may still be worth something to the user.
std::string checkUnreadableFile() {
  TemporaryFolder folder;
  auto unreadable = folder.presets.getChildFile("bass.blocks");
  unreadable.create();
  unreadable.appendText("{}{}");
  PresetManager(folder.presets).save(makePreset("bass", 1));
  if (unreadable.loadFileAsString() != "{}{}") return "the file was changed";
  return checkPresets(folder.presets, { { "bass", 1 } });
}

}

int presetFileCheck() {
  const std::string long_name(150, 'a');
  const std::vector<std::pair<const char*, std::function<std::string()>>> checks = {
    { "names with a dot", [] { return checkNames({ "solo", "bass 1.2", "bass 1.3", "bass 1", "bass 1.blocks", ".bass", "." , ".." }); } },
    { "names that differ in case", [] { return checkNames({ "Foo", "foo", "FOO" }); } },
    { "names with characters a file can't have", [] { return checkNames({ "a/b", "a\\b", "ab", "../a", "/a", "~a", "~", "a:b", "?", "*" }); } },
    { "long names", [&] { return checkNames({ long_name + "1", long_name + "2" }); } },
    { "names that aren't ASCII", [] { return checkNames({ "b\xc3\xa4ss 1.2", "b\xc3\xa4ss 1.3" }); } },
    { "a file from an older version", checkOldFile },
    { "two instances", checkTwoInstances },
    { "a file that can't be read", checkUnreadableFile },
  };

  bool failed = false;
  for (auto& [name, check] : checks) {
    auto wrong = check();
    if (!wrong.empty()) std::cout << "preset files, " << name << ": FAIL, " << wrong << "\n";
    failed |= !wrong.empty();
  }
  if (!failed) std::cout << "preset files: ok, every preset has its own\n";
  return failed ? 1 : 0;
}
