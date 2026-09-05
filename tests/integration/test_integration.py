import pytest
import numpy as np
from pathlib import Path
from pedalboard import load_plugin
from utils import load_audio, generate_sine, rms, samples_equal


# =============================================================================
# Correctness Tests - Verify the actual DSP math is correct
# =============================================================================

# DawShare is a tap, not an effect. The host's audio must come out exactly as it
# went in, at every gain setting: "gain" trims the outgoing stream only. A plugin
# that coloured the mix it is reporting on would be worse than useless on a
# master bus.

@pytest.mark.parametrize("gain_db", [-60.0, -6.0, 0.0, 6.0, 12.0])
def test_output_is_identical_to_input(plugin_path, gain_db):
    """Host audio passes through untouched at any stream gain."""
    plugin = load_plugin(plugin_path)
    plugin.gain_db = gain_db

    input_audio = generate_sine()
    output = plugin.process(input_audio.copy(), 44100)

    np.testing.assert_allclose(
        output, input_audio, rtol=0, atol=1e-7,
        err_msg=f"Plugin altered host audio at gain_db={gain_db}"
    )


def test_stream_gain_does_not_change_host_level(plugin_path):
    """Sweeping stream gain leaves the host output level flat."""
    input_audio = generate_sine()
    reference = rms(input_audio)

    for gain_db in (-60.0, 0.0, 12.0):
        plugin = load_plugin(plugin_path)
        plugin.gain_db = gain_db
        ratio = rms(plugin.process(input_audio.copy(), 44100)) / reference
        assert 0.99 < ratio < 1.01, f"gain_db={gain_db} changed host level to {ratio:.3f}x"


# =============================================================================
# Regression Tests - Catch unintentional changes to DSP output
# Auto-discovers all input files and tests against their references
# =============================================================================

# Test configurations matching generate_references.py
# One setting only: stream gain does not affect host output, so varying it here
# would just write three identical reference files.
GAIN_SETTINGS = [
    (0.0, "unity"),
]


def get_regression_test_cases():
    """Discover all input files and generate test cases."""
    fixtures = Path(__file__).parent.parent / "fixtures"
    input_dir = fixtures / "input"
    ref_dir = fixtures / "references"

    if not input_dir.exists():
        return []

    cases = []
    for input_file in sorted(input_dir.glob("*.wav")):
        stem = input_file.stem
        for gain, suffix in GAIN_SETTINGS:
            ref_file = ref_dir / f"{stem}_{suffix}.wav"
            case_id = f"{stem}_{suffix}"
            cases.append(pytest.param(input_file, ref_file, gain, id=case_id))

    return cases


@pytest.mark.parametrize("input_file,reference_file,gain_db", get_regression_test_cases())
def test_regression(plugin_path, input_file, reference_file, gain_db):
    """Regression: output matches reference for given input and settings."""
    if not input_file.exists():
        pytest.skip(f"Input file not found: {input_file}")
    if not reference_file.exists():
        pytest.skip(f"Reference not found: {reference_file}. Run: python tests/generate_references.py")

    plugin = load_plugin(plugin_path)
    plugin.gain_db = gain_db

    input_audio, sr = load_audio(input_file)
    expected, _ = load_audio(reference_file)
    output = plugin.process(input_audio, sr)

    passed, msg = samples_equal(output, expected)
    assert passed, f"Output changed ({msg}). Intentional? Run: python tests/generate_references.py"
