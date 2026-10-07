#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace dawshare
{

/** Resamples host-rate stereo to 48kHz and packs it as interleaved 16-bit PCM.

    No codec, so what a listener decodes is exactly what was sent, at about
    1.5 Mbps.

    Worker thread only. Unconsumed input is carried between calls rather than
    dropped, so the stream does not drift.
*/
class PcmStreamEncoder
{
public:
    static constexpr int sampleRate = 48000;
    static constexpr int channels   = 2;

    // 20ms.
    static constexpr int frameSamples = 960;

    using ChunkCallback = std::function<void (const std::byte*, size_t)>;

    // Explicit, because JUCE_DECLARE_NON_COPYABLE below declares a copy
    // constructor, and any user-declared constructor suppresses the implicit
    // default one.
    PcmStreamEncoder() = default;

    bool prepare (double hostSampleRate, juce::String& errorOut);
    void reset();

    void process (const float* left, const float* right, int numSamples,
                  const ChunkCallback& onChunk);

private:
    int16_t toPcm (float sample);

    double ratio = 1.0;

    juce::Interpolators::WindowedSinc resamplerL, resamplerR;
    juce::Random dither;

    std::vector<float> inL, inR;
    std::vector<float> outL, outR;
    std::vector<int16_t> pending;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PcmStreamEncoder)
};

}  // namespace dawshare
