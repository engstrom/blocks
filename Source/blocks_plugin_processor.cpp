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

#include "blocks_plugin_processor.h"
#include "PluginEditor.h"

#include "vital/synthesis/synth_engine/sound_engine.h"
#include "vital/common/load_save.h"
#include "vital/synthesis/modules/blocks_voice_handler.h"
#include "playground.h"
#include <algorithm>
#include <map>
#include <set>

PluginProcessor::PluginProcessor(File presets_directory): juce::AudioProcessor(BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true)), SynthGuiInterface(this, false), preset_manager_(std::move(presets_directory)) {

  // for getVoiceHandler()->column_nodes_
  for (auto column_control : synth_->getModuleManager().pool.column_controls_) {
    auto processor = getVoiceHandler()->column_controls_[column_control->id.number - 1];
    for (auto& pair : column_control->parameter_map_) {
      column_control->parameter_map_[pair.first]->value_processor = processor->control_map_[pair.first];
    }
  }

  // for (auto module : getModuleManager().pool.all_modules_) {
  //   for (auto parameter : module->parameters_) {
  //     ValueBridge* bridge = new ValueBridge(*(parameter.get()));
  //     // bridge->
  //     bridge->setListener(this);
  //     auto key = module->name + " " + parameter->name;
  //     bridge_lookup_[key] = bridge;
  //     // parameter->bridge = bridge;
  //     addParameter(bridge);
  //   }
  // }

  // for (auto module : synth.moduleManager.pool.allModules) {
  //   for (auto parameter : module->parameters) {
      // parameter>val
      // addParameter(parameter->audioParameter);
      // parameter->audioParameter->addListener(this);
  //   }
  // }

  // please(); exit(1);

  last_seconds_time_ = 0.0;


  // int num_params = vital::Parameters::getNumParameters();
  // for (int i = 0; i < num_params; ++i) {
  //   const vital::ValueDetails* details = vital::Parameters::getDetails(i);
  //   if (controls_.count(details->name) == 0)
  //     continue;

  //   ValueBridge* bridge = new ValueBridge(details);
  //   bridge->setListener(this);
  //   bridge_lookup_[details->name] = bridge;
    // addParameter(bridge);
  // }

  // bypass_parameter_ = bridge_lookup_["bypass"];
}

PluginProcessor::~PluginProcessor() {
  cancelPendingUpdate();
  midi_manager_ = nullptr;
  // keyboard_state_ = nullptr;
}

SynthGuiInterface* PluginProcessor::getGuiInterface() {

  // AudioProcessorEditor* editor = getActiveEditor();
  // if (editor)
  //   return dynamic_cast<SynthGuiInterface*>(editor);
  return nullptr;
}

void PluginProcessor::beginChangeGesture(const std::string& name) {
  if (bridge_lookup_.count(name)) bridge_lookup_[name]->beginChangeGesture();
}

void PluginProcessor::endChangeGesture(const std::string& name) {
  if (bridge_lookup_.count(name)) bridge_lookup_[name]->endChangeGesture();
}

void PluginProcessor::setValueNotifyHost(const std::string& name, vital::mono_float value) {
  // if (bridge_lookup_.count(name)) {
  //   vital::mono_float plugin_value = bridge_lookup_[name]->convertToPluginValue(value);
  //   bridge_lookup_[name]->setValueNotifyHost(plugin_value);
  // }
}

const juce::CriticalSection& PluginProcessor::getCriticalSection() {
  return getCallbackLock();
}

void PluginProcessor::pauseProcessing(bool pause) {
  suspendProcessing(pause);
}

namespace {
// Goes back to how it was at the end of the scope, so a pause inside another doesn't end it and an exception doesn't
// leave the plugin silent.
struct ScopedPause {
  explicit ScopedPause(PluginProcessor& processor): processor(processor), was_paused(processor.isSuspended()) {
    processor.pauseProcessing(true);
  }
  ~ScopedPause() { processor.pauseProcessing(was_paused); }

  PluginProcessor& processor;
  const bool was_paused;
};
}

const String PluginProcessor::getName() const {
  return JucePlugin_Name;
}

const String PluginProcessor::getInputChannelName(int channel_index) const {
  return String(channel_index + 1);
}

const String PluginProcessor::getOutputChannelName(int channel_index) const {
  return String(channel_index + 1);
}

bool PluginProcessor::isInputChannelStereoPair(int index) const {
  return true;
}

bool PluginProcessor::isOutputChannelStereoPair(int index) const {
  return true;
}

bool PluginProcessor::acceptsMidi() const {
#if JucePlugin_WantsMidiInput
  return true;
#else
  return false;
#endif
}

bool PluginProcessor::producesMidi() const {
#if JucePlugin_ProducesMidiOutput
  return true;
#else
  return false;
#endif
}

bool PluginProcessor::silenceInProducesSilenceOut() const {
  return false;
}

double PluginProcessor::getTailLengthSeconds() const {
  return 0.0;
}

const String PluginProcessor::getProgramName(int index) {
  // SynthGuiInterface* editor = getGuiInterface();
  // if (editor == nullptr || editor->getSynth() == nullptr)
  //   return "";

  return "hep";//editor->getSynth()->getPresetName();
}

void PluginProcessor::prepareToPlay(double sample_rate, int buffer_size) {
  // The editor can be adding a block, which sizes its buffers by the sample rate. Held to the end, so a save on another
  // thread never gets half of the reload. That can't be edit_lock_, because the host's wrapper can already hold this one.
  const juce::ScopedLock lock(getCriticalSection());
  engine_->setSampleRate(sample_rate);
  engine_->updateAllModulationSwitches();
  midi_manager_->setSampleRate(sample_rate);
  // Not the first time, because loading a preset twice changes how it sounds.
  if (engine_prepared_) {
    if (auto preset = preset_manager_.stringToPreset(preset_manager_.presetToString(copyState()))) replaceState(*preset, true);
  }
  engine_prepared_ = true;
}

void PluginProcessor::releaseResources() {
}

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midi_messages) {
  keyboard_state_.processNextMidiBuffer(midi_messages, 0, buffer.getNumSamples(), true);

  static constexpr double kSecondsPerMinute = 60.0f;

  // if (bypass_parameter_->getValue()) {
  //   processBlockBypassed(buffer, midi_messages);
  //   return;
  // }

  int total_samples = buffer.getNumSamples();
  int num_channels = getTotalNumOutputChannels();
  // Hosts may run without a playhead (during scans or offline renders) or leave out any of its fields.
  // Whatever is missing keeps the current tempo and time.
  if (auto* play_head = getPlayHead()) {
    if (const auto position = play_head->getPosition()) {
      const auto bpm = position->getBpm();
      if (bpm && *bpm > 0.0) {
        engine_->setBpm(*bpm);

        const auto ppq = position->getPpqPosition();
        if (position->getIsPlaying() && ppq) {
          double bps = *bpm / kSecondsPerMinute;
          last_seconds_time_ = *ppq / bps;
        }
      }
    }
  }

  handleBlockChanges();
  processModulationChanges();

  if (total_samples)
    processKeyboardEvents(midi_messages, total_samples);

  double sample_time = 1.0 / AudioProcessor::getSampleRate();
  for (int sample_offset = 0; sample_offset < total_samples;) {
    int num_samples = std::min<int>(total_samples - sample_offset, vital::kMaxBufferSize);

    engine_->correctToTime(last_seconds_time_);
    processMidi(midi_messages, sample_offset, sample_offset + num_samples);
    processAudio(&buffer, num_channels, num_samples, sample_offset);

    last_seconds_time_ += num_samples * sample_time;
    sample_offset += num_samples;
  }
}

void PluginProcessor::handleBlockChanges() {
  if (!block_updates_) return;

  getVoiceHandler()->unplugAll();
  getVoiceHandler()->connectAll();

  clearModulations();
  auto connections = getModuleManager().getConnections();
  for (auto c : connections) {
    connectModulationFromModel(c);
  }

  getVoiceHandler()->disconnectAllDefaultEnvs();
  getVoiceHandler()->connectAllDefaultEnvs();

  block_updates_--;
}

bool PluginProcessor::hasEditor() const {
  return true;
}

juce::AudioProcessorEditor* PluginProcessor::createEditor() {
  auto editor = new PluginEditor(keyboard_state_, *this);
  if (TopLevelWindow::getNumTopLevelWindows() == 1) {
    TopLevelWindow* w = TopLevelWindow::getTopLevelWindow(0);
    w->setUsingNativeTitleBar(true);
  }
  return editor;
}

void PluginProcessor::parameterChanged(std::string name, vital::mono_float value) {
  valueChangedExternal(name, value);
}

std::string PluginProcessor::getStateString() {
  return preset_manager_.presetToString(createPreset());
}

Preset PluginProcessor::createPreset() {
  const juce::ScopedLock edit(edit_lock_);
  return copyState();
}

Preset PluginProcessor::copyState() {
  // The audio thread changes modulations too, when it rebuilds them after a block changes.
  const juce::ScopedLock lock(getCriticalSection());
  auto& modules = getModuleManager();
  return Preset::create(getPresetName(), modules.getBlocks(), modules.getModulators(), modules.getConnections(), modules.pool.column_controls_);
}

std::string PluginProcessor::getPresetName() {
  const std::lock_guard<std::mutex> lock(preset_name_lock_);
  return preset_name_;
}

void PluginProcessor::setPresetName(const std::string& name) {
  const std::lock_guard<std::mutex> lock(preset_name_lock_);
  preset_name_ = name;
}

void PluginProcessor::getStateInformation(MemoryBlock& dest_data) {
  std::string state = getStateString();
  dest_data.replaceAll(state.data(), state.size());

  // json data = LoadSave::stateToJson(this, getCallbackLock());
  // data["tuning"] = getTuning()->stateToJson();

  // String data_string = data.dump();
  // MemoryOutputStream stream;
  // stream.writeString(data_string);
  // dest_data.append(stream.getData(), stream.getDataSize());
}

void PluginProcessor::setStateInformation(const void* data, int size_in_bytes) {
  // return;
  auto preset_string = String::fromUTF8(static_cast<const char*> (data), size_in_bytes);
  // std::
  // Not kept for prepareToPlay(), because a host can save the state again without ever calling it.
  if (auto preset = preset_manager_.stringToPreset(preset_string.toStdString())) loadPreset(*preset);
  // juce::MemoryInputStream stream(data, size_in_bytes, false);
  // String data_string = stream.readEntireStreamAsString();

  // pauseProcessing(true);
  // try {
  //   json json_data = json::parse(data_string.toStdString());
  //   LoadSave::jsonToState(this, save_info_, json_data);

  //   if (json_data.count("tuning"))
  //     getTuning()->jsonToState(json_data["tuning"]);
  // } catch (const json::exception& e) {
  //   std::string error = "There was an error open the preset. Preset file is corrupted.";
  //   juce::AlertWindow::showNativeDialogBox("Error opening preset", error, false);
  // }
  // pauseProcessing(false);

  // SynthGuiInterface* editor = getGuiInterface();
  // if (editor)
  //   editor->updateFullGui();
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
  return new PluginProcessor();
}

// MainComponent::Delegate
void PluginProcessor::editorAdjustedModulator(std::string parameter_name, int index, float value) {
  auto modulator = synth_->getModuleManager().getModulator(index);
  modulator->parameter_map_[modulator->getParameterName(parameter_name)]->set(value);
}

void PluginProcessor::editorAdjustedBlock(Index index, int parameter, float value) {
  auto block = synth_->getModuleManager().getBlock(index);

  if (block->id.type == "delay") {
    if (parameter == 4 || parameter == 6) {
      auto sync_parameter_name = parameter == 4 ? "sync" : "sync 2";
      auto sync = block->parameter_map_[sync_parameter_name]->value_processor->value();
      bool is_changing_seconds = block->parameter_map_[sync_parameter_name]->value_processor->value() == 0.0f;
      std::string name = is_changing_seconds ? "frequency" : "tempo";
      if (parameter == 6) name += " 2";
      block->parameter_map_[name]->value_processor->set(value);
      return;
    }
  }

  bool is_changing_delay_tempo = block->id.type == "delay" && parameter == 4;
  bool is_changing_mod_tempo = (block->id.type == "phaser" || block->id.type == "chorus" || block->id.type == "flanger") && parameter == 3;
  if (is_changing_delay_tempo || is_changing_mod_tempo) {
    auto sync = block->parameter_map_["sync"]->value_processor->value();
    bool is_changing_seconds = block->parameter_map_["sync"]->value_processor->value() == 0.0f;
    if (is_changing_seconds) {
      block->parameter_map_["frequency"]->value_processor->set(value);
    } else {
      block->parameter_map_["tempo"]->value_processor->set(value);
    }
    return;
  }

  block->parameters_[parameter]->set(value);
}

void PluginProcessor::editorChangedModulationMagnitude(int index, float magnitude) {
  // synth_->getModuleManager().getConnection(index)->amount_parameter_->set(magnitude);
}

void PluginProcessor::editorChangedModulationPolarity(int index, bool bipolar) {
  synth_->getModuleManager().getConnection(index)->getParameter("bipolar")->set(bipolar);
}

void PluginProcessor::editorAdjustedTab(int column, int parameter, float value) {
  // moduleManager.getTab(column)->parameter(parameter)->setValue(value);
}

std::shared_ptr<model::Module> PluginProcessor::getModulator2(int index) {
  return getModuleManager().getModulator(index);
}

// juce::Array<std::shared_ptr<Modulation>> PluginProcessor::getConnectionsOfSource(std::shared_ptr<Module> source) {
//   return juce::Array<std::shared_ptr<Modulation>>();
// }

std::vector<std::shared_ptr<model::Connection>> PluginProcessor::getModulations() {
  return synth_->getModuleManager().getConnections();
}

// std::vector<std::shared_ptr<model::Modulation>> PluginProcessor::getModulations2() {
//   std::vector<std::shared_ptr<model::Modulation>> modulations;

//   auto& bank = synth_->getModulationBank();
//   for (int i = 0; i < vital::kMaxModulationConnections; i++) {
//     auto mod = bank.atIndex(i);

//     bool is_connection_active = mod->destination_name != "" && mod->source_name != "";
//     if (!is_connection_active) continue;

//     auto modulation = std::make_shared<model::Modulation>(nullptr, nullptr, 0, 1.0f, i, false);
//     modulations.push_back(modulation);
//   }

//   return modulations;
// }

std::shared_ptr<model::Block> PluginProcessor::getBlock2(Index index) {
  return (index.row == -1 || index.column == -1) ? nullptr : synth_->getModuleManager().getBlock(index);
}

std::vector<std::shared_ptr<model::Block>> PluginProcessor::getBlocks() {
  return getModuleManager().getBlocks();
}

// #pragma warning(default:4716)
// std::shared_ptr<Tab> PluginProcessor::getTab(int column) {
  // return moduleManager.getTab(column);
// }

juce::Array<MPENote> PluginProcessor::editorRequestsCurrentlyPlayingNotes() {
  // return currentlyPlayingNotes;
  return {};
}

juce::Array<int> PluginProcessor::editorRequestsActiveColumns() {
  // return moduleManager.getActiveColumns();
  return {};
}

void PluginProcessor::editorRepositionedBlock(Index from, Index to) {
  // clearModulations();
  synth_->repositionBlock(from, to);
  auto block = synth_->getModuleManager().getBlock(to);
  block_updates_++;
}

bool PluginProcessor::editorConnectedModulation(int modulatorIndex, std::string target_name, std::string parameter) {
  return synth_->connectModulation(modulatorIndex, target_name, parameter);
}

void PluginProcessor::editorDisconnectedModulation(ID source_id, std::string target_name, std::string parameter) { // remove modulator index and add source id
  auto connection = synth_->getModuleManager().getConnection(source_id, target_name, parameter);
  if (!connection) return;
  disconnect(connection);
}

void PluginProcessor::editorDisconnectedModulation(int index) {
  auto connection = synth_->getModuleManager().getConnection(index);
  disconnect(connection);
}

Preset PluginProcessor::editorChangedPreset(int index) {
  if (index == -1) {
    // First, so that a load on another thread that finishes after this still reaches the editor.
    dropQueuedRefresh();
    const juce::ScopedLock edit(edit_lock_);
    clear();
    setPresetName("");
    current_preset_index_ = -1;
    return Preset();
  }

  auto preset = preset_manager_.presets[index];
  loadPreset(preset, false);
  current_preset_index_ = index;
  return preset;
}

void PluginProcessor::loadPreset(Preset preset, bool notify_editor) {
  // Before waiting for an edit, so the editor doesn't start another one.
  if (notify_editor) is_editor_outdated_ = true;
  const juce::ScopedLock edit(edit_lock_);
  replaceState(preset, notify_editor);
}

void PluginProcessor::replaceState(Preset preset, bool notify_editor) {
  if (notify_editor) is_editor_outdated_ = true;
  const ScopedPause pause(*this);
  engine_->allSoundsOff();
  clear();
  setPresetName(preset.name);

  // tabs will come back soon 
  // for (auto presetTab : preset.tabs) {
  //   auto tab = moduleManager.addTab(presetTab.id.type, presetTab.column, presetTab.id.number);
  //   tab->length = presetTab.length;
  //   for (auto const& [key, val] : presetTab.parameters)
  //     tab->parameterMap[key]->audioParameter->setValue(val);
  // }

  // The preset can be from a version with other parameters.
  auto set_parameters = [](model::Module& module, std::map<std::string, float> const& parameters) {
    for (auto const& [key, val] : parameters) {
      auto parameter = module.parameter_map_.find(key);
      if (parameter != module.parameter_map_.end()) parameter->second->set(val);
    }
  };

  // A module gets another number when the synth doesn't have the preset's, so modulations look theirs up by the preset's name.
  std::map<std::string, std::shared_ptr<model::Module>> loaded_modules;
  for (auto column_control : getModuleManager().pool.column_controls_) loaded_modules.emplace(column_control->name, column_control);

  for (auto presetBlock : preset.blocks) {
    Index index = { presetBlock.index.first, presetBlock.index.second };
    auto block = addBlock(presetBlock.id.type, index, presetBlock.id.number);
    if (!block) continue;
    loaded_modules.emplace(presetBlock.id.getName(), block);

    set_parameters(*block, presetBlock.parameters);

    // expanding will come back soon 
    // if (presetBlock.length > 1) {
      // expand(block->index, presetBlock.length - 1, true);
    // }
  }

  std::set<std::string> loaded_modulators;
  for (auto presetModulator : preset.modulators) {
    auto modulator = addModulator(presetModulator.id.type, presetModulator.id.number, presetModulator.colour);
    if (!modulator) continue;
    loaded_modules.emplace(presetModulator.id.getName(), modulator);
    loaded_modulators.insert(presetModulator.id.getName());
    set_parameters(*modulator, presetModulator.parameters);
  }

  // Leaves out modulations of what isn't loaded or can't be modulated, then those of their amounts, and so on.
  auto& connections = preset.connections_;
  for (size_t before = connections.size() + 1; connections.size() < before;) {
    before = connections.size();
    std::set<std::string> modulations;
    for (auto const& connection : connections) modulations.insert(ID { "modulation", connection.number }.getName());
    auto missing = [&](auto const& connection) {
      if (!loaded_modulators.count(connection.source)) return true;
      auto target = loaded_modules.find(connection.target);
      if (target != loaded_modules.end()) return !canModulate(*target->second, connection.parameter);
      return !modulations.count(connection.target) || connection.parameter != "amount";
    };
    connections.erase(std::remove_if(connections.begin(), connections.end(), missing), connections.end());
  }

  for (auto presetConnection : connections) {
    const juce::ScopedLock lock(getCriticalSection());
    auto modulator = loaded_modules[presetConnection.source];
    // A modulation can come before the one whose amount it changes. The editor lists them in the order they're loaded.
    auto loaded = loaded_modules.find(presetConnection.target);
    auto target = loaded != loaded_modules.end() ? loaded->second : getModuleManager().getModule(presetConnection.target);
    if (!target) continue;

    auto model = synth_->getModuleManager().addConnection(modulator, target, presetConnection.parameter, presetConnection.number);
    if (!model) continue;
    loaded_modules.emplace(ID { "modulation", presetConnection.number }.getName(), model);

    model->parameter_map_["amount"]->value = presetConnection.amount;
    model->parameter_map_["bipolar"]->value = presetConnection.bipolar;

    connectModulationFromModel(model);
  }


  for (auto column_control : preset.column_controls) {
    auto index = column_control.id.number - 1;
    if (index < 0 || index >= model::columns) continue;
    set_parameters(*getModuleManager().pool.column_controls_[index], column_control.parameters);
  }

  block_updates_++;
  if (!notify_editor) return dropQueuedRefresh();
  const std::lock_guard<std::mutex> lock(editor_preset_lock_);
  editor_preset_ = preset;
  // Again, because the editor may have caught up with an earlier load during this one.
  is_editor_outdated_ = true;
  triggerAsyncUpdate();
}

// A refresh queued by an earlier host load would overwrite the preset the editor just chose.
void PluginProcessor::dropQueuedRefresh() {
  const std::lock_guard<std::mutex> lock(editor_preset_lock_);
  editor_preset_.reset();
  is_editor_outdated_ = false;
}

// Hosts can restore state off the message thread, so the editor is only touched from here.
void PluginProcessor::handleAsyncUpdate() {
  std::optional<Preset> preset;
  {
    const std::lock_guard<std::mutex> lock(editor_preset_lock_);
    preset.swap(editor_preset_);
    is_editor_outdated_ = false;
  }
  if (!preset) return;
  if (auto editor = dynamic_cast<PluginEditor*>(getActiveEditor())) editor->mainComponent.loadState(*preset);
}

void PluginProcessor::clear() {
  const ScopedPause pause(*this);
  // initEngine();
  clearModulations();

  for (auto column_control : getModuleManager().pool.column_controls_) {
    for (auto const& [key, val] : column_control->parameter_map_) {
      column_control->parameter_map_[key]->value_processor->set(column_control->parameter_map_[key]->default_value);
    }
  }

  auto num_modulators = synth_->getModuleManager().getModulators().size();
  for (int i = num_modulators - 1; i >= 0; i--) {
    removeModulator(i);
  }

  auto blocks = synth_->getModuleManager().getBlocks();
  for (int i = blocks.size() - 1; i >= 0; i--) {
    removeBlock(blocks[i]->index);
  }

  getModuleManager().clear();
  getVoiceHandler()->clear();
}

void PluginProcessor::editorRemovedTab(int column) {
  // removeTab(column);
}

// #pragma warning(default:4716)
// std::shared_ptr<Tab> PluginProcessor::editorAddedTab(int column) {
  // auto type = Model::Types::noteTab;
  // return moduleManager.addTab(type, column, -1);
// }

void PluginProcessor::editorRemovedModulator(int index) {
  const juce::ScopedLock edit(edit_lock_);
  removeModulator(index);
}

void PluginProcessor::removeModulator(int index) {
  auto modulator = synth_->getModuleManager().getModulator(index);

  // Disconnecting one can remove others of the same modulator, so the list is read again each time.
  while (true) {
    auto connections = synth_->getModuleManager().getConnectionsOfSource(modulator);
    if (connections.empty()) break;
    disconnect(connections.front());
  }

  const juce::ScopedLock lock(getCriticalSection());
  getVoiceHandler()->removeModulator(index, modulator->id.type, modulator->name);
  getModuleManager().removeModulator(index);
}

void PluginProcessor::disconnect(std::shared_ptr<model::Connection>& connection) {
  // The audio thread rebuilds every modulation after a block changes. If it did that halfway through, it could read a
  // connection whose names are already cleared, or turn the default envelope off again for a modulation about to go.
  const juce::ScopedLock lock(getCriticalSection());

  bool disconnecting_osc_env = connection->source->id.type == "envelope" && connection->target->id.type == "osc" && connection->parameter_name_ == "level";
  if (disconnecting_osc_env) {
    getVoiceHandler()->setDefaultAmpEnvState(connection->target->name, true);
  }

  synth_->disconnectModulation(connection->vital_connection_);
  getModuleManager().removeConnection(connection);

  // The next modulation gets this one's name, and would be changed by anything that still targets its amount.
  for (auto dependent : getModuleManager().getConnectionsOfTarget(connection)) {
    disconnect(dependent);
  }
}

std::shared_ptr<model::Module> PluginProcessor::editorAddedModulator2(std::string code) {
  return synth_->addModulator(code);
}

void PluginProcessor::editorRemovedBlock(Index index) {
  const juce::ScopedLock edit(edit_lock_);
  removeBlock(index);
}

void PluginProcessor::removeBlock(const Index& index) {
  auto block = synth_->getModuleManager().getBlock(index);

  for (auto connection : synth_->getModuleManager().getConnectionsOfTarget(block)) {
    disconnect(connection);
  }

  getVoiceHandler()->removeBlock(index, block, getCriticalSection());
  {
    // Not held for the line above, which frees the block's memory after it lets go of the lock.
    const juce::ScopedLock lock(getCriticalSection());
    synth_->getModuleManager().removeBlock(block);
  }

  block_updates_++;
}

std::shared_ptr<model::Block> PluginProcessor::editorAddedBlock2(std::string type, Index index) {
  const juce::ScopedLock edit(edit_lock_);
  auto block = synth_->addBlock(type, index);
  block_updates_++;
  return block;
}

// std::shared_ptr<model::Block> PluginProcessor::editorAddedBlock3(Model::Type type, Index index) {
//   vital::block_change change;
//   change.index = index;
//   change.type = BlockChangeType::kAdd;
//   auto block = module_manager_.addBlock(type, index);


//   block_change_queue_.enqueue(change);

//   return block;
// }

void PluginProcessor::editorRepositionedTab(int oldColumn, int newColumn) {
  // auto tab = moduleManager.getTab(oldColumn);
  // auto columns = tab->getAllColumns();
  // auto currentBlockVoice = blockVoices[getCurrentVoiceIndex()];
  // currentBlockVoice->setColumnsState(columns, false);

  // tab->column = newColumn;
}

void PluginProcessor::editorChangedTabLength(int column, int length) {
  // auto tab = moduleManager.getTab(column);
  // tab->length = length;
}

void PluginProcessor::editorChangedBlockLength(Index index, int length) {
  // auto parent = moduleManager.getBlock(index);
  // auto difference = length - parent->length;
  // bool expanded = difference > 0;

  // if (expanded) {
  //   expand(index, difference, true);
  // } else {
  //   reduce(index, abs(difference));
  // }
}

bool PluginProcessor::editorSavedPreset(std::string name) {
  auto info = createPreset();
  info.name = name;
  auto index = preset_manager_.save(info);
  if (!index) return false;
  current_preset_index_ = *index;
  setPresetName(name);
  return true;
}

std::pair<float, float> PluginProcessor::editorRequestsModulatorValue(Index moduleIndex, int parameterIndex, int modulatorIndex) {
  // auto voice = blockVoices[getCurrentVoiceIndex()];
  // auto processor = voice->getProcessor(moduleIndex);
  // auto parameter = processor->getParameter(parameterIndex);
  // auto modulationInput = parameter->modulationInputs[modulatorIndex];

  // if (modulationInput)
  //   return { modulationInput->source->getValue(0), modulationInput->connection->getMagnitude() };

  return { 0.0f, 0.0f };
}

std::pair<float, float> PluginProcessor::editorRequestsModulatorValue(int modulationConnectionIndex) {
  // auto connection = moduleManager.getConnection(modulationConnectionIndex);
  // auto currentVoice = blockVoices[getCurrentVoiceIndex()];

  // if (auto modulationInput = currentVoice->getModulationInput(connection))
  //   return { modulationInput->source->getValue(0), modulationInput->connection->getMagnitude() };

  return { 0.0f, 0.0f };
}

Preset PluginProcessor::getStateRepresentation() {
  const juce::ScopedLock edit(edit_lock_);
  const juce::ScopedLock lock(getCriticalSection());
  auto current_state = Preset();
  current_state.name = getPresetName();

  for (auto block : getModuleManager().getBlocks()) {
    auto preset_block = Preset::Block();
    preset_block.index = { block->index.column, block->index.row }; ;
    preset_block.id = block->id;
    preset_block.length = block->length;
    current_state.blocks.push_back(preset_block);
  }

  for (auto column_control : getModuleManager().pool.column_controls_) {
    auto preset_column_control = Preset::Module();
    preset_column_control.id = column_control->id;
    for (auto parameter : column_control->parameter_map_) {
      preset_column_control.parameters[parameter.first] = parameter.second->value_processor->value();
    }
    current_state.column_controls.push_back(preset_column_control);
  }

  // for (auto tab : moduleManager.getTabs()) {
  //   auto presetTab = PresetInfo::Tab();
  //   presetTab.column = tab->column;
  //   presetTab.id = tab->id;
  //   currentState.tabs.add(presetTab);
  // }

  return current_state;
}

StringArray PluginProcessor::editorRequestsPresetNames() {
  StringArray result;
  for (auto preset : preset_manager_.presets) result.add(preset.name);
  return result;
}

const vital::StatusOutput* PluginProcessor::editorRequestsStatusOutput(std::string name) {
  return getStatusOutput(name);
}

// MainComponent::Delegate end 
void PluginProcessor::editorParameterGestureChanged(std::string module_name, std::string parameter_name, bool started) {
  if (JUCE_STANDALONE_APPLICATION) return;
  auto key = module_name + " " + parameter_name;
  if (started) {
    bridge_lookup_[key]->beginChangeGesture();
  } else {
    bridge_lookup_[key]->endChangeGesture();
  }
}

std::vector<std::shared_ptr<model::Module>> PluginProcessor::getModulators2() {
  return synth_->getModuleManager().getModulators();
}

void PluginProcessor::editorStartedAdjustingColumn(std::string control, int column) {

}

void PluginProcessor::editorEndedAdjustingColumn(std::string control, int column) {

}

void PluginProcessor::editorAdjustedColumn(std::string control, int column, float value) {
  getModuleManager().getColumnControl(column)->parameter_map_[control]->value_processor->set(value);
}

void PluginProcessor::setValue(std::string module_id, std::string parameter_name, float value) {
  synth_->getModuleManager().getModule(module_id)->parameter_map_[parameter_name]->value_processor->set(value);
}

int PluginProcessor::findCurrentPreset() {
  const auto& presets = preset_manager_.presets;
  const auto name = getPresetName();
  // A host can have loaded another one since. If it hasn't, the index tells apart presets with the same name.
  if (current_preset_index_ >= 0 && current_preset_index_ < presets.size() && presets[current_preset_index_].name == name) return current_preset_index_;
  if (name.empty()) return -1;
  auto preset = std::find_if(presets.begin(), presets.end(), [&](auto const& preset) { return preset.name == name; });
  return preset == presets.end() ? -1 : std::distance(presets.begin(), preset);
}

std::optional<Preset> PluginProcessor::editorNavigatedPreset(bool next) {
  if (preset_manager_.presets.size() == 0) return {};
  current_preset_index_ = findCurrentPreset();
  int previous_index = current_preset_index_;
  if (next) {
    if (++current_preset_index_ >= preset_manager_.presets.size()) current_preset_index_ = 0;
  } else {
    if (--current_preset_index_ < 0) current_preset_index_ = preset_manager_.presets.size() - 1;
  }
  if (current_preset_index_ == previous_index) return {};
  auto preset = preset_manager_.presets[current_preset_index_];
  loadPreset(preset, false);
  return preset;
}

std::vector<model::CopiedModulation> PluginProcessor::copyModulations(std::shared_ptr<model::Module> target) {
  std::vector<model::CopiedModulation> copied;
  for (auto connection : getModuleManager().getConnectionsOfTarget(target)) {
    copied.push_back({
      .source = connection->source,
      .source_times_retired = connection->source->times_retired,
      .parameter_name = connection->parameter_name_,
      .amount = connection->parameter_map_["amount"]->value,
      .bipolar = connection->parameter_map_["bipolar"]->value,
      .modulations = copyModulations(connection)
    });
  }
  return copied;
}

std::vector<model::CopiedBlock> PluginProcessor::editorCopiedBlocks(const std::vector<Index>& indices) {
  const juce::ScopedLock edit(edit_lock_);
  const juce::ScopedLock lock(getCriticalSection());
  std::vector<model::CopiedBlock> copied;
  for (auto index : indices) {
    auto block = getBlock2(index);
    if (!block) continue;
    std::map<std::string, float> values;
    for (auto const& [name, parameter] : block->parameter_map_) values[name] = parameter->value_processor->value();
    copied.push_back({ .type = block->id.type, .index = index, .values = values, .modulations = copyModulations(block) });
  }
  return copied;
}

bool PluginProcessor::pasteModulations(std::vector<std::pair<const std::vector<model::CopiedModulation>*, std::shared_ptr<model::Module>>> targets) {
  bool is_complete = true;
  // Level by level, so that when they don't all fit, every block's own modulations go before the ones of their amounts.
  for (size_t i = 0; i < targets.size(); i++) {
    const auto [modulations, target] = targets[i];
    for (auto const& copied : *modulations) {
      if (copied.source->times_retired != copied.source_times_retired) {
        is_complete = false;
        continue;
      }
      auto model = getModuleManager().addConnection(copied.source, target, copied.parameter_name);
      if (!model) return false;
      // Only the values, because it has no engine modulation to set until it's connected.
      model->parameter_map_["amount"]->value = copied.amount;
      model->parameter_map_["bipolar"]->value = copied.bipolar;
      connectModulationFromModel(model);
      targets.push_back({ &copied.modulations, model });
    }
  }
  return is_complete;
}

PluginProcessor::Pasted PluginProcessor::editorPastedBlocks(const std::vector<model::CopiedBlock>& copied_blocks, Index target) {
  const juce::ScopedLock edit(edit_lock_);
  Index top_left = copied_blocks[0].index;
  for (auto const& copied : copied_blocks) {
    top_left.column = std::min(top_left.column, copied.index.column);
    top_left.row = std::min(top_left.row, copied.index.row);
  }
  const Index delta = target - top_left;
  std::vector<std::shared_ptr<model::Block>> new_blocks;
  std::vector<std::pair<const std::vector<model::CopiedModulation>*, std::shared_ptr<model::Module>>> targets;
  for (auto const& copied : copied_blocks) {
    auto new_block = synth_->addBlock(copied.type, copied.index + delta);
    if (!new_block) continue;

    const juce::ScopedLock lock(getCriticalSection());
    for (auto const& [name, value] : copied.values) new_block->parameter_map_[name]->set(value);
    new_blocks.push_back(new_block);
    targets.push_back({ &copied.modulations, new_block });
  }
  bool is_complete = new_blocks.size() == copied_blocks.size();
  {
    const juce::ScopedLock lock(getCriticalSection());
    if (!pasteModulations(targets)) is_complete = false;
  }
  block_updates_++;
  return { new_blocks, is_complete };
}

void PluginProcessor::editorStartedAdjustingParameter(ID& id, std::string& parameter_name, bool started) {

}

void PluginProcessor::editorAdjustedParameter(ID& id, std::string& parameter_name, float value) {
  const juce::ScopedLock lock(getCriticalSection());
  auto module = getModuleManager().getModule(id);
  // The mouse keeps hold of a knob whose module a load removed. The module still exists, and would keep the value for its next use.
  if (!getModuleManager().isInUse(module)) return;
  module->getParameter(parameter_name)->set(value);
}