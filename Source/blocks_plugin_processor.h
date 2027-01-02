/* Copyright 2013-2019 Matt Tytel
 *
 * pylon is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * pylon is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with pylon.  If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <mutex>

#include "vital/common/synth_base.h"
#include "vital/value_bridge.h"
#include "MainComponent.h"
#include "vital/common/synth_gui_interface.h"
#include "module_new.h"
#include "connection.h"
#include "model/PresetManager.h"

class ValueBridge;

class PluginProcessor: public SynthBase, public juce::AudioProcessor, public ValueBridge::Listener, public gui::MainComponent::Delegate, public SynthGuiInterface, private juce::AsyncUpdater {
public:
  static constexpr int kSetProgramWaitMilliseconds = 500;

  explicit PluginProcessor(File presets_directory = PresetManager::getUserPresetsDirectory());
  virtual ~PluginProcessor();

  SynthGuiInterface* getGuiInterface() override;
  void beginChangeGesture(const std::string& name) override;
  void endChangeGesture(const std::string& name) override;
  void setValueNotifyHost(const std::string& name, vital::mono_float value) override;
  const juce::CriticalSection& getCriticalSection() override;
  void pauseProcessing(bool pause) override;

  void prepareToPlay(double sample_rate, int buffer_size) override;
  void releaseResources() override;
  void processBlock(AudioSampleBuffer&, MidiBuffer&) override;

  void handleBlockChanges();

  juce::AudioProcessorEditor* createEditor() override;
  bool hasEditor() const override;

  const String getName() const override;
  bool supportsMPE() const override { return true; }

  const String getInputChannelName(int channel_index) const override;
  const String getOutputChannelName(int channel_index) const override;
  bool isInputChannelStereoPair(int index) const override;
  bool isOutputChannelStereoPair(int index) const override;

  bool acceptsMidi() const override;
  bool producesMidi() const override;
  bool silenceInProducesSilenceOut() const override;
  double getTailLengthSeconds() const override;

  int getNumPrograms() override { return 1; }
  int getCurrentProgram() override { return 0; }
  void setCurrentProgram(int index) override { }
  const String getProgramName(int index) override;
  void changeProgramName(int index, const String& new_name) override { }

  void getStateInformation(juce::MemoryBlock& destData) override;
  void setStateInformation(const void* data, int size_in_bytes) override;
  // juce::AudioProcessorParameter* getBypassParameter() const override { return bypass_parameter_; }

  void parameterChanged(std::string name, vital::mono_float value) override;
  void removeModulator(int index);
  void removeBlock(const Index& index);

  // MainComponent::Delegate
  // std::shared_ptr<Tab> editorAddedTab(int column) override;
  void editorRepositionedTab(int oldColumn, int newColumn) override;
  void editorChangedTabLength(int column, int length) override;
  juce::Array<int> editorRequestsActiveColumns() override;

  std::vector<model::CopiedBlock> editorCopiedBlocks(const std::vector<Index>& indices) override;
  Pasted editorPastedBlocks(const std::vector<model::CopiedBlock>& copied_blocks, Index target) override;
  void editorRemovedTab(int column) override;
  void editorRemovedBlock(Index index) override;
  void editorRepositionedBlock(Index from, Index to) override;
  void editorAdjustedBlock(Index index, int parameter, float value) override;
  void editorAdjustedTab(int column, int parameter, float value) override;
  void editorChangedModulationMagnitude(int connectionIndex, float magnitude) override;
  void editorParameterGestureChanged(std::string module_name, std::string paramter_name, bool started) override;
  void editorChangedModulationPolarity(int index, bool bipolar) override;
  void editorDisconnectedModulation(int index) override;
  void editorDisconnectedModulation(ID source_id, std::string target_name, std::string parameter) override;
  bool editorSavedPreset(std::string name) override;
  bool editorConnectedModulation(int modulatorIndex, std::string target_name, std::string parameter) override;
  void editorChangedBlockLength(Index index, int length) override;
  void editorAdjustedModulator(std::string parameter_name, int modulator, float value) override;
  void editorRemovedModulator(int index) override;
  std::optional<Preset> editorNavigatedPreset(bool next) override;

  void editorStartedAdjustingColumn(std::string control, int column) override;
  void editorEndedAdjustingColumn(std::string control, int column) override;
  void editorAdjustedColumn(std::string contorl, int column, float value) override;

  void disconnect(std::shared_ptr<model::Connection>& connection);

  void editorStartedAdjustingParameter(ID& id, std::string& parameter_name, bool started) override;
  void editorAdjustedParameter(ID& id, std::string& parameter_name, float value) override;

  std::shared_ptr<model::Block> getBlock2(Index index) override;
  std::vector<std::shared_ptr<model::Block>> getBlocks() override;
  // std::shared_ptr<Tab> getTab(int column) override;
  std::shared_ptr<model::Block> editorAddedBlock2(std::string code, Index index) override;
  std::shared_ptr<model::Module> editorAddedModulator2(std::string code) override;
  std::shared_ptr<model::Module> getModulator2(int index) override;
  Preset editorChangedPreset(int index) override;
  void clear();
  Preset getStateRepresentation() override;
  std::vector<std::shared_ptr<model::Module>> getModulators2() override;
  // juce::Array<std::shared_ptr<Modulation>> getConnectionsOfSource(std::shared_ptr<Module> source) override;
  std::vector<std::shared_ptr<model::Connection>> getModulations() override;
  bool isEditorOutdated() override { return is_editor_outdated_; }

  std::pair<float, float> editorRequestsModulatorValue(Index moduleIndex, int parameterIndex, int modulatorIndex) override;
  std::pair<float, float> editorRequestsModulatorValue(int modulationConnectionIndex) override;
  StringArray editorRequestsPresetNames() override;
  juce::Array<juce::MPENote> editorRequestsCurrentlyPlayingNotes() override;
  const vital::StatusOutput* editorRequestsStatusOutput(std::string name) override;
  // *********************************************************
private:
  // The last one chosen or saved in the editor, or -1. See findCurrentPreset().
  int current_preset_index_ = -1;
  int findCurrentPreset();
  std::atomic<int> block_updates_ = 0;
  bool engine_prepared_ = false;

  ValueBridge* bypass_parameter_;
  double last_seconds_time_;
  MidiKeyboardState keyboard_state_;
  PresetManager preset_manager_;
  // Held for the whole of an edit that lets go of getCriticalSection() partway, so a save on another thread never gets
  // half of it. Always taken before getCriticalSection(), so never by the audio thread or in prepareToPlay(), which JUCE's
  // AU wrapper can call with getCriticalSection() held.
  juce::CriticalSection edit_lock_;
  void loadPreset(Preset preset, bool notify_editor = true);
  // The caller holds edit_lock_, or getCriticalSection() throughout.
  void replaceState(Preset preset, bool notify_editor);
  void dropQueuedRefresh();
  void handleAsyncUpdate() override;
  std::mutex editor_preset_lock_;
  std::optional<Preset> editor_preset_;
  std::atomic<bool> is_editor_outdated_ = false;
  void setValue(std::string module_id, std::string parameter, float value);
  std::string getStateString();
  Preset createPreset();
  // The caller holds edit_lock_, or is prepareToPlay().
  Preset copyState();
  // Hosts can save and restore state off the message thread.
  std::mutex preset_name_lock_;
  std::string preset_name_;
  std::string getPresetName();
  void setPresetName(const std::string& name);

  // Includes the modulations of their amounts. The caller holds getCriticalSection().
  std::vector<model::CopiedModulation> copyModulations(std::shared_ptr<model::Module> target);
  // Gives the second of each pair the modulations in the first, including the ones of their amounts, for as long as there's
  // room. Returns false if it left any out, for lack of room or because the modulator was deleted after they were copied.
  // The caller holds getCriticalSection().
  bool pasteModulations(std::vector<std::pair<const std::vector<model::CopiedModulation>*, std::shared_ptr<model::Module>>> targets);

  juce::AudioPlayHead::CurrentPositionInfo position_info_;

  std::map<std::string, ValueBridge*> bridge_lookup_;

  JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};