#include "PluginProcessor.h"
#include "dsp/IrLoudness.h"
#include "state/IrStateSerialization.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

// Malformed and hostile impulse responses, from a file and from plugin state
// (issue #71, audit findings NAVE-04, NAVE-05, NAVE-09).
namespace
{
    // A mono 32-bit float WAV whose header can disagree with its contents.
    juce::File writeRawWav (juce::uint32 sampleRate,
                            juce::uint32 declaredSamples,
                            const std::vector<float>& samples)
    {
        juce::MemoryOutputStream out;
        const auto declaredBytes = declaredSamples * 4u;

        out.write ("RIFF", 4);
        out.writeInt (static_cast<int> (36u + declaredBytes));
        out.write ("WAVEfmt ", 8);
        out.writeInt (16);
        out.writeShort (3); // IEEE float
        out.writeShort (1); // mono
        out.writeInt (static_cast<int> (sampleRate));
        out.writeInt (static_cast<int> (sampleRate * 4u));
        out.writeShort (4);
        out.writeShort (32);
        out.write ("data", 4);
        out.writeInt (static_cast<int> (declaredBytes));

        for (const auto sample : samples)
            out.writeFloat (sample);

        const auto file = juce::File::createTempFile (".wav");
        file.replaceWithData (out.getData(), out.getDataSize());
        return file;
    }

    std::vector<float> deltaSamples (size_t length)
    {
        std::vector<float> samples (length, 0.0f);
        samples.front() = 1.0f;
        return samples;
    }

    // Hand-built state blob, so the header can carry values the encoder refuses.
    juce::MemoryBlock makeBlob (double sampleRate, int numChannels, int numSamples, float firstSample)
    {
        juce::MemoryBlock compressed;

        {
            juce::MemoryOutputStream compressedStream (compressed, false);
            juce::GZIPCompressorOutputStream gzip (compressedStream);

            gzip.write ("NIR1", 4);
            gzip.writeDouble (sampleRate);
            gzip.writeInt (numChannels);
            gzip.writeInt (numSamples);
            gzip.writeFloat (firstSample);

            for (int i = 1; i < numChannels * numSamples; ++i)
                gzip.writeFloat (0.0f);
        }

        return compressed;
    }

    bool decodes (const juce::MemoryBlock& blob)
    {
        juce::AudioBuffer<float> buffer;
        double sampleRate = 0.0;
        return IrState::decodeImpulseResponse (blob, buffer, sampleRate);
    }
}

TEST_CASE ("IR files with implausible headers or samples are rejected", "[ir][robustness]")
{
    NaveAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    const auto load = [&processor] (const juce::File& file)
    {
        const auto loadedA = processor.loadImpulseResponseFromFile (file);
        const auto loadedB = processor.loadImpulseResponseFromFileB (file);
        CHECK (loadedA == loadedB);
        file.deleteFile();
        return loadedA;
    };

    SECTION ("control: a well-formed file loads")
    {
        CHECK (load (writeRawWav (48000, 64, deltaSamples (64))));
    }

    SECTION ("a header declaring far more audio than the file holds")
    {
        CHECK_FALSE (load (writeRawWav (48000, 48000 * 60, deltaSamples (64))));
        CHECK (processor.getCurrentIrFilePath().isEmpty());
    }

    SECTION ("sample rates outside the supported range")
    {
        CHECK_FALSE (load (writeRawWav (1, 16, deltaSamples (16))));
        CHECK_FALSE (load (writeRawWav (1000000000, 64, deltaSamples (64))));
    }

    SECTION ("non-finite samples")
    {
        auto samples = deltaSamples (64);
        samples[10] = std::numeric_limits<float>::quiet_NaN();
        CHECK_FALSE (load (writeRawWav (48000, 64, samples)));

        samples[10] = std::numeric_limits<float>::infinity();
        CHECK_FALSE (load (writeRawWav (48000, 64, samples)));
    }

    SECTION ("empty files")
    {
        CHECK_FALSE (load (writeRawWav (48000, 0, {})));

        const auto empty = juce::File::createTempFile (".wav");
        empty.create();
        CHECK_FALSE (load (empty));
    }
}

TEST_CASE ("Embedded IR blobs the plugin could not have written are rejected", "[state][ir-embed][robustness]")
{
    // Control.
    CHECK (decodes (makeBlob (48000.0, 2, 64, 1.0f)));

    // Longer than the encoder's 10 s cap.
    CHECK_FALSE (decodes (makeBlob (48000.0, 1, 48000 * 11, 1.0f)));

    CHECK_FALSE (decodes (makeBlob (48000.0, 8, 64, 1.0f)));
    CHECK_FALSE (decodes (makeBlob (1.0, 1, 4, 1.0f)));
    CHECK_FALSE (decodes (makeBlob (std::numeric_limits<double>::quiet_NaN(), 1, 64, 1.0f)));
    CHECK_FALSE (decodes (makeBlob (48000.0, 1, 64, std::numeric_limits<float>::quiet_NaN())));
}

TEST_CASE ("Loudness normalisation gain is bounded for a near-silent IR", "[dsp][loudness][robustness]")
{
    juce::AudioBuffer<float> quiet (1, 64);
    quiet.clear();
    quiet.setSample (0, 0, 1.0e-6f);

    CHECK (IrLoudness::computeLoudnessGain (quiet, 48000.0) <= 100.0f);
    CHECK (IrLoudness::computeEnergyGain (quiet) <= 100.0f);
}
