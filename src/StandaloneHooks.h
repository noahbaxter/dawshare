#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace dawshare
{

/** Standalone-only actions, reached from shared code.

    The editor is compiled into the shared library, where
    JucePlugin_Build_Standalone is always 0 no matter which format ends up
    linking it, so it cannot call StandalonePluginHolder directly: the code
    would compile away to nothing in every build. The standalone app fills these
    in at startup instead, and they stay null everywhere else.
*/
struct StandaloneHooks
{
    /** The host's audio device state, as an object the web UI renders directly:

            input, output          currently selected device names
            inputs, outputs        every name the device type offers
            sampleRate, bufferSize what the open device is running at
            sampleRates, bufferSizes  what it will accept

        Null in a plugin, where the host owns routing and the panel hides these
        rows entirely rather than showing controls that do nothing. */
    static std::function<juce::var()> describeAudioSetup;

    /** Applies whichever of those fields the object carries and leaves the rest
        alone, so the UI can send one changed control rather than the whole
        setup. Deliberately not paired with a getter for the result: changing a
        device renegotiates rate and buffer, so the caller has to re-read
        describeAudioSetup() rather than assume what it asked for stuck. */
    static std::function<void (const juce::var&)> applyAudioSetup;
};

}  // namespace dawshare
