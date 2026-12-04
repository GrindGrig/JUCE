#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "AudioTools.h"

/** Cadence's audio side. It passes audio through untouched and can:
    - record the track's input (audio and MIDI) for melody analysis,
    - play back the melody it is writing to, mixed into the output,
    - keep the lyric sheets and drafts with the host session.
*/
class CadenceProcessor final : public juce::AudioProcessor
{
public:
    CadenceProcessor();
    ~CadenceProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                        { return true; }

    const juce::String getName() const override            { return "Cadence"; }
    bool acceptsMidi() const override                      { return true; }
    bool producesMidi() const override                     { return false; }
    bool isMidiEffect() const override                     { return false; }
    double getTailLengthSeconds() const override           { return 0.0; }

    int getNumPrograms() override                          { return 1; }
    int getCurrentProgram() override                       { return 0; }
    void setCurrentProgram (int) override                  {}
    const juce::String getProgramName (int) override       { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==============================================================================
    /** The page's saved state (lyric sheets, drafts) as JSON. Saved with the host session. */
    juce::String getUiState() const                        { const juce::ScopedLock sl (uiStateLock); return uiState; }
    void setUiState (const juce::String& json)             { const juce::ScopedLock sl (uiStateLock); uiState = json; }

    //==============================================================================
    // Recording the track input
    void startCapture();

    struct Capture
    {
        std::vector<float> mono;      // at the host sample rate
        double sampleRate = 0;
        std::vector<AudioTools::MidiEvent> midi;
        double bpm = 0;               // host tempo, 0 if the host didn't report one
    };

    /** Stops recording and returns what was recorded. */
    Capture stopCapture();

    bool isCapturing() const noexcept                      { return capturing.load(); }
    double getCaptureSeconds() const noexcept;
    int getCaptureMidiCount() const noexcept               { return midiCount.load(); }
    /** Peak input level since the last call, 0..1. */
    float takeCaptureLevel() noexcept                      { return captureLevel.exchange (0.0f); }

    //==============================================================================
    // Playing back the melody
    /** Replaces the audio that Play plays (mono). */
    void setAuditionAudio (std::vector<float> mono, double sampleRate);
    void clearAuditionAudio();
    void startAudition (double fromSeconds);
    /** Stops playback and returns where it stopped, in seconds. */
    double stopAudition();
    bool isAuditioning() const noexcept                    { return auditioning.load(); }
    double getAuditionSeconds() const noexcept;

    double getHostBpm() const noexcept                     { return hostBpm.load(); }

private:
    juce::CriticalSection uiStateLock;
    juce::String uiState;

    // capture (written by the audio thread, read on the message thread after it stops)
    std::vector<float> captureBuffer;
    std::array<AudioTools::MidiEvent, 8192> midiEvents;
    std::atomic<int> captureWritePos { 0 }, midiCount { 0 };
    std::atomic<bool> capturing { false };
    std::atomic<float> captureLevel { 0.0f };
    std::atomic<double> currentRate { 44100.0 }, hostBpm { 0.0 };

    // audition
    juce::SpinLock auditionLock;
    std::vector<float> audition;
    double auditionRate = 0;
    std::atomic<double> auditionPos { 0.0 };  // in samples of the audition buffer
    std::atomic<bool> auditioning { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CadenceProcessor)
};
