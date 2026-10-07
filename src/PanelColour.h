#pragma once

namespace dawshare
{

/** The panel background, and the only colour three separate layers have to
    agree on: the page in web/main.css, the editor behind the WebView, and the
    standalone window behind that.

    A growing window gains area before the WebView has repainted into it, and
    whatever is underneath shows through for those frames. When the three
    disagree that shows up as a flash on every resize.

    Plain unsigned rather than juce::uint32 so StandaloneApp.cpp can include it
    without dragging in JuceHeader.h, whose include order that file is fussy
    about.
*/
inline constexpr unsigned int panelBackground = 0xff17191f;

}  // namespace dawshare
