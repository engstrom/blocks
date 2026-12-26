<div alt style="text-align: center; transform: scale(.5);">
  <img alt="Block grid with two oscillators feeding a filter and a delay" src="packaging/background.png" />
</div>
<div align="center">

**blocks is a modular synthesizer available as standalone, VST3 & AU for Windows, macOS & Linux.**
</div>

This is a fork of [dan-german/blocks](https://github.com/dan-german/blocks), which hasn't been updated since August 2024. It moves to JUCE 8, fixes crashes and a large memory leak, and removes the analytics and update check. There are no downloads yet, so you'll need to build it yourself.

## How to build

Download [CMake](https://cmake.org) 3.22 or newer (JUCE 8 requires it)

Clone the repo

```
git clone https://github.com/engstrom/blocks
```

Change to project directory

```
cd blocks
```

Populate [JUCE](https://juce.com)

```
git submodule update --init
```

Then build with CMake

```
cmake -Bbuild -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```
This will result in a release build in the build directory.

For more detailed instructions please refer to the [JUCE CMake API](https://github.com/juce-framework/JUCE/blob/master/docs/CMake%20API.md)

## Render tests

`blocks_render` plays a fixed phrase through every preset in `Assets/` without opening a window, and `Tests/render/run.sh` compares the result with the references in `Tests/render/golden/`. References are per platform, because the same preset renders with different samples on each one. `run.sh` picks the set that matches the build.

```
cmake --build build --config Release --target blocks_render
Tests/render/run.sh build/blocks_render_artefacts/Release/blocks_render
```

On Windows, run `run.sh` from Git Bash.

If a change is meant to alter the sound, listen to the new renders and then update the references with `--bless`. That only replaces the set for the platform you run it on, so repeat it on each one. For a platform you don't have, use the renders attached to the failed CI run.

## License

blocks is licensed under the GPL-3.0 (see `LICENSE`). It's built with JUCE 8, whose open-source license is the AGPLv3, so binaries you build and distribute carry AGPLv3 terms.

## How to use

[**Playthrough**](https://youtu.be/f-hJaOvzaT4?si=DZZIarRXv_In-7eQ) by the original author, recorded with the original version

At the center lies the block grid, where you can add sound sources and effects. Sound flows downwards, meaning any effect will shape the sound sources above it.

To the right stands the modulators menu, a space for adding LFOs and envelopes; And to the left you'll find the the modulation matrix, which controls connections between modulators and blocks.

Tabs, placed above the block grid, control which column of blocks activates when a note is played.

## Architecture
<img src="./packaging/uml.svg" width="100%">

## Contributing 
Bug reports and ideas go in this repo's [issues](https://github.com/engstrom/blocks/issues). Pull requests are welcome too.
