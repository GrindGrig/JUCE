#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;

CadenceProcessor::CadenceProcessor()
    : AudioProcessor (BusesProperties().withInput  ("Input",  AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true))
{
}

bool CadenceProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != AudioChannelSet::mono() && out != AudioChannelSet::stereo())
        return false;

    const auto in = layouts.getMainInputChannelSet();
    return in.isDisabled() || in == AudioChannelSet::mono() || in == AudioChannelSet::stereo();
}

void CadenceProcessor::prepareToPlay (double sampleRate, int)
{
    capturing = false;
    currentRate = sampleRate;
    captureBuffer.assign ((size_t) (AudioTools::maxSeconds * sampleRate), 0.0f);
    captureWritePos = 0;
    midiCount = 0;
}

void CadenceProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numIn = getTotalNumInputChannels();
    const auto numOut = getTotalNumOutputChannels();

    if (auto* head = getPlayHead())
        if (auto pos = head->getPosition())
            if (auto bpm = pos->getBpm())
                hostBpm = *bpm;

    // Record the input, mixed to mono, and any incoming notes.
    if (capturing.load() && numIn > 0)
    {
        const auto start = captureWritePos.load();
        const auto space = (int) captureBuffer.size() - start;
        const auto n = jmin (numSamples, space);

        if (n > 0)
        {
            auto* dest = captureBuffer.data() + start;
            FloatVectorOperations::copyWithMultiply (dest, buffer.getReadPointer (0), 1.0f / (float) numIn, n);
            for (int ch = 1; ch < numIn; ++ch)
                FloatVectorOperations::addWithMultiply (dest, buffer.getReadPointer (ch), 1.0f / (float) numIn, n);

            const auto range = FloatVectorOperations::findMinAndMax (dest, n);
            const auto peak = jmax (std::abs (range.getStart()), std::abs (range.getEnd()));
            if (peak > captureLevel.load())
                captureLevel = peak;

            for (const auto metadata : midi)
            {
                const auto msg = metadata.getMessage();
                if (! (msg.isNoteOn() || msg.isNoteOff()))
                    continue;

                const auto index = midiCount.load();
                if (index >= (int) midiEvents.size())
                    break;

                midiEvents[(size_t) index] = { (int64_t) start + metadata.samplePosition, msg.getNoteNumber(), msg.isNoteOn() };
                midiCount.store (index + 1, std::memory_order_release);
            }

            captureWritePos.store (start + n, std::memory_order_release);
        }

        if (n < numSamples)
            capturing = false;  // three minutes recorded: stop by itself
    }

    // The standalone app's input is a microphone: don't send it to the speakers.
    if (wrapperType == wrapperType_Standalone)
        buffer.clear();
    else
        for (int ch = numIn; ch < numOut; ++ch)
            buffer.clear (ch, 0, numSamples);

    // Mix the melody being auditioned into every output channel.
    if (auditioning.load())
    {
        const SpinLock::ScopedTryLockType tryLock (auditionLock);

        if (tryLock.isLocked() && ! audition.empty())
        {
            const auto step = auditionRate / currentRate.load();
            auto pos = auditionPos.load();
            const auto last = (double) audition.size() - 1;

            for (int i = 0; i < numSamples && pos < last; ++i, pos += step)
            {
                const auto i0 = (size_t) pos;
                const auto frac = (float) (pos - (double) i0);
                const auto s = 0.8f * (audition[i0] + frac * (audition[i0 + 1] - audition[i0]));

                for (int ch = 0; ch < numOut; ++ch)
                    buffer.addSample (ch, i, s);
            }

            auditionPos = pos;
            if (pos >= last)
            {
                auditioning = false;
                auditionPos = 0.0;
            }
        }
    }
}

//==============================================================================
void CadenceProcessor::startCapture()
{
    captureWritePos = 0;
    midiCount = 0;
    captureLevel = 0.0f;
    capturing = true;
}

CadenceProcessor::Capture CadenceProcessor::stopCapture()
{
    capturing = false;

    Capture result;
    result.sampleRate = currentRate.load();
    result.bpm = hostBpm.load();

    const auto n = captureWritePos.load (std::memory_order_acquire);
    result.mono.assign (captureBuffer.begin(), captureBuffer.begin() + jlimit (0, (int) captureBuffer.size(), n));

    const auto m = midiCount.load (std::memory_order_acquire);
    result.midi.assign (midiEvents.begin(), midiEvents.begin() + m);
    return result;
}

double CadenceProcessor::getCaptureSeconds() const noexcept
{
    return (double) captureWritePos.load() / currentRate.load();
}

//==============================================================================
void CadenceProcessor::setAuditionAudio (std::vector<float> mono, double sampleRate)
{
    auditioning = false;
    {
        const SpinLock::ScopedLockType sl (auditionLock);
        std::swap (audition, mono);
        auditionRate = sampleRate;
        auditionPos = 0.0;
    }
    // the old buffer is freed here, outside the lock
}

void CadenceProcessor::clearAuditionAudio()
{
    setAuditionAudio ({}, 0);
}

void CadenceProcessor::startAudition (double fromSeconds)
{
    auditionPos = jmax (0.0, fromSeconds * auditionRate);
    auditioning = auditionRate > 0;
}

double CadenceProcessor::stopAudition()
{
    auditioning = false;
    return getAuditionSeconds();
}

double CadenceProcessor::getAuditionSeconds() const noexcept
{
    return auditionRate > 0 ? auditionPos.load() / auditionRate : 0.0;
}

//==============================================================================
void CadenceProcessor::getStateInformation (MemoryBlock& destData)
{
    ValueTree state ("Cadence");
    state.setProperty ("version", 1, nullptr);
    state.setProperty ("ui", getUiState(), nullptr);

    MemoryOutputStream out (destData, false);
    state.writeToStream (out);
}

void CadenceProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const auto state = ValueTree::readFromData (data, (size_t) sizeInBytes);
    if (state.hasType ("Cadence"))
        setUiState (state.getProperty ("ui").toString());
}

AudioProcessorEditor* CadenceProcessor::createEditor()
{
    return new CadenceEditor (*this);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new CadenceProcessor();
}
