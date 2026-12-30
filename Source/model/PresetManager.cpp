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
    return coder->decode(file.loadFileAsString().toStdString());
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

void PresetManager::save(Preset presetData) {
  auto jsonPreset = coder->encode(presetData);
  presetsDirectory.createDirectory();
  writePresetFile(getFileToSaveTo(presetData.name), jsonPreset);

  removePreset(presetData.name);
  if (auto preset = coder->decode(jsonPreset))
    presets.push_back(*preset);
}

void PresetManager::removePreset(const std::string& name) {
  for (int i = 0; i < presets.size(); i++) {
    if (presets[i].name == name) {
      presets.erase(presets.begin() + i);
      break;
    }
  }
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
  // Linux allows 255 bytes, and the temporary file's name is longer than this one.
  while (fileName.getNumBytesAsUTF8() > 200) fileName = fileName.dropLastCharacters(1);

  // A copy the user made has the same preset in it. The preset's own file has the name it was saved with, which used to
  // end at the last dot, or else a number at the end, which is shorter than what a copy of it is called.
  auto usualFile = presetsDirectory.getChildFile(fileName + ".blocks");
  auto oldFile = presetsDirectory.getChildFile(name).withFileExtension("blocks");
  auto rank = [&](const File& file) { return file == usualFile ? 0 : file == oldFile ? 1 : 1 + file.getFileName().length(); };

  auto files = findPresetFiles();
  std::stable_sort(files.begin(), files.end(), [&](const File& a, const File& b) { return rank(a) < rank(b); });
  for (auto& file : files) {
    auto preset = readPresetFile(file);
    if (preset && preset->name == name) return file;
  }
  return presetsDirectory.getNonexistentChildFile(fileName, ".blocks");
}
