/*
  ==============================================================================

    PresetManager.h
    Created: 7 Jul 2021 9:25:24am
    Author:  Dan German

  ==============================================================================
*/

#pragma once
#include "model/PresetInfo.h"
#include "BinaryData.h"
#include <memory>
#include <optional>

class PresetCoder;
class PresetManager {
private:
  File presetsDirectory;
  std::unique_ptr<PresetCoder> coder;

  Array<File> findPresetFiles() const;
  std::optional<Preset> readPresetFile(const File& file) const;
  bool writePresetFile(const File& file, const std::string& contents) const;
  File getFileToSaveTo(const std::string& name) const;
public:
  std::vector<Preset> presets;
  explicit PresetManager(File directory = getUserPresetsDirectory());
  ~PresetManager();

  void save(Preset presetData);

  void loadPresetsDirectory();
  static File getUserPresetsDirectory();
  void loadStockPresets();
  void removePreset(const std::string& name);

  std::string presetToString(Preset preset);
  std::optional<Preset> stringToPreset(std::string preset);
};
