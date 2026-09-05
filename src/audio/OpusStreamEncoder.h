#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstddef>
#include <functional>
#include <vector>

struct OpusEncoder;

namespace dawshare
{

/** Resamples host-rate stereo to 48kHz and encodes 20ms Opus frames.

    Lives entirely on the publisher's worker thread. Nothing here is safe to
    call from the audio thread: it allocates, and it is meant to.

    Input that does not fill a whole output frame is carried over to the next
    call rather than discarded, so no samples are lost at block boundaries and
    the stream does not drift over long sessions.
*/
class OpusStreamEncoder
{
public:
    static constexpr int sampleRate   = 48000;
    static constexpr int channels     = 2;
    static constexpr int frameSamples = 960;  // 20ms at 48kHz

    using PacketCallback = std::function<void (const std::byte*, size_t)>;

    OpusStreamEncoder();
    ~OpusStreamEncoder();

    /** Returns false and fills errorOut if the encoder could not be created. */
    bool prepare (double hostSampleRate, int bitrateBps, juce::String& errorOut);
    void release();
    void setBitrate (int bitrateBps);

    /** Feeds deinterleaved stereo at the host sample rate. Invokes onPacket
        once per completed 20ms frame. */
    void process (const float* left, const float* right, int numSamples,
                  const PacketCallback& onPacket);

private:
    OpusEncoder* encoder = nullptr;
    double ratio = 1.0;  // hostSampleRate / 48000

    juce::Interpolators::WindowedSinc resamplerL, resamplerR;

    std::vector<float> inL, inR;              // host-rate residue
    std::vector<float> outL, outR;            // 48k scratch
    std::vector<float> pending;               // interleaved 48k awaiting a full frame
    std::vector<unsigned char> packet;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OpusStreamEncoder)
};

}  // namespace dawshare
