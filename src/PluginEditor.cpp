#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BinaryData.h"
#include "util/version_compare.h"

#include "StandaloneHooks.h"

// Update manifest published by the release hub (noahbaxter/_plugins) on each
// release: { "version": "x.y.z", "url": "https://..." }
static const char* const kUpdateManifestUrl =
    "https://dichoticstudios.com/updates/dawshare.json";

namespace
{
// Native, self-contained instructions shown when the WebView never renders the UI.
// Built from JUCE widgets (not HTML) so it works even when no browser engine is present,
// which is the common case on Linux where WebKitGTK is not installed by default.
class FallbackView : public juce::Component
{
public:
    FallbackView()
    {
        configLabel(title, juce::String(JucePlugin_Name) + " couldn't load its interface",
                    20.0f, true, juce::Justification::centred, juce::Colours::white);
        configLabel(intro,
                    "The plugin needs a system WebView component to draw its interface. "
                    "Install it below, then reload the plugin.",
                    13.5f, false, juce::Justification::centredTop, juce::Colour(0xb3ffffff));
        configLabel(linuxLabel, "On Linux, install WebKitGTK for your distribution:",
                    13.0f, false, juce::Justification::centred, juce::Colour(0x99ffffff));

        configLink(winLink, "On Windows, install the Microsoft Edge WebView2 Runtime",
                   "https://developer.microsoft.com/microsoft-edge/webview2/consumer/");
        configLink(help, "Need help? Visit dichoticstudios.com",
                   "https://dichoticstudios.com");

        for (int i = 0; i < numDistros; ++i)
        {
            // Distro name: plain label, not part of the copyable command.
            configLabel(distroLabels[i], distros[i], 12.5f, false,
                        juce::Justification::centredRight, juce::Colour(0x99ffffff));

            // Command: selectable read-only field so a copy grabs only the command.
            auto& c = cmdFields[i];
            c.setReadOnly(true);
            c.setMultiLine(false, false);
            c.setCaretVisible(false);
            c.setScrollbarsShown(false);
            c.setPopupMenuEnabled(true);
            c.setFont(juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain)));
            c.setColour(juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
            c.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
            c.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
            c.setColour(juce::TextEditor::textColourId, juce::Colour(0xffdfe3e6));
            c.setColour(juce::TextEditor::highlightColourId, juce::Colour(0x556ca8ff));
            c.setJustification(juce::Justification::centredLeft);
            c.setText(commands[i], false);
            addAndMakeVisible(c);
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(dawshare::panelBackground));

        for (int i = 0; i < numDistros; ++i)
        {
            if (cmdPanels[i].isEmpty()) continue;
            g.setColour(juce::Colour(0xff0e0e0e));
            g.fillRoundedRectangle(cmdPanels[i].toFloat(), 5.0f);
            g.setColour(juce::Colour(0x14ffffff));
            g.drawRoundedRectangle(cmdPanels[i].toFloat().reduced(0.5f), 5.0f, 1.0f);
        }
    }

    void resized() override
    {
        const int contentW = juce::jmin(560, getWidth() - 48);
        const int cx = (getWidth() - contentW) / 2;

        const juce::Font mono(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain));
        const int labelW = 130, colGap = 12, cmdPad = 12;
        const int rowH = 26, rowGap = 7;

        // Each code block is only as wide as its command; the group centres on the widest.
        int maxPanelW = 0;
        for (int i = 0; i < numDistros; ++i)
            maxPanelW = juce::jmax(maxPanelW, juce::GlyphArrangement::getStringWidthInt(mono, commands[i]) + cmdPad * 2 + 16);

        const int groupW = labelW + colGap + maxPanelW;
        const int groupX = juce::jmax(24, (getWidth() - groupW) / 2);
        const int cmdBlockH = numDistros * rowH + (numDistros - 1) * rowGap;

        struct Row { juce::Component* c; int h; int gapAfter; };
        Row rows[] = {
            { &title,     28, 12 },
            { &intro,     40, 22 },
            { &winLink,   22, 20 },
            { &linuxLabel,20, 10 },
            { nullptr,    cmdBlockH, 22 },   // per-distro command rows
            { &help,      22, 0  },
        };

        int totalH = 0;
        for (auto& r : rows) totalH += r.h + r.gapAfter;

        int y = juce::jmax(24, (getHeight() - totalH) / 2);
        for (auto& r : rows)
        {
            if (r.c != nullptr)
            {
                r.c->setBounds(cx, y, contentW, r.h);
            }
            else
            {
                int ry = y;
                const int panelX = groupX + labelW + colGap;
                for (int i = 0; i < numDistros; ++i)
                {
                    distroLabels[i].setBounds(groupX, ry, labelW, rowH);
                    const int panelW = juce::GlyphArrangement::getStringWidthInt(mono, commands[i]) + cmdPad * 2 + 16;
                    cmdPanels[i] = { panelX, ry, panelW, rowH };
                    cmdFields[i].setBounds(cmdPanels[i].reduced(cmdPad, 3));
                    ry += rowH + rowGap;
                }
            }
            y += r.h + r.gapAfter;
        }
    }

private:
    void configLabel(juce::Label& l, const juce::String& text, float size, bool bold,
                     juce::Justification just, juce::Colour colour)
    {
        l.setText(text, juce::dontSendNotification);
        l.setFont(juce::Font(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain)));
        l.setJustificationType(just);
        l.setColour(juce::Label::textColourId, colour);
        l.setBorderSize(juce::BorderSize<int>(0));
        addAndMakeVisible(l);
    }

    void configLink(juce::HyperlinkButton& b, const juce::String& text, const juce::String& url)
    {
        b.setButtonText(text);
        b.setURL(juce::URL(url));
        b.setFont(juce::Font(juce::FontOptions(13.0f, juce::Font::plain)), false, juce::Justification::centred);
        b.setColour(juce::HyperlinkButton::textColourId, juce::Colour(0xff7fbfff));
        addAndMakeVisible(b);
    }

    static constexpr int numDistros = 4;
    const juce::String distros[numDistros]  { "Debian / Ubuntu", "Fedora", "Arch / Manjaro", "openSUSE" };
    const juce::String commands[numDistros] {
        "sudo apt install libwebkit2gtk-4.1-0",
        "sudo dnf install webkit2gtk4.1",
        "sudo pacman -S webkit2gtk-4.1",
        "sudo zypper install libwebkit2gtk-4_1-0"
    };

    juce::Label title, intro, linuxLabel;
    juce::Label distroLabels[numDistros];
    juce::TextEditor cmdFields[numDistros];
    juce::Rectangle<int> cmdPanels[numDistros];
    juce::HyperlinkButton winLink, help;
};
} // namespace

juce::AudioProcessorEditor* DawShareProcessor::createEditor()
{
    return new DawShareEditor(*this);
}

DawShareEditor::DawShareEditor(DawShareProcessor& p)
    : AudioProcessorEditor(&p),
      audioProcessor(p),
      gainRelay{"gain"},
      webView{
          juce::WebBrowserComponent::Options{}
              .withBackend(juce::WebBrowserComponent::Options::Backend::webview2)
              .withWinWebView2Options(
                  juce::WebBrowserComponent::Options::WinWebView2{}
                      .withUserDataFolder(juce::File::getSpecialLocation(
                          juce::File::SpecialLocationType::tempDirectory)))
              .withNativeIntegrationEnabled()
              .withResourceProvider(
                  [this](const auto& url) { return getResource(url); })
              .withNativeFunction("openURL", [](const auto& args, auto complete) {
                  if (args.size() > 0)
                      juce::URL(args[0].toString()).launchInDefaultBrowser();
                  complete({});
              })
              .withNativeFunction("copyText", [](const auto& args, auto complete) {
                  // The WebView's own clipboard API is not available in every
                  // host, and a copy button that silently does nothing is
                  // worse than none.
                  if (args.size() > 0)
                      juce::SystemClipboard::copyTextToClipboard(args[0].toString());
                  complete({});
              })
              .withNativeFunction("getSettings", [this](const auto&, auto complete) {
                  // These ride along in the APVTS ValueTree, so they save with
                  // the project without touching getStateInformation.
                  const auto& state = audioProcessor.getAPVTS().state;
                  auto* obj = new juce::DynamicObject();
                  obj->setProperty("password", state.getProperty("streamPassword", juce::String()).toString());
                  complete(juce::var(obj));
              })
              .withNativeFunction("goLive", [this](const auto& args, auto complete) {
                  auto& state = audioProcessor.getAPVTS().state;
                  state.setProperty("streamPassword",
                                    args.size() > 0 ? args[0].toString() : juce::String(), nullptr);

                  audioProcessor.startStream();
                  complete({});
              })
              .withNativeFunction("stopStream", [this](const auto&, auto complete) {
                  audioProcessor.stopStream();
                  complete({});
              })
              .withNativeFunction("audioSetup", [](const auto&, auto complete) {
                  // Device selection belongs to the standalone host, not the
                  // processor. In a plugin the hook is null, the host owns
                  // routing, and the panel hides these rows rather than showing
                  // controls that would do nothing.
                  complete(dawshare::StandaloneHooks::describeAudioSetup
                               ? dawshare::StandaloneHooks::describeAudioSetup()
                               : juce::var());
              })
              .withNativeFunction("setAudioSetup", [](const auto& args, auto complete) {
                  if (dawshare::StandaloneHooks::applyAudioSetup && args.size() > 0)
                      dawshare::StandaloneHooks::applyAudioSetup(args[0]);

                  // Returns the state that resulted, not the state that was
                  // asked for. Switching device renegotiates rate and buffer, so
                  // the UI has to redraw from what the driver settled on or it
                  // shows a selection the hardware refused.
                  complete(dawshare::StandaloneHooks::describeAudioSetup
                               ? dawshare::StandaloneHooks::describeAudioSetup()
                               : juce::var());
              })
              .withNativeFunction("setMonitor", [this](const auto& args, auto complete) {
                  audioProcessor.setMonitorEnabled(args.size() > 0 && (bool) args[0]);
                  complete({});
              })
              .withNativeFunction("getMonitorState", [this](const auto&, auto complete) {
                  // The UI has no other way to know which wrapper it is drawing
                  // for, and the toggle is meaningless outside the standalone.
                  auto* obj = new juce::DynamicObject();
                  obj->setProperty("standalone",
                                   audioProcessor.wrapperType
                                       == juce::AudioProcessor::wrapperType_Standalone);
                  obj->setProperty("monitor", audioProcessor.isMonitorEnabled());
                  complete(juce::var(obj));
              })
              .withNativeFunction("setUiHeight", [this](const auto& args, auto complete) {
                  if (args.size() > 0)
                  {
                      const auto wanted = juce::jlimit(minHeight, maxHeight, (int) args[0]);

                      // Resizing a component has to happen on the message
                      // thread, and this callback carries no such guarantee.
                      juce::MessageManager::callAsync(
                          [safeThis = juce::Component::SafePointer<DawShareEditor>(this), wanted]
                          {
                              if (safeThis != nullptr && safeThis->getHeight() != wanted)
                                  safeThis->setSize(safeThis->getWidth(), wanted);
                          });
                  }
                  complete({});
              })
              .withNativeFunction("meterLevels", [this](const auto&, auto complete) {
                  // Deliberately separate from streamStatus: the meter wants
                  // ~30Hz and status wants 1Hz, and building the status object
                  // thirty times a second is pure waste.
                  auto& pub = audioProcessor.getPublisher();
                  juce::Array<juce::var> levels;
                  levels.add (pub.getAndResetPeak (0));
                  levels.add (pub.getAndResetPeak (1));
                  complete (levels);
              })
              .withNativeFunction("streamStatus", [this](const auto&, auto complete) {
                  auto& pub = audioProcessor.getPublisher();
                  auto* obj = new juce::DynamicObject();
                  obj->setProperty("state",    dawshare::StreamPublisher::describe(pub.getState()));
                  obj->setProperty("shareUrl", pub.getShareUrl());
                  obj->setProperty("error",    pub.getLastError());
                  obj->setProperty("dropped",  pub.getDroppedBlockCount());
                  obj->setProperty("listeners", pub.getListenerCount());
                  obj->setProperty("locked",   pub.hasPassword());
                  complete (juce::var (obj));
              })
              .withNativeFunction("uiReady", [this](const auto&, auto complete) {
                  // The web UI mounted successfully; cancel the fallback and stop watching.
                  uiReady = true;
                  stopTimer();
                  if (fallbackView)
                      fallbackView->setVisible(false);
                  // The timeout path hides the WebView so the fallback can show
                  // through, so a late uiReady has to put it back. Without this a
                  // single spurious timeout leaves the window permanently blank
                  // for a UI that had in fact loaded fine.
                  webView.setVisible(true);
                  pushVersion();
                  // Only a live UI checks for updates. Firing this from the editor
                  // CONSTRUCTOR ran the network thread inside headless hosts that
                  // instantiate the editor just to inspect it (juce_lv2_helper does,
                  // to write the manifest), and the detached request racing process
                  // exit segfaulted inside NSURLSession.
                  checkForUpdate();
                  complete({});
              })
              .withOptionsFrom(gainRelay)
      },
      gainAttachment{
          *audioProcessor.getAPVTS().getParameter("gain"),
          gainRelay, nullptr}
{
    addAndMakeVisible(webView);
    webView.setWantsKeyboardFocus(false);
    webView.setOpaque(false);

    // Hidden until the timer fires without the WebView reporting the UI ready.
    fallbackView = std::make_unique<FallbackView>();
    addChildComponent(*fallbackView);

    // Fixed width, no user resizing. The panel is a control surface with one
    // column of content, so a draggable corner only ever produces a worse
    // layout. Height follows the content instead: the web UI reports what it
    // needs and the window grows or shrinks to match.
    setResizable(false, false);
    setSize(editorWidth, collapsedHeight);

    // Delay navigation for WebView2 async initialization on Windows
    juce::MessageManager::callAsync([safeThis = juce::Component::SafePointer<DawShareEditor>(this)]() {
        if (safeThis != nullptr)
            safeThis->webView.goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
    });

    // If the web UI hasn't signalled uiReady within a few seconds, assume the WebView
    // failed to render and surface the native fallback instructions.
    //
    // THIS ONLY WORKS WHILE main.js CALLS uiReady SYNCHRONOUSLY. A WebView either
    // starts or does not exist, so "never signalled" does mean "no browser engine"
    // -- but only if a working WebView always signals promptly. Defer uiReady
    // behind requestAnimationFrame or customElements.whenDefined and that stops
    // being true: rAF does not run while a window is occluded, so a plugin opening
    // behind another window loads fine and never signals, and this panel then
    // blames a missing WebView on a machine that has one. Nymphedit and pewpew
    // both hit exactly that.
    startTimer(5000);
}

DawShareEditor::~DawShareEditor()
{
    stopTimer();
}

void DawShareEditor::paint(juce::Graphics& g)
{
    // Only ever seen during a resize, behind a WebView that has not caught up.
    g.fillAll(juce::Colour(dawshare::panelBackground));
}

void DawShareEditor::resized()
{
    webView.setBounds(getLocalBounds());
    if (fallbackView)
        fallbackView->setBounds(getLocalBounds());
}

void DawShareEditor::timerCallback()
{
    stopTimer();
    if (!uiReady && fallbackView != nullptr)
    {
        // The WebView is a native heavyweight component and always paints on top of
        // lightweight JUCE components, so it must be hidden for the fallback to show.
        webView.setVisible(false);
        fallbackView->setVisible(true);
        fallbackView->toFront(false);
    }
}

void DawShareEditor::pushVersion()
{
    juce::String label = "v" + juce::String (JucePlugin_VersionString);

    if (juce::String (DAWSHARE_BUILD_CHANNEL) == "DEV")
    {
        // Not the timestamp baked into DAWSHARE_VERSION_STRING: that one is
        // evaluated when CMake configures, so it goes stale across incremental
        // builds and starts lying about which binary is loaded. JUCE rebuilds
        // its CompilationTime translation unit every build, so this changes
        // whenever the plugin actually does.
        label << " dev " << juce::Time::getCompilationDate().formatted ("%Y-%m-%d %H:%M");
    }

    juce::String js = "(() => { "
                      "const el = document.getElementById('version-num'); "
                      "if (el) el.textContent = "
                    + label.quoted() + "; })()";

    webView.evaluateJavascript (js, nullptr);
}

void DawShareEditor::checkForUpdate()
{
    if (updateCheckDone) return;
    updateCheckDone = true;

    auto safeThis = juce::Component::SafePointer<DawShareEditor>(this);

    std::thread([safeThis]() {
        juce::URL url(kUpdateManifestUrl);
        auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                           .withConnectionTimeoutMs(5000)
                           .withNumRedirectsToFollow(5)
                           .withHttpRequestCmd("GET")
                           .withExtraHeaders("User-Agent: JUCE-Plugin");

        auto stream = url.createInputStream(options);
        if (!stream)
            return;

        auto response = stream->readEntireStreamAsString();
        if (response.isEmpty())
            return;

        auto json = juce::JSON::parse(response);
        auto version = json.getProperty("version", {}).toString();
        auto downloadUrl = json.getProperty("url", {}).toString();
        if (version.isEmpty())
            return;

        if (version.startsWithChar('v') || version.startsWithChar('V'))
            version = version.substring(1);

        if (!plugin_util::isVersionNewer(version.toStdString(),
                                         juce::String(JucePlugin_VersionString).toStdString()))
            return;

        // Escape the strings for safe embedding in the evaluated JS call.
        auto v = version.replace("\\", "\\\\").replace("'", "\\'");
        auto d = downloadUrl.replace("\\", "\\\\").replace("'", "\\'");

        juce::MessageManager::callAsync([safeThis, v, d]() {
            if (safeThis != nullptr) {
                juce::String js = "if (window.onUpdateAvailable) window.onUpdateAvailable('"
                                  + v + "', '" + d + "');";
                safeThis->webView.evaluateJavascript(js, nullptr);
            }
        });
    }).detach();
}

std::optional<juce::WebBrowserComponent::Resource> DawShareEditor::getResource(const juce::String& url)
{
    juce::String urlToRetrieve;

    if (url == "/" || url.endsWithIgnoreCase("juce.backend/") || url.endsWithIgnoreCase("juce.backend"))
    {
        urlToRetrieve = "index.html";
    }
    else if (url.contains("juce.backend/"))
    {
        urlToRetrieve = url.fromLastOccurrenceOf("juce.backend/", false, true);
    }
    else if (url.startsWith("/"))
    {
        urlToRetrieve = url.substring(1);
    }
    else
    {
        urlToRetrieve = url;
    }

    if (urlToRetrieve.isEmpty())
        urlToRetrieve = "index.html";

    struct ResourceEntry { const char* path; const void* data; int size; const char* mime; };
    static const ResourceEntry resources[] = {
        { "index.html",              BinaryData::index_html,      BinaryData::index_htmlSize,      "text/html" },
        { "main.js",                 BinaryData::main_js,         BinaryData::main_jsSize,         "text/javascript" },
        { "main.css",                BinaryData::main_css,        BinaryData::main_cssSize,        "text/css" },
        { "lib/juce-bridge.js",      BinaryData::jucebridge_js,   BinaryData::jucebridge_jsSize,   "text/javascript" },
        { "lib/juce/index.js",       BinaryData::index_js,        BinaryData::index_jsSize,        "text/javascript" },
        { "lib/juce/check_native_interop.js", BinaryData::check_native_interop_js, BinaryData::check_native_interop_jsSize, "text/javascript" },
        { "lib/update-checker.js",          BinaryData::updatechecker_js,         BinaryData::updatechecker_jsSize,         "text/javascript" },
    };

    for (const auto& res : resources)
    {
        if (urlToRetrieve == res.path)
        {
            std::vector<std::byte> bytes(static_cast<size_t>(res.size));
            std::memcpy(bytes.data(), res.data, static_cast<size_t>(res.size));
            return juce::WebBrowserComponent::Resource { std::move(bytes), juce::String(res.mime) };
        }
    }

    return std::nullopt;
}
