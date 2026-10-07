#include "StandaloneHooks.h"

namespace dawshare
{

std::function<juce::var()> StandaloneHooks::describeAudioSetup;
std::function<void (const juce::var&)> StandaloneHooks::applyAudioSetup;

}  // namespace dawshare
