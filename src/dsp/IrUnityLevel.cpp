#include "IrUnityLevel.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace IrUnityLevel
{
    float computeUnityGain (const juce::AudioBuffer<float>& impulseResponse, double sampleRate)
    {
        const auto numChannels = impulseResponse.getNumChannels();
        const auto numSamples = juce::jmin (impulseResponse.getNumSamples(), maximumAnalysedSamples);

        if (numChannels <= 0 || numSamples <= 0 || ! (sampleRate > 0.0))
            return 1.0f;

        // 16384 points keep the bin spacing under 12 Hz at 192 kHz, fine enough
        // to resolve the band without caring how short the IR is.
        const auto fftSize = juce::nextPowerOfTwo (juce::jmax (numSamples, 16384));
        const auto fftOrder = juce::findHighestSetBit (fftSize);

        juce::dsp::FFT fft (fftOrder);
        std::vector<float> spectrum (static_cast<size_t> (fftSize) * 2, 0.0f);

        const auto binWidthHz = sampleRate / static_cast<double> (fftSize);
        const auto highHz = juce::jmin (bandHighHz, sampleRate * 0.45);

        double weightedPower = 0.0;
        double weightSum = 0.0;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            std::fill (spectrum.begin(), spectrum.end(), 0.0f);
            std::copy_n (impulseResponse.getReadPointer (channel), numSamples, spectrum.begin());

            // Magnitude spectrum of the real signal: bins 0 .. fftSize / 2.
            fft.performFrequencyOnlyForwardTransform (spectrum.data(), true);

            for (int bin = 1; bin < fftSize / 2; ++bin)
            {
                const auto frequencyHz = static_cast<double> (bin) * binWidthHz;

                if (frequencyHz < bandLowHz)
                    continue;

                if (frequencyHz > highHz)
                    break;

                const auto weight = 1.0 / frequencyHz;
                const auto magnitude = static_cast<double> (spectrum[static_cast<size_t> (bin)]);

                weightedPower += weight * magnitude * magnitude;
                weightSum += weight;
            }
        }

        if (! (weightSum > 0.0) || ! (weightedPower > 1.0e-20))
            return 1.0f;

        const auto gain = 1.0 / std::sqrt (weightedPower / weightSum);

        return static_cast<float> (juce::jlimit (static_cast<double> (minimumGain),
                                                 static_cast<double> (maximumGain),
                                                 gain));
    }
}
