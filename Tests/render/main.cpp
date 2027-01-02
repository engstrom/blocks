// Offline renderer for regression testing: loads a .blocks preset, plays a fixed
// MIDI phrase through the real plugin processor and writes the result to a file.
//
//   blocks_render render <preset.blocks> <out.flac>
//   blocks_render compare <a> <b> [max-difference-dB]
//   blocks_render reverb-check
//   blocks_render playhead-check <preset.blocks>
//   blocks_render instance-check <preset.blocks>...
//   blocks_render add-remove-check <preset.blocks>
//   blocks_render modulation-check
//   blocks_render modulatable-check
//   blocks_render paste-check
//   blocks_render preset-file-check
//   blocks_render lfo-check
//   blocks_render limit-check
//   blocks_render unknown-check
//   blocks_render reload-check
//   blocks_render defaults-check
//   blocks_render edit-check
//   blocks_render platform

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "vital/synthesis/effects/reverb.h"
#include "vital/synthesis/framework/utils.h"
#include "vital/synthesis/producers/synth_oscillator.h"
#include "add_remove_check.h"
#include "defaults_check.h"
#include "edit_check.h"
#include "lfo_check.h"
#include "limit_check.h"
#include "modulatable_check.h"
#include "modulation_check.h"
#include "paste_check.h"
#include "preset_file_check.h"
#include "reload_check.h"
#include "unknown_check.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <string>
#include <vector>

// Defined by the plugin. Going through it keeps this file from depending on the plugin's own headers.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace {

constexpr unsigned char kJunk = 0xa5;
constexpr std::uint32_t kJunkWord = 0xa5a5a5a5;
std::atomic<bool> fill_new_memory { false };
std::atomic<std::uint32_t> memory_fill { kJunkWord };

struct ScopedMemoryFill {
  explicit ScopedMemoryFill(std::uint32_t word = kJunkWord) {
    memory_fill = word;
    fill_new_memory = true;
  }
  ~ScopedMemoryFill() { fill_new_memory = false; }
};

void* allocate(std::size_t size) {
  void* memory = std::malloc(size > 0 ? size : 1);
  if (memory == nullptr) throw std::bad_alloc();
  if (fill_new_memory) {
    const std::uint32_t word = memory_fill;
    for (std::size_t i = 0; i < size; i += sizeof(word))
      std::memcpy(static_cast<char*>(memory) + i, &word, std::min(sizeof(word), size - i));
  }
  return memory;
}

} // namespace

// New memory often happens to be zeroed, which hides a buffer that nothing cleared. Replacing these for the whole
// renderer lets reverbCheck() and instanceCheck() fill it themselves, the same way on every platform.
void* operator new(std::size_t size) { return allocate(size); }
void* operator new[](std::size_t size) { return allocate(size); }
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }

namespace {

constexpr double kSampleRate = 44100.0;
constexpr int kBlockSize = 512;
constexpr double kLengthSeconds = 3.0;
constexpr float kDefaultToleranceDb = -60.0f;

// Names this build's folder in Tests/render/golden/. It comes from the build rather than from uname, which describes
// the shell: an Intel build running under Rosetta needs the Intel references. An unknown platform still builds;
// run.sh then reports that it has no references.
#if JUCE_MAC
  #define BLOCKS_RENDER_OS "macos"
#elif JUCE_WINDOWS
  #define BLOCKS_RENDER_OS "windows"
#elif JUCE_LINUX
  #define BLOCKS_RENDER_OS "linux"
#else
  #define BLOCKS_RENDER_OS "unknown"
#endif
#if JUCE_ARM && JUCE_64BIT
  #define BLOCKS_RENDER_CPU "arm64"
#elif JUCE_INTEL && JUCE_64BIT
  #define BLOCKS_RENDER_CPU "x86_64"
#else
  #define BLOCKS_RENDER_CPU "unknown"
#endif
constexpr const char* kPlatform = BLOCKS_RENDER_OS "-" BLOCKS_RENDER_CPU;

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

// A host playhead whose fields can each be left out, as hosts are allowed to.
struct TestPlayHead: juce::AudioPlayHead {
  bool has_position = true;
  bool playing = false;
  juce::Optional<double> bpm;
  juce::Optional<double> ppq;

  juce::Optional<PositionInfo> getPosition() const override {
    if (!has_position) return {};
    PositionInfo info;
    info.setIsPlaying(playing);
    info.setBpm(bpm);
    info.setPpqPosition(ppq);
    return info;
  }
};

float toDb(float gain) { return gain > 0.0f ? 20.0f * std::log10(gain) : -200.0f; }

// Gives the next processor the same random numbers every time. Otherwise each one in a process gets its own, and two renders
// of a preset differ. The oscillators' shared table is made first because the first oscillator in a process makes it, which
// uses up a seed that later ones don't.
void restartRandomNumbers() {
  vital::RandomValues::instance();
  vital::utils::RandomGenerator::next_seed_ = 0;
}

// Plays kPhrase through a fresh processor. With no play_head, the processor runs without one, as in some hosts.
void renderPreset(const std::string& preset, juce::AudioPlayHead* play_head, juce::AudioBuffer<float>& output) {
  std::unique_ptr<juce::AudioProcessor> owned_processor(createPluginFilter());
  auto& processor = *owned_processor;
  processor.setPlayHead(play_head);
  processor.setPlayConfigDetails(0, 2, kSampleRate, kBlockSize);
  processor.setStateInformation(preset.data(), (int)preset.size());
  processor.prepareToPlay(kSampleRate, kBlockSize);

  const int total_samples = (int)(kLengthSeconds * kSampleRate);
  output.setSize(2, total_samples);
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
}

float largestDifference(const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b) {
  float worst = 0.0f;
  for (int channel = 0; channel < std::min(a.getNumChannels(), b.getNumChannels()); channel++)
    for (int i = 0; i < std::min(a.getNumSamples(), b.getNumSamples()); i++)
      worst = std::max(worst, std::abs(a.getSample(channel, i) - b.getSample(channel, i)));
  return worst;
}

bool isFinite(const juce::AudioBuffer<float>& buffer) {
  for (int channel = 0; channel < buffer.getNumChannels(); channel++)
    for (int i = 0; i < buffer.getNumSamples(); i++)
      if (!std::isfinite(buffer.getSample(channel, i))) return false;
  return true;
}

int render(const juce::File& preset_file, const juce::File& out_file) {
  auto preset = preset_file.loadFileAsString().toStdString();
  if (preset.empty()) {
    std::cerr << "cannot read " << preset_file.getFullPathName() << "\n";
    return 2;
  }

  juce::AudioBuffer<float> output;
  renderPreset(preset, nullptr, output);
  const int total_samples = output.getNumSamples();

  const bool finite = isFinite(output);

  const float peak = output.getMagnitude(0, total_samples);
  const float rms = std::max(output.getRMSLevel(0, 0, total_samples), output.getRMSLevel(1, 0, total_samples));

  out_file.deleteFile();
  std::unique_ptr<juce::OutputStream> stream = out_file.createOutputStream();
  if (!stream) {
    std::cerr << "cannot write " << out_file.getFullPathName() << "\n";
    return 2;
  }
  juce::FlacAudioFormat flac;
  // On success the writer takes the stream; on failure it stays here and is freed with it.
  auto writer = flac.createWriterFor(stream, juce::AudioFormatWriterOptions().withSampleRate(kSampleRate).withNumChannels(2).withBitsPerSample(16).withQualityOptionIndex(5));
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

  const float worst = largestDifference(a, b);
  const bool pass = toDb(worst) <= tolerance_db;
  std::cout << a_file.getFileNameWithoutExtension() << ": " << (pass ? "ok" : "FAIL") << ", largest difference " << toDb(worst) << " dB\n";
  return pass ? 0 : 1;
}

bool allZero(const vital::mono_float* data, int count) {
  return std::all_of(data, data + count, [](vital::mono_float value) { return value == 0.0f; });
}

// If the operator new above weren't the one in use, a check that fills memory could pass without testing anything.
// Volatile, because the compiler may otherwise assume that new memory has no particular contents.
bool newMemoryHoldsJunk() {
  constexpr size_t kSize = 1 << 20;
  void* memory = ::operator new[](kSize);
  const volatile unsigned char* bytes = static_cast<const volatile unsigned char*>(memory);
  const bool junk = bytes[0] == kJunk && bytes[kSize / 2] == kJunk && bytes[kSize - 1] == kJunk;
  ::operator delete[](memory);
  return junk;
}

// A sample-rate change reallocates the reverb's buffers without a hardReset(), so they must come back zeroed.
int reverbCheck() {
  const ScopedMemoryFill fill;
  if (!newMemoryHoldsJunk()) {
    std::cout << "reverb-check: FAIL, new memory isn't filled with junk, so an uncleared buffer could go unnoticed\n";
    return 1;
  }

  vital::Reverb reverb;
  int current_rate = vital::kDefaultSampleRate;
  for (int sample_rate : { 96000, 44100, 192000 }) {
    const int feedback_size = reverb.max_feedback_size_ + vital::Reverb::kExtraLookupSample;
    const int allpass_size = reverb.getBufferScale(current_rate) * (1 << vital::Reverb::kBaseAllpassBits) * vital::poly_float::kSize;
    for (auto memory : reverb.feedback_memories_) std::fill(memory, memory + feedback_size, 1.0f);
    for (auto lookup : reverb.allpass_lookups_) std::fill((vital::mono_float*)lookup, (vital::mono_float*)lookup + allpass_size, 1.0f);

    reverb.setSampleRate(sample_rate);
    current_rate = sample_rate;

    const int new_feedback_size = reverb.max_feedback_size_ + vital::Reverb::kExtraLookupSample;
    const int new_allpass_size = reverb.getBufferScale(sample_rate) * (1 << vital::Reverb::kBaseAllpassBits) * vital::poly_float::kSize;
    for (auto memory : reverb.feedback_memories_) {
      if (!allZero(memory, new_feedback_size)) {
        std::cout << "reverb-check: FAIL, feedback buffer not cleared after switching to " << sample_rate << " Hz\n";
        return 1;
      }
    }
    for (auto lookup : reverb.allpass_lookups_) {
      if (!allZero((const vital::mono_float*)lookup, new_allpass_size)) {
        std::cout << "reverb-check: FAIL, allpass buffer not cleared after switching to " << sample_rate << " Hz\n";
        return 1;
      }
    }
  }
  std::cout << "reverb-check: ok\n";
  return 0;
}

// A host may omit the playhead or any of its fields. The processor must then keep its current tempo and time.
struct PlayHeadCase {
  const char* name;
  bool null_play_head;
  bool has_position;
  bool playing;
  juce::Optional<double> bpm;
  juce::Optional<double> ppq;
  bool should_match;  // the baseline: stopped at 120 BPM, the engine's default tempo
};

const PlayHeadCase kPlayHeadCases[] = {
  { "baseline", false, true, false, 120.0, {}, true },
  { "no playhead", true, false, false, {}, {}, true },
  { "no position", false, false, false, {}, {}, true },
  { "stopped, no tempo", false, true, false, {}, {}, true },
  { "playing, no tempo or position", false, true, true, {}, {}, true },
  { "playing, no position", false, true, true, 120.0, {}, true },
  { "playing, no tempo", false, true, true, {}, 16.0, true },
  { "playing, zero tempo", false, true, true, 0.0, 16.0, true },
  // The controls show the preset reacts to both tempo and position, so a lost tempo or time would show up.
  { "control: stopped at 90 BPM", false, true, false, 90.0, {}, false },
  { "control: playing at beat 16", false, true, true, 120.0, 16.0, false },
};

int playheadCheck(const juce::File& preset_file) {
  const auto preset = preset_file.loadFileAsString().toStdString();
  if (preset.empty()) {
    std::cerr << "cannot read " << preset_file.getFullPathName() << "\n";
    return 2;
  }

  std::vector<juce::AudioBuffer<float>> renders(std::size(kPlayHeadCases));
  for (int i = 0; i < (int)std::size(kPlayHeadCases); i++) {
    const auto& test = kPlayHeadCases[i];
    TestPlayHead play_head;
    play_head.has_position = test.has_position;
    play_head.playing = test.playing;
    play_head.bpm = test.bpm;
    play_head.ppq = test.ppq;
    restartRandomNumbers();
    renderPreset(preset, test.null_play_head ? nullptr : &play_head, renders[i]);
  }

  const auto& baseline = renders[0];
  int failed = 0;
  for (int i = 0; i < (int)std::size(kPlayHeadCases); i++) {
    const auto& test = kPlayHeadCases[i];
    const bool finite = isFinite(renders[i]);
    const float difference = largestDifference(renders[i], baseline);
    const bool matches = difference == 0.0f;
    if (!finite || matches != test.should_match) {
      std::cout << "playhead-check: FAIL, " << test.name << ": " << (finite ? "" : "non-finite samples, ")
                << (matches ? "same as the baseline" : "differs from the baseline by up to " + std::to_string(toDb(difference)) + " dB") << "\n";
      failed = 1;
    }
  }
  if (!failed) std::cout << "playhead-check: ok\n";
  return failed;
}

// Processors in one process may share nothing that changes the sound except the seeds of their random numbers.
//
// A later instance can also get memory that an earlier one freed, with its values still in it. Which memory it gets
// depends on the platform, so each render gets filled memory instead: junk for the first, and for the second a small
// number that a member nobody set could mistake for a real setting. Filling only the second could hide a fault,
// because the first would then get whatever the preset before it left behind.
int instanceCheck(const juce::StringArray& preset_paths) {
  constexpr std::uint32_t kPlausibleSetting = 1;
  {
    const ScopedMemoryFill fill;
    if (!newMemoryHoldsJunk()) {
      std::cout << "instance-check: FAIL, new memory isn't filled, so this would test nothing\n";
      return 1;
    }
  }

  int failed = 0;
  bool seeds_matter = false;
  for (const auto& path : preset_paths) {
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(path);
    const auto preset = file.loadFileAsString().toStdString();
    if (preset.empty()) {
      std::cerr << "cannot read " << file.getFullPathName() << "\n";
      return 2;
    }

    juce::AudioBuffer<float> first, same_seeds;
    restartRandomNumbers();
    {
      const ScopedMemoryFill fill;
      renderPreset(preset, nullptr, first);
    }
    restartRandomNumbers();
    {
      const ScopedMemoryFill fill(kPlausibleSetting);
      renderPreset(preset, nullptr, same_seeds);
    }

    if (!isFinite(first) || !isFinite(same_seeds)) {
      std::cout << "instance-check: FAIL, " << file.getFileNameWithoutExtension() << ": non-finite samples\n";
      failed = 1;
    } else if (const float difference = largestDifference(first, same_seeds); difference > 0.0f) {
      std::cout << "instance-check: FAIL, " << file.getFileNameWithoutExtension() << ": a second instance with the same random numbers differs by up to "
                << toDb(difference) << " dB\n";
      failed = 1;
    }

    // One preset that differs is enough.
    if (!seeds_matter) {
      juce::AudioBuffer<float> next_seeds;
      const ScopedMemoryFill fill;
      renderPreset(preset, nullptr, next_seeds);
      seeds_matter = largestDifference(first, next_seeds) > 0.0f;
    }
  }
  // Two instances that play the same notes would otherwise start every random phase together.
  if (!seeds_matter) {
    std::cout << "instance-check: FAIL, instances no longer get random numbers of their own\n";
    failed = 1;
  }
  if (!failed) std::cout << "instance-check: ok\n";
  return failed;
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

  if (args.size() == 1 && args[0] == "platform") {
    std::cout << kPlatform << "\n";
    return 0;
  }

  if (args.size() == 1 && args[0] == "reverb-check")
    return reverbCheck();

  if (args.size() == 2 && args[0] == "playhead-check")
    return playheadCheck(juce::File::getCurrentWorkingDirectory().getChildFile(args[1]));

  if (args.size() >= 2 && args[0] == "instance-check") {
    args.remove(0);
    return instanceCheck(args);
  }

  if (args.size() == 2 && args[0] == "add-remove-check")
    return addRemoveCheck(juce::File::getCurrentWorkingDirectory().getChildFile(args[1]));

  if (args.size() == 1 && args[0] == "modulation-check")
    return modulationCheck();

  if (args.size() == 1 && args[0] == "modulatable-check")
    return modulatableCheck();

  if (args.size() == 2 && args[0] == "modulatable-target")
    return modulatableTarget(args[1].toStdString());

  if (args.size() == 1 && args[0] == "paste-check")
    return pasteCheck();

  if (args.size() == 1 && args[0] == "preset-file-check")
    return presetFileCheck();

  if (args.size() == 1 && args[0] == "lfo-check")
    return lfoCheck();

  if (args.size() == 1 && args[0] == "limit-check")
    return limitCheck();

  if (args.size() == 1 && args[0] == "unknown-check")
    return unknownCheck();

  if (args.size() == 1 && args[0] == "reload-check")
    return reloadCheck();

  if (args.size() == 1 && args[0] == "defaults-check")
    return defaultsCheck();

  if (args.size() == 1 && args[0] == "edit-check")
    return editCheck();

  if (args.size() == 4 && args[0] == "modulation-render")
    return modulationRender(args[1].getIntValue(), args[2], juce::File::getCurrentWorkingDirectory().getChildFile(args[3]));

  std::cerr << "usage: blocks_render render <preset.blocks> <out.flac>\n       blocks_render compare <a> <b> [max-difference-dB]\n       blocks_render reverb-check\n"
               "       blocks_render playhead-check <preset.blocks>\n       blocks_render instance-check <preset.blocks>...\n       blocks_render add-remove-check <preset.blocks>\n"
               "       blocks_render modulation-check\n       blocks_render modulatable-check\n       blocks_render paste-check\n       blocks_render preset-file-check\n       blocks_render lfo-check\n       blocks_render limit-check\n       blocks_render unknown-check\n       blocks_render reload-check\n       blocks_render defaults-check\n       blocks_render edit-check\n       blocks_render platform\n";
  return 2;
}
