#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"
#include "ClaudeClient.h"

/** Cadence's window: the Cicada-styled lyrics page in a web view, wired to native code
    for Claude requests, the API key, audio files, recording, playback and session state. */
class CadenceEditor final : public juce::AudioProcessorEditor,
                            private juce::Timer
{
public:
    explicit CadenceEditor (CadenceProcessor&);
    ~CadenceEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    /** Keeps the web view on Cadence's own page; other links open in the system browser. */
    class Browser final : public juce::WebBrowserComponent
    {
    public:
        using WebBrowserComponent::WebBrowserComponent;
        bool pageAboutToLoad (const juce::String& url) override;
    };

    juce::WebBrowserComponent::Options createOptions();
    static std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);

    juce::var hostInfo();
    juce::String apiKey();
    void chooseAudioFile (juce::WebBrowserComponent::NativeFunctionCompletion);
    juce::var stopCaptureAndPackage();
    void timerCallback() override;

    CadenceProcessor& processor;
    juce::ApplicationProperties settings;
    std::unique_ptr<juce::FileChooser> chooser;
    bool wasAuditioning = false, wasCapturing = false;

    ClaudeClient claude;
    Browser browser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CadenceEditor)
};
