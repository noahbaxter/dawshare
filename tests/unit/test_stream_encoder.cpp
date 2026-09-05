#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "audio/OpusStreamEncoder.h"

#include <cmath>
#include <vector>

namespace
{
    constexpr double toneHz = 1000.0;

    // 48000 / 960
    constexpr int framesPerSecond = 50;
}

// The encoder carries unconsumed input between calls rather than discarding it.
// If it ever stopped doing that, the loss would be small per block and invisible
// in a listen test, but it would accumulate into audible drift over a session.
// Counting frames over five seconds is the cheapest way to catch that.
TEST_CASE ("encoder emits 50 frames per second at any host rate", "[encoder]")
{
    for (const double hostRate : { 44100.0, 48000.0, 96000.0 })
    {
        dawshare::OpusStreamEncoder encoder;
        juce::String error;

        REQUIRE (encoder.prepare (hostRate, 128000, error));
        REQUIRE (error.isEmpty());

        const int seconds = GENERATE (5, 60);
        const int blockSize = 512;
        const int totalSamples = (int) (hostRate * seconds);
        const double phaseStep = 2.0 * juce::MathConstants<double>::pi * toneHz / hostRate;

        std::vector<float> left ((size_t) blockSize), right ((size_t) blockSize);
        double phase = 0.0;
        int packets = 0;

        for (int done = 0; done < totalSamples; done += blockSize)
        {
            const int n = juce::jmin (blockSize, totalSamples - done);

            for (int i = 0; i < n; ++i)
            {
                left[(size_t) i] = (float) std::sin (phase);
                right[(size_t) i] = left[(size_t) i];
                phase += phaseStep;
            }

            encoder.process (left.data(), right.data(), n,
                             [&packets] (const std::byte*, size_t) { ++packets; });
        }

        const int expected = seconds * framesPerSecond;

        INFO ("host rate " << hostRate << " produced " << packets << " frames, expected " << expected);

        // The shortfall must be whatever is held back as residue at the end,
        // not something that grows with time. Running 5s and 60s through the
        // same bound is what separates a constant tail from real drift: at 60s
        // a per-block loss would be twelve times larger.
        REQUIRE (packets >= expected - 2);
        REQUIRE (packets <= expected + 2);
    }
}

TEST_CASE ("encoder produces non-empty packets", "[encoder]")
{
    dawshare::OpusStreamEncoder encoder;
    juce::String error;
    REQUIRE (encoder.prepare (48000.0, 160000, error));

    std::vector<float> left (4800, 0.0f), right (4800, 0.0f);

    for (size_t i = 0; i < left.size(); ++i)
    {
        left[i]  = (float) std::sin (2.0 * juce::MathConstants<double>::pi * toneHz * (double) i / 48000.0);
        right[i] = left[i];
    }

    size_t smallest = SIZE_MAX;
    int packets = 0;

    encoder.process (left.data(), right.data(), (int) left.size(),
                     [&] (const std::byte*, size_t size)
                     {
                         smallest = juce::jmin (smallest, size);
                         ++packets;
                     });

    REQUIRE (packets > 0);
    REQUIRE (smallest > 0);
}
