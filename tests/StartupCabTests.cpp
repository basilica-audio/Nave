#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

// FIX1: a fresh instance is a cabinet, not a passthrough. The suite normally
// constructs bare processors (tests/TestMain.cpp); these tests opt back in to
// the state the plug-in ships in.
namespace
{
    struct StartupCabScope
    {
        StartupCabScope() { NaveAudioProcessor::setStartupCabEnabled (true); }
        ~StartupCabScope() { NaveAudioProcessor::setStartupCabEnabled (false); }
    };

    float rmsOf (const juce::AudioBuffer<float>& buffer, int from)
    {
        double sum = 0.0;
        int count = 0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = from; i < buffer.getNumSamples(); ++i, ++count)
                sum += static_cast<double> (buffer.getSample (channel, i)) * buffer.getSample (channel, i);

        return static_cast<float> (std::sqrt (sum / juce::jmax (1, count)));
    }
}

TEST_CASE ("A fresh instance loads the bundled 4x12 into slot A", "[startup][ir]")
{
    const StartupCabScope scope;

    NaveAudioProcessor processor;

    const auto path = processor.getCurrentIrFilePath();
    REQUIRE (path.isNotEmpty());
    CHECK (juce::File (path).getFileName() == "modelled_4x12_ceramic_cone.wav");
    CHECK (processor.presetManager.getCurrentPresetName() == "Default");
}

TEST_CASE ("A fresh instance is audibly not a passthrough", "[startup][ir]")
{
    const StartupCabScope scope;

    NaveAudioProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    // 3 kHz sits above the cabinet's presence region and well inside where a
    // delta would pass it at unity; the cabinet must change the level.
    juce::AudioBuffer<float> reference (2, 48 * 512);
    TestHelpers::fillWithSine (reference, 48000.0, 3000.0, 0.5f);

    juce::AudioBuffer<float> processed;
    processed.makeCopyOf (reference);

    juce::MidiBuffer midi;
    for (int pos = 0; pos < processed.getNumSamples(); pos += 512)
    {
        const auto thisBlock = juce::jmin (512, processed.getNumSamples() - pos);
        juce::AudioBuffer<float> block (processed.getArrayOfWritePointers(), 2, pos, thisBlock);
        processor.processBlock (block, midi);
    }

    REQUIRE (TestHelpers::allSamplesFinite (processed));

    // Residual against the input: a delta (or any unity-gain, zero-phase
    // pass) leaves ~0; a cabinet leaves a large fraction of the input level
    // whatever its gain at this frequency.
    juce::AudioBuffer<float> residual;
    residual.makeCopyOf (processed);
    for (int c = 0; c < 2; ++c)
        residual.addFrom (c, 0, reference, c, 0, residual.getNumSamples(), -1.0f);

    const auto inRms = rmsOf (reference, 12000);
    const auto residualRms = rmsOf (residual, 12000);
    INFO ("residual / input at 3 kHz: " << residualRms / inRms);
    CHECK (residualRms > 0.1f * inRms);
}

TEST_CASE ("Saved state overrides the startup cabinet", "[startup][ir]")
{
    const StartupCabScope scope;

    NaveAudioProcessor source;
    source.loadDefaultImpulseResponse();
    REQUIRE (source.getCurrentIrFilePath().isEmpty());

    juce::MemoryBlock state;
    source.getStateInformation (state);

    NaveAudioProcessor restored;
    REQUIRE (restored.getCurrentIrFilePath().isNotEmpty()); // the startup cab
    restored.setStateInformation (state.getData(), static_cast<int> (state.getSize()));

    CHECK (restored.getCurrentIrFilePath().isEmpty());
}
