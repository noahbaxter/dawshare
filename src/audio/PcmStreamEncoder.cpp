#include "PcmStreamEncoder.h"

#include <cmath>

namespace dawshare
{

namespace
{
    constexpr int lookaheadGuard = 8;

    // Deliberately 32767 rather than 32768: scaling by the larger value lets a
    // sample at exactly +1.0 overflow the positive range.
    constexpr float fullScale = 32767.0f;
}

bool PcmStreamEncoder::prepare (double hostSampleRate, juce::String& errorOut)
{
    if (hostSampleRate <= 0.0)
    {
        errorOut = "Invalid host sample rate";
        return false;
    }

    ratio = hostSampleRate / (double) sampleRate;
    reset();

    inL.reserve  ((size_t) (frameSamples * ratio * 4));
    inR.reserve  ((size_t) (frameSamples * ratio * 4));
    pending.reserve ((size_t) frameSamples * channels * 4);

    return true;
}

void PcmStreamEncoder::reset()
{
    resamplerL.reset();
    resamplerR.reset();
    inL.clear();
    inR.clear();
    pending.clear();
}

int16_t PcmStreamEncoder::toPcm (float sample)
{
    // TPDF dither, one LSB peak to peak. Truncating instead would put
    // correlated distortion exactly where it is audible: reverb tails and
    // quiet passages, which is the material this tool exists to review.
    const float noise = dither.nextFloat() + dither.nextFloat() - 1.0f;
    return (int16_t) juce::jlimit (-32768.0f, 32767.0f, std::round (sample * fullScale + noise));
}

void PcmStreamEncoder::process (const float* left, const float* right, int numSamples,
                                const ChunkCallback& onChunk)
{
    if (numSamples <= 0)
        return;

    // A host already at 48k skips the resampler entirely. Even at 1:1 the
    // interpolator is a filter, and it measurably lowers the level.
    if (ratio == 1.0)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            pending.push_back (toPcm (left[i]));
            pending.push_back (toPcm (right[i]));
        }
    }
    else
    {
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

            jassert (usedL == usedR);
            const int used = juce::jmin (usedL, usedR);

            if (used > 0)
            {
                inL.erase (inL.begin(), inL.begin() + used);
                inR.erase (inR.begin(), inR.begin() + used);
            }

            for (int i = 0; i < maxOut; ++i)
            {
                pending.push_back (toPcm (outL[(size_t) i]));
                pending.push_back (toPcm (outR[(size_t) i]));
            }
        }
    }

    const size_t chunkSamples = (size_t) frameSamples * channels;
    size_t offset = 0;

    while (pending.size() - offset >= chunkSamples)
    {
        onChunk (reinterpret_cast<const std::byte*> (pending.data() + offset),
                 chunkSamples * sizeof (int16_t));
        offset += chunkSamples;
    }

    if (offset > 0)
        pending.erase (pending.begin(), pending.begin() + (std::ptrdiff_t) offset);
}

}  // namespace dawshare
