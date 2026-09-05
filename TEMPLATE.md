# JUCE Plugin Template

**Delete this file after setup.**

A minimal JUCE audio plugin template with testing and CI/CD.

## Quick Start

```bash
# 1. Clone
git clone https://github.com/YOUR_USERNAME/juce-plugin-template.git MyPlugin
cd MyPlugin

# 2. Initialize submodules
git submodule update --init --recursive

# 3. Run setup script
./scripts/init.sh

# 4. Clean up template files
rm scripts/init.sh TEMPLATE.md

# 5. Build
./scripts/build.sh
```

## What's Included

```
.
├── src/                        # Plugin source code
│   ├── PluginProcessor.cpp/h   # DSP and audio processing
│   └── PluginEditor.cpp/h      # GUI
├── scripts/
│   ├── build.sh                # Build script (macOS)
│   └── init.sh                 # Template initialization (delete after use)
├── tests/
│   ├── unit/                   # C++ unit tests (Catch2)
│   ├── integration/            # Python integration tests (pedalboard)
│   ├── compliance/             # pluginval validation
│   ├── fixtures/               # Reference audio files
│   └── utils.py                # Test utilities
├── .github/workflows/
│   ├── build.yml               # PR checks: build + test on all platforms
│   ├── release-dispatch.yml    # Hands releases off to the noahbaxter/_plugins hub
│   └── test-signing.yml        # Manual smoke test for Apple signing secrets
└── third_party/
    └── JUCE/                   # JUCE framework (submodule)
```

## Testing Architecture

Three layers of testing, all runnable via `pytest`:

1. **Unit Tests** (`tests/unit/`) - C++ tests using JUCE's UnitTest framework
2. **Integration Tests** (`tests/integration/`) - Python tests using Spotify's pedalboard to process audio through the actual plugin
3. **Compliance Tests** (`tests/compliance/`) - pluginval VST3/AU validation

```bash
# Run all tests
pytest tests/ -v

# Run specific test types
pytest tests/unit/ -v        # C++ unit tests
pytest tests/integration/ -v # Integration tests
pytest tests/compliance/ -v  # pluginval
```

## CI/CD

Two-tier model shared by all Dichotic Studios plugins:

- **This repo** (`build.yml`): cheap PR checks only: multi-platform build + tests,
  no secrets, publishes nothing.
- **The hub** (`noahbaxter/_plugins`): owns building, signing, notarization,
  packaging, CDN upload, GitHub releases, and the update manifest.
  `release-dispatch.yml` notifies it on every push to main (dry-run build) and
  on version tags (full publish).

### Hub registration (once per plugin)

```bash
cd ../_plugins
make add-plugin NAME=myplugin REPO=noahbaxter/myplugin
# fill in the new plugins.json entry (target, productName, webBuild, ...)
```

Then set the `HUB_DISPATCH_TOKEN` secret on the plugin repo: a fine-grained PAT
with Actions read/write on `noahbaxter/_plugins`.

### Creating a Release

Update `CHANGELOG.md` with a `## [x.y.z]` section, set `VERSION`, then:

```bash
git tag v1.0.0
git push origin v1.0.0
```

The hub builds all three platforms and publishes only if every platform passes.

## Prerequisites

- **macOS**: Xcode
- **Windows**: Visual Studio 2022
- **Linux**: GCC, Make, ALSA/JACK dev libraries
- **Testing**: Python 3.9+, pluginval

## The init.sh Script

The initialization script renames all template placeholders:

- Updates class names (`AudioPluginProcessor` → `YourPluginProcessor`)
- Updates plugin metadata (name, description, company, plugin codes)
- Updates build scripts and CI/CD workflow

## Adding Parameters

```cpp
// In PluginProcessor.cpp createParameterLayout()
params.push_back(std::make_unique<juce::AudioParameterFloat>(
    juce::ParameterID{"myParam", 1},
    "My Parameter",
    juce::NormalisableRange<float>(0.0f, 1.0f),
    0.5f));
```

## Adding DSP

```cpp
// In PluginProcessor.cpp processBlock()
void YourPluginProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    // Your DSP here
}
```

## Updating Reference Files

When you intentionally change DSP output:

```bash
python tests/generate_references.py
git add tests/fixtures/
git commit -m "Update reference files for new DSP behavior"
```

## Resources

- [JUCE Documentation](https://juce.com/learn/documentation)
- [JUCE Tutorials](https://juce.com/learn/tutorials)
- [pedalboard](https://github.com/spotify/pedalboard) - Python audio plugin host
- [pluginval](https://github.com/Tracktion/pluginval) - Plugin validation
