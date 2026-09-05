#include "PluginProcessor.h"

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
}

void DawShareProcessor::releaseResources()
{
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
    // The per-sample gain below is size-independent, so no chunking is needed.

    // Process audio with smoothed parameters
    auto& gainSmoother = updateSmoother("gain");
    for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
    {
        float gain = juce::Decibels::decibelsToGain(gainSmoother.getNextValue());

        for (int channel = 0; channel < totalNumInputChannels; ++channel)
        {
            auto* channelData = buffer.getWritePointer(channel);
            channelData[sample] *= gain;
        }
    }

    // Sanitize output: replace NaN/Inf with 0.0f
    for (int channel = 0; channel < totalNumOutputChannels; ++channel)
    {
        auto* channelData = buffer.getWritePointer(channel);
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
        {
            if (!std::isfinite(channelData[sample]))
                channelData[sample] = 0.0f;
        }
    }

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
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new DawShareProcessor();
}
