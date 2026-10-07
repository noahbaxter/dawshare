#pragma once

#include <JuceHeader.h>
#include <unordered_map>
#include "util/ProcessBlockProbe.h"
#include "net/StreamPublisher.h"

class DawShareProcessor : public juce::AudioProcessor,
                             private juce::AsyncUpdater,
                             private juce::Timer
{
public:
    DawShareProcessor();
    ~DawShareProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

#ifndef JucePlugin_PreferredChannelConfigurations
    bool isBusesLayoutSupported(const juce::AudioProcessor::BusesLayout& layouts) const override;
#endif

    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }

    dawshare::StreamPublisher& getPublisher() { return publisher; }

    /** Starts broadcasting with the password saved in this project's state,
        and records that it is live. A project saved while live starts again by
        itself when it is reopened, to the same link. */
    void startStream();
    void stopStream();

    /** The relay to publish to. Baked in at build time; DAWSHARE_SERVER in the
        environment overrides it, which is how a local relay gets tested. */
    static juce::String serverUrl();

    /** Standalone only: whether the captured audio is also sent to the output
        device. Off by default, because you are normally already hearing the
        source in the app you are capturing, and monitoring it a second time is
        how a loopback device turns into a feedback loop. */
    bool isMonitorEnabled() const noexcept { return monitorEnabled.load(std::memory_order_relaxed); }
    void setMonitorEnabled(bool shouldMonitor);

protected:
    // Call in prepareToPlay to enable smoothing for a parameter
    void enableSmoothing(const juce::String& paramId, double smoothingTimeSeconds = 0.02);

    // Call once per block: updates the smoother's target from the parameter and
    // returns it. Call getNextValue() on the result per sample. (Never look
    // parameters up by string per sample; it hashes on the audio thread.)
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>& updateSmoother(const juce::String& paramId);

    // setLatencySamples() triggers host PDC/graph rebuilds and is not safe to
    // call from the audio thread. This defers it to the message thread.
    void setLatencySamplesDeferred(int newLatency);

    // prepareToPlay's block size, clamped to >= 1. Hosts treat it as an
    // estimate: FL Studio sends larger blocks, some hosts prepare with 0.
    // Size internal buffers from this, and chunk oversized host blocks to it.
    int preparedBlockSize = 1;

private:
    void handleAsyncUpdate() override;
    void timerCallback() override;   // flushes the debug probe at ~1Hz

    // Debug-only audio-callback diagnostics (no-op in release): timing budget,
    // late callbacks, NaN/Inf, peaks. Logs to /tmp/<plugin>_timing.log.
    plugin_util::ProcessBlockProbe blockProbe;

    dawshare::StreamPublisher publisher;

    juce::AudioProcessorValueTreeState apvts;
    std::unordered_map<juce::String, juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>> smoothers;
    double currentSampleRate = 44100.0;
    std::atomic<int> pendingLatencySamples { 0 };
    std::atomic<bool> monitorEnabled { false };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DawShareProcessor)
};
