#!/bin/bash
# Build script for DawShare: one entry point for all local dev workflows.
#
# Usage:
#   ./scripts/build.sh                 # Release build + install (default)
#   ./scripts/build.sh debug           # Debug build + install
#   ./scripts/build.sh standalone      # Build and launch the standalone app
#   ./scripts/build.sh watch           # Standalone with auto-rebuild on src/web changes
#   ./scripts/build.sh clean           # Remove build artifacts
#   ./scripts/build.sh clean --all     # Also remove venv and caches
#   ./scripts/build.sh uninstall       # Remove installed plugins
#   ./scripts/build.sh install         # Install the last build, no rebuild
#   ./scripts/build.sh fast            # arm64 + VST3/AU only, for iterating
#
# Updating a plugin while the DAW is open: run `uninstall`, rescan in the DAW so
# it drops the entry, then `install` and rescan again. Whether that beats a
# restart depends on the host, see the note printed by `uninstall`.
#
# Options:
#   --release                          # RELEASE channel (default is DEV)
#   --no-install                       # Skip installation (release/debug)
#   --no-launch                        # Build standalone without launching

set -e

source "$(dirname "$0")/_common.sh"

RELEASE_DIR="$PROJECT_ROOT/releases"
STANDALONE_BUILD_DIR="$PROJECT_ROOT/build-standalone"
APP_PATH="$STANDALONE_BUILD_DIR/${PLUGIN_NAME}_artefacts/Debug/Standalone/$PRODUCT_NAME.app"
APP_BINARY="$APP_PATH/Contents/MacOS/$PRODUCT_NAME"

# Parse arguments
MODE="Dev"
INSTALL=true
LAUNCH=true
CLEAN_ALL=false

# DEV stamps the version with the commit sha and shows the compile time in the
# UI. RELEASE is the clean version number, and is what CI builds.
BUILD_CHANNEL="DEV"

for arg in "$@"; do
    case $arg in
        dist|Dist|DIST)
            MODE="Dist"
            BUILD_CHANNEL="RELEASE"
            ;;
        dev|Dev|DEV)
            MODE="Dev"
            ;;
        debug|Debug|DEBUG)
            MODE="Debug"
            ;;
        clean|Clean|CLEAN)
            MODE="Clean"
            ;;
        uninstall|Uninstall|UNINSTALL)
            MODE="Uninstall"
            ;;
        install|Install|INSTALL)
            MODE="Install"
            ;;
        standalone|Standalone|STANDALONE)
            MODE="Standalone"
            ;;
        watch|Watch|WATCH)
            MODE="Watch"
            ;;
        --channel=*)
            BUILD_CHANNEL=$(echo "${arg#*=}" | tr '[:lower:]' '[:upper:]')
            ;;
        --no-install)
            INSTALL=false
            ;;
        --no-launch)
            LAUNCH=false
            ;;
        --all|-a)
            CLEAN_ALL=true
            ;;
        --help|-h)
            echo "Usage: ./scripts/build.sh [mode] [options]"
            echo ""
            echo "Modes:"
            echo "  dev         Universal, VST3 + AU, installed. The default."
            echo "  dist        Every format, LTO, zipped, RELEASE channel"
            echo "  debug       Debug configuration, arm64"
            echo "  standalone  Build and launch the standalone app"
            echo "  watch       Standalone with auto-rebuild on src/web changes"
            echo "  install     Install the last build without rebuilding"
            echo "  uninstall   Remove installed plugins"
            echo "  clean       Remove build artifacts (--all: also venv and caches)"
            echo ""
            echo "Options:"
            echo "  --channel=dev|release   Version labelling (dist implies release)"
            echo "  --no-install            Skip installation"
            echo "  --no-launch             Build standalone without launching"
            echo ""
            echo "dev skips LTO and the extra formats. Use dist before shipping."
            exit 0
            ;;
    esac
done

echo -e "${YELLOW}=== $PLUGIN_NAME Build Script (CMake) ===${NC}"
echo "Project root: $PROJECT_ROOT"
echo "Channel: $BUILD_CHANNEL"
echo "Mode: $MODE"

# Remembers which directory produced the installed binaries, so `install` and
# `dist` never disagree about what "the last build" means.
LAST_BUILD_MARKER="$PROJECT_ROOT/.last-build-dir"

record_build_dir() {
    echo "$1" > "$LAST_BUILD_MARKER" 2>/dev/null || true
}

install_plugins() {
    local src_dir="$1"
    local vst3_dest="$HOME/Library/Audio/Plug-Ins/VST3"
    local au_dest="$HOME/Library/Audio/Plug-Ins/Components"

    # Warn about system-level copies: DAWs load /Library over ~/Library, so a
    # stale installer copy silently shadows every dev build installed below.
    local system_vst3="/Library/Audio/Plug-Ins/VST3/$PLUGIN_NAME.vst3"
    local system_au="/Library/Audio/Plug-Ins/Components/$PLUGIN_NAME.component"
    if [ -d "$system_vst3" ] || [ -d "$system_au" ]; then
        echo ""
        echo -e "${YELLOW}⚠  System-level plugin copies detected (they shadow your dev build):${NC}"
        [ -d "$system_vst3" ] && echo "    $system_vst3"
        [ -d "$system_au" ]   && echo "    $system_au"
        if [ -t 0 ]; then
            printf "  Remove them? (requires sudo) [y/N] "
            read -r answer
            if [ "$answer" = "y" ] || [ "$answer" = "Y" ]; then
                [ -d "$system_vst3" ] && sudo rm -rf "$system_vst3" && echo "    Removed $system_vst3"
                [ -d "$system_au" ]   && sudo rm -rf "$system_au"   && echo "    Removed $system_au"
            else
                echo "  Skipped: the DAW may load the old system copy instead of your build."
            fi
        fi
    fi

    echo -e "\n${YELLOW}Installing plugins to user library...${NC}"
    mkdir -p "$vst3_dest" "$au_dest"

    local vst3_name="$PRODUCT_NAME.vst3"
    local au_name="$PRODUCT_NAME.component"

    if [ -d "$src_dir/VST3/$vst3_name" ]; then
        rm -rf "$vst3_dest/$PLUGIN_NAME.vst3"
        cp -R "$src_dir/VST3/$vst3_name" "$vst3_dest/$PLUGIN_NAME.vst3"
        if [ -f "$vst3_dest/$PLUGIN_NAME.vst3/Contents/MacOS/$PRODUCT_NAME" ]; then
            echo -e "${GREEN}✓ Installed VST3 to $vst3_dest${NC}"
        else
            echo -e "${RED}✗ VST3 installation failed - binary not found${NC}"
            exit 1
        fi
    fi

    if [ -d "$src_dir/AU/$au_name" ]; then
        rm -rf "$au_dest/$PLUGIN_NAME.component"
        cp -R "$src_dir/AU/$au_name" "$au_dest/$PLUGIN_NAME.component"
        if [ -f "$au_dest/$PLUGIN_NAME.component/Contents/MacOS/$PRODUCT_NAME" ]; then
            echo -e "${GREEN}✓ Installed AU to $au_dest${NC}"
        else
            echo -e "${RED}✗ AU installation failed - binary not found${NC}"
            exit 1
        fi
    fi

    # Touch bundles to trigger DAW rescan
    touch "$vst3_dest/$PLUGIN_NAME.vst3" 2>/dev/null || true
    touch "$au_dest/$PLUGIN_NAME.component" 2>/dev/null || true
    echo -e "${CYAN}Hint: If your DAW shows an old version, rescan plugins or restart the DAW.${NC}"
}

needs_reconfigure() {
    local build_dir="$1"
    if [ ! -f "$build_dir/CMakeCache.txt" ]; then
        return 0
    fi
    if ! grep -q "CMAKE_HOME_DIRECTORY:INTERNAL=$PROJECT_ROOT" "$build_dir/CMakeCache.txt" 2>/dev/null; then
        echo -e "${YELLOW}Project path changed, reconfiguring...${NC}"
        rm -rf "$build_dir"
        return 0
    fi
    if [ "$PROJECT_ROOT/CMakeLists.txt" -nt "$build_dir/CMakeCache.txt" ]; then
        echo -e "${YELLOW}CMakeLists.txt changed, reconfiguring...${NC}"
        return 0
    fi
    if [ -f "$PROJECT_ROOT/VERSION" ]; then
        local current_version cached_version
        current_version=$(cat "$PROJECT_ROOT/VERSION" | tr -d '[:space:]')
        cached_version=$(grep "^CMAKE_PROJECT_VERSION:STATIC=" "$build_dir/CMakeCache.txt" 2>/dev/null | cut -d= -f2)
        if [ "$current_version" != "$cached_version" ]; then
            echo -e "${YELLOW}VERSION changed ($cached_version → $current_version), reconfiguring...${NC}"
            rm -rf "$build_dir"
            return 0
        fi
    fi
    return 1
}

# --- Standalone helpers (Debug build in its own dir for fast UI iteration) ---

quit_standalone() {
    # Gracefully quit any running instance first so JUCE saves its state (audio
    # device selection and parameters persist only via the clean-quit path; a
    # plain SIGTERM skips that and loses your tweaks between builds).
    osascript -e "quit app \"$PRODUCT_NAME\"" 2>/dev/null || true
    for _ in $(seq 1 25); do
        pgrep -f "$PRODUCT_NAME.app" >/dev/null 2>&1 || break
        sleep 0.2
    done
    pkill -f "$PRODUCT_NAME.app" 2>/dev/null || true
    sleep 0.3
}

configure_standalone() {
    local xcodeproj="$STANDALONE_BUILD_DIR/${PLUGIN_NAME}.xcodeproj"
    local need_configure=false
    if [ ! -f "$STANDALONE_BUILD_DIR/CMakeCache.txt" ] || [ ! -d "$xcodeproj" ]; then
        need_configure=true
    elif ! grep -q "CMAKE_HOME_DIRECTORY:INTERNAL=$PROJECT_ROOT" "$STANDALONE_BUILD_DIR/CMakeCache.txt" 2>/dev/null; then
        echo -e "${YELLOW}Project path changed, reconfiguring...${NC}"
        rm -rf "$STANDALONE_BUILD_DIR"
        need_configure=true
    elif [ "$PROJECT_ROOT/CMakeLists.txt" -nt "$STANDALONE_BUILD_DIR/CMakeCache.txt" ]; then
        echo -e "${YELLOW}CMakeLists.txt changed, reconfiguring...${NC}"
        need_configure=true
    elif [ -f "$PROJECT_ROOT/VERSION" ]; then
        local current_version cached_version
        current_version=$(cat "$PROJECT_ROOT/VERSION" | tr -d '[:space:]')
        cached_version=$(grep "^CMAKE_PROJECT_VERSION:STATIC=" "$STANDALONE_BUILD_DIR/CMakeCache.txt" 2>/dev/null | cut -d= -f2)
        if [ "$current_version" != "$cached_version" ]; then
            echo -e "${YELLOW}VERSION changed ($cached_version → $current_version), reconfiguring...${NC}"
            rm -rf "$STANDALONE_BUILD_DIR"
            need_configure=true
        fi
    fi

    if [ "$need_configure" = true ]; then
        echo -e "${YELLOW}Configuring CMake (first build takes ~30s)...${NC}"
        CMAKE_OUTPUT=$(cmake -B "$STANDALONE_BUILD_DIR" -G Xcode \
            -DCMAKE_OSX_ARCHITECTURES="arm64" \
            -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 \
            "$PROJECT_ROOT" 2>&1) || {
            echo "$CMAKE_OUTPUT"
            echo -e "${RED}CMake configuration failed: cleaning stale build dir${NC}"
            rm -rf "$STANDALONE_BUILD_DIR"
            exit 1
        }
        fix_ownership "$STANDALONE_BUILD_DIR"
        echo -e "${GREEN}✓ CMake configured${NC}"
    fi
}

build_standalone() {
    echo -e "${YELLOW}Building standalone app...${NC}"
    BUILD_OUTPUT=$(cmake --build "$STANDALONE_BUILD_DIR" --config Debug --target ${PLUGIN_NAME}_Standalone --parallel -- -quiet 2>&1) || {
        echo "$BUILD_OUTPUT"
        echo -e "${RED}Build failed${NC}"
        return 1
    }
    fix_ownership "$STANDALONE_BUILD_DIR"

    if [ ! -d "$APP_PATH" ]; then
        echo -e "${RED}Build failed - app not found at $APP_PATH${NC}"
        return 1
    fi
    return 0
}

run_watch() {
    if ! command -v fswatch &> /dev/null; then
        echo -e "${RED}fswatch not found. Install with: brew install fswatch${NC}"
        exit 1
    fi

    APP_PID=""

    kill_app() {
        if [ -n "$APP_PID" ] && kill -0 "$APP_PID" 2>/dev/null; then
            kill "$APP_PID" 2>/dev/null
            wait "$APP_PID" 2>/dev/null
        fi
        APP_PID=""
    }

    cleanup() {
        echo -e "\n${YELLOW}Stopping watch...${NC}"
        kill_app
        exit 0
    }
    trap cleanup SIGINT SIGTERM

    echo -e "${CYAN}=== Watch Mode ===${NC}"
    echo -e "Watching: src/, web/"
    echo -e "Press Ctrl+C to stop\n"

    # Launch initial instance
    "$APP_BINARY" &
    APP_PID=$!
    echo -e "${GREEN}✓ Launched (pid $APP_PID)${NC}"

    # Watch and rebuild. -l 0.5 debounces rapid saves; path mode (no -o) lets us
    # skip files the build itself rewrites, which would retrigger the watch forever.
    fswatch -l 0.5 "$PROJECT_ROOT/src" "$PROJECT_ROOT/web" | while read -r changed; do
        case "$changed" in
            *.generated.*) continue ;;
        esac
        # Coalesce a burst into ONE rebuild: a multi-file save emits an event per
        # file, and events queue up while a slow rebuild runs. Swallow everything
        # until the stream goes quiet for 1s, so we rebuild once per burst.
        while read -r -t 1 _drain; do :; done

        START=$(python3 -c 'import time; print(time.time())')
        echo -e "\n${YELLOW}Change detected, rebuilding...${NC}"

        # Touch CMakeLists to force BinaryData regeneration (CMake misses web/ changes)
        touch "$PROJECT_ROOT/CMakeLists.txt"

        if build_standalone; then
            BUILD_DONE=$(python3 -c 'import time; print(time.time())')
            kill_app
            "$APP_BINARY" &
            APP_PID=$!
            END=$(python3 -c 'import time; print(time.time())')
            BUILD_TIME=$(python3 -c "print(f'{${BUILD_DONE} - ${START}:.2f}s')")
            TOTAL_TIME=$(python3 -c "print(f'{${END} - ${START}:.2f}s')")
            echo -e "${GREEN}✓ Reloaded (pid $APP_PID)${NC} (build: ${BUILD_TIME}, total: ${TOTAL_TIME})"
        else
            echo -e "${RED}Build failed - keeping current version${NC}"
        fi
    done
    exit 0
}

case "$MODE" in
    Clean)
        echo -e "\n${YELLOW}Cleaning build artifacts...${NC}"
        for dir in "$BUILD_DIR" "$STANDALONE_BUILD_DIR" "$TESTS_DIR/unit/build" "$TESTS_DIR/output" "$RELEASE_DIR"; do
            if [ -d "$dir" ]; then
                echo "Removing ${dir#$PROJECT_ROOT/}/"
                rm -rf "$dir"
            fi
        done

        echo "Removing __pycache__ directories"
        find "$PROJECT_ROOT" -type d -name "__pycache__" -exec rm -rf {} + 2>/dev/null || true
        find "$PROJECT_ROOT" -type d -name ".pytest_cache" -exec rm -rf {} + 2>/dev/null || true
        find "$PROJECT_ROOT" -type f -name "*.pyc" -delete 2>/dev/null || true

        if [ "$CLEAN_ALL" = true ]; then
            echo -e "${YELLOW}Deep clean...${NC}"
            if [ -d "$VENV_DIR" ]; then
                echo "Removing .venv/"
                rm -rf "$VENV_DIR"
            fi
            if [ -f "$PROJECT_ROOT/CMakeUserPresets.json" ]; then
                echo "Removing CMakeUserPresets.json"
                rm -f "$PROJECT_ROOT/CMakeUserPresets.json"
            fi
        fi
        echo -e "${GREEN}✓ Cleaned${NC}"
        ;;

    Uninstall)
        echo -e "\n${YELLOW}Removing installed plugins...${NC}"
        removed=0
        for bundle in \
            "$HOME/Library/Audio/Plug-Ins/VST3/$PLUGIN_NAME.vst3" \
            "$HOME/Library/Audio/Plug-Ins/Components/$PLUGIN_NAME.component" \
            "$HOME/Library/Audio/Plug-Ins/CLAP/$PRODUCT_NAME.clap" \
            "$HOME/.lv2/$PRODUCT_NAME.lv2"
        do
            if [ -e "$bundle" ]; then
                rm -rf "$bundle"
                echo "  removed $bundle"
                removed=$((removed + 1))
            fi
        done

        if [ "$removed" -eq 0 ]; then
            echo "  nothing installed"
        fi

        echo -e "${GREEN}✓ Uninstalled${NC}"
        echo ""
        echo -e "${CYAN}To swap the plugin without closing the DAW:${NC}"
        echo "  1. rescan plugins in the DAW now, so it drops the missing entry"
        echo "  2. ./scripts/build.sh install"
        echo "  3. rescan again"
        echo ""
        echo -e "${YELLOW}This does not always work.${NC} A host keeps the loaded binary"
        echo "mapped for the life of the process, so any instance already placed on a"
        echo "track keeps running the old code until the project is reopened. Reaper"
        echo "generally picks up the new build on rescan; Logic caches AU validation"
        echo "and Ableton often needs a restart regardless."
        ;;

    Dev)
        # A universal release of five formats recompiles the JUCE plugin client
        # wrappers once per format per architecture, which is most of the wall
        # clock and all of it wasted when the target is one VST3 on this machine.
        #
        # Its own build directory on purpose: sharing one with the universal
        # build would force a full reconfigure on every switch.
        FAST_BUILD_DIR="$PROJECT_ROOT/build-dev"

        ensure_submodules

        CCACHE_ARGS=()
        if command -v ccache >/dev/null 2>&1; then
            CCACHE_ARGS=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
            echo -e "${CYAN}Using ccache${NC}"
        fi

        echo -e "\n${YELLOW}Configuring dev build (universal, VST3 + AU)...${NC}"
        cmake -B "$FAST_BUILD_DIR" \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
            -DDAWSHARE_FAST_BUILD=ON \
            -DBUILD_CHANNEL="$BUILD_CHANNEL" \
            "${CCACHE_ARGS[@]}" \
            > /dev/null || exit 1

        echo -e "${YELLOW}Building...${NC}"
        cmake --build "$FAST_BUILD_DIR" --config Release \
            --target ${PLUGIN_NAME}_VST3 ${PLUGIN_NAME}_AU \
            -j$(cpu_count) || exit 1

        if [ "$INSTALL" = true ]; then
            install_plugins "$FAST_BUILD_DIR/${PLUGIN_NAME}_artefacts/Release"
        fi
        record_build_dir "$FAST_BUILD_DIR"

        echo ""
        echo -e "${CYAN}VST3 + AU only, no LTO, no packaging. Run 'dist' before shipping.${NC}"
        ;;

    Install)
        # Whichever directory built last, so this cannot silently install a
        # stale universal build after a dev build, or the reverse.
        last_dir=$(cat "$LAST_BUILD_MARKER" 2>/dev/null || echo "")
        src_dir="$last_dir/${PLUGIN_NAME}_artefacts/Release"

        if [ -z "$last_dir" ] || [ ! -d "$src_dir" ]; then
            echo -e "${RED}No build found to install.${NC}"
            echo "Run ./scripts/build.sh first."
            exit 1
        fi

        echo -e "${CYAN}Installing from $(basename "$last_dir")${NC}"
        install_plugins "$src_dir"
        ;;

    Standalone|Watch)
        ensure_submodules
        quit_standalone
        configure_standalone
        build_standalone || exit 1

        if [ "$MODE" = "Watch" ]; then
            run_watch
        elif [ "$LAUNCH" = true ]; then
            echo -e "${GREEN}✓ Built. Launching (Ctrl+C to quit)...${NC}"
            exec "$APP_BINARY"
        else
            echo -e "${GREEN}✓ Built.${NC}"
        fi
        ;;

    Debug)
        ensure_submodules
        check_stale_cache

        if needs_reconfigure "$BUILD_DIR"; then
            echo -e "\n${YELLOW}Configuring Debug build...${NC}"
        fi
        cmake -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_OSX_ARCHITECTURES="arm64" -DBUILD_CHANNEL="$BUILD_CHANNEL"

        echo -e "\n${YELLOW}Building Debug...${NC}"
        cmake --build "$BUILD_DIR" --config Debug -j$(cpu_count)

        echo -e "${GREEN}✓ Debug build complete${NC}"

        if [ "$INSTALL" = true ]; then
            install_plugins "$BUILD_DIR/${PLUGIN_NAME}_artefacts/Debug"
        fi
        ;;

    Dist)
        ensure_submodules
        check_stale_cache

        if needs_reconfigure "$BUILD_DIR"; then
            echo -e "\n${YELLOW}Configuring Release build (Universal Binary)...${NC}"
        fi
        CCACHE_ARGS=()
        if command -v ccache >/dev/null 2>&1; then
            CCACHE_ARGS=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
        fi

        cmake -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DBUILD_CHANNEL="$BUILD_CHANNEL" "${CCACHE_ARGS[@]}"

        echo -e "\n${YELLOW}Building Release...${NC}"
        cmake --build "$BUILD_DIR" --config Release -j$(cpu_count)

        ARTEFACTS_DIR="$BUILD_DIR/${PLUGIN_NAME}_artefacts/Release"
        VST3_PATH="$ARTEFACTS_DIR/VST3/$PRODUCT_NAME.vst3"
        AU_PATH="$ARTEFACTS_DIR/AU/$PRODUCT_NAME.component"

        if [ ! -d "$VST3_PATH" ] || [ ! -d "$AU_PATH" ]; then
            echo -e "${RED}Error: Build artifacts missing${NC}"
            exit 1
        fi

        # Report every format CMake was configured to build (required + optional)
        echo -e "\n${YELLOW}Build artifacts:${NC}"
        for fmt_ext in "VST3:vst3" "AU:component" "AAX:aaxplugin" "LV2:lv2" "CLAP:clap" "Standalone:app"; do
            fmt="${fmt_ext%%:*}"
            ext="${fmt_ext##*:}"
            fmt_path="$ARTEFACTS_DIR/$fmt/$PRODUCT_NAME.$ext"
            if [ -e "$fmt_path" ]; then
                if [ "$fmt" = "AAX" ]; then
                    echo -e "  ${GREEN}✓ AAX${NC} (unsigned/dev-only - won't load in Pro Tools until PACE-signed)"
                else
                    echo -e "  ${GREEN}✓ $fmt${NC}"
                fi
            elif [ "$fmt" = "VST3" ] || [ "$fmt" = "AU" ]; then
                : # already handled by the hard-fail above
            else
                echo -e "  ${YELLOW}- $fmt not built${NC}"
            fi
        done

        # Check Universal Binary
        echo "Checking architectures..."
        VST3_ARCHS=$(lipo -archs "$VST3_PATH/Contents/MacOS/$PRODUCT_NAME" 2>/dev/null || echo "unknown")

        if [[ "$VST3_ARCHS" == *"arm64"* ]] && [[ "$VST3_ARCHS" == *"x86_64"* ]]; then
            echo -e "${GREEN}✓ VST3 is Universal Binary: $VST3_ARCHS${NC}"
        else
            echo -e "${YELLOW}Warning: VST3 is not universal: $VST3_ARCHS${NC}"
        fi

        echo -e "${GREEN}✓ Release build complete${NC}"

        if [ "$INSTALL" = true ]; then
            install_plugins "$ARTEFACTS_DIR"
            record_build_dir "$BUILD_DIR"
        fi

        # Create Release Package
        echo -e "\n${YELLOW}Creating release package...${NC}"
        VERSION=$(cat "$PROJECT_ROOT/VERSION" 2>/dev/null || echo "0.1.0")
        RELEASE_NAME="$PLUGIN_NAME-v${VERSION}-macOS"
        TEMP_DIR="/tmp/$RELEASE_NAME"

        rm -rf "$TEMP_DIR"
        mkdir -p "$TEMP_DIR"

        cp -R "$VST3_PATH" "$TEMP_DIR/$PLUGIN_NAME.vst3"
        cp -R "$AU_PATH" "$TEMP_DIR/$PLUGIN_NAME.component"

        cat > "$TEMP_DIR/Install.command" << 'INSTALL_SCRIPT'
#!/bin/bash
DIR="$( cd "$( dirname "${BASH_SOURCE[0]}" )" && pwd )"
PLUGIN_NAME="DawShare"
echo "Installing $PLUGIN_NAME..."
mkdir -p "$HOME/Library/Audio/Plug-Ins/VST3"
mkdir -p "$HOME/Library/Audio/Plug-Ins/Components"
cp -R "$DIR/$PLUGIN_NAME.vst3" "$HOME/Library/Audio/Plug-Ins/VST3/"
cp -R "$DIR/$PLUGIN_NAME.component" "$HOME/Library/Audio/Plug-Ins/Components/"
echo ""
echo "Removing Gatekeeper quarantine attributes (may require password)..."
sudo xattr -cr "$HOME/Library/Audio/Plug-Ins/VST3/$PLUGIN_NAME.vst3"
sudo xattr -cr "$HOME/Library/Audio/Plug-Ins/Components/$PLUGIN_NAME.component"
echo ""
echo "Done! Please restart your DAW."
read -p "Press any key to exit..."
INSTALL_SCRIPT
        chmod +x "$TEMP_DIR/Install.command"

        cat > "$TEMP_DIR/README.txt" << EOF
$PLUGIN_NAME v${VERSION} - macOS Release

This bundle contains:
- $PLUGIN_NAME.vst3 (VST3 plugin)
- $PLUGIN_NAME.component (Audio Unit plugin)
- Install.command (automatic installer script)

Installation:
1. Double-click Install.command for automatic installation
2. Or manually copy plugins to:
   - VST3: ~/Library/Audio/Plug-Ins/VST3/
   - AU: ~/Library/Audio/Plug-Ins/Components/

Requirements: macOS 10.15 or later
Built: $(date)
EOF

        mkdir -p "$RELEASE_DIR"
        cd /tmp
        zip -qr "$RELEASE_DIR/${RELEASE_NAME}.zip" "$RELEASE_NAME" -x "*.DS_Store"
        rm -rf "$TEMP_DIR"

        echo -e "${GREEN}✓ Release package created: $RELEASE_DIR/${RELEASE_NAME}.zip${NC}"
        ;;
esac

echo ""
echo -e "${GREEN}Done!${NC}"
