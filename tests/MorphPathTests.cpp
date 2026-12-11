#include "dsp/CabConvolutionEngine.h"
#include "dsp/MorphEngine.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <random>
#include <thread>

// The Morph path as the engine drives it (issues #68, #69, #70, NAVE-08). The
// MorphEngine unit tests call setBlend() themselves, which is how a missing
// production caller went unnoticed.
namespace
{
    constexpr int blockSize = 512;
    using BlendMode = CabConvolutionEngine::BlendMode;

    // A damped sine: one resonance at `frequencyHz`, captured at `sampleRate`.
    juce::AudioBuffer<float> makeResonance (double frequencyHz, double sampleRate)
    {
        juce::AudioBuffer<float> ir (1, static_cast<int> (0.03 * sampleRate));

        for (int i = 0; i < ir.getNumSamples(); ++i)
        {
            const auto t = static_cast<double> (i) / sampleRate;
            ir.setSample (0, i, static_cast<float> (std::exp (-t / 0.003)
                                                     * std::sin (juce::MathConstants<double>::twoPi * frequencyHz * t)));
        }

        return ir;
    }

    juce::AudioBuffer<float> makeNoiseTail (double sampleRate)
    {
        std::mt19937 random (11);
        std::uniform_real_distribution<float> distribution (-1.0f, 1.0f);
        juce::AudioBuffer<float> ir (1, static_cast<int> (0.5 * sampleRate));

        for (int i = 0; i < ir.getNumSamples(); ++i)
            ir.setSample (0, i, distribution (random)
                                    * std::exp (-3.0f * static_cast<float> (i) / static_cast<float> (ir.getNumSamples())));

        return ir;
    }

    // Processes `numBlocks` of silence or of a loud sine and returns the output.
    juce::AudioBuffer<float> run (CabConvolutionEngine& engine, int numBlocks, float amplitude)
    {
        juce::AudioBuffer<float> output (2, numBlocks * blockSize);
        juce::AudioBuffer<float> buffer (2, blockSize);

        for (int block = 0; block < numBlocks; ++block)
        {
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < blockSize; ++i)
                    buffer.setSample (channel, i, amplitude * std::sin (0.05f * static_cast<float> (block * blockSize + i)));

            juce::dsp::AudioBlock<float> audioBlock (buffer);
            engine.process (audioBlock);

            for (int channel = 0; channel < 2; ++channel)
                output.copyFrom (channel, block * blockSize, buffer, channel, 0, blockSize);
        }

        return output;
    }

    // Silent blocks with real time between them, so the worker can publish and
    // the audio side can adopt and finish its crossfades.
    void settle (CabConvolutionEngine& engine)
    {
        for (int i = 0; i < 250; ++i)
        {
            run (engine, 1, 0.0f);
            std::this_thread::sleep_for (std::chrono::milliseconds (3));
        }
    }

    juce::AudioBuffer<float> impulseResponseOf (CabConvolutionEngine& engine)
    {
        constexpr int numBlocks = 16;
        juce::AudioBuffer<float> output (2, numBlocks * blockSize);
        output.clear();
        output.setSample (0, 0, 1.0f);
        output.setSample (1, 0, 1.0f);

        for (int block = 0; block < numBlocks; ++block)
        {
            auto audioBlock = juce::dsp::AudioBlock<float> (output)
                                  .getSubBlock (static_cast<size_t> (block * blockSize), blockSize);
            engine.process (audioBlock);
        }

        return output;
    }

    double magnitudeAt (const juce::AudioBuffer<float>& signal, double frequencyHz, double sampleRate)
    {
        std::complex<double> sum;
        const auto step = -juce::MathConstants<double>::twoPi * frequencyHz / sampleRate;

        for (int i = 0; i < signal.getNumSamples(); ++i)
            sum += static_cast<double> (signal.getSample (0, i)) * std::polar (1.0, step * i);

        return std::abs (sum);
    }

    double peakFrequency (const juce::AudioBuffer<float>& signal, double sampleRate)
    {
        double best = 0.0, bestMagnitude = -1.0;

        for (double frequency = 200.0; frequency <= 4000.0; frequency += 10.0)
            if (const auto magnitude = magnitudeAt (signal, frequency, sampleRate); magnitude > bestMagnitude)
            {
                best = frequency;
                bestMagnitude = magnitude;
            }

        return best;
    }

    juce::dsp::ProcessSpec specFor (double sampleRate)
    {
        return { sampleRate, static_cast<juce::uint32> (blockSize), 2 };
    }
}

TEST_CASE ("The Blend control moves the Morph path", "[dsp][morph]")
{
    constexpr double sampleRate = 48000.0;

    CabConvolutionEngine engine;
    engine.setBlendMode (BlendMode::Morph);
    engine.prepare (specFor (sampleRate));
    engine.setImpulseResponse (makeResonance (300.0, sampleRate), sampleRate);
    engine.setImpulseResponseB (makeResonance (3000.0, sampleRate), sampleRate);

    engine.setBlendProportion (0.0f);
    settle (engine);
    const auto atA = impulseResponseOf (engine);

    CHECK (magnitudeAt (atA, 300.0, sampleRate) > 4.0 * magnitudeAt (atA, 3000.0, sampleRate));

    settle (engine);
    engine.setBlendProportion (1.0f);
    settle (engine);
    const auto atB = impulseResponseOf (engine);

    CHECK (magnitudeAt (atB, 3000.0, sampleRate) > 4.0 * magnitudeAt (atB, 300.0, sampleRate));
}

TEST_CASE ("IR B Trim and IR B Delay act on the Morph path", "[dsp][morph]")
{
    constexpr double sampleRate = 48000.0;

    const auto render = [&] (float blend, float trimDb, float delayMs)
    {
        CabConvolutionEngine engine;
        engine.setBlendMode (BlendMode::Morph);
        engine.setBlendProportion (blend);
        engine.setIrBTrimDb (trimDb);
        engine.setIrBDelayMs (delayMs);
        engine.prepare (specFor (sampleRate));
        engine.setImpulseResponse (makeResonance (1000.0, sampleRate), sampleRate);
        engine.setImpulseResponseB (makeResonance (1000.0, sampleRate), sampleRate);
        settle (engine);
        return impulseResponseOf (engine);
    };

    const auto peakPosition = [] (const juce::AudioBuffer<float>& signal)
    {
        const auto* data = signal.getReadPointer (0);
        return static_cast<int> (std::max_element (data, data + signal.getNumSamples(),
                                                   [] (float a, float b) { return std::abs (a) < std::abs (b); })
                                 - data);
    };

    const auto levelDb = [&] (const juce::AudioBuffer<float>& signal)
    {
        return juce::Decibels::gainToDecibels (magnitudeAt (signal, 1000.0, sampleRate));
    };

    // blend, then the share of a 2 ms offset (96 samples) that reaches the
    // output: +2 ms delays B, -2 ms delays A.
    const auto flat = render (1.0f, 0.0f, 0.0f);
    CHECK (std::abs (levelDb (render (1.0f, 12.0f, 0.0f)) - levelDb (flat) - 12.0) < 0.5);
    CHECK (std::abs (levelDb (render (0.5f, 12.0f, 0.0f)) - levelDb (render (0.5f, 0.0f, 0.0f)) - 6.0) < 0.5);
    CHECK (std::abs (peakPosition (render (1.0f, 0.0f, 2.0f)) - peakPosition (flat) - 96) <= 1);
    CHECK (std::abs (peakPosition (render (1.0f, 0.0f, -2.0f)) - peakPosition (flat)) <= 1);
    CHECK (std::abs (peakPosition (render (0.0f, 0.0f, -2.0f)) - peakPosition (render (0.0f, 0.0f, 0.0f)) - 96) <= 1);
}

TEST_CASE ("Morph and Crossfade play an IR at its own pitch and at the same level", "[dsp][morph][resampling]")
{
    constexpr double irRate = 48000.0;
    const auto hostRate = GENERATE (44100.0, 96000.0);
    const auto gainMode = GENERATE (CabConvolutionEngine::GainMode::Energy, CabConvolutionEngine::GainMode::Loudness);
    CAPTURE (hostRate, static_cast<int> (gainMode));

    const auto render = [&] (BlendMode mode)
    {
        CabConvolutionEngine engine;
        engine.setGainMode (gainMode);
        engine.setBlendMode (mode);
        // Loaded before prepare(), as a restored session does.
        engine.setImpulseResponse (makeResonance (1000.0, irRate), irRate);
        engine.prepare (specFor (hostRate));
        settle (engine);
        return impulseResponseOf (engine);
    };

    const auto morph = render (BlendMode::Morph);
    const auto crossfade = render (BlendMode::Crossfade);

    CHECK (std::abs (peakFrequency (morph, hostRate) - 1000.0) <= 30.0);
    CHECK (std::abs (peakFrequency (crossfade, hostRate) - 1000.0) <= 30.0);

    const auto levelDifferenceDb = juce::Decibels::gainToDecibels (magnitudeAt (morph, 1000.0, hostRate)
                                                                    / magnitudeAt (crossfade, 1000.0, hostRate));
    CHECK (std::abs (levelDifferenceDb) < 1.0);
}

TEST_CASE ("Switching Blend Mode does not replay a frozen tail", "[dsp][morph]")
{
    constexpr double sampleRate = 48000.0;
    const auto first = GENERATE (BlendMode::Crossfade, BlendMode::Morph);
    const auto second = first == BlendMode::Morph ? BlendMode::Crossfade : BlendMode::Morph;
    CAPTURE (static_cast<int> (first));

    CabConvolutionEngine engine;
    engine.setBlendMode (first);
    engine.setImpulseResponse (makeNoiseTail (sampleRate), sampleRate);
    engine.prepare (specFor (sampleRate));
    settle (engine);

    // Switch away while loud, so the engine being left holds a loud history.
    run (engine, 60, 0.5f);
    engine.setBlendMode (second);
    run (engine, 20, 0.5f);
    settle (engine);
    run (engine, 100, 0.0f);

    engine.setBlendMode (first);
    const auto output = run (engine, 10, 0.0f);

    CHECK (juce::Decibels::gainToDecibels (output.getMagnitude (0, output.getNumSamples()), -200.0f) < -90.0f);
}

TEST_CASE ("Re-preparing while the morph worker is busy is safe", "[dsp][morph][threading]")
{
    // A crash trip-wire rather than a deterministic reproduction: the race is a
    // few milliseconds wide.
    MorphEngine morph;
    morph.prepare (specFor (48000.0));
    morph.setImpulseResponse (0, makeNoiseTail (48000.0), 48000.0);
    morph.setImpulseResponse (1, makeResonance (700.0, 48000.0), 48000.0);

    std::atomic<bool> stop { false };

    std::thread mover ([&]
    {
        for (int i = 0; ! stop.load(); ++i)
        {
            morph.setBlend (static_cast<float> (i % 100) * 0.01f);
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
    });

    constexpr double rates[] = { 44100.0, 96000.0, 192000.0 };

    for (int i = 0; i < 90; ++i)
    {
        morph.prepare ({ rates[i % 3], static_cast<juce::uint32> (i % 2 == 0 ? 32 : 1024), 2 });
        std::this_thread::sleep_for (std::chrono::milliseconds (i % 7));
    }

    stop = true;
    mover.join();

    juce::AudioBuffer<float> buffer (2, 1024);
    buffer.clear();
    buffer.setSample (0, 0, 1.0f);
    juce::dsp::AudioBlock<float> block (buffer);
    morph.process (block);

    CHECK (std::isfinite (buffer.getMagnitude (0, buffer.getNumSamples())));
}
