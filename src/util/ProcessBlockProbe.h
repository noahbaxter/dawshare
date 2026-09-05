#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <chrono>
#include <cmath>

namespace plugin_util {

#if JUCE_DEBUG

/**
 * Audio-callback diagnostic probe (debug builds only).
 *
 * Measures, per processBlock call:
 *   - execution time vs the deadline budget (numSamples / sampleRate),
 *   - the inter-callback gap (was the callback even invoked on time?),
 *   - output-buffer integrity: NaN/Inf, peak, and block-boundary discontinuities.
 *
 * The audio thread calls beginBlock()/endBlock(); the message thread calls flush()
 * (~1Hz) to append per-second peaks to /tmp/<plugin>_timing.log. A worstRatio > 1.0
 * or a "LATE CALLBACK" flag means the device missed its deadline; clean numbers
 * while audio audibly glitches point downstream of the plugin.
 *
 * In release builds this entire class compiles to no-ops (see the #else below), so
 * the processor can call it unconditionally with zero overhead.
 */
class ProcessBlockProbe
{
public:
    void beginBlock()
    {
        blockStart_ = std::chrono::steady_clock::now();
        const double startUs = toMicros(blockStart_);
        if (haveLastStart_)
            updateMax(maxGapUs_, startUs - lastStartUs_);   // gap since the previous callback began
        lastStartUs_ = startUs;
        haveLastStart_ = true;
    }

    void endBlock(const juce::AudioBuffer<float>& buffer, double sampleRate)
    {
        const double execUs = toMicros(std::chrono::steady_clock::now()) - toMicros(blockStart_);
        const int ns = buffer.getNumSamples();
        const double budgetUs = (sampleRate > 0.0 && ns > 0) ? (ns / sampleRate) * 1.0e6 : 0.0;

        budgetUs_.store(budgetUs, std::memory_order_relaxed);
        lastExecUs_.store(execUs, std::memory_order_relaxed);
        blockCount_.fetch_add(1, std::memory_order_relaxed);
        updateMax(maxExecUs_, execUs);
        if (budgetUs > 0.0)
        {
            const double ratio = execUs / budgetUs;
            updateMax(worstRatio_, ratio);
            if (ratio >= 0.8) overBudget_.fetch_add(1, std::memory_order_relaxed);
        }
        scanOutput(buffer, ns);
    }

    void flush()   // message thread, ~1Hz
    {
        static juce::uint32 lastMs = 0;
        const juce::uint32 now = juce::Time::getMillisecondCounter();
        if (now - lastMs < 1000) return;
        lastMs = now;

        const double maxUs  = maxExecUs_.exchange(0.0, std::memory_order_relaxed);
        const double worst  = worstRatio_.exchange(0.0, std::memory_order_relaxed);
        const double maxGap = maxGapUs_.exchange(0.0, std::memory_order_relaxed);
        const double peak   = maxPeak_.exchange(0.0, std::memory_order_relaxed);
        const double jump   = maxBoundaryJump_.exchange(0.0, std::memory_order_relaxed);
        const double budget = budgetUs_.load(std::memory_order_relaxed);
        const auto   total  = static_cast<juce::int64>(blockCount_.load(std::memory_order_relaxed));
        const auto   over   = static_cast<juce::int64>(overBudget_.load(std::memory_order_relaxed));
        const auto   nanInf = static_cast<juce::int64>(nanInf_.load(std::memory_order_relaxed));

        const bool lateCallback = (budget > 0.0 && maxGap > budget * 1.8);

        juce::String line;
        line << juce::Time::getCurrentTime().toString (false, true)
             << "  maxExec=" << juce::String (maxUs, 1) << "us/" << juce::String (budget, 0) << "us"
             << "  worstRatio=" << juce::String (worst, 3)
             << "  maxGap=" << juce::String (maxGap, 1) << "us" << (lateCallback ? " <-- LATE CALLBACK" : "")
             << "  peak=" << juce::String (peak, 3)
             << "  boundaryJump=" << juce::String (jump, 3)
             << "  nanInf=" << nanInf
             << "  overBudget=" << over
             << "  blocks=" << total
             << juce::newLine;

        const juce::String logName = juce::String(JucePlugin_Name).toLowerCase().removeCharacters(" ") + "_timing.log";
        juce::File ("/tmp/" + logName).appendText (line, false, false, nullptr);
    }

private:
    static double toMicros(std::chrono::steady_clock::time_point t)
    {
        return std::chrono::duration<double, std::micro>(t.time_since_epoch()).count();
    }
    static void updateMax(std::atomic<double>& slot, double v)
    {
        double prev = slot.load(std::memory_order_relaxed);
        while (v > prev && !slot.compare_exchange_weak(prev, v, std::memory_order_relaxed)) {}
    }
    void scanOutput(const juce::AudioBuffer<float>& buffer, int ns)
    {
        const int nch = buffer.getNumChannels();
        int nbad = 0;
        float peak = 0.0f;
        for (int ch = 0; ch < nch; ++ch)
        {
            const float* d = buffer.getReadPointer(ch);
            for (int i = 0; i < ns; ++i)
            {
                const float v = d[i];
                if (std::isnan(v) || std::isinf(v)) { ++nbad; continue; }
                const float a = std::abs(v);
                if (a > peak) peak = a;
            }
        }
        if (nbad > 0) nanInf_.fetch_add((uint64_t) nbad, std::memory_order_relaxed);
        updateMax(maxPeak_, peak);
        if (nch > 0 && ns > 0)
        {
            const float first = buffer.getSample(0, 0);
            if (haveLastOut_ && std::isfinite(first) && std::isfinite(lastOut_))
                updateMax(maxBoundaryJump_, std::abs((double) first - (double) lastOut_));
            lastOut_ = buffer.getSample(0, ns - 1);
            haveLastOut_ = true;
        }
    }

    std::chrono::steady_clock::time_point blockStart_{};
    double lastStartUs_ = 0.0;  bool haveLastStart_ = false;   // audio-thread only
    float  lastOut_ = 0.0f;     bool haveLastOut_ = false;     // audio-thread only

    std::atomic<double> lastExecUs_{0.0}, maxExecUs_{0.0}, worstRatio_{0.0};
    std::atomic<double> maxGapUs_{0.0}, budgetUs_{0.0}, maxPeak_{0.0}, maxBoundaryJump_{0.0};
    std::atomic<uint64_t> blockCount_{0}, overBudget_{0}, nanInf_{0};
};

#else  // release: zero-overhead no-op

class ProcessBlockProbe
{
public:
    void beginBlock() {}
    void endBlock(const juce::AudioBuffer<float>&, double) {}
    void flush() {}
};

#endif

} // namespace plugin_util
