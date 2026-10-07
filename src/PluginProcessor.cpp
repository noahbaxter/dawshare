#include "PluginProcessor.h"

// Baked in so installing the plugin is the entire setup. Forks point it at
// their own relay with cmake -DDAWSHARE_RELAY_URL=https://... ; the fallback
// below only applies to builds that bypass CMake.
#ifndef DAWSHARE_RELAY_URL
 #define DAWSHARE_RELAY_URL "https://dawshare.dichoticstudios.com"
#endif

juce::String DawShareProcessor::serverUrl()
{
    return juce::SystemStats::getEnvironmentVariable ("DAWSHARE_SERVER", DAWSHARE_RELAY_URL);
}

void DawShareProcessor::startStream()
{
    // Made once and kept with the project, so a stop/start or a reopened
    // session keeps the link that was already shared.
    auto secret = apvts.state.getProperty ("streamSecret", juce::String()).toString();

    if (secret.isEmpty())
    {
        secret = juce::Uuid().toString();
        apvts.state.setProperty ("streamSecret", secret, nullptr);
    }

    apvts.state.setProperty ("streamLive", true, nullptr);

    publisher.goLive (serverUrl(), secret,
                      apvts.state.getProperty ("streamPassword", juce::String()).toString());
}

void DawShareProcessor::stopStream()
{
    apvts.state.setProperty ("streamLive", false, nullptr);
    publisher.stop();
}

DawShareProcessor::DawShareProcessor()
#ifndef JucePlugin_PreferredChannelConfigurations
    : AudioProcessor(BusesProperties()
#if ! JucePlugin_IsMidiEffect
#if ! JucePlugin_IsSynth
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
#endif
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
#endif
                         ),
      apvts(*this, nullptr, "Parameters", createParameterLayout())
#endif
{
#if JUCE_DEBUG
    startTimer(1000);   // flush the audio-callback probe log at ~1Hz
#endif
}

DawShareProcessor::~DawShareProcessor()
{
    stopTimer();
    // No deferred latency callback may fire after teardown.
    cancelPendingUpdate();
}

void DawShareProcessor::timerCallback()
{
    blockProbe.flush();
}

juce::AudioProcessorValueTreeState::ParameterLayout DawShareProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"gain", 1},
        "Gain",
        juce::NormalisableRange<float>(-60.0f, 12.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));

    return {params.begin(), params.end()};
}

void DawShareProcessor::enableSmoothing(const juce::String& paramId, double smoothingTimeSeconds)
{
    smoothers[paramId].reset(currentSampleRate, smoothingTimeSeconds);
}

juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>& DawShareProcessor::updateSmoother(const juce::String& paramId)
{
    auto& smoother = smoothers[paramId];
    if (auto* param = apvts.getRawParameterValue(paramId))
        smoother.setTargetValue(param->load());
    return smoother;
}

void DawShareProcessor::setLatencySamplesDeferred(int newLatency)
{
    pendingLatencySamples.store(newLatency, std::memory_order_relaxed);
    triggerAsyncUpdate();
}

void DawShareProcessor::handleAsyncUpdate()
{
    setLatencySamples(pendingLatencySamples.load(std::memory_order_relaxed));
    // Some hosts cache latency at load time and don't pick up changes without this.
    updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withLatencyChanged(true));
}

const juce::String DawShareProcessor::getName() const
{
    return JucePlugin_Name;
}

bool DawShareProcessor::acceptsMidi() const
{
#if JucePlugin_WantsMidiInput
    return true;
#else
    return false;
#endif
}

bool DawShareProcessor::producesMidi() const
{
#if JucePlugin_ProducesMidiOutput
    return true;
#else
    return false;
#endif
}

bool DawShareProcessor::isMidiEffect() const
{
#if JucePlugin_IsMidiEffect
    return true;
#else
    return false;
#endif
}

double DawShareProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

int DawShareProcessor::getNumPrograms()
{
    return 1;
}

int DawShareProcessor::getCurrentProgram()
{
    return 0;
}

void DawShareProcessor::setCurrentProgram(int index)
{
    juce::ignoreUnused(index);
}

const juce::String DawShareProcessor::getProgramName(int index)
{
    juce::ignoreUnused(index);
    return {};
}

void DawShareProcessor::changeProgramName(int index, const juce::String& newName)
{
    juce::ignoreUnused(index, newName);
}

void DawShareProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    preparedBlockSize = std::max(1, samplesPerBlock);

    // Enable smoothing for parameters that need it
    enableSmoothing("gain", 0.02); // 20ms smoothing

    // Latency-introducing DSP should report here so the host has it from the
    // first block, then use setLatencySamplesDeferred() for runtime changes.
    setLatencySamples(0);

    publisher.prepare(sampleRate, preparedBlockSize);
}

void DawShareProcessor::releaseResources()
{
    // Deliberately does not stop the stream. Hosts call this around every
    // render, bounce and consolidate, then prepare again, and a broadcast that
    // ended each time would have to be restarted by hand mid-session.
}

#ifndef JucePlugin_PreferredChannelConfigurations
bool DawShareProcessor::isBusesLayoutSupported(const juce::AudioProcessor::BusesLayout& layouts) const
{
#if JucePlugin_IsMidiEffect
    juce::ignoreUnused(layouts);
    return true;
#else
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono() &&
        layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

#if ! JucePlugin_IsSynth
    if (layouts.getMainOutputChannelSet() != layouts.getMainInputChannelSet())
        return false;
#endif

    return true;
#endif
}
#endif

void DawShareProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused(midiMessages);
    juce::ScopedNoDenormals noDenormals;
    blockProbe.beginBlock();

    auto totalNumInputChannels = getTotalNumInputChannels();
    auto totalNumOutputChannels = getTotalNumOutputChannels();

    for (auto i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear(i, 0, buffer.getNumSamples());

    // Hosts treat prepareToPlay's block size as an estimate: FL Studio sends
    // larger blocks and some hosts send zero-length ones. DSP that sizes
    // internal buffers in prepareToPlay must split oversized blocks into
    // chunks of <= preparedBlockSize, e.g.:
    //   for (int offset = 0; offset < numSamples; offset += preparedBlockSize)
    //       processChunk(offset, std::min(preparedBlockSize, numSamples - offset));
    // The tap below is size-independent, so no chunking is needed.

    // DawShare is a tap, not an effect. The host's audio passes through
    // untouched: anything else would mean the plugin colours the mix it is
    // supposed to be reporting on. "gain" trims the outgoing stream only.
    auto& gainSmoother = updateSmoother("gain");
    const float streamGain = juce::Decibels::decibelsToGain(gainSmoother.getTargetValue());
    gainSmoother.skip(buffer.getNumSamples());

    // An offline render runs as fast as the machine allows, not at playback
    // speed, so to a listener it would be seconds of audio arriving in a burst.
    if (! isNonRealtime())
        publisher.pushAudio(buffer.getArrayOfReadPointers(),
                            totalNumInputChannels,
                            buffer.getNumSamples(),
                            streamGain);

    // Standalone is a capture tool, not an insert. There is no downstream to
    // feed, and the input is normally a loopback device carrying audio the
    // user can already hear, so echoing it to the output device gains nothing
    // and, on a real input, howls. The plugin builds are untouched: a plugin
    // that swallowed its own bus would be broken.
    if (wrapperType == wrapperType_Standalone
        && ! monitorEnabled.load(std::memory_order_relaxed))
        buffer.clear();

    blockProbe.endBlock(buffer, currentSampleRate);
}

bool DawShareProcessor::hasEditor() const
{
    return true;
}

// createEditor() lives in PluginEditor.cpp to avoid pulling WebView
// dependencies into headless builds (unit tests with JUCE_WEB_BROWSER=0)

void DawShareProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, destData);
}

void DawShareProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (xml != nullptr && xml->hasTagName(apvts.state.getType()))
    {
        // A host may hand state back to a plugin that is already broadcasting.
        // That must not end the stream or change its link, so the running
        // stream's settings win over whatever the incoming state says.
        static const char* const streamKeys[] = { "streamSecret", "streamPassword", "streamLive" };

        const bool wasLive = (bool) apvts.state.getProperty("streamLive", false);
        juce::var kept[3];

        for (int i = 0; i < 3; ++i)
            kept[i] = apvts.state.getProperty(streamKeys[i]);

        apvts.replaceState(juce::ValueTree::fromXml(*xml));
        monitorEnabled.store((bool) apvts.state.getProperty("monitor", false),
                             std::memory_order_relaxed);

        if (wasLive)
        {
            for (int i = 0; i < 3; ++i)
                apvts.state.setProperty(streamKeys[i], kept[i], nullptr);
        }
        else if ((bool) apvts.state.getProperty("streamLive", false))
        {
            // Saved while live: pick the broadcast back up, same link.
            startStream();
        }
    }
}

void DawShareProcessor::setMonitorEnabled(bool shouldMonitor)
{
    // Deliberately a state property rather than a parameter: it is meaningless
    // outside the standalone, and a DAW should not see it as automatable.
    monitorEnabled.store(shouldMonitor, std::memory_order_relaxed);
    apvts.state.setProperty("monitor", shouldMonitor, nullptr);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new DawShareProcessor();
}
