#!/bin/bash
# Test runner for DawShare
#
# Usage:
#   ./scripts/test.sh              # Run all tests (unit + integration + compliance)
#   ./scripts/test.sh -v           # Run all tests with verbose output
#   ./scripts/test.sh unit         # Run only unit tests
#   ./scripts/test.sh integration  # Run only integration tests
#   ./scripts/test.sh compliance   # Run only compliance tests
#   ./scripts/test.sh validate     # Run pluginval (default strictness 10)
#   ./scripts/test.sh validate 5   # Run pluginval at strictness 5

set -e

SCRIPT_DIR="$( cd "$( dirname "${BASH_SOURCE[0]}" )" && pwd )"
source "$SCRIPT_DIR/_common.sh"

# Parse arguments
VERBOSE=""
TEST_TYPE="all"
VALIDATE_STRICTNESS=""

for arg in "$@"; do
    case $arg in
        -v|--verbose)
            VERBOSE="-v"
            ;;
        unit|Unit|UNIT)
            TEST_TYPE="unit"
            ;;
        integration|Integration|INTEGRATION)
            TEST_TYPE="integration"
            ;;
        compliance|Compliance|COMPLIANCE)
            TEST_TYPE="compliance"
            ;;
        validate|Validate|VALIDATE)
            TEST_TYPE="validate"
            ;;
        all|All|ALL)
            TEST_TYPE="all"
            ;;
        [0-9]|[0-9][0-9])
            VALIDATE_STRICTNESS="$arg"
            ;;
        --help|-h)
            echo "Usage: ./scripts/test.sh [options] [test_type]"
            echo ""
            echo "Test types:"
            echo "  all          Run unit + integration + compliance (default)"
            echo "  unit         Run C++ unit tests only"
            echo "  integration  Run Python integration tests only"
            echo "  compliance   Run pluginval compliance tests only"
            echo "  validate     Run pluginval directly (default strictness 10)"
            echo "  validate 5   Run pluginval at specific strictness level"
            echo ""
            echo "Options:"
            echo "  -v, --verbose  Verbose output"
            exit 0
            ;;
    esac
done

echo -e "${YELLOW}=== DawShare Test Runner ===${NC}"
echo "Test type: $TEST_TYPE"

# Ensure venv is set up
ensure_venv

# Installed plugin location. Unit tests build from source and don't need it;
# integration/compliance/validate skip gracefully when it's missing.
PLUGIN_PATH="$HOME/Library/Audio/Plug-Ins/VST3/DawShare.vst3"

plugin_installed() {
    if [ ! -d "$PLUGIN_PATH" ]; then
        echo -e "${YELLOW}Plugin not found at $PLUGIN_PATH: skipping (run ./scripts/build.sh first)${NC}"
        return 1
    fi
    return 0
}

run_unit_tests() {
    echo -e "\n${BLUE}=== Running C++ Unit Tests ===${NC}"
    echo -e "${YELLOW}Building unit tests...${NC}"
    "$TESTS_DIR/unit/build.sh"
    pytest "$TESTS_DIR/unit" $VERBOSE
}

# The end-to-end stream test needs a relay to publish to (./scripts/dev.sh
# runs one). Without this variable those tests skip and the rest still run.
#   DAWSHARE_TEST_SERVER=http://localhost:8787 ./scripts/test.sh integration
run_integration_tests() {
    echo -e "\n${BLUE}=== Running Integration Tests ===${NC}"
    plugin_installed || return 0
    pytest "$TESTS_DIR/integration" $VERBOSE
}

run_compliance_tests() {
    echo -e "\n${BLUE}=== Running Compliance Tests ===${NC}"
    plugin_installed || return 0
    pytest "$TESTS_DIR/compliance" $VERBOSE
}

run_validate() {
    local strictness="${VALIDATE_STRICTNESS:-10}"
    echo -e "\n${BLUE}=== Running pluginval (strictness $strictness) ===${NC}"
    plugin_installed || return 0

    local pluginval=""
    if command -v pluginval &> /dev/null; then
        pluginval="pluginval"
    elif [[ -x "/Applications/pluginval.app/Contents/MacOS/pluginval" ]]; then
        pluginval="/Applications/pluginval.app/Contents/MacOS/pluginval"
    elif [[ -x "/usr/local/bin/pluginval" ]]; then
        pluginval="/usr/local/bin/pluginval"
    else
        echo -e "${RED}pluginval not found${NC}"
        echo "Install from: https://github.com/Tracktion/pluginval"
        exit 1
    fi

    "$pluginval" --strictness-level "$strictness" --validate "$PLUGIN_PATH"
}

case "$TEST_TYPE" in
    unit)
        run_unit_tests
        ;;
    integration)
        run_integration_tests
        ;;
    compliance)
        run_compliance_tests
        ;;
    validate)
        run_validate
        ;;
    all)
        run_unit_tests
        run_integration_tests
        run_compliance_tests
        ;;
esac

echo ""
echo -e "${GREEN}All tests passed!${NC}"
