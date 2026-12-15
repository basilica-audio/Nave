cmake_minimum_required(VERSION 3.24)

# Must be set before the first project() call to take effect.
# CI overrides CMAKE_OSX_ARCHITECTURES explicitly for release/universal builds;
# local builds are left at the native architecture.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment target" FORCE)

# JUCE's build tooling (juceaide) and some CMake find-modules it triggers
# (e.g. FindThreads) expect the C toolchain to be available; declaring it
# here at the top level avoids it being enabled implicitly deeper inside
# JUCE's CMake helpers, which has been observed to break Ninja's generate
# step (missing CMAKE_C_COMPILE_OBJECT rule variable).
project(Nave VERSION 0.5.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(cmake/CPM.cmake)

# CPMAddPackage automatically respects the CPM_SOURCE_CACHE environment
# variable if it is set, reusing a shared package cache across builds/checkouts.
if(DEFINED ENV{CPM_SOURCE_CACHE})
    message(STATUS "Nave: using CPM_SOURCE_CACHE at $ENV{CPM_SOURCE_CACHE}")
endif()

CPMAddPackage(
    NAME JUCE
    GITHUB_REPOSITORY juce-framework/JUCE
    GIT_TAG 8.0.18-security
    GIT_SHALLOW TRUE
)

# ==============================================================================
# Plugin target
# ==============================================================================

juce_add_plugin(Nave
    # The trading name, not the legal person. This is the string a host groups
    # plugins by - Logic's plugin manager, Cubase's vendor column, Reaper's FX
    # browser - and the suite ships under one brand. Display only: the VST3
    # class ID derives from PLUGIN_MANUFACTURER_CODE + PLUGIN_CODE alone (JUCE
    # 8.0.14, juce_VST3ModuleInfo.h, VST3Interface::jucePluginId) and the Audio
    # Unit identity triple stays (aufx, Nave's PLUGIN_CODE, Yvsv), so no
    # existing session is disturbed. See docs/branding.md.
    COMPANY_NAME "Basilica Audio"
    # DELIBERATELY NOT RENAMED to com.basilicaaudio.*, and not an oversight.
    # The bundle ID is how a host recognises this plugin across sessions, and
    # how every preset file ever written names it ("plugin" field). Changing it
    # makes every existing project treat this as a different plugin, for no
    # user-visible benefit - nothing a customer sees flows from it. Recorded in
    # basilica-audio/.github docs/adr/0001-suite-vendor-identity.md.
    BUNDLE_ID com.yvesvogl.nave
    PLUGIN_MANUFACTURER_CODE Yvsv
    PLUGIN_CODE Nave
    FORMATS AU VST3 Standalone
    PRODUCT_NAME "Nave"
    COMPANY_WEBSITE "https://basilica-audio.github.io/website/"
    # Names the legal person, not the trading name above, and stays that way:
    # Basilica Audio is how the suite is sold, Yves Vogl is who holds the
    # copyright. Aligning the two would make this notice less accurate.
    COMPANY_COPYRIGHT "Copyright (c) 2026 Yves Vogl"
    DESCRIPTION "Cabinet impulse-response loader with partitioned convolution"
    VST3_CATEGORIES Fx Filter
    COPY_PLUGIN_AFTER_BUILD TRUE
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    ICON_BIG "docs/assets/icon.png"
)

# ==============================================================================
# Embedded assets: M2 preset system factory presets (presets/factory/*.json)
# and the M2 i18n frame's German translation (resources/i18n/de.txt). See
# src/presets/PresetManager.h and src/presets/Localisation.h - both consume
# these purely via BinaryData:: symbols passed in from PluginProcessor.cpp/
# PluginEditor.cpp, never by including BinaryData.h themselves, so they stay
# portable to sibling plugins (see docs/preset-system-notes.md).
# ==============================================================================

juce_add_binary_data(NaveBinaryData SOURCES
    presets/factory/default.json
    presets/factory/tameTheFizz.json
    presets/factory/liveStage.json
    presets/factory/darkVintage.json
    presets/factory/pushedBackInTheRoom.json
    presets/factory/touchOfRoomMic.json
    presets/factory/evenBlend.json
    presets/factory/parallelCabBlendedDry.json
    presets/factory/micMorph.json
    presets/factory/bassPunch.json
    presets/factory/bassVintage.json
    presets/factory/bassHorn.json
    presets/factory/tightStack.json
    resources/i18n/de.txt
    # M3 photoreal GUI assets (resources/gui/, copied from the suite's
    # Blender pre-render pipeline at .scaffold/gui-assets/ - see each asset
    # family's README there for provenance/verification). The repo is
    # self-contained: these copies are the ones the plugin ships with. No
    # toggle filmstrip or VU-meter assets: Nave's layout-manifest.json has
    # zero toggle params and no meter bays (see PluginEditorLayout.h).
    resources/gui/knob_brass_strip_160px_128f.png
    resources/gui/knob_brass_strip_320px_128f.png
    resources/gui/faceplate_nave_900x600.png
    resources/gui/faceplate_nave_1800x1200.png
    # Wave-3 compositional GUI (campaign 2026-08, supersedes the filmstrip
    # faceplate assets above, which stay embedded per the suite's
    # "superseded, not deleted" convention):
    #   - plate_nave.png: the accepted EMPTY family plate render
    #     (.scaffold/gui-assets/rollout-2026-07/nave/out/plate-01.png - see
    #     out/VERDICT.md).
    #   - sprite_knob_brass.png + sprite_ir_slot_{a,b}.png: extracted
    #     control sprites from .scaffold/gui-assets/sprite-library/ (see its
    #     provenance.md for source render + crop rect per sprite),
    #     backing-blended via blend_sprite_backing.py so their basalt
    #     patches cross-fade into the local plate ground (no visible
    #     rectangular patches). The D1 cartridge slots (DECISIONS.md D1)
    #     bake the empty slot + load button only; the loaded IR's name is
    #     live JUCE text (gui/IrCartridgeSlot.h).
    #   - layout_manifest.json: the compositional layout manifest, the
    #     single source of truth for control positions (see
    #     src/gui/LayoutManifest.h).
    resources/gui/plate_nave.png
    resources/gui/sprite_knob_brass.png
    resources/gui/sprite_ir_slot_a.png
    resources/gui/sprite_ir_slot_b.png
    resources/gui/layout_manifest.json
    # Suite typography: EB Garamond (OFL, resources/fonts/OFL-EBGaramond.txt)
    # - the engraved control lettering + the IR-name window text are drawn
    # live (text is never baked into the renders).
    resources/fonts/EBGaramond-Regular.ttf
    resources/fonts/EBGaramond-SemiBold.ttf
    # Brand icon (already the plugin's ICON_BIG; embedded here additionally
    # so the editor can draw it in the faceplate's header roundel).
    docs/assets/icon-256.png
    # The bundled factory IR library (issue #33). The IR browser is a
    # directory scanner (src/ir/IrLibrary.h), so a library that exists only
    # inside the release archive is one the plugin cannot see until the user
    # has found and copied it by hand. Embedding it lets the browser's
    # "Install Library" button write it into IrLibrary::defaultDirectory() on
    # request - see src/ir/FactoryIrLibrary.h, and nave::factoryIrAssets() in
    # PluginEditor.cpp for the BinaryData:: symbols these produce.
    #
    # The audio is nine mono 24-bit WAVs, ~96 KiB in total; all nine are
    # GENERATED by tools/ir-synth/cabsynth.py rather than recorded, which is
    # what clears #33's licensing bar. LICENSES.md, CC0-1.0.txt and
    # manifest.json are embedded alongside them so an installed copy carries
    # its own provenance rather than pointing back at this repository.
    resources/irs/modelled_4x12_ceramic_cone.wav
    resources/irs/modelled_4x12_ceramic_edge.wav
    resources/irs/modelled_4x12_ceramic_room.wav
    resources/irs/modelled_2x12_alnico_cone.wav
    resources/irs/modelled_1x12_combo_cone.wav
    resources/irs/modelled_8x10_cone.wav
    resources/irs/modelled_8x10_edge.wav
    resources/irs/modelled_1x15_vintage.wav
    resources/irs/modelled_4x10_horn.wav
    resources/irs/LICENSES.md
    resources/irs/CC0-1.0.txt
    resources/irs/manifest.json
)

# ==============================================================================
# SharedCode: an INTERFACE target carrying the plugin's sources, definitions,
# and library links so that both the plugin targets (AU/VST3/Standalone) and
# the Tests executable compile the exact same code (Pamplejuce pattern, see
# https://github.com/sudara/pamplejuce), avoiding ODR violations between them.
# ==============================================================================

add_library(SharedCode INTERFACE)

target_compile_features(SharedCode INTERFACE cxx_std_20)

file(GLOB_RECURSE NaveSources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

target_sources(SharedCode INTERFACE ${NaveSources})

target_include_directories(SharedCode INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_compile_definitions(SharedCode INTERFACE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    # AGPLv3 usage permits disabling the splash screen.
    JUCE_DISPLAY_SPLASH_SCREEN=0
    # Issue #54 (fleet audit classes 2/2b; the mechanism and measurements are
    # basilica-audio/Crypta#99's): juce::dsp's per-call denormal guard makes
    # the render depend on the host's buffer size on Intel, and it is
    # redundant here.
    #
    # util::snapToZero() (JUCE 8.0.14, juce_dsp/juce_dsp.h) zeroes a filter's
    # internal state at the END of every process() call once its magnitude
    # falls below 1e-8. In Nave it is called once per call by every
    # juce::dsp::IIR::Filter instance - the LoCut/HiCut cut chains (three
    # ProcessorDuplicators each: the 12 dB/oct section and both 24 dB/oct
    # cascade sections) and the two Distance shelving filters. The snap
    # events therefore land on the host's block boundaries: move the
    # boundaries and the state trajectory, and so the output, changes.
    # JUCE_SNAP_TO_ZERO is `#if JUCE_INTEL`
    # (juce_audio_basics/buffers/juce_FloatVectorOperations.h), so this was
    # an Intel-only property - an offline bounce at one buffer size need not
    # match realtime monitoring at another on an Intel machine, while an
    # Apple Silicon build of the same source is unaffected. Crypta#99
    # measured the effect at -75.9 dB / 1.3e-03 peak worst case for its
    # filter set, agreeing to 0.2 dB between MSVC and Apple clang x86_64,
    # which ruled out codegen.
    #
    # Denormal protection is NOT removed by switching the guard off - it
    # moves from state-zeroing at call boundaries to the FPU, which is both
    # stronger and free. NaveAudioProcessor::processBlock() opens with
    # juce::ScopedNoDenormals, which sets MXCSR FTZ|DAZ (mask 0x8040) on
    # Intel and FPCR FZ on ARM for the whole callback and restores the
    # host's own mode on the way out, so every arithmetic result is flushed
    # rather than only the filter state juce::dsp happens to snap. No DSP in
    # this plugin runs outside that scope: processBlockBypassed() is JUCE's
    # default, which performs no arithmetic. The outcome is pinned by
    # tests/RobustnessTests.cpp's decaying-tail gate ("nothing denormal
    # survives a decay to silence"), which was written and falsified BEFORE
    # this flag was flipped - Miserere's engines turned out to depend on the
    # library snap for their exact-zero rest (basilica-audio/Miserere#46),
    # and that is the failure mode the ordering guards against.
    # src/PluginProcessor.cpp carries the preprocessor interlock tying this
    # flag to ScopedNoDenormals being functional, so it cannot be set on a
    # target where that class compiles to nothing.
    JUCE_DSP_ENABLE_SNAP_TO_ZERO=0
)

# Add any extra juce:: modules a specific plugin needs (e.g. juce_audio_formats
# for reading impulse-response files) to this list.
target_link_libraries(SharedCode INTERFACE
    juce::juce_audio_formats
    juce::juce_audio_utils
    # juce::SHA256, for the preset -> IR content-hash reference (issue #42,
    # src/presets/IrReference.h). juce_cryptography depends only on juce_core
    # and links nothing external, so this adds no third-party surface - and a
    # hand-rolled SHA-256 to avoid the module would be a worse trade.
    juce::juce_cryptography
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags
    NaveBinaryData
)

target_link_libraries(Nave PRIVATE SharedCode)

# ==============================================================================
# Tests
# ==============================================================================

enable_testing()
set(CTEST_OUTPUT_ON_FAILURE ON)

CPMAddPackage(
    NAME Catch2
    GITHUB_REPOSITORY catchorg/Catch2
    GIT_TAG v3.16.1
)

file(GLOB_RECURSE NaveTestSources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.h")

add_executable(Tests ${NaveTestSources})

target_compile_features(Tests PRIVATE cxx_std_20)

target_link_libraries(Tests PRIVATE SharedCode Catch2::Catch2)

# Copy over the plugin target's compile definitions (JucePlugin_* macros etc.)
# so plugin code compiles identically when built as part of the Tests binary.
target_compile_definitions(Tests PRIVATE
    $<TARGET_PROPERTY:Nave,COMPILE_DEFINITIONS>
    JUCE_MODAL_LOOPS_PERMITTED=1
    # Absolute path to docs/, so tests/gui/EditorSnapshotTests.cpp can write
    # the committed docs/gui-preview.png directly rather than a copy step.
    NAVE_DOCS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/docs"
    # The bundled factory IR library (issue #33) is shipped as files installed
    # into the user's IR library folder, not as BinaryData, because the browser
    # is a directory scanner - so tests/FactoryIrLibraryTests.cpp reads the
    # assets from the source tree, the same bytes the release archive stages.
    NAVE_IR_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/resources/irs"
    # Absolute path to src/, so tests/I18nCoverageTests.cpp (issue #49) can
    # extract the TRANS() string table from the same sources this binary was
    # compiled from and hold resources/i18n/de.txt (read back from its
    # embedded BinaryData bytes - the shipped copy, not the intent) to full
    # coverage of it.
    NAVE_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src"
)

set_target_properties(Tests PROPERTIES XCODE_GENERATE_SCHEME ON)

include(${Catch2_SOURCE_DIR}/extras/Catch.cmake)

if(CMAKE_GENERATOR STREQUAL "Xcode")
    set(NaveDiscoveryMode PRE_TEST)
else()
    set(NaveDiscoveryMode POST_BUILD)
endif()

catch_discover_tests(Tests DISCOVERY_MODE ${NaveDiscoveryMode})
