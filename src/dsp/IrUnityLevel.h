#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

// Unity, sample-rate-independent IR level (FIX2 of the Nave product review).
//
// juce::dsp::Convolution's Normalise::yes scales an IR to a fixed ENERGY
// (0.125 / sqrt(sum h^2)) AFTER resampling it to the host rate, which has two
// audible consequences: a cabinet loaded into a bare delta costs 9-13 dB, and
// the same IR plays at a level that grows with the session's sample rate
// (about 3 dB per octave of rate).
//
// This asks a different question of the IR: what does it do to a pink-weighted
// guitar signal? computeUnityGain() returns the factor that makes the mean
// power of |H(f)|^2, weighted by 1/f over 80 Hz - 6 kHz and integrated over
// frequency in Hz (not over samples), equal to 1. A unit impulse therefore
// returns 1, and the result does not depend on the rate the IR was stored at.
//
// The host-rate half of the story (an IR resampled to another rate keeps its
// per-sample amplitude, so its digital gain scales by newRate / irRate) is
// done by juce::dsp::Convolution with Normalise::no, and by MorphEngine's
// non-normalised branch.
namespace IrUnityLevel
{
    inline constexpr double bandLowHz = 80.0;
    inline constexpr double bandHighHz = 6000.0;

    // Longest part of the IR that is analysed. A cabinet's band energy is in its
    // first few hundred milliseconds; this bounds the transform for a 30 s IR.
    inline constexpr int maximumAnalysedSamples = 1 << 18;

    // Largest boost, and smallest cut, ever applied (matches IrLoudness's +40 dB cap).
    inline constexpr float maximumGain = 100.0f;
    inline constexpr float minimumGain = 0.001f;

    // 1.0 for an empty or silent IR, or one with no energy in the band.
    float computeUnityGain (const juce::AudioBuffer<float>& impulseResponse, double impulseResponseSampleRate);
}
