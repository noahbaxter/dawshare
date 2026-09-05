#include "SessionClient.h"

namespace dawshare
{

juce::String SessionClient::normaliseBase (const juce::String& url)
{
    auto trimmed = url.trim().trimCharactersAtEnd ("/");

    if (trimmed.isEmpty())
        return trimmed;

    // A bare "localhost:8099" is not a URL as far as juce::URL is concerned, and
    // the resulting failure reads as "server unreachable" rather than "you left
    // off the scheme". Assume http for loopback, https for anything else.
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


SessionInfo SessionClient::request (const juce::String& controlPlaneUrl,
                                    const juce::String& password,
                                    juce::String& errorOut)
{
    SessionInfo info;

    if (controlPlaneUrl.isEmpty())
    {
        errorOut = "No control plane URL configured";
        return info;
    }

    auto* request = new juce::DynamicObject();

    if (password.isNotEmpty())
        request->setProperty ("password", password);

    const auto base = normaliseBase (controlPlaneUrl);
    juce::URL url (base + "/session");
    url = url.withPOSTData (juce::JSON::toString (juce::var (request)));

    int statusCode = 0;
    auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                       .withExtraHeaders ("Content-Type: application/json")
                       .withConnectionTimeoutMs (10000)
                       .withStatusCode (&statusCode);

    auto stream = url.createInputStream (options);

    if (stream == nullptr)
    {
        errorOut = "Could not reach the control plane at " + base;
        return info;
    }

    const auto body = stream->readEntireStreamAsString();

    if (statusCode < 200 || statusCode >= 300)
    {
        errorOut = "Control plane returned HTTP " + juce::String (statusCode)
                 + (body.isNotEmpty() ? (": " + body.substring (0, 200)) : juce::String());
        return info;
    }

    const auto parsed = juce::JSON::parse (body);

    if (! parsed.isObject())
    {
        errorOut = "Control plane returned a malformed response";
        return info;
    }

    info.whipUrl  = parsed.getProperty ("whip_url",  juce::var()).toString();
    info.token    = parsed.getProperty ("token",     juce::var()).toString();
    info.shareUrl = parsed.getProperty ("share_url", juce::var()).toString();

    if (! info.isValid())
        errorOut = "Control plane response was missing whip_url or share_url";

    return info;
}

}  // namespace dawshare
