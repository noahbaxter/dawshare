/*
    A DawShare broadcaster with no plugin, no DAW and no window.

    The same StreamPublisher the plugin runs, fed a known tone instead of a
    master bus, so the whole path can be tested without anyone clicking START. Prints machine-readable lines on stdout:

        SHARE <url>          the link a listener should open
        STATE <name>         every time the publisher's state changes
        ERROR <text>         whatever getLastError() reports
        READY                live, and audio is going in
        DONE                 stopped cleanly

    Usage:
        publish_host --server https://host --secret some-secret
                     [--seconds 30] [--tone 440] [--password pw] [--reprepare]

    The tone is deliberate: a listener that decodes a clean sine at the
    frequency it was told to expect has proved the path end to end, which
    "some bytes arrived" does not.
*/

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include "net/StreamPublisher.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int    blockSize  = 480;   // 10ms, so pacing errors stay small

    void emit (const juce::String& line)
    {
        // Unbuffered: the harness reads these while the process is still alive,
        // and a buffered SHARE line would arrive after the test gave up.
        std::fputs ((line + "\n").toRawUTF8(), stdout);
        std::fflush (stdout);
    }

    juce::String argValue (const juce::StringArray& args, const juce::String& name,
                           const juce::String& fallback = {})
    {
        const auto index = args.indexOf (name);
        return (index >= 0 && index + 1 < args.size()) ? args[index + 1] : fallback;
    }
}

int main (int argc, char* argv[])
{
    // No ScopedJuceInitialiser_GUI on purpose: it lives in juce_gui_basics, and
    // nothing here needs a message loop. The publisher and its socket run their
    // own threads.
    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String (argv[i]));

    const auto server = argValue (args, "--server");
    const auto secret = argValue (args, "--secret");

    if (server.isEmpty() || secret.isEmpty())
    {
        emit ("ERROR --server and --secret are required");
        return 2;
    }

    const auto seconds = argValue (args, "--seconds", "30").getFloatValue();
    const auto toneHz  = argValue (args, "--tone", "440").getDoubleValue();

    dawshare::StreamPublisher publisher;
    publisher.prepare (sampleRate, blockSize);
    publisher.goLive (server, secret, argValue (args, "--password"));

    std::vector<float> left ((size_t) blockSize), right ((size_t) blockSize);
    float* channels[2] = { left.data(), right.data() };

    double phase = 0.0;
    const double increment = juce::MathConstants<double>::twoPi * toneHz / sampleRate;

    // What a host does around a render or consolidate: prepare again, first
    // with the same settings (the stream must not notice), later with a
    // different block size (the stream restarts and comes back by itself).
    const bool reprepare = args.contains ("--reprepare");
    int reprepared = 0;

    auto lastState = dawshare::StreamPublisher::State::idle;
    juce::String lastShare, lastError;
    bool announcedReady = false;

    const auto started = std::chrono::steady_clock::now();
    auto nextBlock = started;

    while (true)
    {
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration<double> (now - started).count();

        if (elapsed >= seconds)
            break;

        if (reprepare && reprepared == 0 && elapsed >= seconds / 3.0)
        {
            ++reprepared;
            emit ("PREPARE same");
            publisher.prepare (sampleRate, blockSize);
        }
        else if (reprepare && reprepared == 1 && elapsed >= seconds * 2.0 / 3.0)
        {
            ++reprepared;
            emit ("PREPARE changed");
            publisher.prepare (sampleRate, blockSize * 4);
        }

        const auto state = publisher.getState();

        if (state != lastState)
        {
            lastState = state;
            emit ("STATE " + dawshare::StreamPublisher::describe (state));
        }

        if (const auto share = publisher.getShareUrl(); share != lastShare)
        {
            lastShare = share;
            if (share.isNotEmpty())
                emit ("SHARE " + share);
        }

        if (const auto error = publisher.getLastError(); error != lastError)
        {
            lastError = error;
            if (error.isNotEmpty())
                emit ("ERROR " + error);
        }

        if (! announcedReady && state == dawshare::StreamPublisher::State::live
            && lastShare.isNotEmpty())
        {
            announcedReady = true;
            emit ("READY");
        }

        // Offline without being asked to stop: no server, or another publisher
        // took this secret's room.
        if (state == dawshare::StreamPublisher::State::idle)
        {
            emit ("DONE");
            publisher.stop();
            return 1;
        }

        // A full-scale sine would clip anything downstream that adds gain, and
        // -6 dBFS still leaves the spectral peak unmistakable.
        for (int i = 0; i < blockSize; ++i)
        {
            const auto sample = (float) (0.5 * std::sin (phase));
            left[(size_t) i] = right[(size_t) i] = sample;
            phase += increment;

            if (phase >= juce::MathConstants<double>::twoPi)
                phase -= juce::MathConstants<double>::twoPi;
        }

        publisher.pushAudio (channels, 2, blockSize, 1.0f);

        // Real time, not as fast as possible: the FIFO is sized for a live
        // stream and pushing faster than the encoder drains just drops blocks.
        nextBlock += std::chrono::microseconds ((long long) (blockSize * 1e6 / sampleRate));
        std::this_thread::sleep_until (nextBlock);
    }

    publisher.stop();
    emit ("DONE");
    return 0;
}
