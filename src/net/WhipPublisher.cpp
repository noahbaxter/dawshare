#include "WhipPublisher.h"

#include "SessionClient.h"
#include "../audio/OpusStreamEncoder.h"

#include <rtc/rtc.hpp>

#include <cmath>

namespace dawshare
{

namespace
{
    constexpr uint32_t audioSsrc        = 42;
    constexpr int      opusPayloadType  = 111;
    constexpr int      gatheringTimeoutMs = 10000;
    constexpr int      idleWaitMs       = 4;

    // Two seconds of slack. Deep enough that a stalled worker does not drop
    // audio, shallow enough that a wedged connection does not add latency
    // forever.
    constexpr double   fifoSeconds      = 2.0;
}

struct WhipPublisher::Impl
{
    OpusStreamEncoder encoder;

    std::shared_ptr<rtc::PeerConnection>          pc;
    std::shared_ptr<rtc::Track>                   track;
    std::shared_ptr<rtc::RtpPacketizationConfig>  rtpConfig;

    SessionInfo session;
};

WhipPublisher::WhipPublisher()
    : juce::Thread ("dawshare publisher"),
      impl (std::make_unique<Impl>())
{
}

WhipPublisher::~WhipPublisher()
{
    stop();
}

juce::String WhipPublisher::describe (State s)
{
    switch (s)
    {
        case State::idle:              return "Offline";
        case State::requestingSession: return "Requesting session";
        case State::connecting:        return "Connecting";
        case State::live:              return "Live";
        case State::reconnecting:      return "Reconnecting";
        case State::failed:            return "Failed";
    }
    return "Unknown";
}

void WhipPublisher::prepare (double hostSampleRate, int maxBlockSize)
{
    hostRate = hostSampleRate > 0.0 ? hostSampleRate : 48000.0;

    const int capacity = juce::nextPowerOfTwo (
        juce::jmax (maxBlockSize * 8, (int) (hostRate * fifoSeconds)));

    fifoL.assign ((size_t) capacity, 0.0f);
    fifoR.assign ((size_t) capacity, 0.0f);
    fifo.setTotalSize (capacity);
    fifo.reset();

    // The worker drains in chunks no larger than this, so it never allocates.
    const int chunk = juce::jmax (maxBlockSize * 4, 4096);
    scratchL.assign ((size_t) chunk, 0.0f);
    scratchR.assign ((size_t) chunk, 0.0f);
}

void WhipPublisher::releaseResources()
{
    stop();
}

void WhipPublisher::pushAudio (const float* const* channelData, int numChannels, int numSamples,
                               float gain) noexcept
{
    if (numSamples <= 0 || numChannels <= 0)
        return;

    const float* left  = channelData[0];
    const float* right = numChannels > 1 ? channelData[1] : channelData[0];

    // Metering happens before the capturing gate on purpose. A meter that only
    // moves once you are live cannot tell you "not started" from "started but
    // receiving silence", which is the failure this exists to make visible.
    float blockPeakL = 0.0f, blockPeakR = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        blockPeakL = juce::jmax (blockPeakL, std::abs (left[i]));
        blockPeakR = juce::jmax (blockPeakR, std::abs (right[i]));
    }

    if (std::isfinite (blockPeakL))
        for (float seen = peakL.load (std::memory_order_relaxed);
             blockPeakL > seen && ! peakL.compare_exchange_weak (seen, blockPeakL, std::memory_order_relaxed); )
            {}

    if (std::isfinite (blockPeakR))
        for (float seen = peakR.load (std::memory_order_relaxed);
             blockPeakR > seen && ! peakR.compare_exchange_weak (seen, blockPeakR, std::memory_order_relaxed); )
            {}

    if (! capturing.load (std::memory_order_acquire))
        return;

    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    fifo.prepareToWrite (numSamples, start1, size1, start2, size2);

    if (size1 + size2 < numSamples)
    {
        // The worker is not keeping up. Drop this block rather than block the
        // audio thread, and make the loss visible instead of silent.
        fifo.finishedWrite (0);
        droppedBlocks.fetch_add (1, std::memory_order_relaxed);
        return;
    }

    // Sanitising happens here, on the copy, and never on the host's buffer. A
    // tap that laundered NaN out of the master bus would hide a bug upstream
    // and stop being transparent. Letting one reach opus_encode_float, on the
    // other hand, corrupts the stream for every listener.
    const auto clean = [] (float x) noexcept
    {
        return std::isfinite (x) ? x : 0.0f;
    };

    for (int i = 0; i < size1; ++i)
    {
        fifoL[(size_t) (start1 + i)] = clean (left[i]  * gain);
        fifoR[(size_t) (start1 + i)] = clean (right[i] * gain);
    }

    for (int i = 0; i < size2; ++i)
    {
        fifoL[(size_t) (start2 + i)] = clean (left[size1 + i]  * gain);
        fifoR[(size_t) (start2 + i)] = clean (right[size1 + i] * gain);
    }

    fifo.finishedWrite (size1 + size2);
}

float WhipPublisher::getAndResetPeak (int channel) noexcept
{
    auto& peak = channel == 0 ? peakL : peakR;
    return peak.exchange (0.0f, std::memory_order_relaxed);
}

void WhipPublisher::goLive (const juce::String& controlPlaneUrl, int bitrateBps,
                            const juce::String& sessionPassword)
{
    stop();

    controlPlane = controlPlaneUrl;
    bitrate = bitrateBps;
    password = sessionPassword;

    droppedBlocks.store (0, std::memory_order_relaxed);
    listeners.store (0, std::memory_order_relaxed);
    setError ({});
    setShareUrl ({});
    state.store (State::requestingSession, std::memory_order_relaxed);

    startThread (juce::Thread::Priority::high);
}

void WhipPublisher::stop()
{
    capturing.store (false, std::memory_order_release);
    signalThreadShouldExit();
    notify();
    stopThread (3000);
    teardownConnection();
    state.store (State::idle, std::memory_order_relaxed);
}

void WhipPublisher::run()
{
    if (! requestSession())
    {
        state.store (State::failed, std::memory_order_relaxed);
        return;
    }

    int attempt = 0;

    while (! threadShouldExit())
    {
        state.store (attempt == 0 ? State::connecting : State::reconnecting,
                     std::memory_order_relaxed);

        if (! connect())
        {
            teardownConnection();

            if (threadShouldExit())
                break;

            // 1s, 2s, 4s ... capped at 30s. The session is not re-requested, so
            // the link already handed to listeners keeps working across a drop.
            const int backoffMs = juce::jmin (30000, 1000 << juce::jmin (attempt, 5));
            ++attempt;

            // Consume any stale signal first, otherwise this returns at once.
            wait (0);

            if (! threadShouldExit())
                wait (backoffMs);

            continue;
        }

        attempt = 0;
        state.store (State::live, std::memory_order_relaxed);
        connectionLost.store (false, std::memory_order_release);
        fifo.reset();
        capturing.store (true, std::memory_order_release);

        pump();

        capturing.store (false, std::memory_order_release);
        teardownConnection();
    }

    capturing.store (false, std::memory_order_release);
}

void WhipPublisher::pump()
{
    const auto sendPacket = [this] (const std::byte* data, size_t size)
    {
        if (impl->track == nullptr || ! impl->track->isOpen())
            return;

        try
        {
            impl->rtpConfig->timestamp += OpusStreamEncoder::frameSamples;
            impl->track->send (data, size);
        }
        catch (const std::exception& e)
        {
            setError (juce::String ("Send failed: ") + e.what());
            connectionLost.store (true, std::memory_order_release);
        }
    };

    while (! threadShouldExit() && ! connectionLost.load (std::memory_order_acquire))
    {
        const int ready = fifo.getNumReady();

        if (ready <= 0)
        {
            wait (idleWaitMs);
            continue;
        }

        const int wanted = juce::jmin (ready, (int) scratchL.size());

        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        fifo.prepareToRead (wanted, start1, size1, start2, size2);

        if (size1 > 0)
        {
            std::copy (fifoL.begin() + start1, fifoL.begin() + start1 + size1, scratchL.begin());
            std::copy (fifoR.begin() + start1, fifoR.begin() + start1 + size1, scratchR.begin());
        }

        if (size2 > 0)
        {
            std::copy (fifoL.begin() + start2, fifoL.begin() + start2 + size2, scratchL.begin() + size1);
            std::copy (fifoR.begin() + start2, fifoR.begin() + start2 + size2, scratchR.begin() + size1);
        }

        fifo.finishedRead (size1 + size2);

        impl->encoder.process (scratchL.data(), scratchR.data(), size1 + size2, sendPacket);
    }
}

bool WhipPublisher::requestSession()
{
    juce::String error;
    impl->session = SessionClient::request (controlPlane, password, error);

    if (! impl->session.isValid())
    {
        setError (error.isNotEmpty() ? error : juce::String ("Could not start a session"));
        return false;
    }

    setShareUrl (impl->session.shareUrl);
    return true;
}

bool WhipPublisher::connect()
{
    juce::String error;

    if (! impl->encoder.prepare (hostRate, bitrate, error))
    {
        setError (error);
        return false;
    }

    try
    {
        rtc::Configuration config;
        config.iceServers.emplace_back ("stun:stun.l.google.com:19302");

        impl->pc = std::make_shared<rtc::PeerConnection> (config);

        impl->pc->onStateChange ([this] (rtc::PeerConnection::State s)
        {
            if (s == rtc::PeerConnection::State::Disconnected
                || s == rtc::PeerConnection::State::Failed
                || s == rtc::PeerConnection::State::Closed)
            {
                // Deliberately no notify() here. A failing connection closes
                // itself, and waking the thread would cancel the backoff sleep
                // that this very failure just scheduled, turning 1/2/4s retries
                // into a flat-out spin. pump() polls this flag every few ms, so
                // nothing is lost by letting the sleep run.
                connectionLost.store (true, std::memory_order_release);
            }
        });

        rtc::Description::Audio media ("audio", rtc::Description::Direction::SendOnly);
        media.addOpusCodec (opusPayloadType);
        media.addSSRC (audioSsrc, "dawshare-audio");

        impl->track = impl->pc->addTrack (media);

        impl->rtpConfig = std::make_shared<rtc::RtpPacketizationConfig> (
            audioSsrc, "dawshare-audio", opusPayloadType,
            rtc::OpusRtpPacketizer::DefaultClockRate);

        auto packetizer = std::make_shared<rtc::OpusRtpPacketizer> (impl->rtpConfig);
        packetizer->addToChain (std::make_shared<rtc::RtcpSrReporter> (impl->rtpConfig));
        packetizer->addToChain (std::make_shared<rtc::RtcpNackResponder>());
        impl->track->setMediaHandler (packetizer);

        // Gather before POSTing. WHIP is a single request/response, so there is
        // no channel to trickle candidates over afterwards.
        juce::WaitableEvent gathered;

        impl->pc->onGatheringStateChange ([&gathered] (rtc::PeerConnection::GatheringState s)
        {
            if (s == rtc::PeerConnection::GatheringState::Complete)
                gathered.signal();
        });

        impl->pc->setLocalDescription();

        if (! gathered.wait (gatheringTimeoutMs))
        {
            setError ("Timed out gathering ICE candidates");
            return false;
        }

        auto local = impl->pc->localDescription();

        if (! local.has_value())
        {
            setError ("No local description was produced");
            return false;
        }

        const juce::String offer (std::string (local.value()).c_str());

        juce::URL whip (impl->session.whipUrl);
        whip = whip.withPOSTData (offer);

        juce::String headers = "Content-Type: application/sdp";

        if (impl->session.token.isNotEmpty())
            headers += "\r\nAuthorization: Bearer " + impl->session.token;

        int statusCode = 0;
        auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                           .withExtraHeaders (headers)
                           .withConnectionTimeoutMs (10000)
                           .withStatusCode (&statusCode);

        auto stream = whip.createInputStream (options);

        if (stream == nullptr)
        {
            setError ("Could not reach the WHIP endpoint");
            return false;
        }

        const auto answer = stream->readEntireStreamAsString();

        if (statusCode < 200 || statusCode >= 300)
        {
            setError ("WHIP endpoint returned HTTP " + juce::String (statusCode)
                      + (answer.isNotEmpty() ? (": " + answer.substring (0, 200)) : juce::String()));
            return false;
        }

        impl->pc->setRemoteDescription (rtc::Description (answer.toStdString(), "answer"));
        setError ({});
        return true;
    }
    catch (const std::exception& e)
    {
        setError (juce::String ("WebRTC setup failed: ") + e.what());
        return false;
    }
}

void WhipPublisher::teardownConnection()
{
    if (impl == nullptr)
        return;

    try
    {
        if (impl->pc != nullptr)
            impl->pc->close();
    }
    catch (const std::exception&)
    {
        // Closing a connection that already failed is not worth reporting.
    }

    impl->track.reset();
    impl->rtpConfig.reset();
    impl->pc.reset();
    impl->encoder.release();
}

void WhipPublisher::setError (const juce::String& message)
{
    const juce::ScopedLock sl (textLock);
    lastError = message;
}

void WhipPublisher::setShareUrl (const juce::String& url)
{
    const juce::ScopedLock sl (textLock);
    shareUrl = url;
}

juce::String WhipPublisher::getShareUrl() const
{
    const juce::ScopedLock sl (textLock);
    return shareUrl;
}

juce::String WhipPublisher::getLastError() const
{
    const juce::ScopedLock sl (textLock);
    return lastError;
}

}  // namespace dawshare
