#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "dsp/CabConvolutionEngine.h"
#include "dsp/IrUnityLevel.h"
#include "params/ParameterIds.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

// FIX2: IR level is unity (pink-weighted, 80 Hz - 6 kHz) and does not depend
// on the session sample rate; sessions saved before it keep the old level.
namespace
{
    bool decodeAsset (const basilica::ir::FactoryIrAsset& asset, juce::AudioBuffer<float>& buffer, double& rate)
    {
        juce::WavAudioFormat wav;
        auto stream = std::make_unique<juce::MemoryInputStream> (asset.data, static_cast<size_t> (asset.dataSize), false);
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (stream.release(), true));

        if (reader == nullptr)
            return false;

        buffer.setSize (static_cast<int> (reader->numChannels), static_cast<int> (reader->lengthInSamples));
        reader->read (&buffer, 0, buffer.getNumSamples(), 0, true, true);
        rate = reader->sampleRate;
        return true;
    }

    // Equal power per octave (pink) from 100 Hz to 5 kHz, six tones per octave.
    juce::AudioBuffer<float> makePinkMultiSine (double sampleRate, int numSamples)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);
        buffer.clear();

        juce::Random random (1234);
        std::vector<double> phases;

        for (double frequency = 100.0; frequency <= 5000.0; frequency *= std::pow (2.0, 1.0 / 6.0))
            phases.push_back (random.nextDouble() * juce::MathConstants<double>::twoPi);

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);
            size_t tone = 0;

            for (double frequency = 100.0; frequency <= 5000.0; frequency *= std::pow (2.0, 1.0 / 6.0), ++tone)
                for (int i = 0; i < numSamples; ++i)
                    data[i] += 0.02f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * frequency * i / sampleRate + phases[tone]));
        }

        return buffer;
    }

    float rmsFrom (const juce::AudioBuffer<float>& buffer, int from)
    {
        double sum = 0.0;
        int count = 0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = from; i < buffer.getNumSamples(); ++i, ++count)
                sum += static_cast<double> (buffer.getSample (channel, i)) * buffer.getSample (channel, i);

        return static_cast<float> (std::sqrt (sum / count));
    }

    // Pink-band level change of an IR through the engine, in dB.
    float levelChangeDb (const juce::AudioBuffer<float>& ir, double irRate, double hostRate, bool unity)
    {
        constexpr int blockSize = 32768;

        CabConvolutionEngine engine;
        engine.setUnityIrLevel (unity);
        engine.setImpulseResponse (ir, irRate);

        juce::dsp::ProcessSpec spec;
        spec.sampleRate = hostRate;
        spec.maximumBlockSize = static_cast<juce::uint32> (blockSize);
        spec.numChannels = 2;
        engine.prepare (spec);

        const auto reference = makePinkMultiSine (hostRate, blockSize);
        juce::AudioBuffer<float> processed;
        processed.makeCopyOf (reference);

        juce::dsp::AudioBlock<float> block (processed);
        engine.process (block);

        return 20.0f * std::log10 (rmsFrom (processed, blockSize / 2) / rmsFrom (reference, blockSize / 2));
    }
}

TEST_CASE ("Unity gain: a unit impulse is already unity, and the gain scales with the IR", "[level][unity]")
{
    juce::AudioBuffer<float> delta (1, 64);
    delta.clear();
    delta.setSample (0, 0, 1.0f);

    CHECK (IrUnityLevel::computeUnityGain (delta, 48000.0) == Catch::Approx (1.0f).margin (1.0e-3f));

    delta.setSample (0, 0, 0.25f);
    CHECK (IrUnityLevel::computeUnityGain (delta, 48000.0) == Catch::Approx (4.0f).margin (1.0e-2f));

    juce::AudioBuffer<float> silence (1, 64);
    silence.clear();
    CHECK (IrUnityLevel::computeUnityGain (silence, 48000.0) == 1.0f);
}

TEST_CASE ("Unity level: every bundled cabinet keeps the pink-band level at 48 kHz", "[level][unity]")
{
    for (const auto& asset : nave::factoryIrAssets())
    {
        if (! juce::String (asset.fileName).endsWithIgnoreCase (".wav"))
            continue;

        INFO (asset.fileName);

        juce::AudioBuffer<float> ir;
        double irRate = 0.0;
        REQUIRE (decodeAsset (asset, ir, irRate));

        const auto unityDb = levelChangeDb (ir, irRate, 48000.0, true);
        const auto legacyDb = levelChangeDb (ir, irRate, 48000.0, false);

        INFO ("unity " << unityDb << " dB, legacy energy normalisation " << legacyDb << " dB");
        CHECK (std::abs (unityDb) < 1.5f);
        // Control: the old maths really did cost level, so this test can tell them apart.
        CHECK (legacyDb < -4.0f);
    }
}

TEST_CASE ("Unity level: the level does not depend on the host sample rate", "[level][unity]")
{
    for (const auto& asset : nave::factoryIrAssets())
    {
        if (! juce::String (asset.fileName).endsWithIgnoreCase (".wav"))
            continue;

        INFO (asset.fileName);

        juce::AudioBuffer<float> ir;
        double irRate = 0.0;
        REQUIRE (decodeAsset (asset, ir, irRate));

        float lowest = 1000.0f, highest = -1000.0f;

        for (const auto hostRate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            const auto db = levelChangeDb (ir, irRate, hostRate, true);
            INFO ("host " << hostRate << " Hz: " << db << " dB");
            lowest = juce::jmin (lowest, db);
            highest = juce::jmax (highest, db);
        }

        CHECK (highest - lowest < 1.0f);
    }
}

TEST_CASE ("Unity level: sessions saved before it keep their level model", "[level][unity][state]")
{
    // A state written by a bare (pre-unity) processor carries no property.
    NaveAudioProcessor legacy;
    juce::MemoryBlock legacyState;
    legacy.getStateInformation (legacyState);

    NaveAudioProcessor::setStartupCabEnabled (true);
    NaveAudioProcessor fresh;
    NaveAudioProcessor restored;
    NaveAudioProcessor::setStartupCabEnabled (false);

    const auto propertyOf = [] (NaveAudioProcessor& processor)
    {
        juce::MemoryBlock state;
        processor.getStateInformation (state);
        const auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), static_cast<int> (state.getSize()));
        REQUIRE (xml != nullptr);
        return xml->hasAttribute (ParamIDs::unityIrLevelProperty);
    };

    CHECK (propertyOf (fresh));

    restored.setStateInformation (legacyState.getData(), static_cast<int> (legacyState.getSize()));
    CHECK_FALSE (propertyOf (restored)); // re-saving does not upgrade it
}
