/*
  ==============================================================================

    PresetManager.cpp
    Created: 7 Jul 2021 9:25:24am
    Author:  Dan German

  ==============================================================================
*/

#include "model/PresetManager.h"
#include "PresetCoder.h"
#include <algorithm>
#include <tuple>

std::string PresetManager::presetToString(Preset presetData) { return coder->encode(presetData); }
std::optional<Preset> PresetManager::stringToPreset(std::string preset) { return coder->decode(preset); }

PresetManager::PresetManager(File directory): presetsDirectory(std::move(directory)), coder(std::make_unique<PresetCoder>()) {
  loadPresetsDirectory();
  loadStockPresets();
}

// Defined here, where PresetCoder is complete, so unique_ptr can delete it.
PresetManager::~PresetManager() = default;

File PresetManager::getUserPresetsDirectory() {
  File homeDirectory = File::getSpecialLocation(File::userHomeDirectory);
  return homeDirectory.getChildFile("Music").getChildFile("blocks").getChildFile("Presets");
}

void PresetManager::loadPresetsDirectory() {
  for (auto& file : findPresetFiles())
    if (auto preset = readPresetFile(file)) presets.push_back(*preset);
}

Array<File> PresetManager::findPresetFiles() const {
  auto files = presetsDirectory.findChildFiles(File::findFiles, false);
  files.removeIf([](const File& file) { return file.getFileExtension() != ".blocks"; });
  return files;
}

std::optional<Preset> PresetManager::readPresetFile(const File& file) const {
  try {
    auto preset = coder->decode(file.loadFileAsString().toStdString());
    if (preset) preset->file = file;
    return preset;
  } catch (const std::exception& e) {
    DBG("Error decoding " + file.getFullPathName());
    return {};
  }
}

void PresetManager::loadStockPresets() {
  auto count = BinaryData::namedResourceListSize;

  for (int i = 0; i < count; i++) {
    String fileName = BinaryData::namedResourceList[i];

    if (fileName.contains(StringRef("blocks"))) {
      int size;
      auto preset = BinaryData::getNamedResource(BinaryData::namedResourceList[i], size);
      std::string presetString;

      for (int j = 0; j < size; j++)
        presetString += preset[j];
        
      if (auto preset = coder->decode(presetString))
        presets.push_back(*preset);
    }
  }
}

int PresetManager::save(Preset presetData) {
  auto jsonPreset = coder->encode(presetData);
  presetsDirectory.createDirectory();
  auto file = getFileToSaveTo(presetData.name);
  auto written = writePresetFile(file, jsonPreset);

  // A built-in preset or a copy the user made can have the same name. They stay, as they would after a restart. A preset with
  // another name goes only when its file now has this one, because after a failed save the list may be the only place it's in.
  presets.erase(std::remove_if(presets.begin(), presets.end(), [&](const Preset& preset) {
    if (preset.file == File()) return false;
    if (preset.name != presetData.name) return written && preset.file == file;
    return preset.file == file || !preset.file.existsAsFile();
  }), presets.end());
  auto saved = coder->decode(jsonPreset);
  saved->file = file;
  auto firstBuiltIn = std::find_if(presets.begin(), presets.end(), [](const Preset& preset) { return preset.file == File(); });
  return std::distance(presets.begin(), presets.insert(firstBuiltIn, *saved));
}

// File::replaceWithText() replaces the file even if the disk was too full to write the new contents. The stream doesn't tell
// when only a part of them was written, but the size does.
bool PresetManager::writePresetFile(const File& file, const std::string& contents) const {
  TemporaryFile temporaryFile(file, TemporaryFile::useHiddenFile);
  temporaryFile.getFile().appendData(contents.data(), contents.size());
  if (temporaryFile.getFile().getSize() != (int64)contents.size()) return false;
  return temporaryFile.overwriteTargetFileWithTemporary();
}

// A file's name can't tell which preset is in it: some characters aren't allowed there, and "Foo" and "foo" are one file on
// macOS and Windows. Another instance may also have saved since this one started, so this looks in the files themselves.
File PresetManager::getFileToSaveTo(const std::string& name) const {
  // JUCE takes a path that starts with ~ to be outside the folder.
  auto fileName = File::createLegalFileName(name).removeCharacters("~");
#if JUCE_MAC
  // Listing the folder gives names in this form, and save() compares them with this one.
  fileName = fileName.convertToPrecomposedUnicode();
#endif
  // Linux allows 255 bytes, and the temporary file's name is longer than this one.
  while (fileName.getNumBytesAsUTF8() > 200) fileName = fileName.dropLastCharacters(1);
  // Windows opens a device instead of a file for these, whatever comes after the first dot, and waits for it forever.
  static const StringArray devices { "con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
                                     "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9" };
  if (devices.contains(fileName.upToFirstOccurrenceOf(".", false, false).trim(), true)) fileName = "_" + fileName;

  // A copy the user made has the same preset in it. The preset's own file has its name, or what an older version made of the
  // name by ending it at the last dot, or its name with a number, which a copy of that one can have in front of more.
  auto usualFile = presetsDirectory.getChildFile(fileName + ".blocks");
  auto oldFile = presetsDirectory.getChildFile(name).withFileExtension("blocks");
  auto rank = [&](const File& file) {
    auto found = file.getFileName();
    auto kind = file == usualFile ? 0 : file == oldFile ? 1 : found.startsWith(fileName + "(") ? 2 : 3;
    return std::make_tuple(kind, found.length(), found);
  };

  auto files = findPresetFiles();
  std::sort(files.begin(), files.end(), [&](const File& a, const File& b) { return rank(a) < rank(b); });
  for (auto& file : files) {
    auto preset = readPresetFile(file);
    if (preset && preset->name == name) return file;
  }
  return presetsDirectory.getNonexistentChildFile(fileName, ".blocks");
}
