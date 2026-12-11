#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

// The one place untrusted impulse-response audio is validated: user files here,
// and the blob embedded in plugin state (src/state/IrStateSerialization.cpp),
// which shares these limits.
//
// A file header is only a claim. juce::WavAudioFormat takes lengthInSamples
// from the declared size of the data chunk, not from the file's real size, so
// the declared length is checked BEFORE anything is allocated from it.
namespace IrLimits
{
    // Longest file accepted. Cabinet IRs are well under one second; this leaves
    // room for long room and hall responses.
    inline constexpr double maximumFileSeconds = 30.0;

    inline constexpr double minimumSampleRate = 8000.0;
    inline constexpr double maximumSampleRate = 384000.0;

    // The engine is stereo at most. Extra channels in a file are ignored.
    inline constexpr int maximumChannels = 2;

    // False for NaN as well as for values outside the range.
    inline bool isSupportedSampleRate (double sampleRate) noexcept
    {
        return sampleRate >= minimumSampleRate && sampleRate <= maximumSampleRate;
    }

    // True if no sample is NaN or infinite. One non-finite tap would turn the
    // convolver's output non-finite for as long as the IR stays loaded.
    bool allSamplesAreFinite (const juce::AudioBuffer<float>& buffer) noexcept;
}

namespace IrFileLoader
{
    // Decodes an impulse-response file into `destinationBuffer` (1 or 2
    // channels). Returns false, leaving the outputs untouched, if the file is
    // missing, unreadable, empty, over the limits above, or contains
    // non-finite samples. Blocking file I/O: never call from the audio thread.
    bool read (const juce::File& file,
               juce::AudioBuffer<float>& destinationBuffer,
               double& destinationSampleRate);
}
