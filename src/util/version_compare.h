#pragma once

#include <string>

// Semver comparison for the update notifier. Pure C++ (no JUCE) so unit tests
// can include it directly. Callers strip any leading 'v' before comparing.
namespace plugin_util
{

// Parse major/minor/patch from a dotted version string. Missing parts and any
// non-numeric part are treated as 0.
inline void parseVersion(const std::string& v, int out[3])
{
    out[0] = out[1] = out[2] = 0;

    int part = 0;
    int value = 0;
    bool anyDigit = false;
    bool locked = false;   // a non-digit ends the numeric run for this part
    for (char c : v)
    {
        if (c == '.')
        {
            if (part < 3)
                out[part] = anyDigit ? value : 0;
            ++part;
            value = 0;
            anyDigit = false;
            locked = false;
            if (part >= 3)
                break;
        }
        else if (!locked && c >= '0' && c <= '9')
        {
            value = value * 10 + (c - '0');
            anyDigit = true;
        }
        else
        {
            // Any other character (letters, '-', whitespace) ends this part's number,
            // so "1.2.3-beta" keeps 3 as the patch and "2b3" reads 2, not 23.
            locked = true;
        }
    }
    if (part < 3)
        out[part] = anyDigit ? value : 0;
}

// True when remote is a strictly newer version than local.
inline bool isVersionNewer(const std::string& remote, const std::string& local)
{
    int r[3], l[3];
    parseVersion(remote, r);
    parseVersion(local, l);

    for (int i = 0; i < 3; ++i)
    {
        if (r[i] > l[i]) return true;
        if (r[i] < l[i]) return false;
    }
    return false;
}

} // namespace plugin_util
