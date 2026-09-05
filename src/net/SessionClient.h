#pragma once

#include <juce_core/juce_core.h>

namespace dawshare
{

/** What the control plane hands back when a broadcast starts. */
struct SessionInfo
{
    juce::String whipUrl;   // where the plugin publishes
    juce::String token;     // bearer token for the WHIP POST
    juce::String shareUrl;  // what the user sends to listeners

    bool isValid() const noexcept { return whipUrl.isNotEmpty() && shareUrl.isNotEmpty(); }
};

/** Asks the control plane to allocate a session.

    Blocking. Worker thread only.
*/
class SessionClient
{
public:
    /** Adds a scheme when one is missing: http for loopback, https otherwise. */
    static juce::String normaliseBase (const juce::String& url);

    static SessionInfo request (const juce::String& controlPlaneUrl,
                                const juce::String& password,
                                juce::String& errorOut);
};

}  // namespace dawshare
