#include "PluginProcessor.h"
#include "ir/IrFileLoader.h"
#include "PluginEditor.h"
#include "ir/IrLibrary.h"
#include "params/ParameterIds.h"
#include "params/ParameterLayout.h"
#include "presets/IrReference.h"
#include "state/IrStateSerialization.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_cryptography/juce_cryptography.h>

#include <map>

#include <BinaryData.h>

#include <limits>

// Issue #54: the interlock behind CMakeLists.txt's JUCE_DSP_ENABLE_SNAP_TO_ZERO=0.
//
// Switching juce::dsp's per-call snap-to-zero guard off is what makes this
// plugin's render independent of the host's block size on Intel (see the
// comment on the flag in CMakeLists.txt for the mechanism). What makes it
// SAFE is that denormal protection does not go away with it: processBlock()
// below opens with juce::ScopedNoDenormals, which sets the CPU's
// flush-to-zero / denormals-are-zero modes for the whole callback and
// restores the host's own mode on the way out.
//
// That is only true where ScopedNoDenormals actually does something. JUCE
// 8.0.14 implements it under
// `JUCE_USE_SSE_INTRINSICS || (JUCE_USE_ARM_NEON || (JUCE_64BIT && JUCE_ARM))`
// (juce_audio_basics/buffers/juce_FloatVectorOperations.cpp) and compiles it
// to an empty class otherwise. On any target where that condition is false,
// turning the guard off would trade a block-size-dependence bug for a
// denormal CPU-spike bug - so it fails the build here instead, with this
// comment attached, rather than shipping silently unprotected.
//
// The condition holds for every target this plugin ships to: JUCE_INTEL
// implies JUCE_USE_SSE_INTRINSICS (juce_audio_basics.h defines it to 1 and
// only #undefs it when ! JUCE_INTEL), and snap-to-zero is itself
// `#if JUCE_INTEL`, so a target that would have snapped is by construction a
// target where FTZ|DAZ is available.
//
// A preprocessor check rather than a static_assert: JUCE spells these as
// "defined to 1 or not defined at all", which #if evaluates and a C++
// constant expression cannot.
#if ! JUCE_DSP_ENABLE_SNAP_TO_ZERO
 #if ! (JUCE_USE_SSE_INTRINSICS || JUCE_USE_ARM_NEON || (JUCE_64BIT && JUCE_ARM))
  #error "JUCE_DSP_ENABLE_SNAP_TO_ZERO is off (see CMakeLists.txt / issue #54), but juce::ScopedNoDenormals compiles to nothing on this target, which would leave the DSP with no denormal protection at all. Either restore the guard for this target or provide hardware flush-to-zero another way."
 #endif
#endif

namespace
{
    // The small, Nave-specific config surface PresetManager needs (see
    // src/presets/PresetManager.h's class docs) - everything else about the
    // preset system is fully generic and portable to sibling plugins (see
    // docs/preset-system-notes.md).
    basilica::presets::PresetManagerConfig makePresetManagerConfig()
    {
        // JucePlugin_CFBundleIdentifier expands to a raw (unquoted) token
        // sequence, not a string literal - JUCE_STRINGIFY() is the
        // documented way to turn it into one (see JUCE's own
        // juce_CoreMidi_mac.mm for the same pattern). This is always
        // "com.yvesvogl.nave" here (BUNDLE_ID in CMakeLists.txt), matching
        // the "plugin" field baked into every presets/factory/*.json file.
        basilica::presets::PresetManagerConfig config;
        config.pluginId = JUCE_STRINGIFY (JucePlugin_CFBundleIdentifier);
        config.pluginName = JucePlugin_Name;
        config.manufacturerName = "Basilica Audio";
        // Presets saved before the suite adopted its trading name still live
        // under the old folder. PresetManager copies them across on first
        // construction - copies, never moves, so an older build still finds
        // its own. See docs/branding.md.
        config.legacyManufacturerName = "Yves Vogl";
        config.pluginVersion = JucePlugin_VersionString;
        // userPresetsDirectoryOverrideForTests intentionally left
        // default-constructed (empty) - production instances always use the
        // real platform-standard preset location (see PresetManager.h).
        return config;
    }

    // A preset's "stateVersion". User presets saved by v0.3.0-v0.5.0 carry
    // none (issue #79), so for those the writing build's version decides.
    int presetSchemaVersion (const juce::var& preset)
    {
        if (preset.hasProperty (ParamIDs::stateVersionProperty))
            return static_cast<int> (preset[ParamIDs::stateVersionProperty]);

        const auto version = juce::StringArray::fromTokens (preset["pluginVersion"].toString(), ".", "");
        const auto writtenSinceSchema2 = version[0].getIntValue() > 0 || version[1].getIntValue() >= 3;

        return writtenSinceSchema2 ? IrState::currentSchemaVersion : IrState::legacySchemaVersion;
    }

    // BinaryData symbol names are derived from the presets/factory/*.json
    // file names passed to juce_add_binary_data() in CMakeLists.txt (dots
    // become underscores) - this list must stay in sync with that SOURCES
    // list. Order here only affects factory-preset iteration order before
    // getAllPresets() re-sorts alphabetically, so it isn't otherwise
    // significant.
    std::vector<basilica::presets::FactoryPresetAsset> makeFactoryPresetAssets()
    {
        return {
            { BinaryData::default_json, BinaryData::default_jsonSize },
            { BinaryData::tameTheFizz_json, BinaryData::tameTheFizz_jsonSize },
            { BinaryData::liveStage_json, BinaryData::liveStage_jsonSize },
            { BinaryData::darkVintage_json, BinaryData::darkVintage_jsonSize },
            { BinaryData::pushedBackInTheRoom_json, BinaryData::pushedBackInTheRoom_jsonSize },
            { BinaryData::touchOfRoomMic_json, BinaryData::touchOfRoomMic_jsonSize },
            { BinaryData::evenBlend_json, BinaryData::evenBlend_jsonSize },
            { BinaryData::parallelCabBlendedDry_json, BinaryData::parallelCabBlendedDry_jsonSize },
            { BinaryData::micMorph_json, BinaryData::micMorph_jsonSize },
            { BinaryData::tightStack_json, BinaryData::tightStack_jsonSize },
            { BinaryData::bassPunch_json, BinaryData::bassPunch_jsonSize },
            { BinaryData::bassVintage_json, BinaryData::bassVintage_jsonSize },
            { BinaryData::bassHorn_json, BinaryData::bassHorn_jsonSize },
        };
    }

    // Nave's embedded IRs, indexed by the SHA-256 of their bytes (issue #45,
    // src/ir/BundledIrSource.h).
    //
    // One instance for the whole process rather than one per plugin
    // instance: building it hashes every embedded IR, and a host with eight
    // Naves on eight tracks has no reason to do that eight times. Both
    // statics have static storage duration and this one is initialised from
    // the other, so the asset vector is constructed first and destroyed last
    // - no lifetime hazard from the pointers BundledIrSource keeps into it.
    // Function-local static initialisation is thread-safe in C++11 and later.
    juce::File& defaultBundledIrCacheOverride()
    {
        static juce::File folder;
        return folder;
    }

    const basilica::ir::BundledIrSource& bundledIrSource()
    {
        static const basilica::ir::BundledIrSource source { nave::factoryIrAssets() };
        return source;
    }
}

//==============================================================================
NaveAudioProcessor::NaveAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout()),
      presetManager (apvts, makePresetManagerConfig(), makeFactoryPresetAssets())
{
    loCutHz = apvts.getRawParameterValue (ParamIDs::loCut);
    hiCutHz = apvts.getRawParameterValue (ParamIDs::hiCut);
    mixPercent = apvts.getRawParameterValue (ParamIDs::mix);
    levelDb = apvts.getRawParameterValue (ParamIDs::level);
    irBlendPercent = apvts.getRawParameterValue (ParamIDs::irBlend);
    micDistancePercent = apvts.getRawParameterValue (ParamIDs::micDistance);

    jassert (loCutHz != nullptr);
    jassert (hiCutHz != nullptr);
    jassert (mixPercent != nullptr);
    jassert (levelDb != nullptr);
    jassert (irBlendPercent != nullptr);
    jassert (micDistancePercent != nullptr);

    blendModeChoice = apvts.getRawParameterValue (ParamIDs::blendMode);
    irBTrimDb = apvts.getRawParameterValue (ParamIDs::irBTrim);
    irBPolarity = apvts.getRawParameterValue (ParamIDs::irBPolarity);
    irBDelayMs = apvts.getRawParameterValue (ParamIDs::irBDelay);
    distanceAirOn = apvts.getRawParameterValue (ParamIDs::distanceAir);
    loCutSlopeChoice = apvts.getRawParameterValue (ParamIDs::loCutSlope);
    hiCutSlopeChoice = apvts.getRawParameterValue (ParamIDs::hiCutSlope);

    jassert (blendModeChoice != nullptr);
    jassert (irBTrimDb != nullptr);
    jassert (irBPolarity != nullptr);
    jassert (irBDelayMs != nullptr);
    jassert (distanceAirOn != nullptr);
    jassert (loCutSlopeChoice != nullptr);
    jassert (hiCutSlopeChoice != nullptr);

    // The four content-changing parameters get listeners rather than
    // per-block polling - see the AsyncUpdater rationale in PluginProcessor.h.
    for (const auto* id : { ParamIDs::alignMode, ParamIDs::irGainMode,
                             ParamIDs::irAMinPhase, ParamIDs::irBMinPhase })
        apvts.addParameterListener (id, this);

    // Issue #42: presets may carry an OPTIONAL reference to the IR they were
    // made with (src/presets/IrReference.h). Installed through
    // PresetManager's generic extra-field hooks so the portable preset class
    // never learns what an impulse response is.
    bundledIrCacheDirectoryOverride = defaultBundledIrCacheOverride();

    refreshIrSearchRoots();

    installPresetIrCallbacks (presetManager);

    // A new instance uses the unity IR level model; sessions saved before it
    // existed lack the property and keep their level (setStateInformation).
    // Like the startup cabinet, bare processors in the test suite opt out.
    if (isStartupCabEnabled())
    {
        apvts.state.setProperty (ParamIDs::unityIrLevelProperty, true, nullptr);
        engine.setUnityIrLevel (true);
    }

    // M2 default resolution: user "Default" preset > factory "Default"
    // preset > the ParameterLayout defaults apvts was just constructed
    // with above (see PresetManager::applyStartupDefault()'s docs).
    //
    // The factory "Default" preset references the bundled 4x12 cone, so a
    // fresh instance sounds like a cabinet instead of a passthrough. The
    // reference resolves from the embedded copy; nothing needs installing.
    reconfigurePoller.startTimerHz (30);

    applyingStartupPreset = true;
    presetManager.applyStartupDefault();
    applyingStartupPreset = false;
}

NaveAudioProcessor::~NaveAudioProcessor()
{
    // Both are essential and both must happen before any member is destroyed:
    // a listener left registered could fire into a half-destroyed processor,
    // and a pending async callback could do the same.
    for (const auto* id : { ParamIDs::alignMode, ParamIDs::irGainMode,
                             ParamIDs::irAMinPhase, ParamIDs::irBMinPhase })
        apvts.removeParameterListener (id, this);

    reconfigurePoller.stopTimer();
    cancelPendingUpdate();
}

void NaveAudioProcessor::pollReconfigureRequest()
{
    if (reconfigureRequested.exchange (false, std::memory_order_acq_rel))
        triggerAsyncUpdate();
}

void NaveAudioProcessor::parameterChanged (const juce::String&, float)
{
    // This listener fires on whichever thread set the value, which for host
    // automation is the audio thread. juce::AsyncUpdater::triggerAsyncUpdate()
    // may allocate/lock (see juce_AsyncUpdater.h), so it is only called when
    // we are already on the message thread. Any other thread just raises an
    // atomic flag that the message-thread poller (see ReconfigurePoller)
    // turns into the same coalesced reconfiguration.
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr
        && juce::MessageManager::getInstanceWithoutCreating()->isThisTheMessageThread())
        triggerAsyncUpdate();
    else
        reconfigureRequested.store (true, std::memory_order_release);
}

void NaveAudioProcessor::handleAsyncUpdate()
{
    reconfigureEngineFromParameters();
}

void NaveAudioProcessor::applyAudioThreadParameters()
{
    // The cheap half of the v0.3.0 parameter set: gains, delays, modes and
    // slopes, none of which allocate or touch impulse-response content, so
    // they can be pushed straight through from the audio thread every block
    // exactly as the v0.1/v0.2 parameters are.
    engine.setBlendMode (blendModeChoice->load (std::memory_order_relaxed) > 0.5f
                              ? CabConvolutionEngine::BlendMode::Morph
                              : CabConvolutionEngine::BlendMode::Crossfade);

    engine.setIrBTrimDb (irBTrimDb->load (std::memory_order_relaxed));
    engine.setIrBPolarityInverted (irBPolarity->load (std::memory_order_relaxed) > 0.5f);
    engine.setIrBDelayMs (irBDelayMs->load (std::memory_order_relaxed));
    engine.setDistanceAirEnabled (distanceAirOn->load (std::memory_order_relaxed) > 0.5f);

    engine.setLoCutSlope (loCutSlopeChoice->load (std::memory_order_relaxed) > 0.5f
                               ? CabConvolutionEngine::Slope::TwentyFourDbPerOctave
                               : CabConvolutionEngine::Slope::TwelveDbPerOctave);
    engine.setHiCutSlope (hiCutSlopeChoice->load (std::memory_order_relaxed) > 0.5f
                               ? CabConvolutionEngine::Slope::TwentyFourDbPerOctave
                               : CabConvolutionEngine::Slope::TwelveDbPerOctave);
}

void NaveAudioProcessor::reconfigureEngineFromParameters()
{
    const auto choiceIndex = [this] (const char* id)
    {
        if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id)))
            return parameter->getIndex();

        return 0;
    };

    const auto boolValue = [this] (const char* id)
    {
        if (auto* parameter = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter (id)))
            return parameter->get();

        return false;
    };

    // Order matters: gain mode and min-phase both reload slot content, and
    // alignMode re-derives slot B from whatever slot A ended up as. Setting
    // alignment last means IR B is aligned against the final IR A.
    // Level model first: it decides how the slots below are scaled.
    engine.setUnityIrLevel (static_cast<bool> (apvts.state.getProperty (ParamIDs::unityIrLevelProperty, false)));

    engine.setGainMode (choiceIndex (ParamIDs::irGainMode) == 1
                             ? CabConvolutionEngine::GainMode::Loudness
                             : CabConvolutionEngine::GainMode::Energy);

    engine.setIrAMinPhase (boolValue (ParamIDs::irAMinPhase));
    engine.setIrBMinPhase (boolValue (ParamIDs::irBMinPhase));

    engine.setAlignMode (choiceIndex (ParamIDs::alignMode) == 0
                              ? IrAlignment::Mode::Legacy
                              : IrAlignment::Mode::Precise);
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout NaveAudioProcessor::createParameterLayout()
{
    return nave::createParameterLayout();
}

//==============================================================================
const juce::String NaveAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool NaveAudioProcessor::acceptsMidi() const
{
    return false;
}

bool NaveAudioProcessor::producesMidi() const
{
    return false;
}

bool NaveAudioProcessor::isMidiEffect() const
{
    return false;
}

double NaveAudioProcessor::getTailLengthSeconds() const
{
    // v0.3.0 correctness fix. Reporting 0 told the host the plugin had no tail,
    // so bounce/freeze/bypass operations truncated a decaying cabinet the
    // moment the source stopped. The real answer is the longer of the two
    // loaded IRs (0 while both slots hold the default delta, which genuinely
    // has no tail).
    return engine.getTailLengthSeconds();
}

int NaveAudioProcessor::getNumPrograms()
{
    return 1;
}

int NaveAudioProcessor::getCurrentProgram()
{
    return 0;
}

void NaveAudioProcessor::setCurrentProgram (int)
{
}

const juce::String NaveAudioProcessor::getProgramName (int)
{
    return {};
}

void NaveAudioProcessor::changeProgramName (int, const juce::String&)
{
}

//==============================================================================
void NaveAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = static_cast<juce::uint32> (samplesPerBlock);
    spec.numChannels = static_cast<juce::uint32> (getTotalNumOutputChannels());

    // Seed the engine's parameters from the current APVTS state before
    // prepare() primes filter coefficients/convolution state, so the very
    // first block after prepareToPlay() already reflects the host/session's
    // actual parameter values rather than the engine's built-in defaults.
    engine.setLoCutHz (loCutHz->load (std::memory_order_relaxed));
    engine.setHiCutHz (hiCutHz->load (std::memory_order_relaxed));
    engine.setMixProportion (mixPercent->load (std::memory_order_relaxed) * 0.01f);
    engine.setLevelDb (levelDb->load (std::memory_order_relaxed));
    engine.setBlendProportion (irBlendPercent->load (std::memory_order_relaxed) * 0.01f);
    engine.setDistancePercent (micDistancePercent->load (std::memory_order_relaxed));

    applyAudioThreadParameters();

    // Mono-in/stereo-out: the host has granted more output channels than input
    // channels, so the engine fills the extras from channel 0.
    engine.setDuplicateFirstChannel (getTotalNumInputChannels() == 1
                                      && getTotalNumOutputChannels() > 1);

    // The content-changing parameters are message-thread work, and
    // prepareToPlay() is a message-thread call, so they can be applied
    // directly here rather than going through the AsyncUpdater.
    reconfigureEngineFromParameters();

    engine.prepare (spec);

    // The convolution engine is the only potential source of reported
    // latency (zero for the default zero-latency configuration this engine
    // always uses, but reported generically); the dry path is delay-
    // compensated against it internally by CabConvolutionEngine's
    // DryWetMixer (see docs/architecture.md).
    setLatencySamples (engine.getLatencySamples());
}

void NaveAudioProcessor::releaseResources()
{
}

void NaveAudioProcessor::reset()
{
    engine.reset();
}

bool NaveAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mono = juce::AudioChannelSet::mono();
    const auto stereo = juce::AudioChannelSet::stereo();

    const auto mainOut = layouts.getMainOutputChannelSet();
    const auto mainIn = layouts.getMainInputChannelSet();

    if (mainOut != mono && mainOut != stereo)
        return false;

    // Matched layouts (mono->mono, stereo->stereo) as before, plus mono->stereo
    // (v0.3.0, survey gap #10): a guitarist's mono DI is the single most common
    // source for this plugin, and refusing the layout forced hosts to either
    // wrap it in a converter or play it out of one side. The engine duplicates
    // channel 0 into channel 1 at the top of the chain.
    if (mainIn == mainOut)
        return true;

    return mainIn == mono && mainOut == stereo;
}

void NaveAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const auto totalNumInputChannels = getTotalNumInputChannels();
    const auto totalNumOutputChannels = getTotalNumOutputChannels();

    // Buses are constrained to in == out (mono or stereo), so this is
    // normally a no-op, but it's cheap insurance against stray channels.
    for (auto channel = totalNumInputChannels; channel < totalNumOutputChannels; ++channel)
        buffer.clear (channel, 0, buffer.getNumSamples());

    engine.setLoCutHz (loCutHz->load (std::memory_order_relaxed));
    engine.setHiCutHz (hiCutHz->load (std::memory_order_relaxed));
    engine.setMixProportion (mixPercent->load (std::memory_order_relaxed) * 0.01f);
    engine.setLevelDb (levelDb->load (std::memory_order_relaxed));
    engine.setBlendProportion (irBlendPercent->load (std::memory_order_relaxed) * 0.01f);
    engine.setDistancePercent (micDistancePercent->load (std::memory_order_relaxed));

    applyAudioThreadParameters();

    juce::dsp::AudioBlock<float> block (buffer);
    engine.process (block);
}

void NaveAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    // Zero latency, so bypass is a straight wire. Only mono-in/stereo-out needs
    // work: JUCE's default would silence the channel that has no input.
    const auto numInputs = getTotalNumInputChannels();

    for (auto channel = numInputs; channel < getTotalNumOutputChannels(); ++channel)
    {
        if (numInputs > 0)
            buffer.copyFrom (channel, 0, buffer, 0, 0, buffer.getNumSamples());
        else
            buffer.clear (channel, 0, buffer.getNumSamples());
    }
}

//==============================================================================
bool NaveAudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* NaveAudioProcessor::createEditor()
{
    return new NaveAudioProcessorEditor (*this);
}

//==============================================================================
bool NaveAudioProcessor::loadImpulseResponseFromFile (const juce::File& irFile)
{
    juce::AudioBuffer<float> irBuffer;
    double irSampleRate = 0.0;

    // Validates and bounds the file; see src/ir/IrFileLoader.h.
    if (! IrFileLoader::read (irFile, irBuffer, irSampleRate))
        return false;

    engine.setImpulseResponse (std::move (irBuffer), irSampleRate);

    // Persisted directly on the live APVTS state (rather than as an APVTS
    // float parameter - a file path has no meaningful numeric
    // representation) so it round-trips through the normal
    // getStateInformation()/setStateInformation() flow alongside the
    // regular parameters.
    apvts.state.setProperty (ParamIDs::irFilePathProperty, irFile.getFullPathName(), nullptr);

    return true;
}

void NaveAudioProcessor::loadDefaultImpulseResponse()
{
    engine.loadDefaultImpulseResponse();
    apvts.state.setProperty (ParamIDs::irFilePathProperty, juce::String(), nullptr);
}

juce::String NaveAudioProcessor::getCurrentIrFilePath() const
{
    return apvts.state.getProperty (ParamIDs::irFilePathProperty, juce::String()).toString();
}

bool NaveAudioProcessor::loadImpulseResponseFromFileB (const juce::File& irFile)
{
    juce::AudioBuffer<float> irBuffer;
    double irSampleRate = 0.0;

    // Validates and bounds the file; see src/ir/IrFileLoader.h.
    if (! IrFileLoader::read (irFile, irBuffer, irSampleRate))
        return false;

    engine.setImpulseResponseB (std::move (irBuffer), irSampleRate);

    apvts.state.setProperty (ParamIDs::irFilePathBProperty, irFile.getFullPathName(), nullptr);

    return true;
}

void NaveAudioProcessor::loadDefaultImpulseResponseB()
{
    engine.loadDefaultImpulseResponseB();
    apvts.state.setProperty (ParamIDs::irFilePathBProperty, juce::String(), nullptr);
}

juce::String NaveAudioProcessor::getCurrentIrFilePathB() const
{
    return apvts.state.getProperty (ParamIDs::irFilePathBProperty, juce::String()).toString();
}

const juce::AudioBuffer<float>& NaveAudioProcessor::getLoadedImpulseResponse (int slotIndex) const noexcept
{
    return engine.getRawImpulseResponse (slotIndex);
}

double NaveAudioProcessor::getLoadedImpulseResponseSampleRate (int slotIndex) const noexcept
{
    return engine.getRawImpulseResponseSampleRate (slotIndex);
}

//==============================================================================
// Preset -> IR references (issue #42). See src/presets/IrReference.h for why
// the identifier is a hash of the file's BYTES and never its name or id, and
// src/ir/IrContentIndex.h for the resolution side.

void NaveAudioProcessor::installPresetIrCallbacks (basilica::presets::PresetManager& manager)
{
    manager.setExtraFieldCallbacks (
        [this] (juce::DynamicObject& presetObject)
        {
            presetObject.setProperty (ParamIDs::stateVersionProperty, IrState::currentSchemaVersion);
            capturePresetIrReferences (presetObject);
        },
        [this] (const juce::var& presetObject)
        {
            // Before the IR references: alignMode decides how IR B is aligned
            // when it loads. Shared with setStateInformation(), so old presets
            // and old sessions migrate the same way.
            IrState::migrateParametersIfNeeded (apvts, presetSchemaVersion (presetObject));
            applyPresetIrReferences (presetObject);
        });
}

std::vector<juce::File> NaveAudioProcessor::getIrSearchRoots() const
{
    std::vector<juce::File> searchRoots;

    const auto storedFolder = apvts.state.getProperty (ParamIDs::irLibraryFolderProperty, juce::String()).toString();

    // The folder the browser is actually pointed at comes first: a user who
    // has chosen their own library expects presets to resolve against it.
    if (storedFolder.isNotEmpty())
        searchRoots.push_back (juce::File (storedFolder));

    // ...then the out-of-the-box location, which is where the browser's
    // "Install Library" button writes Nave's bundled cabinets. Included
    // unconditionally so a factory preset's reference resolves for a user who
    // installed the library and then pointed the browser somewhere else.
    searchRoots.push_back (basilica::ir::IrLibrary::defaultDirectory());

    return searchRoots;
}

void NaveAudioProcessor::refreshIrSearchRoots()
{
    irContentIndex.setSearchRoots (getIrSearchRoots());
}

juce::String NaveAudioProcessor::bundledDisplayNameForContentHash (const juce::String& contentHash) const
{
    // Answered from the bytes actually embedded in this binary rather than
    // from resources/irs/manifest.json, so a message can never claim an IR is
    // "part of the bundled library" on the strength of a manifest entry whose
    // audio did not ship.
    return bundledIrSource().displayNameForContentHash (contentHash);
}

juce::File NaveAudioProcessor::getBundledIrCacheDirectory() const
{
    return bundledIrCacheDirectoryOverride != juce::File()
               ? bundledIrCacheDirectoryOverride
               : basilica::ir::IrLibrary::bundledCacheDirectory();
}

void NaveAudioProcessor::setDefaultBundledIrCacheDirectoryForTests (const juce::File& folder)
{
    defaultBundledIrCacheOverride() = folder;
}

void NaveAudioProcessor::setBundledIrCacheDirectoryForTests (const juce::File& folder)
{
    bundledIrCacheDirectoryOverride = folder;
}

NaveAudioProcessor::ResolvedIrReference
NaveAudioProcessor::resolveIrReference (const juce::String& contentHash, const juce::String& currentIrPath)
{
    const auto wanted = contentHash.trim().toLowerCase();

    // Nothing to resolve. Kept separate from notFound because they mean
    // different things to the caller: this raises no notice, a miss does.
    if (wanted.isEmpty())
        return { IrReferenceSource::notReferenced, {} };

    // A digest that is not a digest cannot be satisfied by anything, so it is
    // a MISS rather than "no reference" - the preset meant to name an IR and
    // failed to, and saying so is more honest than pretending it named
    // nothing. Validated here as well as inside both sources so the outcome
    // does not depend on which source is asked first.
    if (wanted.length() != 64 || ! wanted.containsOnly ("0123456789abcdef"))
        return { IrReferenceSource::notFound, {} };

    // Already exactly these bytes: leave the convolver alone rather than
    // reloading it, so recalling a preset for the cab that is already up
    // costs nothing and cannot glitch.
    if (currentIrPath.isNotEmpty())
    {
        const juce::File current (currentIrPath);

        if (basilica::presets::contentHashOfFile (current) == wanted)
            return { IrReferenceSource::alreadyLoaded, current };
    }

    refreshIrSearchRoots();

    // PRECEDENCE, decided in #45: the user's library first, Nave's embedded
    // copy only after it.
    //
    // The ordering is not a tie-break between two different sounds - a digest
    // can only match bytes equal to it, so when both sources hold it they
    // hold the same audio, and there is no "mismatch between the sources" to
    // surface. What the ordering decides is which FILE the slot ends up
    // pointing at, and the user's own copy is the right answer there: it is
    // the one they can see in the browser, replace, move or audition, and
    // preferring the invisible one would make "Install Library" pointless.
    if (const auto fromLibrary = irContentIndex.findByContentHash (
            wanted,
            [&wanted]() -> juce::int64
            {
                const auto* asset = bundledIrSource().findByContentHash (wanted);
                return asset != nullptr ? static_cast<juce::int64> (asset->dataSize) : -1;
            }()); fromLibrary.existsAsFile())
        return { IrReferenceSource::library, fromLibrary };

    if (const auto materialised = bundledIrSource().materialiseByContentHash (wanted, getBundledIrCacheDirectory());
        materialised.existsAsFile())
        return { IrReferenceSource::bundled, materialised };

    return { IrReferenceSource::notFound, {} };
}

void NaveAudioProcessor::capturePresetIrReferences (juce::DynamicObject& presetObject)
{
    const auto referenceFor = [] (const juce::String& path)
    {
        basilica::presets::IrReference reference;

        if (path.isEmpty())
            return reference; // the default delta IR: nothing to reference

        const juce::File file (path);
        reference.contentHash = basilica::presets::contentHashOfFile (file);

        if (reference.isPresent())
            reference.displayName = basilica::presets::displayNameForIrFile (file);

        return reference;
    };

    basilica::presets::PresetIrReferences references;
    references.slotA = referenceFor (getCurrentIrFilePath());
    references.slotB = referenceFor (getCurrentIrFilePathB());

    // Writes nothing at all when neither slot holds a user IR, so a preset
    // saved from the default state is byte-identical to a pre-#42 one.
    basilica::presets::writeIrReferences (presetObject, references);
}

void NaveAudioProcessor::applyPresetIrReferences (const juce::var& presetObject)
{
    // Every preset load replaces the previous one's notice - including a load
    // that has nothing to report, which clears it. The listener is told on
    // EVERY load, empty string included: a listener that only ever heard about
    // misses would keep showing a message about a preset the user has since
    // moved on from. Hence the single publishing exit below rather than an
    // early return.
    // The startup preset's cabinet is skipped when the suite asks for a bare
    // processor (see setStartupCabEnabled()).
    if (applyingStartupPreset && ! isStartupCabEnabled())
        return;

    const auto previousNotice = presetIrNotice;
    presetIrNotice.clear();

    const auto publish = [this, &previousNotice]
    {
        if (onPresetIrNotice != nullptr && presetIrNotice != previousNotice)
            onPresetIrNotice (presetIrNotice);
    };

    const auto references = basilica::presets::readIrReferences (presetObject);

    if (! references.isPresent())
    {
        // The overwhelmingly common case, and it costs no file I/O.
        publish();
        return;
    }

    juce::StringArray missingDescriptions;
    bool anyMissingIsBundled = false;

    const auto applySlot = [&] (const basilica::presets::IrReference& reference,
                                const juce::String& slotLabel,
                                const juce::String& currentPath,
                                bool isSlotA)
    {
        if (! reference.isPresent())
            return;

        const auto resolved = resolveIrReference (reference.contentHash, currentPath);

        switch (resolved.source)
        {
            case IrReferenceSource::notReferenced:
            case IrReferenceSource::alreadyLoaded:
                return;

            case IrReferenceSource::library:
            case IrReferenceSource::bundled:
                if (isSlotA ? loadImpulseResponseFromFile (resolved.file)
                            : loadImpulseResponseFromFileB (resolved.file))
                    return;

                // The file was found and hashes correctly but would not
                // decode (a WAV variant the reader does not handle, a
                // truncation that happened between the hash and the read).
                // Falls through to the miss path rather than being swallowed:
                // a slot that did not get filled must say so.
                break;

            case IrReferenceSource::notFound:
                break;
        }

        // MISS. Decision D2: the parameters have already been applied, the
        // slot keeps whatever was in it, and NOTHING is substituted - a
        // different cabinet loaded here would be the silent-wrong-sound
        // failure the content hash exists to prevent. All that is left to do
        // is say what was expected.
        const auto bundledName = bundledDisplayNameForContentHash (reference.contentHash);

        if (bundledName.isNotEmpty())
            anyMissingIsBundled = true;

        auto expectedName = reference.displayName.trim();

        if (expectedName.isEmpty())
            expectedName = bundledName;

        if (expectedName.isEmpty())
            expectedName = reference.contentHash.substring (0, 12); // a preset that named nothing

        missingDescriptions.add ("\"" + expectedName + "\" (" + slotLabel + ")");
    };

    applySlot (references.slotA, TRANS ("IR A"), getCurrentIrFilePath(), true);
    applySlot (references.slotB, TRANS ("IR B"), getCurrentIrFilePathB(), false);

    if (missingDescriptions.isEmpty())
    {
        publish();
        return;
    }

    const auto separator = TRANS (" and ");
    const auto joined = missingDescriptions.joinIntoString (separator);

    presetIrNotice = (missingDescriptions.size() == 1
                          ? TRANS ("This preset was made with NAMES, which is not in your IR library.")
                          : TRANS ("This preset was made with NAMES, which are not in your IR library."))
                          .replace ("NAMES", joined)
                      + " "
                      + TRANS ("Its settings were loaded and the IR slots were left as they were.");

    // A bundled digest reaching the miss path no longer means "you have not
    // installed the library" - since #45 it resolves from the embedded copy
    // whether or not the library is installed. The only way to get here with
    // one of Nave's own IRs is that the embedded copy could not be written to
    // disk (an unwritable or full location), so the hint points at the other
    // route to the same files rather than at a step the user has effectively
    // already had done for them.
    if (anyMissingIsBundled)
        presetIrNotice += " " + TRANS ("Nave could not write out its own copy of them. "
                                        "Use Browse... and then Install Library to add Nave's bundled cabinets.");

    publish();
}

//==============================================================================
void NaveAudioProcessor::embedImpulseResponsesIntoState (juce::ValueTree& state) const
{
    const auto embedSlot = [this, &state] (int slotIndex, const char* property)
    {
        // A copy taken under the engine's lock: hosts call getStateInformation()
        // from threads that can run while an IR is being loaded.
        juce::AudioBuffer<float> raw;
        double rawSampleRate = 0.0;
        juce::MemoryBlock blob;

        // The RAW buffer is embedded - pre-alignment, pre-min-phase,
        // pre-normalisation. Saving the processed version would bake whatever
        // switches happened to be on at save time into the audio, so toggling
        // min-phase off after a reload would no longer restore the original.
        if (engine.copyRawImpulseResponse (slotIndex, raw, rawSampleRate))
            blob = IrState::encodeImpulseResponse (raw, rawSampleRate);

        // No user IR, or over the size cap (path-only): drop any blob restored
        // from an earlier save, so a cleared IR cannot come back.
        if (blob.getSize() > 0)
            state.setProperty (property, juce::var (std::move (blob)), nullptr);
        else
            state.removeProperty (property, nullptr);
    };

    embedSlot (0, ParamIDs::irAudioAProperty);
    embedSlot (1, ParamIDs::irAudioBProperty);

    IrState::stampSchemaVersion (state);
}

void NaveAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    // The audio goes into the snapshot, never into the live tree, which other
    // threads read.
    auto state = apvts.copyState();
    embedImpulseResponsesIntoState (state);

    const std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void NaveAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xmlState (getXmlFromBinary (data, sizeInBytes));

    if (xmlState == nullptr || ! xmlState->hasTagName (apvts.state.getType()))
        return;

    const auto loadedState = juce::ValueTree::fromXml (*xmlState);
    const auto loadedSchemaVersion = IrState::readSchemaVersion (loadedState);

    apvts.replaceState (loadedState);

    // v1 -> v2 migration, before anything is loaded: it decides which
    // alignment maths IR B is about to be processed with.
    IrState::migrateParametersIfNeeded (apvts, loadedSchemaVersion);
    IrState::stampSchemaVersion (apvts.state);

    // The engine's message-thread configuration comes from parameters that
    // have just changed wholesale, and it governs how the IRs below are
    // processed - so it has to be applied first.
    reconfigureEngineFromParameters();

    restoreImpulseResponsesFromState();

    // The restored session carries the user's IR library folder
    // (ParamIDs::irLibraryFolderProperty), which is where a preset loaded
    // later in this session will look for its referenced IR.
    refreshIrSearchRoots();
}

void NaveAudioProcessor::restoreImpulseResponsesFromState()
{
    // setStateInformation() is a session/preset-load operation, never called
    // from the audio thread, so the blocking file I/O below is safe here. IR A
    // is restored first so it becomes the reference IR B's phase alignment is
    // computed against (see CabConvolutionEngine::setImpulseResponseB()),
    // matching how the two are loaded during normal interactive use (IR A
    // almost always loaded before IR B).
    //
    // Precedence, per slot: EMBEDDED AUDIO first, then the stored path, then
    // the default delta IR. Embedded audio is authoritative because it is the
    // only source that cannot have changed since the session was saved - the
    // file at the stored path may have been edited, replaced, or deleted.
    const auto restoreSlot = [this] (int slotIndex)
    {
        const auto* audioProperty = slotIndex == 0 ? ParamIDs::irAudioAProperty
                                                    : ParamIDs::irAudioBProperty;

        const auto loadEmbedded = [&]
        {
            const auto value = apvts.state.getProperty (audioProperty);

            if (const auto* blob = value.getBinaryData())
            {
                juce::AudioBuffer<float> buffer;
                double bufferSampleRate = 0.0;

                if (IrState::decodeImpulseResponse (*blob, buffer, bufferSampleRate))
                {
                    if (slotIndex == 0)
                        engine.setImpulseResponse (std::move (buffer), bufferSampleRate);
                    else
                        engine.setImpulseResponseB (std::move (buffer), bufferSampleRate);

                    return true;
                }
            }

            return false;
        };

        if (loadEmbedded())
            return;

        const auto path = slotIndex == 0 ? getCurrentIrFilePath() : getCurrentIrFilePathB();

        if (path.isNotEmpty())
        {
            const juce::File file (path);

            if (file.existsAsFile())
            {
                const auto loaded = slotIndex == 0 ? loadImpulseResponseFromFile (file)
                                                    : loadImpulseResponseFromFileB (file);

                if (loaded)
                    return;
            }
        }

        // No embedded audio and no readable file: fall back cleanly to the
        // delta IR rather than leaving whatever the previous session had.
        if (slotIndex == 0)
            loadDefaultImpulseResponse();
        else
            loadDefaultImpulseResponseB();
    };

    restoreSlot (0);
    restoreSlot (1);
}

//==============================================================================
// This creates new instances of the plugin.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new NaveAudioProcessor();
}
