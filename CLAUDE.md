# DawShare

JUCE audio plugin. VST3/AU on macOS, VST3 on Windows, VST3/LV2/CLAP on Linux.

## Build

```bash
./scripts/build.sh              # Dev build: universal VST3 + AU, no LTO, installed
./scripts/build.sh dist         # Every format, LTO, zipped, RELEASE channel
./scripts/build.sh debug        # Debug build
./scripts/build.sh standalone   # Build and launch standalone app
./scripts/build.sh watch        # Auto-rebuild on src/web changes
./scripts/build.sh install      # Install the last build without rebuilding
./scripts/build.sh clean        # Remove build artifacts
```

`--no-install` skips installing, `--no-launch` skips launching the standalone.

## Test

```bash
./scripts/test.sh               # Run unit + integration + compliance
./scripts/test.sh unit          # C++ unit tests only
./scripts/test.sh integration   # Python integration tests only
./scripts/test.sh compliance    # pluginval compliance tests only
./scripts/test.sh validate      # pluginval at strictness 10 (or: validate 5)
```

## Adding Web Assets

New JS/CSS/images need registration in two places or the build silently breaks:

1. Add file path to `juce_add_binary_data(DawShareData ...)` in `CMakeLists.txt`
2. Register in `PluginEditor.cpp` `getResource()` table
3. BinaryData naming: hyphens are dropped entirely (NOT converted to underscores),
   dots become underscores (`my-file.js` -> `myfile_js`, not `my_file_js`).
   Wrong name = cryptic linker error.

## Versioning

- `VERSION` at repo root is the single source of truth; CMake reads it.
- Local/CI builds are `DEV` channel with a sha-stamped version string;
  `-DBUILD_CHANNEL=RELEASE` builds carry the plain version.
- Releases: add a `## [x.y.z]` section to `CHANGELOG.md`, set `VERSION`, tag
  `vx.y.z`, push. The noahbaxter/_plugins hub builds, signs, and publishes.

## Standalone-only code

`src/PluginEditor.cpp` and everything else in `target_sources(DawShare ...)` compiles
into the shared library **once**, with `JucePlugin_Build_Standalone` always `0`. A
`#if JucePlugin_Build_Standalone` block there compiles to nothing in every format,
silently. Standalone-only behaviour goes in `src/StandaloneApp.cpp` (built only into
the `DawShare_Standalone` target) and is reached from shared code through
`src/StandaloneHooks.h`, which is null in plugin builds.

`juce_StandaloneFilterWindow.h` is not self-contained: include the same preamble
JUCE's own standalone TU uses, or you get "undeclared identifier 'std'".

## Rules

- Don't run build/test commands -- tell me to run them
- Don't increment or commit changes to `VERSION`
