#include "PluginProcessor.h"
#include "params/ParameterIds.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <limits>
#include <thread>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;

    void setParameter (NaveAudioProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    juce::AudioBuffer<float> processSine (NaveAudioProcessor& processor, int numSamples, int startSample = 0)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);
        TestHelpers::fillWithSine (buffer, sampleRate, 440.0, 0.5f, startSample);
        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);
        return buffer;
    }
}

TEST_CASE ("Non-finite or overflowing input does not latch the plugin", "[robustness][nan]")
{
    NaveAudioProcessor processor;
    // Engage the recursive filters, which hold a NaN for ever once they see one.
    setParameter (processor, ParamIDs::loCut, 120.0f);
    setParameter (processor, ParamIDs::hiCut, 6000.0f);
    processor.prepareToPlay (sampleRate, blockSize);
    processSine (processor, blockSize);

    juce::AudioBuffer<float> poison (2, blockSize);
    juce::MidiBuffer midi;

    for (const auto value : { std::numeric_limits<float>::quiet_NaN(),
                              std::numeric_limits<float>::infinity(),
                              std::numeric_limits<float>::max() })
    {
        TestHelpers::fillWithSine (poison, sampleRate, 440.0, 0.5f);
        poison.setSample (0, 10, value);
        poison.setSample (1, 11, -value);
        processor.processBlock (poison, midi);
        CHECK (TestHelpers::allSamplesFinite (poison));

        // Deliberately no reset().
        juce::AudioBuffer<float> after;

        for (int block = 0; block < 20; ++block)
            after = processSine (processor, blockSize, block * blockSize);

        CHECK (TestHelpers::allSamplesFinite (after));
        CHECK (TestHelpers::rms (after) > 0.05);
        CHECK (TestHelpers::peakAbsolute (after) < 2.0f);
    }
}

TEST_CASE ("A block larger than announced renders like the same audio in small blocks", "[robustness][blocksize]")
{
    constexpr int total = blockSize * 16;

    const auto render = [] (int chunk)
    {
        NaveAudioProcessor processor;
        setParameter (processor, ParamIDs::mix, 50.0f);
        setParameter (processor, ParamIDs::irBlend, 50.0f);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> output (2, total);

        for (int start = 0; start < total; start += chunk)
        {
            const auto block = processSine (processor, chunk, start);

            for (int channel = 0; channel < 2; ++channel)
                output.copyFrom (channel, start, block, channel, 0, chunk);
        }

        return output;
    };

    const auto reference = render (blockSize);
    const auto oversize = render (total);

    float worst = 0.0f;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < total; ++i)
            worst = juce::jmax (worst, std::abs (reference.getSample (channel, i) - oversize.getSample (channel, i)));

    CHECK (worst < 1.0e-4f);
}

TEST_CASE ("Bypass keeps both channels in mono-in/stereo-out", "[robustness][bypass]")
{
    NaveAudioProcessor processor;

    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (juce::AudioChannelSet::mono());
    layout.outputBuses.add (juce::AudioChannelSet::stereo());
    REQUIRE (processor.setBusesLayout (layout));
    processor.prepareToPlay (sampleRate, blockSize);

    juce::AudioBuffer<float> buffer (2, blockSize);
    TestHelpers::fillWithSine (buffer, sampleRate, 440.0, 0.5f);
    buffer.clear (1, 0, blockSize);
    juce::MidiBuffer midi;
    processor.processBlockBypassed (buffer, midi);

    for (int i = 0; i < blockSize; ++i)
        REQUIRE (buffer.getSample (1, i) == buffer.getSample (0, i));

    CHECK (buffer.getMagnitude (1, 0, blockSize) > 0.4f);
}

TEST_CASE ("Saving state while another thread loads IRs yields whole IRs", "[robustness][state][threading]")
{
    const auto irFile = juce::File::createTempFile (".wav");
    juce::AudioBuffer<float> ir (2, 4096);
    TestHelpers::fillWithSine (ir, sampleRate, 200.0, 0.5f);
    REQUIRE (TestHelpers::writeWavFile (irFile, ir, sampleRate));

    NaveAudioProcessor processor;
    processor.prepareToPlay (sampleRate, blockSize);

    std::atomic<bool> stop { false };

    // A crash and use-after-free trip-wire for the host's save thread.
    std::thread saver ([&]
    {
        while (! stop.load())
        {
            juce::MemoryBlock state;
            processor.getStateInformation (state);
        }
    });

    for (int i = 0; i < 100; ++i)
    {
        processor.loadImpulseResponseFromFile (irFile);
        processor.loadDefaultImpulseResponse();
    }

    REQUIRE (processor.loadImpulseResponseFromFile (irFile));
    stop = true;
    saver.join();

    juce::MemoryBlock state;
    processor.getStateInformation (state);

    NaveAudioProcessor restored;
    restored.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    CHECK (restored.getLoadedImpulseResponse (0).getNumSamples() == ir.getNumSamples());

    irFile.deleteFile();
}
