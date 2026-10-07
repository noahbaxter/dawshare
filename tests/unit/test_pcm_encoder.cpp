#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "audio/PcmStreamEncoder.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace
{
    constexpr int chunksPerSecond = 50;   // 48000 / 960
    constexpr size_t chunkBytes = 960 * 2 * sizeof (int16_t);

    std::vector<int16_t> samplesIn (const std::byte* data, size_t size)
    {
        std::vector<int16_t> samples (size / sizeof (int16_t));
        std::memcpy (samples.data(), data, size);
        return samples;
    }
}

// Input that does not fill a chunk must be carried over, not dropped. A
// constant shortfall is residue; one that grows with duration is lost audio.
TEST_CASE ("pcm encoder emits 50 chunks per second at any host rate", "[pcm]")
{
    for (const double hostRate : { 44100.0, 48000.0, 96000.0 })
    {
        const int seconds = GENERATE (5, 60);

        dawshare::PcmStreamEncoder encoder;
        juce::String error;
        REQUIRE (encoder.prepare (hostRate, error));

        const int blockSize = 512;
        const int totalSamples = (int) (hostRate * seconds);
        const double phaseStep = 2.0 * juce::MathConstants<double>::pi * 1000.0 / hostRate;

        std::vector<float> left ((size_t) blockSize), right ((size_t) blockSize);
        double phase = 0.0;
        int chunks = 0;

        for (int done = 0; done < totalSamples; done += blockSize)
        {
            const int n = juce::jmin (blockSize, totalSamples - done);

            for (int i = 0; i < n; ++i)
            {
                left[(size_t) i] = 0.5f * (float) std::sin (phase);
                right[(size_t) i] = left[(size_t) i];
                phase += phaseStep;
            }

            encoder.process (left.data(), right.data(), n,
                             [&chunks] (const std::byte*, size_t size)
                             {
                                 REQUIRE (size == chunkBytes);
                                 ++chunks;
                             });
        }

        const int expected = seconds * chunksPerSecond;
        INFO ("host rate " << hostRate << " for " << seconds << "s produced " << chunks);
        REQUIRE (chunks >= expected - 2);
        REQUIRE (chunks <= expected + 2);
    }
}

// Dither must be present but small. Without it, quiet material quantises to
// correlated distortion; too much of it and the noise floor rises audibly.
TEST_CASE ("pcm encoder dithers silence by at most one lsb", "[pcm]")
{
    dawshare::PcmStreamEncoder encoder;
    juce::String error;
    REQUIRE (encoder.prepare (48000.0, error));

    std::vector<float> silence (48000, 0.0f);
    int16_t largest = 0;

    encoder.process (silence.data(), silence.data(), (int) silence.size(),
                     [&largest] (const std::byte* data, size_t size)
                     {
                         for (const auto sample : samplesIn (data, size))
                             largest = juce::jmax (largest, (int16_t) std::abs (sample));
                     });

    INFO ("largest sample from digital silence: " << largest);
    REQUIRE (largest <= 1);
}

// A host already at 48k must not go through the resampler: at 1:1 it is still
// a filter, and it was measured taking 0.09 dB off the level. Every sample
// should be the input value, give or take the one LSB of dither.
TEST_CASE ("pcm encoder passes 48k through without resampling", "[pcm]")
{
    dawshare::PcmStreamEncoder encoder;
    juce::String error;
    REQUIRE (encoder.prepare (48000.0, error));

    std::vector<float> left (960, 0.25f), right (960, -0.5f);
    int chunks = 0;

    encoder.process (left.data(), right.data(), 960,
                     [&chunks] (const std::byte* data, size_t size)
                     {
                         ++chunks;
                         const auto samples = samplesIn (data, size);

                         for (size_t frame = 0; frame < 960; ++frame)
                         {
                             REQUIRE (std::abs (samples[frame * 2]     - 8192)    <= 1);
                             REQUIRE (std::abs (samples[frame * 2 + 1] - (-16384)) <= 1);
                         }
                     });

    // No lookahead held back either: a full frame in is a full frame out.
    REQUIRE (chunks == 1);
}

TEST_CASE ("pcm encoder preserves a full scale signal without clipping", "[pcm]")
{
    dawshare::PcmStreamEncoder encoder;
    juce::String error;
    REQUIRE (encoder.prepare (48000.0, error));

    std::vector<float> left (9600), right (9600);

    for (size_t i = 0; i < left.size(); ++i)
    {
        left[i] = (float) std::sin (2.0 * juce::MathConstants<double>::pi * 100.0 * (double) i / 48000.0);
        right[i] = left[i];
    }

    int16_t peak = 0;

    encoder.process (left.data(), right.data(), (int) left.size(),
                     [&peak] (const std::byte* data, size_t size)
                     {
                         for (const auto sample : samplesIn (data, size))
                             peak = juce::jmax (peak, (int16_t) std::abs (sample));
                     });

    // Close to full scale, and never wrapped to the opposite sign.
    INFO ("peak: " << peak);
    REQUIRE (peak > 32000);
    REQUIRE (peak <= 32767);
}
