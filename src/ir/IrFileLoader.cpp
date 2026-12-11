#include "IrFileLoader.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>

namespace IrLimits
{
    bool allSamplesAreFinite (const juce::AudioBuffer<float>& buffer) noexcept
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* data = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (data[i]))
                    return false;
        }

        return true;
    }
}

namespace IrFileLoader
{
    bool read (const juce::File& file,
               juce::AudioBuffer<float>& destinationBuffer,
               double& destinationSampleRate)
    {
        if (! file.existsAsFile())
            return false;

        // Local and short-lived: the reader never outlives the manager.
        juce::AudioFormatManager formatManager;
        formatManager.registerBasicFormats();

        const std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));

        if (reader == nullptr
            || reader->numChannels == 0
            || ! IrLimits::isSupportedSampleRate (reader->sampleRate)
            || reader->lengthInSamples <= 0
            || static_cast<double> (reader->lengthInSamples) > IrLimits::maximumFileSeconds * reader->sampleRate)
            return false;

        const auto numChannels = juce::jmin (IrLimits::maximumChannels, static_cast<int> (reader->numChannels));
        const auto numSamples = static_cast<int> (reader->lengthInSamples);

        juce::AudioBuffer<float> buffer (numChannels, numSamples);

        if (! reader->read (&buffer, 0, numSamples, 0, true, true)
            || ! IrLimits::allSamplesAreFinite (buffer))
            return false;

        destinationBuffer = std::move (buffer);
        destinationSampleRate = reader->sampleRate;

        return true;
    }
}
