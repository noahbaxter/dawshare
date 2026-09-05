#include "OpusStreamEncoder.h"

#include <opus.h>

namespace dawshare
{

namespace
{
    // Opus never needs anywhere near this for 20ms stereo, but the API wants a
    // ceiling and undersizing it silently truncates frames.
    constexpr size_t maxPacketBytes = 4000;

    // The windowed-sinc interpolator reads ahead of the sample it is producing.
    // Holding back a few input samples keeps it from asking for more than we
    // have; they are carried to the next call, not dropped.
    constexpr int lookaheadGuard = 8;
}

OpusStreamEncoder::OpusStreamEncoder()
{
    packet.resize (maxPacketBytes);
}

OpusStreamEncoder::~OpusStreamEncoder()
{
    release();
}

bool OpusStreamEncoder::prepare (double hostSampleRate, int bitrateBps, juce::String& errorOut)
{
    release();

    if (hostSampleRate <= 0.0)
    {
        errorOut = "Invalid host sample rate";
        return false;
    }

    int err = OPUS_OK;
    encoder = opus_encoder_create (sampleRate, channels, OPUS_APPLICATION_AUDIO, &err);

    if (err != OPUS_OK || encoder == nullptr)
    {
        errorOut = juce::String ("opus_encoder_create failed: ") + opus_strerror (err);
        encoder = nullptr;
        return false;
    }

    // Music, not speech: full band, no DTX, no FEC games.
    opus_encoder_ctl (encoder, OPUS_SET_BITRATE (bitrateBps));
    opus_encoder_ctl (encoder, OPUS_SET_VBR (1));
    opus_encoder_ctl (encoder, OPUS_SET_SIGNAL (OPUS_SIGNAL_MUSIC));
    opus_encoder_ctl (encoder, OPUS_SET_BANDWIDTH (OPUS_BANDWIDTH_FULLBAND));
    opus_encoder_ctl (encoder, OPUS_SET_COMPLEXITY (10));
    opus_encoder_ctl (encoder, OPUS_SET_DTX (0));
    opus_encoder_ctl (encoder, OPUS_SET_INBAND_FEC (0));

    ratio = hostSampleRate / (double) sampleRate;

    resamplerL.reset();
    resamplerR.reset();

    inL.clear();
    inR.clear();
    pending.clear();

    // Two 20ms frames of slack, so steady-state operation never reallocates.
    inL.reserve  ((size_t) (frameSamples * ratio * 4));
    inR.reserve  ((size_t) (frameSamples * ratio * 4));
    pending.reserve ((size_t) frameSamples * channels * 4);

    return true;
}

void OpusStreamEncoder::release()
{
    if (encoder != nullptr)
    {
        opus_encoder_destroy (encoder);
        encoder = nullptr;
    }
}

void OpusStreamEncoder::setBitrate (int bitrateBps)
{
    if (encoder != nullptr)
        opus_encoder_ctl (encoder, OPUS_SET_BITRATE (bitrateBps));
}

void OpusStreamEncoder::process (const float* left, const float* right, int numSamples,
                                 const PacketCallback& onPacket)
{
    if (encoder == nullptr || numSamples <= 0)
        return;

    inL.insert (inL.end(), left,  left  + numSamples);
    inR.insert (inR.end(), right, right + numSamples);

    const int available = (int) inL.size();
    const int maxOut = (int) ((double) (available - lookaheadGuard) / ratio);

    if (maxOut > 0)
    {
        outL.resize ((size_t) maxOut);
        outR.resize ((size_t) maxOut);

        const int usedL = resamplerL.process (ratio, inL.data(), outL.data(), maxOut, available, 0);
        const int usedR = resamplerR.process (ratio, inR.data(), outR.data(), maxOut, available, 0);

        // Both channels run the same ratio over the same input length, so they
        // consume identically. If they ever did not, the channels would drift
        // apart, so trust the smaller and keep them locked together.
        jassert (usedL == usedR);
        const int used = juce::jmin (usedL, usedR);

        if (used > 0)
        {
            inL.erase (inL.begin(), inL.begin() + used);
            inR.erase (inR.begin(), inR.begin() + used);
        }

        for (int i = 0; i < maxOut; ++i)
        {
            pending.push_back (outL[(size_t) i]);
            pending.push_back (outR[(size_t) i]);
        }
    }

    const size_t frameFloats = (size_t) frameSamples * channels;
    size_t offset = 0;

    while (pending.size() - offset >= frameFloats)
    {
        const int bytes = opus_encode_float (encoder,
                                             pending.data() + offset,
                                             frameSamples,
                                             packet.data(),
                                             (opus_int32) packet.size());
        offset += frameFloats;

        if (bytes > 0)
            onPacket (reinterpret_cast<const std::byte*> (packet.data()), (size_t) bytes);
    }

    if (offset > 0)
        pending.erase (pending.begin(), pending.begin() + (std::ptrdiff_t) offset);
}

}  // namespace dawshare
