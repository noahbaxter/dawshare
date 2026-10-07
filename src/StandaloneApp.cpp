// This header is not self-contained: it names AudioProcessor, String and Array
// unqualified and pulls in juce_CreatePluginFilter.h, which needs
// ::createPluginFilter() already declared. JUCE's own standalone translation
// unit sets all that up first, so this mirrors its include order exactly.
#include <juce_audio_plugin_client/detail/juce_IncludeModuleHeaders.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

#include "PanelColour.h"
#include "StandaloneHooks.h"

/*
    A replacement for JUCE's stock standalone shell.

    The default one draws its own title bar with its own minimise and close
    buttons on the wrong side for the platform, parks an "Options" text button
    inside it, and reserves a strip for a feedback-loop warning. That reads as a
    developer harness, not an application.

    This is the same host with the chrome removed: a native title bar, and the
    plugin's own panel as the entire window. Device selection moved to the gear
    in that panel, so there is one settings affordance instead of two.
*/
namespace dawshare
{

class StandaloneWindow final : public juce::DocumentWindow
{
public:
    StandaloneWindow (const juce::String& title,
                      std::unique_ptr<juce::StandalonePluginHolder> holderIn)
        : DocumentWindow (title,
                          juce::Colour (panelBackground),
                          DocumentWindow::minimiseButton | DocumentWindow::closeButton),
          holder (std::move (holderIn))
    {
        // The whole point: the OS draws the frame, so the buttons sit where
        // that platform puts them and the window behaves like every other one.
        setUsingNativeTitleBar (true);

        // Owned, so the window follows the editor when the web UI reports a new
        // height rather than leaving a gap or clipping the panel.
        setContentOwned (holder->processor->createEditorIfNeeded(), true);

        setResizable (false, false);
        centreWithSize (getWidth(), getHeight());
    }

    ~StandaloneWindow() override
    {
        clearContentComponent();
    }

    void closeButtonPressed() override
    {
        holder->savePluginState();
        juce::JUCEApplicationBase::quit();
    }

    juce::StandalonePluginHolder& getHolder() const noexcept { return *holder; }

private:
    std::unique_ptr<juce::StandalonePluginHolder> holder;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StandaloneWindow)
};

class StandaloneApp final : public juce::JUCEApplication
{
public:
    StandaloneApp()
    {
        juce::PropertiesFile::Options options;
        options.applicationName     = juce::CharPointer_UTF8 (JucePlugin_Name);
        options.filenameSuffix      = ".settings";
        options.osxLibrarySubFolder = "Application Support";
       #if JUCE_LINUX || JUCE_BSD
        options.folderName          = "~/.config";
       #else
        options.folderName          = "";
       #endif

        appProperties.setStorageParameters (options);
    }

    const juce::String getApplicationName() override    { return juce::CharPointer_UTF8 (JucePlugin_Name); }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override          { return true; }
    void anotherInstanceStarted (const juce::String&) override {}

    void initialise (const juce::String&) override
    {
        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty())
        {
            jassertfalse;
            return;
        }

        // takeOwnershipOfSettings is false: appProperties owns the settings
        // file and outlives the holder.
        auto holder = std::make_unique<juce::StandalonePluginHolder> (
            appProperties.getUserSettings(),
            false,
            juce::String{},
            nullptr,
            juce::Array<juce::StandalonePluginHolder::PluginInOuts>{},
            false);

        // JUCE mutes the standalone's input by default, because its wrapper
        // feeds input straight to the output device. DawShare clears that
        // output instead (see processBlock), so there is no loop to protect
        // against, and muting the input would silence the one signal the app
        // exists to capture.
        holder->getMuteInputValue().setValue (false);

        auto* holderPtr = holder.get();

        StandaloneHooks::describeAudioSetup = [holderPtr]
        {
            return describeAudioSetup (holderPtr->deviceManager);
        };

        StandaloneHooks::applyAudioSetup = [holderPtr] (const juce::var& changes)
        {
            applyAudioSetup (holderPtr->deviceManager, changes);
        };

        window = std::make_unique<StandaloneWindow> (getApplicationName(), std::move (holder));
        window->setVisible (true);
    }

    void shutdown() override
    {
        // Before the window, since the hooks capture the holder it owns.
        StandaloneHooks::describeAudioSetup = nullptr;
        StandaloneHooks::applyAudioSetup = nullptr;
        window = nullptr;
        appProperties.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (window != nullptr)
            window->getHolder().savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
        {
            juce::Timer::callAfterDelay (100, []
            {
                if (auto* app = juce::JUCEApplicationBase::getInstance())
                    app->systemRequestedQuit();
            });
        }
        else
        {
            quit();
        }
    }

private:
    /* Device selection is drawn by the panel like every other setting, so this
       side only answers two questions: what is there, and change it. There is
       no window here on purpose. The stock standalone opened one, and so did an
       earlier version of this file, which put a second settings surface on top
       of the one the panel had just revealed. */
    static juce::var describeAudioSetup (juce::AudioDeviceManager& dm)
    {
        auto* obj = new juce::DynamicObject();
        const auto setup = dm.getAudioDeviceSetup();

        juce::Array<juce::var> inputs, outputs, sampleRates, bufferSizes;

        if (auto* type = dm.getCurrentDeviceTypeObject())
        {
            // Without this a device plugged in after launch never appears, and
            // the panel is read fresh every time it opens precisely so it can.
            type->scanForDevices();

            for (const auto& name : type->getDeviceNames (true))
                inputs.add (name);

            for (const auto& name : type->getDeviceNames (false))
                outputs.add (name);
        }

        // Rates and sizes come from the open device, not the type: they are a
        // property of the hardware that is actually running.
        if (auto* device = dm.getCurrentAudioDevice())
        {
            for (const auto rate : device->getAvailableSampleRates())
                sampleRates.add ((int) rate);

            for (const auto size : device->getAvailableBufferSizes())
                bufferSizes.add (size);
        }

        obj->setProperty ("input",       setup.inputDeviceName);
        obj->setProperty ("output",      setup.outputDeviceName);
        obj->setProperty ("sampleRate",  (int) setup.sampleRate);
        obj->setProperty ("bufferSize",  setup.bufferSize);
        obj->setProperty ("inputs",      inputs);
        obj->setProperty ("outputs",     outputs);
        obj->setProperty ("sampleRates", sampleRates);
        obj->setProperty ("bufferSizes", bufferSizes);

        return juce::var (obj);
    }

    static void applyAudioSetup (juce::AudioDeviceManager& dm, const juce::var& changes)
    {
        auto* fields = changes.getDynamicObject();

        if (fields == nullptr)
            return;

        auto setup = dm.getAudioDeviceSetup();

        // Presence, not truthiness: an empty device name is the valid way to
        // say "none", and buffer sizes are never zero, so a missing key is the
        // only thing that means "leave this alone".
        if (fields->hasProperty ("input"))
        {
            setup.inputDeviceName = changes["input"].toString();
            setup.useDefaultInputChannels = true;
        }

        if (fields->hasProperty ("output"))
        {
            setup.outputDeviceName = changes["output"].toString();
            setup.useDefaultOutputChannels = true;
        }

        if (fields->hasProperty ("sampleRate"))
            setup.sampleRate = (double) (int) changes["sampleRate"];

        if (fields->hasProperty ("bufferSize"))
            setup.bufferSize = (int) changes["bufferSize"];

        // treatAsChosenDevice: this came from the user picking one, so it should
        // survive a restart rather than being re-derived from defaults.
        dm.setAudioDeviceSetup (setup, true);
    }

    juce::ApplicationProperties appProperties;
    std::unique_ptr<StandaloneWindow> window;
};

}  // namespace dawshare

JUCE_CREATE_APPLICATION_DEFINE (dawshare::StandaloneApp)
