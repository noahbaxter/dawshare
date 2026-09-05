#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>
#include <vector>

namespace dawshare
{

/** Publishes the host's stereo output to a WHIP endpoint as Opus over WebRTC.

    Split strictly in two. `pushAudio` runs on the audio thread and does nothing
    but copy into a lock-free FIFO. Everything expensive (resampling, encoding,
    DTLS, ICE, HTTP) runs on this object's own thread.

    The one rule that matters: `pushAudio` must never block, allocate, lock, or
    log. A click in a listener's monitor is the worst failure this tool has.
*/
class WhipPublisher : private juce::Thread
{
public:
    enum class State
    {
        idle,
        requestingSession,
        connecting,
        live,
        reconnecting,
        failed
    };

    WhipPublisher();
    ~WhipPublisher() override;

    /** Call from prepareToPlay, never while audio is running. */
    void prepare (double hostSampleRate, int maxBlockSize);
    void releaseResources();

    /** AUDIO THREAD ONLY. */
    void pushAudio (const float* const* channelData, int numChannels, int numSamples,
                    float gain) noexcept;

    void goLive (const juce::String& controlPlaneUrl, int bitrateBps,
                 const juce::String& sessionPassword);
    void stop();

    State getState() const noexcept                { return state.load (std::memory_order_relaxed); }
    int   getDroppedBlockCount() const noexcept    { return droppedBlocks.load (std::memory_order_relaxed); }
    int   getListenerCount() const noexcept        { return listeners.load (std::memory_order_relaxed); }

    juce::String getShareUrl() const;
    juce::String getLastError() const;

    /** Peak since the last read, then resets. Metering runs whether or not the
        stream is live, so the meter shows signal before you go live: an idle
        meter is the difference between "not started" and "started but silent". */
    float getAndResetPeak (int channel) noexcept;

    static juce::String describe (State);

private:
    void run() override;
    bool requestSession();
    bool connect();
    void pump();
    void teardownConnection();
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
    std::atomic<bool>  connectionLost { false };
    std::atomic<float> peakL          { 0.0f };
    std::atomic<float> peakR          { 0.0f };
    std::atomic<State> state         { State::idle };
    std::atomic<int>   droppedBlocks { 0 };
    std::atomic<int>   listeners     { 0 };

    double hostRate = 48000.0;
    int    bitrate  = 160000;
    juce::String controlPlane;
    juce::String password;

    mutable juce::CriticalSection textLock;
    juce::String shareUrl, lastError;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WhipPublisher)
};

}  // namespace dawshare
