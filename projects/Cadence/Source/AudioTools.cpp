#include "AudioTools.h"

using namespace juce;

namespace AudioTools
{

std::vector<float> resample (const float* input, int numSamples, double inputRate, double outputRate)
{
    if (numSamples <= 0 || inputRate <= 0 || outputRate <= 0)
        return {};

    std::vector<float> source (input, input + numSamples);

    if (outputRate < inputRate)
    {
        // Two cascaded 2nd-order low-passes just under the new Nyquist frequency.
        const auto coeffs = IIRCoefficients::makeLowPass (inputRate, outputRate * 0.45);
        for (int pass = 0; pass < 2; ++pass)
        {
            IIRFilter filter;
            filter.setCoefficients (coeffs);
            filter.processSamples (source.data(), numSamples);
        }
    }

    const auto ratio = inputRate / outputRate;
    const auto numOut = (int) std::floor ((double) numSamples / ratio);
    std::vector<float> output ((size_t) jmax (0, numOut));

    if (numOut > 0)
    {
        LagrangeInterpolator interpolator;
        interpolator.process (ratio, source.data(), output.data(), numOut, numSamples, 0);
    }

    return output;
}

Decoded decodeFile (const File& file)
{
    AudioFormatManager formats;
    formats.registerBasicFormats();

    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0 || reader->lengthInSamples <= 0)
        return {};

    const auto toRead = (int) jmin (reader->lengthInSamples, (int64) (maxSeconds * reader->sampleRate));
    const auto channels = (int) jmax (1u, reader->numChannels);

    AudioBuffer<float> buffer (channels, toRead);
    if (! reader->read (&buffer, 0, toRead, 0, true, true))
        return {};

    Decoded result;
    result.sampleRate = reader->sampleRate;
    result.fullDuration = (double) reader->lengthInSamples / reader->sampleRate;
    result.mono.assign ((size_t) toRead, 0.0f);

    for (int ch = 0; ch < channels; ++ch)
        FloatVectorOperations::addWithMultiply (result.mono.data(), buffer.getReadPointer (ch), 1.0f / (float) channels, toRead);

    return result;
}

String floatsToBase64 (const std::vector<float>& samples)
{
    static_assert (sizeof (float) == 4, "float32 expected");

    MemoryBlock block (samples.size() * sizeof (float));
    auto* out = static_cast<uint8*> (block.getData());

    for (size_t i = 0; i < samples.size(); ++i)
    {
        uint32 bits;
        std::memcpy (&bits, &samples[i], 4);
        bits = ByteOrder::swapIfBigEndian (bits);
        std::memcpy (out + i * 4, &bits, 4);
    }

    return Base64::toBase64 (block.getData(), block.getSize());
}

var notesFromMidi (const std::vector<MidiEvent>& events, double sampleRate, double endTime)
{
    Array<var> notes;

    if (sampleRate <= 0)
        return notes;

    int currentNote = -1;
    double currentStart = 0;

    const auto closeCurrent = [&] (double t)
    {
        if (currentNote >= 0 && t - currentStart >= 0.03)
        {
            auto* n = new DynamicObject();
            n->setProperty ("t0", currentStart);
            n->setProperty ("t1", t);
            n->setProperty ("midi", currentNote);
            notes.add (var (n));
        }
        currentNote = -1;
    };

    for (const auto& e : events)
    {
        const auto t = (double) e.samplePosition / sampleRate;

        if (e.on)
        {
            closeCurrent (t);
            currentNote = e.note;
            currentStart = t;
        }
        else if (e.note == currentNote)
        {
            closeCurrent (t);
        }
    }

    closeCurrent (endTime);
    return notes;
}

} // namespace AudioTools
