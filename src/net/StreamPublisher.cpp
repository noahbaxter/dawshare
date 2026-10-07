#include "StreamPublisher.h"

#include "../audio/PcmStreamEncoder.h"

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace dawshare
{

namespace
{
    // u32 sequence, u8 format, u8 channels, u16 sample rate, all little-endian,
    // then interleaved samples. Eight bytes so the PCM that follows stays
    // 16-bit aligned for the browser's Int16Array. Format 1 is 16-bit PCM.
    constexpr size_t  headerBytes = 8;
    constexpr uint8_t formatPcm16 = 1;

    void writeHeader (std::byte* out, uint32_t sequence)
    {
        const auto rate = (uint16_t) PcmStreamEncoder::sampleRate;

        out[0] = (std::byte) (sequence & 0xff);
        out[1] = (std::byte) ((sequence >> 8) & 0xff);
        out[2] = (std::byte) ((sequence >> 16) & 0xff);
        out[3] = (std::byte) ((sequence >> 24) & 0xff);
        out[4] = (std::byte) formatPcm16;
        out[5] = (std::byte) PcmStreamEncoder::channels;
        out[6] = (std::byte) (rate & 0xff);
        out[7] = (std::byte) ((rate >> 8) & 0xff);
    }

    // Doubles as the send timeout. A send blocks until the frame is on the
    // wire, and one that cannot finish within this long closes the socket,
    // which is what turns an uplink too slow for the stream into a reconnect
    // instead of a backlog listeners hear as growing delay.
    constexpr int heartbeatSeconds = 5;

    constexpr int maxReconnectWaitMs  = 10000;
    constexpr int idleWaitMs          = 4;
    constexpr int threadStopTimeoutMs = 10000;

    // Two seconds of slack. Deep enough that a stalled worker does not drop
    // audio, shallow enough that a wedged connection does not add latency
    // forever.
    constexpr double fifoSeconds = 2.0;

    // The relay closes the older socket with this reason when a second
    // publisher arrives holding the same secret.
    const char* const replacedReason = "replaced";
}

struct StreamPublisher::Impl
{
    PcmStreamEncoder pcm;
    ix::WebSocket socket;
};

StreamPublisher::StreamPublisher()
    : juce::Thread ("dawshare publisher"),
      impl (std::make_unique<Impl>())
{
    // Winsock needs starting once per process. Everywhere else this is a no-op.
    static std::once_flag once;
    std::call_once (once, [] { ix::initNetSystem(); });
}

StreamPublisher::~StreamPublisher()
{
    stop();
}

juce::String StreamPublisher::describe (State s)
{
    switch (s)
    {
        case State::idle:          return "Offline";
        case State::connecting:    return "Connecting";
        case State::live:          return "Live";
        case State::reconnecting:  return "Reconnecting";
    }
    return "Unknown";
}

juce::String StreamPublisher::normaliseServer (const juce::String& url)
{
    auto trimmed = url.trim().trimCharactersAtEnd ("/");

    if (trimmed.isEmpty())
        return trimmed;

    // Assume http for loopback, where a dev relay has no certificate, and
    // https for anything else.
    if (! trimmed.containsIgnoreCase ("://"))
    {
        const auto host = trimmed.upToFirstOccurrenceOf (":", false, false);
        const bool isLocal = host.equalsIgnoreCase ("localhost")
                          || host == "127.0.0.1"
                          || host.endsWithIgnoreCase (".local");

        trimmed = (isLocal ? "http://" : "https://") + trimmed;
    }

    return trimmed;
}

void StreamPublisher::prepare (double hostSampleRate, int maxBlockSize)
{
    const double newRate = hostSampleRate > 0.0 ? hostSampleRate : 48000.0;

    const int capacity = juce::nextPowerOfTwo (
        juce::jmax (maxBlockSize * 8, (int) (newRate * fifoSeconds)));
    const int chunk = juce::jmax (maxBlockSize * 4, 4096);

    // Hosts re-prepare constantly: around every render, bounce and consolidate,
    // and some on every transport start. Nearly always with the same settings,
    // in which case a live stream must carry on untouched.
    if (newRate == hostRate && capacity == (int) fifoL.size() && chunk == (int) scratchL.size())
        return;

    // The worker reads these buffers, so they cannot be resized under it. A
    // real change of rate or block size restarts the stream instead. The room
    // comes from the secret, so listeners keep the same link.
    const bool wasLive = isThreadRunning();

    if (wasLive)
        stop();

    hostRate = newRate;

    fifoL.assign ((size_t) capacity, 0.0f);
    fifoR.assign ((size_t) capacity, 0.0f);
    fifo.setTotalSize (capacity);
    fifo.reset();

    // The worker drains in chunks no larger than this, so it never allocates.
    scratchL.assign ((size_t) chunk, 0.0f);
    scratchR.assign ((size_t) chunk, 0.0f);

    if (wasLive)
        goLive (server, secret, password);
}

void StreamPublisher::pushAudio (const float* const* channelData, int numChannels, int numSamples,
                               float gain) noexcept
{
    if (numSamples <= 0 || numChannels <= 0)
        return;

    const float* left  = channelData[0];
    const float* right = numChannels > 1 ? channelData[1] : channelData[0];

    // Metering happens before the capturing gate on purpose. A meter that only
    // moves once you are live cannot tell you "not started" from "started but
    // receiving silence", which is the failure this exists to make visible.
    //
    // Gain is folded in because this is the level listeners receive, and the
    // gain control exists to bring exactly that under full scale.
    float blockPeakL = 0.0f, blockPeakR = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        blockPeakL = juce::jmax (blockPeakL, std::abs (left[i]  * gain));
        blockPeakR = juce::jmax (blockPeakR, std::abs (right[i] * gain));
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
    // and stop being transparent.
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

float StreamPublisher::getAndResetPeak (int channel) noexcept
{
    auto& peak = channel == 0 ? peakL : peakR;
    return peak.exchange (0.0f, std::memory_order_relaxed);
}

void StreamPublisher::goLive (const juce::String& serverUrl, const juce::String& streamSecret,
                              const juce::String& listenerPassword)
{
    stop();

    server = normaliseServer (serverUrl);
    secret = streamSecret;
    password = listenerPassword;

    droppedBlocks.store (0, std::memory_order_relaxed);
    setError ({});
    setShareUrl ({});

    if (server.isEmpty() || secret.isEmpty())
    {
        setError ("No server set");
        return;
    }

    // http -> ws and https -> wss in one move.
    auto url = "ws" + server.fromFirstOccurrenceOf ("http", false, true)
               + "/pub/" + juce::URL::addEscapeChars (secret, true);

    if (password.isNotEmpty())
        url += "?p=" + juce::URL::addEscapeChars (password, true);

    auto& socket = impl->socket;
    socket.setUrl (url.toStdString());
    socket.disablePerMessageDeflate();
    socket.setPingInterval (heartbeatSeconds);
    socket.enableAutomaticReconnection();
    socket.setMaxWaitBetweenReconnectionRetries ((uint32_t) maxReconnectWaitMs);

    // Runs on the socket's own thread, for as long as the socket is started.
    socket.setOnMessageCallback ([this] (const ix::WebSocketMessagePtr& message)
    {
        switch (message->type)
        {
            case ix::WebSocketMessageType::Open:
                setError ({});
                socketOpen.store (true, std::memory_order_release);
                state.store (State::live, std::memory_order_relaxed);
                break;

            case ix::WebSocketMessageType::Close:
                socketOpen.store (false, std::memory_order_release);
                listeners.store (0, std::memory_order_relaxed);

                if (message->closeInfo.reason == replacedReason)
                {
                    // Two instances with the same secret, which is what a
                    // duplicated track or a copied project gives you. Left to
                    // reconnect, each would knock the other off every few
                    // seconds for ever. The newer one keeps the link.
                    impl->socket.disableAutomaticReconnection();
                    setError ("Another instance is broadcasting this link");
                    replaced.store (true, std::memory_order_release);
                }
                else if (state.load (std::memory_order_relaxed) != State::idle)
                {
                    state.store (State::reconnecting, std::memory_order_relaxed);
                }
                break;

            case ix::WebSocketMessageType::Error:
                // The socket retries by itself with a growing wait. This only
                // says why, so a wrong address reads as one and not as a hang.
                setError (juce::String (message->errorInfo.reason).trim());
                break;

            case ix::WebSocketMessageType::Message:
                if (! message->binary)
                    handleRelayMessage (juce::String (message->str));
                break;

            case ix::WebSocketMessageType::Ping:
            case ix::WebSocketMessageType::Pong:
            case ix::WebSocketMessageType::Fragment:
                break;
        }
    });

    replaced.store (false, std::memory_order_release);
    state.store (State::connecting, std::memory_order_relaxed);
    capturing.store (true, std::memory_order_release);

    socket.start();
    startThread (juce::Thread::Priority::high);
}

void StreamPublisher::stop()
{
    capturing.store (false, std::memory_order_release);
    state.store (State::idle, std::memory_order_relaxed);

    // The socket first: a send blocked on a dead connection only returns once
    // the socket is closed under it, and the worker cannot exit until it does.
    signalThreadShouldExit();
    notify();
    impl->socket.stop();
    stopThread (threadStopTimeoutMs);

    socketOpen.store (false, std::memory_order_release);
    listeners.store (0, std::memory_order_relaxed);
}

void StreamPublisher::run()
{
    juce::String error;

    if (! impl->pcm.prepare (hostRate, error))
    {
        setError (error);
        return;
    }

    std::vector<std::byte> frame;
    frame.reserve (headerBytes + (size_t) PcmStreamEncoder::frameSamples
                                     * PcmStreamEncoder::channels * sizeof (int16_t));

    uint32_t sequence = 0;
    bool wasOpen = false;

    const auto sendFrame = [&] (const std::byte* data, size_t size)
    {
        frame.resize (headerBytes + size);
        writeHeader (frame.data(), sequence++);
        std::memcpy (frame.data() + headerBytes, data, size);

        // Blocks until the frame is on the wire. A failure here is a dropped
        // connection, which the socket reports and repairs by itself.
        impl->socket.sendBinary (ix::IXWebSocketSendData (
            reinterpret_cast<const char*> (frame.data()), frame.size()));
    };

    while (! threadShouldExit() && ! replaced.load (std::memory_order_acquire))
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

        // While the socket is down the audio is read and thrown away, so the
        // FIFO never backs up and listeners rejoin at the present moment
        // rather than at wherever the connection dropped.
        const bool open = socketOpen.load (std::memory_order_acquire);

        if (open && ! wasOpen)
            impl->pcm.reset();

        wasOpen = open;

        if (open)
            impl->pcm.process (scratchL.data(), scratchR.data(), size1 + size2, sendFrame);
    }

    if (replaced.load (std::memory_order_acquire))
    {
        capturing.store (false, std::memory_order_release);
        state.store (State::idle, std::memory_order_relaxed);
    }
}

void StreamPublisher::handleRelayMessage (const juce::String& message)
{
    const auto parsed = juce::JSON::parse (message);

    if (! parsed.isObject())
        return;

    // Sent once, on joining. The room is the relay's hash of the secret, so
    // the plugin cannot know the link until it has been told.
    if (const auto room = parsed.getProperty ("room", juce::var()).toString(); room.isNotEmpty())
        setShareUrl (server + "/s/" + room);

    if (parsed.hasProperty ("listeners"))
        listeners.store ((int) parsed.getProperty ("listeners", 0), std::memory_order_relaxed);
}

void StreamPublisher::setError (const juce::String& message)
{
    const juce::ScopedLock sl (textLock);
    lastError = message;
}

void StreamPublisher::setShareUrl (const juce::String& url)
{
    const juce::ScopedLock sl (textLock);
    shareUrl = url;
}

juce::String StreamPublisher::getShareUrl() const
{
    const juce::ScopedLock sl (textLock);
    return shareUrl;
}

juce::String StreamPublisher::getLastError() const
{
    const juce::ScopedLock sl (textLock);
    return lastError;
}

}  // namespace dawshare
