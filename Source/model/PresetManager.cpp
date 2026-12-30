/*
  ==============================================================================

    PresetManager.cpp
    Created: 7 Jul 2021 9:25:24am
    Author:  Dan German

  ==============================================================================
*/

#include "model/PresetManager.h"
#include "PresetCoder.h"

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
  getFileToSaveTo(presetData.name).replaceWithText(jsonPreset);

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

// A file's name can't tell which preset is in it: some characters aren't allowed there, and "Foo" and "foo" are one file on
// macOS and Windows. Another instance may also have saved since this one started, so this looks in the files themselves.
File PresetManager::getFileToSaveTo(const std::string& name) const {
  for (auto& file : findPresetFiles()) {
    auto preset = readPresetFile(file);
    if (preset && preset->name == name) return file;
  }

  // JUCE takes a path that starts with ~ to be outside the folder.
  auto fileName = File::createLegalFileName(name).removeCharacters("~");
  return presetsDirectory.getNonexistentChildFile(fileName, ".blocks");
}
