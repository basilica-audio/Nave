#include "PluginProcessor.h"

#include <catch2/catch_test_macros.hpp>

#include <utility>
#include <vector>

// AU parameter order pin (basilica-audio/.github#14, basilica-audio/Nave#78).
//
// JUCE sorts the AUv2 parameter list by (versionHint, hash of the ID), and
// Logic Pro / GarageBand address parameters by that index. Adding a parameter
// with the same hint as the others moves the index of existing ones.
//
// Rules:
//   * Parameters in the latest released tag keep hint 1, forever.
//   * A parameter added later gets hint = major * 10000 + minor * 100 + patch
//     of the release that first ships it (v0.6.0 -> 600). Once released, its
//     hint never changes.
//   * A shipped parameter is never removed.
//
// A parameter added, removed or re-hinted without editing this table fails the
// test, which forces that decision to be made on purpose.
namespace
{
    // In declaration order. Hint 1 = shipped in v0.5.0 or earlier.
    const std::vector<std::pair<const char*, int>> expectedParameters {
        { "loCut", 1 },
        { "hiCut", 1 },
        { "irBlend", 1 },
        { "micDistance", 1 },
        { "mix", 1 },
        { "level", 1 },
        { "blendMode", 1 },
        { "alignMode", 1 },
        { "irBTrim", 1 },
        { "irBPolarity", 1 },
        { "irBDelay", 1 },
        { "irGainMode", 1 },
        { "irAMinPhase", 1 },
        { "irBMinPhase", 1 },
        { "distanceAir", 1 },
        { "loCutSlope", 1 },
        { "hiCutSlope", 1 },
    };
}

TEST_CASE ("AU parameter order: every parameter's ID and version hint is pinned", "[parameters][au-order]")
{
    NaveAudioProcessor processor;
    const auto& params = processor.getParameters();

    REQUIRE (params.size() == (int) expectedParameters.size());

    for (int i = 0; i < params.size(); ++i)
    {
        INFO ("parameter index " << i);
        auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (params[i]);
        REQUIRE (withId != nullptr);

        CHECK (withId->paramID.toStdString() == expectedParameters[(size_t) i].first);
        CHECK (withId->getVersionHint() == expectedParameters[(size_t) i].second);
    }
}
