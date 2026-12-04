#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace AudioTools
{
    /** Sample rate of the mono signal the page's melody analysis expects. */
    constexpr double analysisRate = 16000.0;

    /** The longest stretch of audio Cadence analyses or keeps, in seconds. */
    constexpr double maxSeconds = 180.0;

    /** Resamples a mono signal, low-pass filtering first when going down in rate. */
    std::vector<float> resample (const float* input, int numSamples, double inputRate, double outputRate);

    /** Decodes up to maxSeconds of an audio file, mixed to mono. Empty on failure. */
    struct Decoded
    {
        std::vector<float> mono;
        double sampleRate = 0;
        double fullDuration = 0;  // of the whole file, which may be longer than what was read
    };

    Decoded decodeFile (const juce::File&);

    /** Little-endian float32 bytes as base64, the format the page decodes. */
    juce::String floatsToBase64 (const std::vector<float>&);

    /** A recorded MIDI note-on or note-off. */
    struct MidiEvent
    {
        int64_t samplePosition = 0;
        int note = 0;
        bool on = false;
    };

    /** Pairs note-ons with note-offs into monophonic {t0, t1, midi} notes, sorted by start.
        When notes overlap, the newer one ends the older (a melody is one line). */
    juce::var notesFromMidi (const std::vector<MidiEvent>&, double sampleRate, double endTime);
}
