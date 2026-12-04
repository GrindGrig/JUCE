#include "PluginEditor.h"
#include <BinaryData.h>
#include <cicada_ui/cicada_ui.h>

using namespace juce;

namespace
{
    constexpr const char* apiKeySetting = "anthropicApiKey";

    String wrapperName (AudioProcessor::WrapperType type)
    {
        if (type == AudioProcessor::wrapperType_VST3)       return "VST3";
        if (type == AudioProcessor::wrapperType_AudioUnit)  return "AU";
        if (type == AudioProcessor::wrapperType_Standalone) return "Standalone";
        return "Plug-in";
    }

    var makeObject (std::initializer_list<std::pair<const char*, var>> props)
    {
        auto* o = new DynamicObject();
        for (const auto& [name, value] : props)
            o->setProperty (name, value);
        return var (o);
    }
}

//==============================================================================
CadenceEditor::CadenceEditor (CadenceProcessor& p)
    : AudioProcessorEditor (p),
      processor (p),
      claude ({
          [safe = Component::SafePointer<CadenceEditor> (this)] (const String& id, const String& text)
          {
              if (safe != nullptr)
                  safe->browser.emitEventIfBrowserIsVisible ("claudeText", makeObject ({ { "id", id }, { "text", text } }));
          },
          [safe = Component::SafePointer<CadenceEditor> (this)] (const String& id, const String& text, bool truncated)
          {
              if (safe != nullptr)
                  safe->browser.emitEventIfBrowserIsVisible ("claudeDone", makeObject ({ { "id", id }, { "text", text }, { "truncated", truncated } }));
          },
          [safe = Component::SafePointer<CadenceEditor> (this)] (const String& id, const String& code, const String& message, const String& partial)
          {
              if (safe != nullptr)
                  safe->browser.emitEventIfBrowserIsVisible ("claudeError", makeObject ({ { "id", id }, { "code", code }, { "message", message }, { "text", partial } }));
          } }),
      browser (createOptions())
{
    PropertiesFile::Options options;
    options.applicationName     = "Cadence";
    options.folderName          = "Cicada";
    options.filenameSuffix      = ".settings";
    options.osxLibrarySubFolder = "Application Support";
    settings.setStorageParameters (options);

    addAndMakeVisible (browser);
    browser.goToURL (WebBrowserComponent::getResourceProviderRoot());

    setResizable (true, true);
    setResizeLimits (860, 600, 2400, 1800);
    setSize (1100, 800);

    startTimerHz (20);
}

CadenceEditor::~CadenceEditor()
{
    stopTimer();
}

void CadenceEditor::paint (Graphics& g)
{
    // Shows for a moment while the page loads.
    cicada::paintVenation (g, getLocalBounds());
}

void CadenceEditor::resized()
{
    browser.setBounds (getLocalBounds());
}

//==============================================================================
bool CadenceEditor::Browser::pageAboutToLoad (const String& url)
{
    if (url.startsWith (getResourceProviderRoot()) || url.startsWith ("about:"))
        return true;

    if (url.startsWith ("https://") || url.startsWith ("http://"))
        URL (url).launchInDefaultBrowser();

    return false;
}

std::optional<WebBrowserComponent::Resource> CadenceEditor::getResource (const String& url)
{
    const auto path = url.fromFirstOccurrenceOf ("/", false, false);

    if (path.isEmpty() || path == "index.html")
    {
        const auto* data = reinterpret_cast<const std::byte*> (CadenceAssets::cadence_html);
        return WebBrowserComponent::Resource { std::vector<std::byte> (data, data + CadenceAssets::cadence_htmlSize),
                                               "text/html; charset=utf-8" };
    }

    return std::nullopt;
}

String CadenceEditor::apiKey()
{
    auto key = settings.getUserSettings()->getValue (apiKeySetting).trim();
    if (key.isEmpty())
        key = SystemStats::getEnvironmentVariable ("ANTHROPIC_API_KEY", {}).trim();
    return key;
}

var CadenceEditor::hostInfo()
{
    const auto stored = settings.getUserSettings()->getValue (apiKeySetting).trim();
    const auto key = apiKey();

    return makeObject ({
        { "host", wrapperName (processor.wrapperType) },
        { "model", ClaudeClient::model },
        { "hasApiKey", key.isNotEmpty() },
        { "keySource", stored.isNotEmpty() ? "settings" : (key.isNotEmpty() ? "environment" : "") },
        { "keyHint", key.length() > 8 ? "…" + key.getLastCharacters (4) : String() },
        { "settingsFile", settings.getUserSettings()->getFile().getFullPathName() },
        { "bpm", processor.getHostBpm() }
    });
}

//==============================================================================
WebBrowserComponent::Options CadenceEditor::createOptions()
{
    using Completion = WebBrowserComponent::NativeFunctionCompletion;

    return WebBrowserComponent::Options{}
        .withBackend (WebBrowserComponent::Options::Backend::webview2)
        .withWinWebView2Options (WebBrowserComponent::Options::WinWebView2{}
                                     .withUserDataFolder (File::getSpecialLocation (File::tempDirectory).getChildFile ("CadenceWebView")))
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withResourceProvider ([] (const auto& url) { return getResource (url); })

        // Settings and the API key
        .withNativeFunction ("getHostInfo", [this] (const Array<var>&, Completion complete)
        {
            complete (hostInfo());
        })
        .withNativeFunction ("setApiKey", [this] (const Array<var>& args, Completion complete)
        {
            settings.getUserSettings()->setValue (apiKeySetting, args[0].toString().trim());
            settings.saveIfNeeded();
            complete (hostInfo());
        })
        .withNativeFunction ("clearApiKey", [this] (const Array<var>&, Completion complete)
        {
            settings.getUserSettings()->removeValue (apiKeySetting);
            settings.saveIfNeeded();
            complete (hostInfo());
        })

        // Claude
        .withNativeFunction ("claudeStart", [this] (const Array<var>& args, Completion complete)
        {
            const auto key = apiKey();
            if (key.isEmpty())
            {
                complete (makeObject ({ { "error", "no_api_key" } }));
                return;
            }

            const auto messages = JSON::parse (args[1].toString());
            if (! messages.isArray() || messages.size() == 0)
            {
                complete (makeObject ({ { "error", "invalid_request" } }));
                return;
            }

            const auto effort = args[2]["effort"].toString();
            claude.start (args[0].toString(), key, messages, effort.isNotEmpty() ? effort : "medium");
            complete (makeObject ({ { "ok", true } }));
        })
        .withNativeFunction ("claudeCancel", [this] (const Array<var>& args, Completion complete)
        {
            claude.cancel (args[0].toString());
            complete (true);
        })

        // Lyric sheets and drafts, saved with the host session
        .withNativeFunction ("loadState", [this] (const Array<var>&, Completion complete)
        {
            complete (processor.getUiState());
        })
        .withNativeFunction ("saveState", [this] (const Array<var>& args, Completion complete)
        {
            processor.setUiState (args[0].toString());
            complete (true);
        })

        // Melody sources
        .withNativeFunction ("chooseAudioFile", [this] (const Array<var>&, Completion complete)
        {
            chooseAudioFile (std::move (complete));
        })
        .withNativeFunction ("captureStart", [this] (const Array<var>&, Completion complete)
        {
            processor.stopAudition();
            processor.startCapture();
            complete (true);
        })
        .withNativeFunction ("captureStop", [this] (const Array<var>&, Completion complete)
        {
            complete (stopCaptureAndPackage());
        })

        // Playback
        .withNativeFunction ("playAudio", [this] (const Array<var>& args, Completion complete)
        {
            processor.startAudition ((double) args[0]);
            complete (processor.isAuditioning());
        })
        .withNativeFunction ("stopAudio", [this] (const Array<var>&, Completion complete)
        {
            complete (processor.stopAudition());
        })
        .withNativeFunction ("clearAudio", [this] (const Array<var>&, Completion complete)
        {
            processor.clearAuditionAudio();
            complete (true);
        });
}

//==============================================================================
void CadenceEditor::chooseAudioFile (WebBrowserComponent::NativeFunctionCompletion complete)
{
    chooser = std::make_unique<FileChooser> ("Choose a recording of the melody", File(),
                                             "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a");

    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                          [safe = Component::SafePointer<CadenceEditor> (this), complete] (const FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (safe == nullptr || ! file.existsAsFile())
        {
            complete (var());
            return;
        }

        // Decoding a few minutes of audio can take a moment: keep it off the message thread.
        Thread::launch ([safe, complete, file]
        {
            auto decoded = std::make_shared<AudioTools::Decoded> (AudioTools::decodeFile (file));
            var result;

            if (! decoded->mono.empty())
            {
                const auto forAnalysis = AudioTools::resample (decoded->mono.data(), (int) decoded->mono.size(),
                                                               decoded->sampleRate, AudioTools::analysisRate);
                result = makeObject ({
                    { "name", file.getFileName() },
                    { "duration", decoded->fullDuration },
                    { "sampleRate", AudioTools::analysisRate },
                    { "samples", AudioTools::floatsToBase64 (forAnalysis) }
                });
            }
            else
            {
                result = makeObject ({ { "error", "Couldn't read " + file.getFileName() + ". Try WAV, AIFF, FLAC, OGG or MP3." } });
            }

            MessageManager::callAsync ([safe, complete, decoded, result]
            {
                if (safe != nullptr && ! decoded->mono.empty())
                    safe->processor.setAuditionAudio (std::move (decoded->mono), decoded->sampleRate);

                complete (result);
            });
        });
    });
}

var CadenceEditor::stopCaptureAndPackage()
{
    auto capture = processor.stopCapture();
    const auto seconds = capture.sampleRate > 0 ? (double) capture.mono.size() / capture.sampleRate : 0.0;

    const auto forAnalysis = AudioTools::resample (capture.mono.data(), (int) capture.mono.size(),
                                                   capture.sampleRate, AudioTools::analysisRate);
    const auto notes = AudioTools::notesFromMidi (capture.midi, capture.sampleRate, seconds);

    processor.setAuditionAudio (std::move (capture.mono), capture.sampleRate);

    return makeObject ({
        { "name", "Track input, " + Time::getCurrentTime().formatted ("%H:%M") },
        { "duration", seconds },
        { "sampleRate", AudioTools::analysisRate },
        { "samples", AudioTools::floatsToBase64 (forAnalysis) },
        { "notes", notes },
        { "bpm", capture.bpm }
    });
}

void CadenceEditor::timerCallback()
{
    const auto capturing = processor.isCapturing();
    if (capturing || wasCapturing)
    {
        browser.emitEventIfBrowserIsVisible ("captureState", makeObject ({
            { "capturing", capturing },
            { "seconds", processor.getCaptureSeconds() },
            { "level", processor.takeCaptureLevel() },
            { "notes", processor.getCaptureMidiCount() }
        }));
    }
    wasCapturing = capturing;

    const auto playing = processor.isAuditioning();
    if (playing || wasAuditioning)
        browser.emitEventIfBrowserIsVisible ("playPos", makeObject ({
            { "t", processor.getAuditionSeconds() },
            { "playing", playing }
        }));

    wasAuditioning = playing;
}
