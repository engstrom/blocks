// Offline renderer for regression testing: loads a .blocks preset, plays a fixed
// MIDI phrase through the real plugin processor and writes the result to a file.
//
//   blocks_render render <preset.blocks> <out.flac>
//   blocks_render compare <a> <b> [max-difference-dB]

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <iostream>

// Defined by the plugin. Going through it keeps this file from depending on the plugin's own headers.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace {

constexpr double kSampleRate = 44100.0;
constexpr int kBlockSize = 512;
constexpr double kLengthSeconds = 3.0;
constexpr float kDefaultToleranceDb = -60.0f;

struct NoteEvent {
  double seconds;
  int note;
  bool on;
};

// One held bass note, then a triad, then a tail long enough to hear releases and effects.
const NoteEvent kPhrase[] = {
  { 0.05, 48, true },  { 0.85, 48, false },
  { 1.00, 60, true },  { 1.00, 64, true },  { 1.00, 67, true },
  { 1.80, 60, false }, { 1.80, 64, false }, { 1.80, 67, false },
};

// The processor dereferences the host playhead without a null check.
struct StoppedPlayHead: juce::AudioPlayHead {
  juce::Optional<PositionInfo> getPosition() const override {
    PositionInfo info;
    info.setBpm(120.0);
    info.setIsPlaying(false);
    return info;
  }
};

float toDb(float gain) { return gain > 0.0f ? 20.0f * std::log10(gain) : -200.0f; }

int render(const juce::File& preset_file, const juce::File& out_file) {
  auto preset = preset_file.loadFileAsString().toStdString();
  if (preset.empty()) {
    std::cerr << "cannot read " << preset_file.getFullPathName() << "\n";
    return 2;
  }

  std::unique_ptr<juce::AudioProcessor> owned_processor(createPluginFilter());
  auto& processor = *owned_processor;
  StoppedPlayHead play_head;
  processor.setPlayHead(&play_head);
  processor.setPlayConfigDetails(0, 2, kSampleRate, kBlockSize);
  processor.setStateInformation(preset.data(), (int)preset.size());
  processor.prepareToPlay(kSampleRate, kBlockSize);

  const int total_samples = (int)(kLengthSeconds * kSampleRate);
  juce::AudioBuffer<float> output(2, total_samples);
  output.clear();
  juce::AudioBuffer<float> block(2, kBlockSize);

  for (int start = 0; start < total_samples; start += kBlockSize) {
    const int count = std::min(kBlockSize, total_samples - start);
    juce::MidiBuffer midi;
    for (const auto& event : kPhrase) {
      const int position = (int)(event.seconds * kSampleRate);
      if (position < start || position >= start + count) continue;
      midi.addEvent(event.on ? juce::MidiMessage::noteOn(1, event.note, (juce::uint8)100)
                             : juce::MidiMessage::noteOff(1, event.note), position - start);
    }
    block.setSize(2, count, false, false, true);
    block.clear();
    processor.processBlock(block, midi);
    for (int channel = 0; channel < 2; channel++) output.copyFrom(channel, start, block, channel, 0, count);
  }
  processor.releaseResources();

  bool finite = true;
  for (int channel = 0; channel < 2; channel++)
    for (int i = 0; i < total_samples; i++)
      if (!std::isfinite(output.getSample(channel, i))) finite = false;

  const float peak = output.getMagnitude(0, total_samples);
  const float rms = std::max(output.getRMSLevel(0, 0, total_samples), output.getRMSLevel(1, 0, total_samples));

  out_file.deleteFile();
  std::unique_ptr<juce::FileOutputStream> stream = out_file.createOutputStream();
  if (!stream) {
    std::cerr << "cannot write " << out_file.getFullPathName() << "\n";
    return 2;
  }
  juce::FlacAudioFormat flac;
  std::unique_ptr<juce::AudioFormatWriter> writer(flac.createWriterFor(stream.get(), kSampleRate, 2, 16, {}, 5));
  if (writer) stream.release();
  if (!writer || !writer->writeFromAudioSampleBuffer(output, 0, total_samples)) {
    std::cerr << "cannot write " << out_file.getFullPathName() << "\n";
    return 2;
  }
  writer.reset();

  std::cout << preset_file.getFileNameWithoutExtension() << ": peak " << toDb(peak) << " dB, rms " << toDb(rms) << " dB"
            << (finite ? "" : ", NON-FINITE SAMPLES") << (peak == 0.0f ? ", SILENT" : "") << (peak > 1.0f ? ", CLIPS" : "") << "\n";
  return finite ? 0 : 1;
}

bool load(const juce::File& file, juce::AudioBuffer<float>& into, double& sample_rate) {
  juce::AudioFormatManager formats;
  formats.registerBasicFormats();
  std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
  if (!reader) return false;
  sample_rate = reader->sampleRate;
  into.setSize((int)reader->numChannels, (int)reader->lengthInSamples);
  return reader->read(&into, 0, (int)reader->lengthInSamples, 0, true, true);
}

int compare(const juce::File& a_file, const juce::File& b_file, float tolerance_db) {
  juce::AudioBuffer<float> a, b;
  double a_rate = 0.0, b_rate = 0.0;
  if (!load(a_file, a, a_rate) || !load(b_file, b, b_rate)) {
    std::cerr << "cannot read one of the files\n";
    return 2;
  }
  if (a_rate != b_rate || a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples()) {
    std::cout << a_file.getFileNameWithoutExtension() << ": FAIL, sample rate, length or channel count differs\n";
    return 1;
  }

  float worst = 0.0f;
  for (int channel = 0; channel < a.getNumChannels(); channel++)
    for (int i = 0; i < a.getNumSamples(); i++)
      worst = std::max(worst, std::abs(a.getSample(channel, i) - b.getSample(channel, i)));

  const bool pass = toDb(worst) <= tolerance_db;
  std::cout << a_file.getFileNameWithoutExtension() << ": " << (pass ? "ok" : "FAIL") << ", largest difference " << toDb(worst) << " dB\n";
  return pass ? 0 : 1;
}

}

int main(int argc, char* argv[]) {
  juce::ScopedJuceInitialiser_GUI juce_init;
  juce::StringArray args(argv + 1, argc - 1);

  if (args.size() == 3 && args[0] == "render")
    return render(juce::File::getCurrentWorkingDirectory().getChildFile(args[1]), juce::File::getCurrentWorkingDirectory().getChildFile(args[2]));

  if ((args.size() == 3 || args.size() == 4) && args[0] == "compare")
    return compare(juce::File::getCurrentWorkingDirectory().getChildFile(args[1]), juce::File::getCurrentWorkingDirectory().getChildFile(args[2]),
                   args.size() == 4 ? args[3].getFloatValue() : kDefaultToleranceDb);

  std::cerr << "usage: blocks_render render <preset.blocks> <out.flac>\n       blocks_render compare <a> <b> [max-difference-dB]\n";
  return 2;
}
