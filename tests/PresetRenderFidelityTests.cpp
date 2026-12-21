#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <iostream>
#include <thread>

// Do presets and saved sessions really restore the SOUND, not only the
// parameters? Renders audio instead of comparing state.
//  1. every factory preset: preset path vs getStateInformation/setStateInformation
//     round trip into a second fresh processor must null (< -90 dB residual);
//  2. a legacy state (no unityIrLevel property) renders at the old level, a
//     state saved by this build at the unity level (within +-1.5 dB of bypass);
//  3. the level of every factory preset vs the bypassed signal is reported
//     (printed with the [level-report] tag) and bounded.
namespace
{
    constexpr double sr = 48000.0;
    constexpr int blk = 512;

    struct StartupCabScope
    {
        StartupCabScope() { NaveAudioProcessor::setStartupCabEnabled (true); }
        ~StartupCabScope() { NaveAudioProcessor::setStartupCabEnabled (false); }
    };

    juce::AudioBuffer<float> makePink (int numSamples)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);
        buffer.clear();
        juce::Random random (4321);
        int tone = 0;

        for (double f = 100.0; f <= 5000.0; f *= std::pow (2.0, 1.0 / 6.0), ++tone)
        {
            const auto phase = random.nextDouble() * juce::MathConstants<double>::twoPi;
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < numSamples; ++i)
                    buffer.getWritePointer (c)[i] += 0.02f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * f * i / sr + phase));
        }
        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& b, int from)
    {
        double sum = 0.0; int n = 0;
        for (int c = 0; c < b.getNumChannels(); ++c)
            for (int i = from; i < b.getNumSamples(); ++i, ++n)
                sum += static_cast<double> (b.getSample (c, i)) * b.getSample (c, i);
        return std::sqrt (sum / juce::jmax (1, n));
    }

    void run (NaveAudioProcessor& p, juce::AudioBuffer<float>& b)
    {
        juce::MidiBuffer midi;
        for (int pos = 0; pos < b.getNumSamples(); pos += blk)
        {
            const auto n = juce::jmin (blk, b.getNumSamples() - pos);
            juce::AudioBuffer<float> block (b.getArrayOfWritePointers(), 2, pos, n);
            p.processBlock (block, midi);
        }
    }

    // Prepare, let background IR/morph loads finish, reset, then measure.
    juce::AudioBuffer<float> render (NaveAudioProcessor& p, const juce::AudioBuffer<float>& input)
    {
        p.setPlayConfigDetails (2, 2, sr, blk);
        p.prepareToPlay (sr, blk);

        juce::AudioBuffer<float> warm (2, 48000);
        warm.makeCopyOf (makePink (48000));
        run (p, warm);
        juce::Thread::sleep (400);
        run (p, warm);
        p.reset();

        juce::AudioBuffer<float> out;
        out.makeCopyOf (input);
        run (p, out);
        REQUIRE (TestHelpers::allSamplesFinite (out));
        return out;
    }

    juce::MemoryBlock stateOf (NaveAudioProcessor& p)
    {
        juce::MemoryBlock m;
        p.getStateInformation (m);
        return m;
    }

    double levelVsBypassDb (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out)
    {
        return juce::Decibels::gainToDecibels (rms (out, 24000) / rms (in, 24000));
    }

    const juce::File cacheDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("NaveFidelityBundledIrs");
}

TEST_CASE ("Every factory preset renders identically via the preset path and via a state round trip", "[preset][fidelity]")
{
    const StartupCabScope scope;
    const auto input = makePink (96000);

    NaveAudioProcessor lister;
    const auto presets = lister.presetManager.getAllPresets();
    int factoryCount = 0;

    for (const auto& entry : presets)
    {
        if (! entry.isFactory)
            continue;

        ++factoryCount;
        DYNAMIC_SECTION (entry.name)
        {
            NaveAudioProcessor viaPreset;
            viaPreset.setBundledIrCacheDirectoryForTests (cacheDir);
            REQUIRE (viaPreset.presetManager.loadPreset (entry.name));
            const auto a = render (viaPreset, input);

            const auto saved = stateOf (viaPreset);

            NaveAudioProcessor viaState;
            viaState.setBundledIrCacheDirectoryForTests (cacheDir);
            viaState.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
            const auto b = render (viaState, input);

            juce::AudioBuffer<float> residual;
            residual.makeCopyOf (a);
            for (int c = 0; c < 2; ++c)
                residual.addFrom (c, 0, b, c, 0, residual.getNumSamples(), -1.0f);

            const auto reference = rms (a, 24000);
            REQUIRE (reference > 0.0);
            const auto residualDb = juce::Decibels::gainToDecibels (rms (residual, 24000) / reference);
            CAPTURE (residualDb);
            CHECK (residualDb < -90.0);

            const auto level = levelVsBypassDb (input, a);
            std::cout << "[level-report] " << entry.name << ": " << level << " dB vs bypass\n";
        }
    }

    CHECK (factoryCount == 13);
}

TEST_CASE ("A legacy state keeps the old level, a state saved by this build gets the unity level", "[preset][fidelity][unity]")
{
    const StartupCabScope scope;
    const auto input = makePink (96000);

    NaveAudioProcessor fresh;
    const auto saved = stateOf (fresh);

    // The saved state carries the gate.
    auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), static_cast<int> (saved.getSize()));
    REQUIRE (xml != nullptr);
    CHECK (xml->hasAttribute (ParamIDs::unityIrLevelProperty));

    NaveAudioProcessor modern;
    modern.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    const auto modernLevel = levelVsBypassDb (input, render (modern, input));

    xml->removeAttribute (ParamIDs::unityIrLevelProperty);
    juce::MemoryBlock legacyState;
    juce::AudioProcessor::copyXmlToBinary (*xml, legacyState);

    NaveAudioProcessor legacy;
    legacy.setStateInformation (legacyState.getData(), static_cast<int> (legacyState.getSize()));
    const auto legacyLevel = levelVsBypassDb (input, render (legacy, input));

    std::cout << "[level-report] unity " << modernLevel << " dB, legacy " << legacyLevel << " dB\n";

    CHECK (std::abs (modernLevel) < 1.5);
    CHECK (std::abs (legacyLevel - modernLevel) > 2.0); // legacy is audibly different
}
