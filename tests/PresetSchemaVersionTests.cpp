#include "PluginProcessor.h"
#include "params/ParameterIds.h"
#include "presets/PresetManager.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <utility>

// Issue #79: user presets were saved without a "stateVersion", so recalling one
// ran the pre-v0.3.0 migration and reset IR Align to Legacy.
namespace
{
    struct ScratchPresets
    {
        ScratchPresets()
            : directory (juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("nave-schema-" + juce::Uuid().toString()))
        {
            directory.createDirectory();
        }

        ~ScratchPresets() { directory.deleteRecursively(); }

        basilica::presets::PresetManagerConfig config() const
        {
            basilica::presets::PresetManagerConfig result;
            result.pluginId = "com.yvesvogl.nave";
            result.pluginName = "Nave";
            result.manufacturerName = "Basilica Audio";
            result.pluginVersion = "0.5.0";
            result.userPresetsDirectoryOverrideForTests = directory;
            return result;
        }

        juce::File directory;
    };

    float alignModeOf (NaveAudioProcessor& processor)
    {
        auto* parameter = processor.apvts.getParameter (ParamIDs::alignMode);
        return parameter->convertFrom0to1 (parameter->getValue());
    }

    void setAlignMode (NaveAudioProcessor& processor, float index)
    {
        auto* parameter = processor.apvts.getParameter (ParamIDs::alignMode);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (index));
    }
}

TEST_CASE ("A saved user preset keeps IR Align", "[presets][migration]")
{
    ScratchPresets scratch;
    NaveAudioProcessor processor;
    basilica::presets::PresetManager manager (processor.apvts, scratch.config(), {});
    processor.installPresetIrCallbacks (manager);

    setAlignMode (processor, 1.0f);
    REQUIRE (manager.saveUserPreset ("Precise", "Guitar"));
    setAlignMode (processor, 0.0f);
    REQUIRE (manager.loadPreset ("Precise"));

    CHECK (alignModeOf (processor) == 1.0f);
}

TEST_CASE ("A preset without a schema version migrates by the build that wrote it", "[presets][migration]")
{
    const auto [pluginVersion, expected] = GENERATE (std::pair { "0.2.0", 0.0f },
                                                     std::pair { "0.3.0", 1.0f },
                                                     std::pair { "0.5.0", 1.0f },
                                                     std::pair { "1.0.0", 1.0f });
    CAPTURE (pluginVersion);

    ScratchPresets scratch;
    const auto text = juce::String (R"({ "format": "basilica-preset-1", "plugin": "com.yvesvogl.nave",
                                         "pluginVersion": ")")
                      + pluginVersion
                      + R"(", "name": "Old", "category": "Guitar", "parameters": { "alignMode": 1.0 } })";
    REQUIRE (scratch.directory.getChildFile ("Old.basilicapreset").replaceWithText (text));

    NaveAudioProcessor processor;
    basilica::presets::PresetManager manager (processor.apvts, scratch.config(), {});
    processor.installPresetIrCallbacks (manager);
    REQUIRE (manager.loadPreset ("Old"));

    CHECK (alignModeOf (processor) == expected);
}
