#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>
#include <vector>

namespace dawshare
{

/** Publishes the host's stereo output to a relay as 16-bit PCM over one
    outbound WebSocket. The relay copies it to every listener.

    Split strictly in two. `pushAudio` runs on the audio thread and does nothing
    but copy into a lock-free FIFO. Resampling, packing and sending run on this
    object's own thread, and the socket keeps itself connected on another.

    The one rule that matters: `pushAudio` must never block, allocate, lock, or
    log. A click in a listener's monitor is the worst failure this tool has.
*/
class StreamPublisher : private juce::Thread
{
public:
    enum class State
    {
        idle,
        connecting,
        live,
        reconnecting
    };

    StreamPublisher();
    ~StreamPublisher() override;

    /** Call from prepareToPlay, never while audio is running. Safe while live:
        unchanged settings leave the stream alone, changed ones restart it. */
    void prepare (double hostSampleRate, int maxBlockSize);

    /** AUDIO THREAD ONLY. */
    void pushAudio (const float* const* channelData, int numChannels, int numSamples,
                    float gain) noexcept;

    /** The secret is what lets this plugin, and nobody holding only the link,
        publish to its room. The relay derives the room from it, so the same
        secret always produces the same link.

        A non-empty password is asked of every listener by the relay. It is
        sent with each connection and stored nowhere but here. */
    void goLive (const juce::String& serverUrl, const juce::String& secret,
                 const juce::String& listenerPassword = {});
    void stop();

    State getState() const noexcept                { return state.load (std::memory_order_relaxed); }
    int   getDroppedBlockCount() const noexcept    { return droppedBlocks.load (std::memory_order_relaxed); }
    int   getListenerCount() const noexcept        { return listeners.load (std::memory_order_relaxed); }

    /** Message thread only: set by goLive. */
    bool hasPassword() const noexcept              { return password.isNotEmpty(); }

    juce::String getShareUrl() const;
    juce::String getLastError() const;

    /** Peak since the last read, then resets. Metering runs whether or not the
        stream is live, so the meter shows signal before you go live: an idle
        meter is the difference between "not started" and "started but silent". */
    float getAndResetPeak (int channel) noexcept;

    static juce::String describe (State);

    /** Adds a scheme when one is missing: http for loopback, https otherwise. */
    static juce::String normaliseServer (const juce::String& url);

private:
    void run() override;
    void handleRelayMessage (const juce::String& message);
    void setError (const juce::String& message);
    void setShareUrl (const juce::String& url);

    struct Impl;
    std::unique_ptr<Impl> impl;

    // Counts frames rather than floats, so a stereo pair can never straddle the
    // FIFO's wrap point.
    juce::AbstractFifo fifo { 1 };
    std::vector<float> fifoL, fifoR;
    std::vector<float> scratchL, scratchR;

    std::atomic<bool>  capturing     { false };
    std::atomic<bool>  socketOpen    { false };
    std::atomic<bool>  replaced      { false };
    std::atomic<float> peakL         { 0.0f };
    std::atomic<float> peakR         { 0.0f };
    std::atomic<State> state         { State::idle };
    std::atomic<int>   droppedBlocks { 0 };
    std::atomic<int>   listeners     { 0 };

    double hostRate = 48000.0;
    juce::String server, secret, password;

    mutable juce::CriticalSection textLock;
    juce::String shareUrl, lastError;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StreamPublisher)
};

}  // namespace dawshare
