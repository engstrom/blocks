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
#if !JUCE_WINDOWS
 #include <csignal>
 #include <sys/resource.h>
#endif

namespace {

struct TemporaryFolder {
  // The presets go one level down, where a file saved outside their folder can be seen.
  const juce::File root = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("blocks preset check " + juce::Uuid().toString());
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

// Saves over a preset that's in own_name and in a copy of that file, and checks that the copy stays as it was.
std::string checkCopy(const std::string& name, const std::string& own_name, const std::string& copy_name) {
  TemporaryFolder folder;
  auto own = folder.presets.getChildFile(own_name), copy = folder.presets.getChildFile(copy_name);
  own.create();
  own.appendText(PresetManager(folder.presets).presetToString(makePreset(name, 1)));
  own.copyFileTo(copy);
  auto before = copy.loadFileAsString();
  PresetManager(folder.presets).save(makePreset(name, 2));
  if (copy.loadFileAsString() != before) return "\n  \"" + copy_name + "\" was changed instead of \"" + own_name + "\"";
  if (own.loadFileAsString() == before) return "\n  \"" + own_name + "\" wasn't changed";
  return {};
}

std::string checkCopies() {
  std::string wrong;
  // The folder's files come in any order, so one copy isn't enough.
  for (auto copy : { "a bass", "b", "bass (1)", "bass backup", "bass copy", "z" })
    wrong += checkCopy("bass", "bass.blocks", std::string(copy) + ".blocks");
  for (auto copy : { "a bass 1", "b", "bass 1 (1)", "bass 1 backup", "z" })
    wrong += checkCopy("bass 1.2", "bass 1.blocks", std::string(copy) + ".blocks");
  for (auto copy : { "a bass(2)", "b", "bass(2) (1)", "bass(2) backup", "z" })
    wrong += checkCopy("bass", "bass(2).blocks", std::string(copy) + ".blocks");
  return wrong;
}

// Every preset's name and the length of its first block, in order, since a restart can change the order of the list.
std::vector<std::pair<std::string, int>> listPresets(const PresetManager& manager) {
  std::vector<std::pair<std::string, int>> list;
  for (auto& preset : manager.presets) list.push_back({ preset.name, preset.blocks.empty() ? 0 : preset.blocks[0].length });
  std::sort(list.begin(), list.end());
  return list;
}

// Saves more than once under a name, and checks after each save that the list has what it will have after a restart.
std::string saveRepeatedly(const juce::File& folder, const std::string& name) {
  std::string wrong;
  int length = 100;
  for (int instance = 1; instance <= 2; instance++) {
    PresetManager manager(folder);
    for (int save = 1; save <= 3; save++) {
      manager.save(makePreset(name, ++length));
      if (listPresets(manager) == listPresets(PresetManager(folder))) continue;
      wrong += "\n  save " + std::to_string(save) + " of instance " + std::to_string(instance) + " leaves these in the list:";
      for (auto& [found, found_length] : listPresets(manager))
        if (found == name) wrong += " " + std::to_string(found_length);
      wrong += ", and a restart these:";
      for (auto found_length : readLengths(folder, name)) wrong += " " + std::to_string(found_length);
    }
  }
  return wrong;
}

std::string checkListWithBuiltIn() {
  TemporaryFolder folder;
  return saveRepeatedly(folder.presets, PresetManager(folder.presets).presets.at(0).name);
}

std::string checkListWithCopy() {
  TemporaryFolder folder;
  PresetManager(folder.presets).save(makePreset("bass", 1));
  for (auto copy : { "a bass.blocks", "z.blocks" }) folder.presets.getChildFile("bass.blocks").copyFileTo(folder.presets.getChildFile(copy));
  return saveRepeatedly(folder.presets, "bass");
}

// The preset moves to a file with another name, because the user deleted the one an older version made.
std::string checkListWithDeletedFile() {
  TemporaryFolder folder;
  auto old_file = folder.presets.getChildFile("bass 1.blocks");
  old_file.create();
  old_file.appendText(PresetManager(folder.presets).presetToString(makePreset("bass 1.2", 1)));
  PresetManager manager(folder.presets);
  old_file.deleteFile();
  manager.save(makePreset("bass 1.2", 2));
  return listPresets(manager) == listPresets(PresetManager(folder.presets)) ? "" : "the deleted one is still in the list";
}

// "a/b" and "ab" both go in "ab.blocks" when it's free.
std::string checkListWithReusedFile() {
  TemporaryFolder folder;
  PresetManager manager(folder.presets);
  manager.save(makePreset("a/b", 1));
  folder.presets.getChildFile("ab.blocks").deleteFile();
  manager.save(makePreset("ab", 2));
  manager.save(makePreset("a/b", 3));
  return listPresets(manager) == listPresets(PresetManager(folder.presets)) ? "" : "the one whose file was reused is still in the list";
}

// macOS lists a file with one character for "e" and its accent also when they're two in the preset's name.
std::string checkListWithCombiningAccent() {
  TemporaryFolder folder;
  return saveRepeatedly(folder.presets, "cafe\xcc\x81");
}

// What couldn't be saved is only in the list, so another preset that would have gone in the same file can't replace it.
std::string checkListWithFailedSaves() {
  TemporaryFolder folder;
  PresetManager manager(folder.presets);
  folder.presets.getParentDirectory().create();
  auto expected = listPresets(manager);
  expected.push_back({ "a/b", 2 });
  expected.push_back({ "ab", 3 });
  std::sort(expected.begin(), expected.end());
  manager.save(makePreset("a/b", 1));
  manager.save(makePreset("a/b", 2));
  manager.save(makePreset("ab", 3));
  if (folder.presets.exists()) return "the saves didn't fail";
  return listPresets(manager) == expected ? "" : "it doesn't have the newest version of each preset";
}

// A host's state has only a preset's name, so the first one with the name is taken for it.
std::string checkListOrder() {
  TemporaryFolder folder;
  PresetManager manager(folder.presets);
  const auto name = manager.presets.at(0).name;
  manager.save(makePreset(name, 100));
  auto index = manager.save(makePreset(name, 101));
  if (index != 0 || manager.presets[0].blocks[0].length != 101) return "the saved preset isn't before the built-in ones";
  return {};
}

#if !JUCE_WINDOWS
// A limit on the size of files stands in for a full disk.
std::string checkFullDisk() {
  TemporaryFolder folder;
  PresetManager manager(folder.presets);
  manager.save(makePreset("bass", 1));

  rlimit limit;
  getrlimit(RLIMIT_FSIZE, &limit);
  auto small = limit;
  small.rlim_cur = 16;
  auto handler = std::signal(SIGXFSZ, SIG_IGN);
  setrlimit(RLIMIT_FSIZE, &small);
  manager.save(makePreset("bass", 2));
  setrlimit(RLIMIT_FSIZE, &limit);
  std::signal(SIGXFSZ, handler);

  auto wrong = checkPresets(folder.presets, { { "bass", 1 } });
  if (wrong.empty() && folder.countFiles() != 1) return "the unfinished file is still there";
  return wrong;
}
#endif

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
  std::string long_umlauts;
  for (int i = 0; i < 127; i++) long_umlauts += "\xc3\xa4";
  const std::vector<std::pair<const char*, std::function<std::string()>>> checks = {
    { "names with a dot", [] { return checkNames({ "solo", "bass 1.2", "bass 1.3", "bass 1", "bass 1.blocks", ".bass", "." , ".." }); } },
    { "names that differ in case", [] { return checkNames({ "Foo", "foo", "FOO" }); } },
    { "names with characters a file can't have", [] { return checkNames({ "a/b", "a\\b", "ab", "../a", "/a", "~a", "~", "a:b", "?", "*" }); } },
    { "names Windows keeps for devices", [] { return checkNames({ "aux", "con.1", "NUL", "_aux" }); } },
    { "long names", [&] { return checkNames({ long_name + "1", long_name + "2", long_umlauts + "1", long_umlauts + "2" }); } },
    { "names that aren't ASCII", [] { return checkNames({ "b\xc3\xa4ss 1.2", "b\xc3\xa4ss 1.3" }); } },
    { "a file from an older version", checkOldFile },
    { "copies the user made", checkCopies },
    { "two instances", checkTwoInstances },
    { "the list, with a built-in preset's name", checkListWithBuiltIn },
    { "the list, with copies the user made", checkListWithCopy },
    { "the list, with a file the user deleted", checkListWithDeletedFile },
    { "the list, with a file another preset has now", checkListWithReusedFile },
    { "the list, with a combining accent in a name", checkListWithCombiningAccent },
    { "the list, after saves that failed", checkListWithFailedSaves },
    { "the order of the list", checkListOrder },
#if !JUCE_WINDOWS
    { "a full disk", checkFullDisk },
#endif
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
