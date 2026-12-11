#include "IrStateSerialization.h"

#include "../ir/IrFileLoader.h"
#include "../params/ParameterIds.h"

#include <juce_dsp/juce_dsp.h>

namespace
{
    // 'NIR1' - Nave Impulse Response, format 1. Checked on decode so a blob
    // written by some other plugin (or a truncated one) is rejected rather
    // than reinterpreted as samples.
    constexpr char magic[IrState::magicSize] = { 'N', 'I', 'R', '1' };

    constexpr int headerSize = IrState::magicSize
                                + static_cast<int> (sizeof (double))   // sampleRate
                                + static_cast<int> (sizeof (juce::int32))  // numChannels
                                + static_cast<int> (sizeof (juce::int32)); // numSamples

    // The encoder's and the decoder's one definition of a blob this plugin can
    // have written. It bounds the decoder's allocation to about 30 MB.
    bool isEmbeddable (int numChannels, int numSamples, double sampleRate) noexcept
    {
        return numChannels > 0 && numChannels <= IrLimits::maximumChannels
                && numSamples > 0
                && IrLimits::isSupportedSampleRate (sampleRate)
                && static_cast<double> (numSamples) / sampleRate <= IrState::maximumEmbeddedSeconds;
    }
}

namespace IrState
{
    juce::MemoryBlock encodeImpulseResponse (const juce::AudioBuffer<float>& buffer, double sampleRate)
    {
        const auto numChannels = buffer.getNumChannels();
        const auto numSamples = buffer.getNumSamples();

        // Past the length cap the slot stays path-only, exactly as v0.2 behaved,
        // so a pathologically long IR cannot bloat the host's session file.
        if (! isEmbeddable (numChannels, numSamples, sampleRate))
            return {};

        juce::MemoryBlock compressed;

        {
            juce::MemoryOutputStream compressedStream (compressed, false);

            // Scoped so the compressor flushes its gzip trailer before
            // `compressed` is read below - without the scope the blob would be
            // truncated and would fail its own decode.
            juce::GZIPCompressorOutputStream gzip (compressedStream);

            gzip.write (magic, magicSize);
            gzip.writeDouble (sampleRate);
            gzip.writeInt (numChannels);
            gzip.writeInt (numSamples);

            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto* source = buffer.getReadPointer (channel);

                for (int i = 0; i < numSamples; ++i)
                    gzip.writeFloat (source[i]);
            }
        }

        return compressed;
    }

    bool decodeImpulseResponse (const juce::MemoryBlock& data,
                                 juce::AudioBuffer<float>& destinationBuffer,
                                 double& destinationSampleRate)
    {
        if (data.getSize() == 0)
            return false;

        juce::MemoryInputStream compressedStream (data, false);
        juce::GZIPDecompressorInputStream gzip (compressedStream);

        // The header is read and validated on its own, and the payload is then
        // read only up to the length it declares. The data is untrusted (host
        // state): decompressing it whole would let a few KB expand to GBs.
        char header[headerSize] = {};

        if (gzip.read (header, headerSize) != headerSize
            || std::memcmp (header, magic, magicSize) != 0)
            return false;

        juce::MemoryInputStream headerStream (header + magicSize, headerSize - magicSize, false);

        const auto sampleRate = headerStream.readDouble();
        const auto numChannels = headerStream.readInt();
        const auto numSamples = headerStream.readInt();

        if (! isEmbeddable (numChannels, numSamples, sampleRate))
            return false;

        const auto payloadBytes = static_cast<size_t> (numChannels)
                                   * static_cast<size_t> (numSamples)
                                   * sizeof (float);

        juce::MemoryBlock payload;
        gzip.readIntoMemoryBlock (payload, static_cast<juce::pointer_sized_int> (payloadBytes));

        // A short payload is a truncated blob, never half an IR.
        if (payload.getSize() != payloadBytes)
            return false;

        juce::MemoryInputStream stream (payload, false);

        juce::AudioBuffer<float> buffer (numChannels, numSamples);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto* destination = buffer.getWritePointer (channel);

            for (int i = 0; i < numSamples; ++i)
                destination[i] = stream.readFloat();
        }

        if (! IrLimits::allSamplesAreFinite (buffer))
            return false;

        destinationBuffer = std::move (buffer);
        destinationSampleRate = sampleRate;

        return true;
    }

    int readSchemaVersion (const juce::ValueTree& state)
    {
        return static_cast<int> (state.getProperty (ParamIDs::stateVersionProperty, legacySchemaVersion));
    }

    void stampSchemaVersion (juce::ValueTree& state)
    {
        state.setProperty (ParamIDs::stateVersionProperty, currentSchemaVersion, nullptr);
    }

    void migrateParametersIfNeeded (juce::AudioProcessorValueTreeState& apvts, int loadedSchemaVersion)
    {
        if (loadedSchemaVersion >= currentSchemaVersion)
            return;

        // See the header for why alignMode is the only parameter that needs
        // touching: every other v0.3.0 addition defaults to a neutral value,
        // so a v1 state that simply lacks them already loads correctly.
        if (auto* parameter = apvts.getParameter (ParamIDs::alignMode))
        {
            // Index 0 == Legacy in the choice list (src/params/ParameterLayout.cpp).
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (0.0f));
        }
    }
}
