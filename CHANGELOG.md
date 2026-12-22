# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog 1.1.0](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Changed

- Knobs show short, unit-aware value popups and hover tooltips. Not sound-changing.
- **Impulse responses load at unity level, at any sample rate** (Energy gain mode). JUCE's
  normalisation scaled every IR to a fixed energy, so loading a cabinet cost 9-13 dB and the same
  IR played about 3 dB louder per octave of session rate. New and reset instances now scale each IR
  so a pink-weighted signal (80 Hz - 6 kHz) keeps its level. Sessions saved by earlier versions keep
  the old level model, even when re-saved. Loudness mode is unchanged. **Sound-changing** for new
  instances (louder than before by the amounts above); factory presets were voiced at the old level.
- **A fresh instance is a cabinet, and every factory preset names its cabinets.** The factory
  `Default` now loads the bundled 4x12 Ceramic Cone into slot A; before, a new instance was a
  delta passthrough and seven of ten factory presets were EQ on a delta. Every preset now
  references bundled IRs, and three Bass presets (8x10, 1x15, 4x10 Horn) are new. **Sound-changing**:
  default voice and all factory presets. Saved sessions are unaffected.

### Fixed

- **Closing the editor no longer stalls on a hung IR library folder** (up to 5 s before). Not sound-changing.
- **No `triggerAsyncUpdate()` from the audio thread; IR lookup reads fewer files; symlink loops.**
  Content-changing parameters changed by host automation now raise an atomic flag that a
  message-thread timer turns into the reconfiguration. Resolving a bundled-cab preset reference only
  hashes library files of the bundled IR's exact size. The library scan no longer follows symlink
  cycles. Not sound-changing.
- **AU parameter order is pinned** (#78). A test now fixes every parameter's ID and version hint, so
  parameters added after v0.5.0 must carry a higher hint (600 for v0.6.0) and cannot move the AU
  index of shipped ones. No parameter changed. Sound: unchanged.
- **User presets keep their IR Align setting** (#79). Saved presets carried no schema version, so
  recalling one reset IR Align to Legacy. Presets now record it, and existing ones written by
  v0.3.0 or later load as saved. **Sound-changing** for those presets: they now sound as saved,
  which differs from what recalling them played before.
- **Impulse responses are bounded and validated before they are used** (#71). A file is rejected
  if it declares more than 30 s of audio, has a sample rate outside 8-384 kHz or contains NaN or
  infinite samples; previously the declared length alone sized the allocation, so a damaged WAV
  header could allocate gigabytes. The IR embedded in a session or preset is read only up to the
  length its header declares and is held to the encoder's own limits (2 channels, 10 s). The
  loudness-normalisation gain is capped at +40 dB. Sound: unchanged for valid IRs; only a
  near-silent IR that needed more than +40 dB of normalisation now plays quieter.
- **Bad samples and oversized blocks no longer break the plugin** (#72). Non-finite input is
  replaced by silence, a non-finite output resets the signal path, blocks larger than the host
  announced are processed in pieces, and bypass in mono-in/stereo-out keeps both channels.
  Sound: unchanged for finite audio in announced block sizes.
- **Saving a session while an impulse response loads is safe** (#72). The state is built from a
  locked copy of the IR and no longer writes the audio into the live parameter tree. Sound:
  unchanged.
- **Morph mode follows the IR Blend control** (#68). The engine never told the morph worker the
  Blend position, so Morph always played IR A. **Sound-changing** for any session or preset
  (including *Mic Morph*) that uses Morph with Blend above 0%.
- **Morph mode resamples impulse responses to the host sample rate** and level-matches them the
  way Crossfade does (#69). Before, an IR whose rate differed from the host's played at the wrong
  pitch, and with IR Gain Match on Energy it also skipped the normalisation. **Sound-changing** for
  Morph sessions with a user IR.
- **IR B Trim and IR B Delay work in Morph mode** (#77). Both are weighted by IR Blend: the trim
  contributes its dB value times Blend, the delay shifts the interpolated arrival time. IR B
  Polarity stays Crossfade-only. **Sound-changing** for Morph sessions with either control off zero.
- **No stale audio after switching Blend Mode** (#72). The convolver being left is flushed or reset
  instead of replaying its old tail on the way back. Sound: unchanged apart from that burst.
- **Re-preparing no longer races the morph worker thread** (#70). Sound: unchanged.

### Security

- **JUCE bumped from 8.0.14 to 8.0.18-security.** The four upstream releases since 8.0.14 are
  security patches for code paths that receive untrusted bytes here: the host's state chunk
  (`setStateInformation` -> XML / ValueTree parsing, now depth- and size-limited), preset JSON
  (nesting limit), invalid input from VST3 and AU hosts and the audio files this plugin decodes through `AudioFormatManager` (malformed WAV/AIFF channel counts and metadata, FLAC/MP3/Vorbis/CAF). No API this plugin uses
  changed. Verified by the full test suite and by pluginval strictness 10 (VST3 + AU, arm64 and
  the thinned x86_64 slice) and `auval -strict` in CI. Catch2 moves from v3.15.2 to v3.16.1 in
  the same change (test-only dependency).

### Added

- **A factory-preset headroom gate** (`tests/PresetHeadroomTests.cpp`). Every shipped factory
  preset is rendered through the real `AudioProcessor` at 48 kHz against the suite reference
  programme — four plucked notes spanning E1 41.203 Hz to A5 880.000 Hz, twelve harmonics each,
  peak-normalised to **−12 dBFS**, the level a track is conventionally recorded at and therefore
  the level a preset's author must be assumed to have voiced for — and its output peak asserted
  **below 0 dBFS**. A preset added later that clips this reference fails here.

  The case asserts how many factory presets it exercised (10), so a preset library that
  stopped loading is distinguishable from every preset passing, and it measures **both** ways a
  user arrives at a preset: a restored session (state first, then `prepareToPlay()`, so every
  smoothed stage is primed at the preset's own values) and a mid-session click in the preset
  browser (parameters jump while the DSP is still primed for the old ones). Those are not the
  same measurement — in `basilica-audio/Aureate` the difference was a 17.6 dB blast the
  session-load path could not see at all. The recall path is held to "below full scale **or**
  below where you already were", so a transition is blamed only for clipping it *introduced*.

  **Nothing needed fixing.** All 10 presets already pass on both paths, at −8.20 to
  −21.29 dBFS on session load (worst *Live Stage* at −8.20 dBFS) and no worse
  than −8.20 dBFS on recall; the departure state renders at −12.00 dBFS. No
  preset is raised toward the line either — the gate is a ceiling, not a level-matching target,
  and relative loudness between presets stays a taste question.

### Changed

- **The suite now presents itself as Basilica Audio in every host.** `COMPANY_NAME` moves from
  `Yves Vogl` to `Basilica Audio`, so Nave files under the brand in Logic's plugin manager,
  Cubase's vendor column and Reaper's FX browser instead of under a person's name. **Plugin
  identity is untouched** and no session is affected: the VST3 class ID derives from
  `PLUGIN_MANUFACTURER_CODE` + `PLUGIN_CODE` alone (JUCE 8.0.14, `juce_VST3ModuleInfo.h`'s
  `VST3Interface::jucePluginId`) and the Audio Unit triple stays `(aufx, <PLUGIN_CODE>, Yvsv)` -
  both diffed on a real build before and after the change. The bundle ID stays
  `com.yvesvogl.nave` on purpose, because changing it is what would break existing projects, and
  `COMPANY_COPYRIGHT` still names the copyright holder rather than the trading name. See
  [`docs/branding.md`](docs/branding.md) and basilica-audio/.github ADR 0001.
- **User presets now live under `Basilica Audio`, and the ones you already saved come with them.**
  The folder moves to `~/Library/Audio/Presets/Basilica Audio/Nave/` (macOS) and
  `%APPDATA%\Basilica Audio\Nave\Presets\` (Windows). On first launch `PresetManager` copies
  every preset out of the old `Yves Vogl` folder into the new one. It **copies rather than moves**,
  so an older build - or a downgrade - still finds its presets where it left them, and it never
  overwrites a file already present under the new name. Nothing is deleted, ever.
- **Plugin metadata now carries the vendor URL, the copyright string, a real description and
  the VST3 sub-category.** `COMPANY_WEBSITE`, `COMPANY_COPYRIGHT` and `DESCRIPTION` were never
  set, so a shipped bundle carried an empty `NSHumanReadableCopyright`, an empty VST3 vendor
  URL, and an AU `description` that was just the plugin name again; `VST3_CATEGORIES` fell back
  to JUCE's bare `Fx` default, which filed every plugin in the suite under the same
  undifferentiated heading in a VST3 host's browser. Nave now declares
  `Fx Filter` (JUCE 8.0.14, `juce_add_plugin`). **Plugin identity is unchanged** — the VST3 class
  ID is derived from `PLUGIN_MANUFACTURER_CODE` + `PLUGIN_CODE` alone
  (`juce_VST3ModuleInfo.h`'s `VST3Interface::jucePluginId`) and the AU type/subtype/manufacturer
  triple is untouched, so existing sessions keep resolving to the same plugin.

### Fixed

- **Release notes are the changelog again, not a list of PR titles.** `release.yml` now builds the
  release body from this file's section for the tag being released, via the suite-wide
  `basilica-audio/.github/release-notes` action, and appends what a downloader actually needs: what
  each archive contains, the signing status per platform stated accurately (macOS signed, notarised
  and stapled; Windows **not** code-signed, so SmartScreen will warn), the install paths, the AU
  rescan hint, and links to the manual and the product page. A tag whose version has no section in
  this file now fails the release job rather than publishing an empty page.
- **The manual's caveat list no longer says the binaries are unsigned.** macOS release
  bundles are Developer-ID-signed, notarised and stapled; Windows is not yet
  Authenticode-signed, which is what the caveat now says.
- **The README no longer tells users the binaries do not exist.** The Installation section
  said *"No pre-built binaries are published yet"* while the banner four lines above it linked
  the Releases page, and the banner in turn described the macOS builds as *"currently
  unsigned"*. Both claims were false. The Installation section now describes the actual
  download-and-copy flow, and the banner states what the release workflow actually produces:
  verified against the shipped `v0.5.0` `.component` with `codesign --verify --strict`
  (`Developer ID Application: Yves Vogl (M5WT732AY5)`), `spctl -a -t open`
  (`source=Notarized Developer ID`) and `stapler validate`.
- **The documented factory-preset count matches what ships** (8 -> 10); `presets/factory/` holds 10.

### Added

- **A `Documentation` section in the README** pointing at the user manual, the factory-preset
  reference, the changelog and the product page — the manual was only reachable from a
  sentence in the middle of the Signal flow section.

### Added (the nine bundled cabinets, measured rather than assumed, issue #47)

- **`tools/ir-synth/measure_irs.py`: the bundled library characterised as a SET.** `verify_irs.py` answers "is each of these files a sound signal"; this answers the questions that only exist because the nine are a library — level match, polarity consistency, whether each pair still differs in the direction its name claims, whether an aligned blend of a pair sums coherently, whether sealed/ported/open-back stay distinguishable on the measurements, and how close any two cabinets are once level-matched. Runs in CI as a gate (`--check`), standard library only, and every threshold carries its derivation in the source rather than being a round number.

  Loudness is evaluated in the frequency domain — `10 log10( Σ S|H|²|K|² / Σ S|K|² )` with K the ITU-R BS.1770-4 weighting re-derived from the same analog prototypes `src/dsp/IrLoudness.cpp` uses — so there is no test signal, no seed and no run-to-run variance, and the script and the plugin agree on what "loudness" means by construction. It is reported against five source spectra because the answer depends on the source, and a conclusion that holds for only one is not a conclusion.

- **`tests/BundledIrVoicingTests.cpp`: the same characterisation, through the plugin's own DSP.** 181 assertions over the shipped bytes, measured with `IrAlignment`, `IrLoudness` and `juce::dsp::FFT` rather than a script's own arithmetic — polarity as the engine detects it, the level spread each gain mode actually leaves, the pair claims, the blend coherence, and each cabinet's −10 dB band, roll-off order and T20 pinned to what it shipped with. ADR-0004 forbids retuning a bundled IR in place because presets resolve by a hash of its bytes; this is the ratchet that turns that rule into a build failure.

### Fixed (issue #47)

- **`resources/irs/LICENSES.md` published a −10 dB band for every cabinet that was read off the response's single highest point.** For a guitar or bass cabinet that point is an upper-mid resonance, so the figures described the width of that resonance rather than the cabinet's bandwidth, and for `guitar-412-room` the search terminated in a reflection comb notch and published a **562 Hz** low corner for an IR that is 1.5 dB down at 125 Hz. All nine bands are now referenced to each cabinet's own 100 Hz – 4 kHz mean on a third-octave-smoothed curve, which is the resolution loudspeaker response is conventionally reported at, and the method is stated in the file. No audio changed; the numbers were wrong, not the cabinets.

- **`guitar-412-room` was documented as having "no proximity rise" and measurably does not.** The direct field does lose it — 2.5 dB of low-mid lift at one metre against the close capture's 4.8 dB — but the model's four early reflections put it back, and the shipped response lands within 0.4 dB of the close capture on an 80–160 Hz-against-400 Hz–1 kHz proximity index. Re-documented in `manifest.json` (through the generator, so the WAV bytes are unchanged and reproducibility holds) and in `LICENSES.md`, where the useful consequence is now stated: what an IR Blend between the pair controls is time, not weight — blending them adds room without thinning the low end.

- **ADR-0004 gave its own footprint two different values**, 129.7 KiB in the Footprint section and 127.2 KiB three paragraphs later in Consequences. The figure is now 130.7 KiB everywhere, updated for the documentation edits above, and still asserted against the bytes actually compiled into the binary.

### Added (German translation coverage becomes a measured gate, issue #49)

- **The seven missing German strings** in `resources/i18n/de.txt` — the bundled-IR miss notices from #45 and the #42 preset-reference strings (`IR A`/`IR B`, the singular/plural "made with NAMES" sentences, the slots-left-as-they-were sentence, the join separator, and the could-not-write-out hint). Locked style rules apply (Du-Form); `Browse...`/`Install Library` stay in English because the buttons they name are untranslated UI labels.
- **`tests/I18nCoverageTests.cpp`: translation coverage measured from the shipped bytes, both directions.** The German side is `BinaryData::de_txt` — the bytes actually compiled into the binary, not the file in the tree (#48's measure-the-bytes pattern); the English side is the `TRANS()` string-literal table extracted from `src/` (`NAVE_SRC_DIR`). A user-facing string without a de entry fails naming the exact string, and a de entry without a source string fails as stale — so coverage cannot silently regress again, in either direction. A second case proves the file loads as a `juce::LocalisedStrings` document and actually translates (JUCE 8.0.14).

### Added (headline: a bundled IR library, generated rather than sourced)

- **Nine bundled cabinet impulse responses** (`resources/irs/`, issue #33) — five guitar (`4x12 Ceramic Cone`, `4x12 Ceramic Edge`, `4x12 Room 1m`, `2x12 Alnico Cone`, `1x12 Combo Cone`) and four bass (`8x10 Cone`, `8x10 Edge`, `1x15 Vintage`, `4x10 Horn`). Embedded in the plugin and installed on request into `Music/Nave/Impulse Responses` — `IrLibrary::defaultDirectory()`, the folder the IR browser already scans out of the box — and also staged as loose files in the release archive for anyone who would rather place them by hand (see **Install Library** below).

  **They are models, not captures.** Nothing here is a recording of any cabinet, speaker or microphone, and none is named after one. Each is computed by `tools/ir-synth/cabsynth.py` from a documented analytical model — driver/box alignment (second-order sealed, fourth-order vented, first-order dipole for an open back), cone-breakup modes, voice-coil-inductance roll-off, baffle and floor reflections at physical excess path lengths, microphone proximity and directivity, and for the room model four early reflections plus a diffuse tail from an explicitly-seeded LCG. #33 made unambiguous labelling a binding condition on ever shipping synthetic IRs: every filename begins with `modelled_`, and `tests/FactoryIrLibraryTests.cpp` asserts it rather than leaving it to review.

  **Generating them is what cleared the licensing bar.** "Beyond doubt" licensing is very hard to source: a cabinet capture carries rights from the cabinet, from the microphone and from whoever pressed record, the popular free packs carry unclear or non-redistributable terms, and mirrors routinely misstate them. A generated IR removes the question rather than answering it — there is no third-party recording, so there is nothing to trace and no licensor to find. The generator ships with the audio: re-run it, get byte-identical output, compare the SHA-256 in `resources/irs/manifest.json`. All nine are dedicated to the public domain under **CC0 1.0 Universal** (legal code committed at `resources/irs/CC0-1.0.txt`), so no attribution is required of anybody.

  The four bass cabinets are **byte-identical** to the ones bundled with `basilica-audio/Crypta`, generated from the same script and the same model ids.

- **The bundled library installs itself, from inside the plugin** (`src/ir/FactoryIrLibrary.{h,cpp}`, issue #33). The nine IRs plus `LICENSES.md`, `CC0-1.0.txt` and `manifest.json` are now embedded via `juce_add_binary_data`, and the IR browser grows an **Install Library** button that writes them into `IrLibrary::defaultDirectory()` (`Music/Nave/Impulse Responses`) and lists them immediately.

  This is what makes the library reachable. The browser is a directory scanner, so a library that exists only inside the release archive is one the plugin cannot see until the user has found the archive again, found the right folder in it, and copied it to exactly the right path — three chances to end up looking at "No impulse responses found" with the cabinets sitting on disk two folders away. The archive copy stays, for anyone who would rather place the files themselves.

  **Nothing is written without a click.** `IrLibrary::defaultDirectory()` documents that it deliberately creates nothing, and that is unchanged: the button is the only caller, and it is only offered while the library is not already installed intact. "Intact" is checked byte-wise rather than by existence, so a truncated or edited file re-offers the install instead of leaving a broken cabinet in the list — which also makes the action a repair, and makes running it twice a no-op.

  The provenance files travel with the audio rather than staying behind in the repository, because #33's licensing bar is a licence committed *alongside* the audio; an installed copy without it would not meet the bar it was written for. None of the three is an audio file, so the browser never lists them as cabinets.

  Cost: **+130.7 KiB of embedded assets per architecture slice**, i.e. +278 KiB on the universal macOS VST3 binary (62,217,072 → 62,501,712 bytes) and +294 KiB on the AU.

- **`tests/FactoryIrInstallTests.cpp` and four new IR-browser cases** — that the embedded copy is byte-identical to the verified files in `resources/irs/` (the one failure mode an embedded duplicate introduces: drifting away from the audio that `verify_irs.py` and the committed SHA-256 manifest actually vouch for), that installing into an empty folder produces exactly nine browsable cabinets and three provenance files, that a second install writes nothing, that a truncated *and* a deleted file are both detected and repaired, that an installed cabinet loads through the convolution engine and changes the signal, and that a row from a freshly installed library loads into the target slot through the editor's real browser wiring. Every install in the suite targets a temporary directory — the real `Music` folder is never a destination in a test.

- **The bundled set is a decided set, with a stated stability policy** (`docs/adr/0004-bundled-ir-library-curation.md`, issue #33). Nine cabinets, chosen around **pairs** rather than breadth: `guitar-412-cone` / `-edge` / `-room` is one cabinet in three positions (the close+room pair IR Blend needs and the two-position pair Morph needs), `bass-810-cone` / `-edge` is the same for bass, and the remaining four buy structural variety — sealed vs. ported vs. open-back dipole, cone vs. horn — rather than another 4x12 with different EQ. Nine is a **stopping point, not a target**: generated IRs are nearly free in bytes, which is exactly why the number needs a stated reason to stop, since every extra model is another thing nobody has listened to and another file whose bytes a preset may come to depend on.

  **Documented footprint: 133,840 bytes (130.7 KiB) of embedded assets per architecture slice** — 98,700 bytes of audio plus 35,140 of provenance — asserted against the bytes actually compiled into the binary, with a 256 KiB ceiling so a future addition has to be a deliberate one.

  **Release policy, made enforceable.** Presets resolve by a hash of an IR's bytes, so: a bundled IR may be **renamed freely** (the digest does not change, no preset notices); it is **never retuned in place** (a retune ships as a new id and a new file, and the old file stays); **removal is a breaking change** for presets and belongs in a major version; and an **id, once shipped, is permanent**. The nine ids are carried as a literal list in `tests/BundledIrCurationTests.cpp`, which is the ratchet that makes the policy a build failure rather than a paragraph.

- **Every bundled cabinet now carries its stable id in code** (`FactoryIrAsset::stableId`, issue #33) — `"guitar-412-cone"`, the same string `resources/irs/manifest.json` already recorded. It names the **model**, not the audio: it is how documentation, release notes and sibling plugins refer to the same cabinet across a rename, and it is **never** a resolution key, because an identity-based lookup would silently follow a retuned model — the exact failure #42 chose a byte hash to prevent. A test asks the resolution surface directly and asserts an id resolves nothing.

- **`tests/BundledIrCurationTests.cpp`** — six cases covering the set rather than the signals (`tests/FactoryIrLibraryTests.cpp` already measures the audio): that the shipped ids are exactly the nine decided ones with both families and both mic-position pairs intact, that every embedded cabinet's id is unique and matches the manifest entry for the same file (and that the provenance files carry no id), that the id is not derivable from the file name it is meant to survive, that an id cannot resolve anything, that the licence and manifest are embedded **with** the audio and that `LICENSES.md` names every cabinet by file *and* by id and labels each as a model, and that the footprint matches the documented figure.

- **Fixed: the embedded assets were not byte-identical between platforms** (`.gitattributes`, issue #33). Git's default `text=auto` rewrites LF to CRLF in the working tree on Windows, so every embedded *text* asset — `LICENSES.md`, `CC0-1.0.txt`, `manifest.json`, `resources/i18n/de.txt`, the ten factory preset JSONs — was one byte per line larger in a Windows build than in a macOS one. The same commit shipped different bytes depending on who built it, which made `LICENSES.md`'s own claim that the embedded provenance *is* the repository's provenance untrue on Windows. The embedded assets are now marked `-text`.

  **The cabinets were never affected.** A `.wav` contains NUL bytes, so Git always treated them as binary; the preset → IR content hashes (`src/presets/IrReference.h`) never depended on this. Found by the new footprint assertion, which measured 34,919 provenance bytes on Windows CI against 34,137 on macOS — exactly the 782 line endings in the three provenance files.

- `resources/irs/LICENSES.md` gains **Footprint** and **Stability across releases** sections, and its "Adding to the library" checklist now covers assigning a permanent id, registering it in `nave::factoryIrAssets()`, and updating the pinned list and the footprint figure.

- **`tools/ir-synth/` — the generator and the verifier** (`cabsynth.py`, `verify_irs.py`, `README.md`). Standard-library Python 3 only: no numpy, no network access, deliberately, because a generator that needs a pinned scientific stack to reproduce its output is a weaker reproducibility claim than one that needs nothing. `verify_irs.py` measures the shipped `.wav` files as signals — format, clipping, DC, unity peak magnitude response, decay, bandwidth — and fails on any that do not clear the thresholds. It now gates CI on both platforms.

- **`tests/FactoryIrLibraryTests.cpp`** — seven cases that verify the library through the plugin rather than through the measurement script: that `IrLibrary::scan()` (the browser's own scanner) lists all nine, that every filename is labelled as a model, that each decodes with the engine's reader to the documented format, that none clips or carries DC, that each is normalised to `max |H(f)| = 0 dBFS`, that each has faded to digital silence by its last sample rather than being cut off mid-ring, that **the convolution engine loads every one of the nine and audibly changes the signal**, and that the voicings are measurably different from one another (the cone/edge pairs, the dark/bright extremes, the bass/guitar low-end split, and the room model's tail).

- `docs/manual.md` gains a **"The bundled library"** section: what the set contains, where to copy it, that the files are models rather than recordings, and which pairs are built to be blended against each other in the IR A / IR B slots.

- **A preset can reference the impulse response it was made with** (`src/presets/IrReference.{h,cpp}`, `src/ir/IrContentIndex.{h,cpp}`, issue #42, the acceptance bullet split out of #33). In a cabinet-IR plugin the cab dominates the perceived tone, so a preset that recalled every parameter *except* the cabinet was not recalling the sound on its label — it was recalling a filter setting applied to whatever happened to be loaded, silently. Saving a preset now records a fingerprint of each IR slot; loading it puts those cabinets back.

  **The reference is optional and overridable.** A preset saved with no IR loaded records nothing and behaves exactly as before — the written file is byte-identical to what the previous saver produced, with no empty `"ir"` object. Loading a preset and then swapping the cab is the intended gesture, not a fight with the format.

  **The identifier tracks BYTES, not identity** — a SHA-256 of the IR file's audio, the same digest `resources/irs/manifest.json` already records per bundled cabinet. The bundled IRs come out of `cabsynth.py` byte-identically on regeneration, so the reference survives a rebuild of the library; but if a cabinet model is ever *retuned*, the sound changes, and an identity-based id (`"guitar-412-cone"`) would silently follow the retuned file — the preset would keep loading, keep looking correct, and quietly recall a different sound. A byte hash **misses** after a retune, which degrades loudly instead of lying. A human-readable name travels beside the hash purely for the message; nothing ever resolves by name, which is also why renaming or moving an IR does not break a preset that references it.

- **A referenced IR that is missing never fails the preset** (issue #42). The parameters load in full, the IR slots are left exactly as they were, and a non-modal notice under the IR bay names what was expected — *"This preset was made with "Modelled 4x10 Horn" (IR A), which is not in your IR library."* — adding how to get it when the missing cabinet is one of Nave's own (see #45 below, which made that case unreachable except on a write failure). **Nothing is ever substituted**: a nearby or similarly-named IR loaded in its place would reintroduce exactly the silent-wrong-sound failure the content hash exists to prevent. The notice is a `juce::Label`, not a dialog: the preset *did* open, so there is nothing to confirm and nothing to block on. It clears on the next preset load or the next manual IR change.

- **Three factory presets now reference bundled cabinets** — *Even Blend* and *Touch of Room Mic* (`4x12 Ceramic Cone` + `4x12 Room 1m`, the "close+room" pair their own entries in `docs/presets.md` describe, at the two documented blend ratios) and *Mic Morph* (`4x12 Ceramic Cone` + `4x12 Ceramic Edge`, two positions on the *same* cabinet, which is the only material Morph is meaningful on). All three were previously silent no-ops out of the box: `docs/presets.md` said in as many words that they "only become audible once something real is loaded into slot B". The remaining seven reference nothing, deliberately — see the note below.

- **A preset's IR reference now resolves from the embedded bundle as well as the library folder** (`src/ir/BundledIrSource.{h,cpp}`, issue #45). The three factory presets above referenced content that was already inside the binary, yet a first-run user met a notice on them until they had pressed **Install Library** — a step they did not ask for, to hear a *factory* preset the way it was made. They now resolve out of the box, with nothing on disk.

  **Precedence: the user's library first, the embedded copy only after it.** The ordering picks which *file* the slot points at and never which *sound* comes out — a digest can only match bytes equal to it, so when both sources hold a reference they hold the same audio, and there is no "the two sources disagree" case to surface. The user's own copy wins because it is the one they can see, rename, move or replace; preferring the invisible one would make **Install Library** pointless.

  **There is still exactly one decode path.** The objection to an embedded resolution path was that it would be a second way to turn bundled content into engine samples, and two paths to one audible outcome drift — one grows a normalisation or a sample-rate conversion the other does not. So nothing decodes from memory: the embedded bytes are written to `<user app data>/Basilica Audio/Nave/Bundled Impulse Responses` and handed to the same `loadImpulseResponseFromFile()` a browser selection uses. That also keeps the stored IR path an honest path to a real file, so re-saving the preset re-derives the same digest and a session reload can still find the audio.

  **The embedded copy is a resolution source, not a library.** It is never scanned, never listed and never offered; it only ever answers an explicit reference to specific bytes, and it is keyed by digest alone, so a user preset can only reach bytes it could equally have named. Its cache folder is deliberately *not* `Music/Nave/Impulse Responses` — writing there would be the silent install the plugin refuses to perform, and would put files the user never chose into their own listing. **Install Library** keeps its single, unchanged meaning. The cache is reconstructible: deleting it costs nothing.

- **Every IR-reference lookup now has exactly one defined outcome** (issue #45): *not referenced* (no digest), *already loaded* (the slot is those bytes — no reload, no glitch), *library*, *bundled*, or *not found*. A malformed digest is deliberately a **miss** rather than "no reference": the preset meant to name an IR and failed to, and saying so is more honest than pretending it named nothing. The not-found path performs **no audio operation at all** — the slot keeps the samples it had, which is why it cannot produce a NaN, a discontinuity or a dropout — and that now includes the case where the embedded copy exists but cannot be written to disk. The notice's hint changed accordingly: a bundled cabinet reaching the miss path no longer means "you have not installed the library", so it says the copy could not be written out and points at the other route to the same files.

- **`tests/BundledIrResolutionTests.cpp`** — fifteen cases pinning the above: that the embedded source indexes the nine cabinets and *not* the three provenance files (a preset must not be able to resolve its IR slot to a Markdown file), that materialising is byte-exact, idempotent and repairs a tampered file, that every bundled digest resolves to its own bytes, that all five lookup outcomes are reachable and exclusive, that an unwritable cache degrades to a miss with the preset still opening, that a miss leaves the engine's IR bit-identical and the render finite and in range, that a factory preset resolves with nothing installed and its reference survives a re-save, that an installed library takes precedence and the embedded source is not even reached, that **both sources put sample-identical audio into the engine**, that a bundled cabinet cannot be shadowed by a file wearing its name, that a user's own copy under any other name is used instead, and that a retuned cabinet still misses loudly. Nothing is wall-clock sensitive, and no test writes into the real user location.

- **Backward compatibility in the direction that gets forgotten: a preset written by this build opens in an older one.** The format tag stays `basilica-preset-1` and the IR reference is an added optional top-level key. That is deliberate and load-bearing: the v1 loader validates exactly two fields (`format`, `plugin`) and reads every other key by name, so an unknown key survives validation and is ignored — but a bumped tag would have made every build already in the field refuse the file outright, turning graceful degradation into a hard failure to open. `tests/V1PresetLoaderReplica.h` reproduces the v1 parse path verbatim (from `src/presets/PresetManager.cpp` at commit `2afb1ac`) so a v2 preset can actually be run through it in-process, and a test pins that `presetFormatTag` still reads `basilica-preset-1`.

- **`PresetManager` grew two generic extra-field hooks, not an IR field** (`captureExtraFields` / `applyExtraFields`). The preset system is copied verbatim into sibling plugins, so it carries Nave's IR reference without ever learning what an impulse response is — the same arrangement as the existing `migrateFromSchemaVersion` hook.

- **17 new tests** (`tests/PresetIrReferenceTests.cpp`, 292 assertions): that the hash is stable across repeat computation and identical for the same bytes under a different name in a different folder, and that every bundled IR's digest matches the committed manifest; that the content index resolves by bytes and keeps resolving across a rename; that a v1 preset loads here with every parameter intact and the IR slots untouched; that a resolvable reference selects that IR **and the audio reaches the convolution engine** (compared against the file's samples, not against a path property); that a missing reference loads the parameters, leaves the slot's samples bit-identical, substitutes neither the decoy sitting next to it in the same folder nor anything else, and raises a notice naming what was expected; that the notice clears when a subsequent preset resolves cleanly; that a v2 preset round-trips save → load → save byte for byte; that a rename carries the reference across unchanged; and that every factory reference resolves against the bundled library as *embedded in the binary*, while the same presets with the library not installed still open with their parameters and say what is missing. None of it is wall-clock sensitive.


### Changed

- **Renaming a user preset now preserves the whole document rather than rebuilding it.** `renameUserPreset()` previously stamped the *current live* parameter values and this build's `pluginVersion` into the renamed file and then copied the original's parameters back over the top. It now copies every property and replaces only `name`, so a rename relabels a preset and changes nothing else — which is also what keeps a plugin-specific extra field (the IR reference) from being silently dropped or re-recorded by a rename.
- The macOS and Windows release archives now stage an `Impulse Responses/` folder alongside `AU/`, `VST3/` and `Standalone/`, containing the nine IRs, `INSTALL.txt`, `LICENSES.md`, `CC0-1.0.txt` and `manifest.json`. `INSTALL.txt` now leads with the in-plugin **Install Library** button and presents the hand-copy route as the alternative it has become.

### Notes

- **The bundled IRs have not been listened to.** They are verified by measurement — response curves, DC, normalisation, decay, engine load, voicing spread — and labelled as such. Whether the set is the *right* set for the plugin's heavy-music focus, and whether each cabinet is musically convincing, is issue #33's remaining open question and needs ears.
- **Seven of the ten factory presets still reference no IR, on purpose.** The three that do (*Even Blend*, *Touch of Room Mic*, *Mic Morph*) are recipes for a specific *pair* of captures; the other seven are LoCut/HiCut/Distance/Mix recipes meant to apply to whatever cabinet the player already has, and pinning one to them would turn a tone-shaping starting point into a named cab sound that nobody has listened to. Same reasoning as the note above: the set has been measured, not heard.

## [0.5.0] - 2026-08-20

### Fixed

- **Audio-thread `juce::dsp::Convolution::reset()` breaking the convolver's single-producer queue contract, aborting hosts** (#34). `CabConvolutionEngine::process()` cleared IR B's convolver from the audio thread whenever Blend crossed from disengaged to engaged. In JUCE 8.0.14 `Convolution::reset()` is not a passive state clear but a background-message-queue *producer* (`Impl::reset()` -> `destroyPreviousEngine()` -> `BackgroundMessageQueue::push()`, documented "only safe to call from a single thread at a time" and wrapping a single-producer `AbstractFifo`), and the message thread produces into that same per-instance queue from every slot-B loader path. An IR B load, gain-mode, min-phase or align change landing at the same moment as a Blend re-engagement therefore gave two concurrent producers: a queue slot could be published before it was written, and JUCE's convolution loader thread then invoked a default-constructed `FixedSizeFunction` - `std::bad_function_call` on a thread with no reachable catch handler, i.e. an immediate `abort`. This is the same crash class as #27 but a different producer, which #27's `messageThreadMutex` structurally could not cover, because the audio thread must never take that mutex. Observed intermittently under `pluginval --strictness-level 10` on macOS during its layout-restore phase, which automates parameters while re-preparing the processor.

  The audio thread is now out of the producer set entirely: `process()` calls exactly one `juce::dsp::Convolution` method, `process()`. Where IR B's convolver previously needed resetting, the engine instead keeps it running on a **silenced** input for one impulse-response length after the branch goes inactive ("silent flush"). A convolver is a finite-memory LTI system, so once its IR's worth of zero samples has been pushed through it, its output can no longer contain any contribution from pre-disengagement input - which is exactly the stale-overlap-add-tail guarantee #12 needed. The cost is bounded by construction: at most one extra convolution per block, for at most one IR length after a disengagement, i.e. never more than what Blend > 0 already costs, and exactly zero at the default Blend 0%. Re-engaging inside the flush window is smoother than the reset was, since the residual tail keeps decaying instead of being truncated.

  The reproduction test then exposed a *second*, narrower producer pair, which the fix above does not cover and which predates #18: `Convolution::processSamples()` itself calls `ConvolutionEngineQueue::postPendingCommand()`, so an IR load issued from the message thread while the audio thread is processing leaves a window - between the shared `pendingCommand` slot being written and being pushed - in which both threads push. This is JUCE's own design, and `juce_Convolution.h` gives the answer directly: "If you need to load new impulse responses during processing the load() calls must be synchronised with process() calls, which in practice means making the load() call from the audio thread. The loadImpulseResponse() functions *are* wait-free and are therefore suitable for use in a realtime context." The engine now follows it: the message thread still does all the expensive, allocating preparation (resampling, min-phase, inter-IR alignment, loudness matching) and then merely *stages* the finished buffer behind a `juce::SpinLock`; `process()` picks it up with a `ScopedTryLockType` - which never blocks, a contended block simply defers the load by one block - and performs the wait-free `loadImpulseResponse()` itself. While audio is running, the audio thread is now the only thread that touches a live convolver. `prepare()` drains any staged load directly, since JUCE requires the IR to be loaded before `prepare()` and `prepare()` is by contract never concurrent with `process()`.

  `CabConvolutionEngine::reset()` was a third, unreported instance of the same defect - it calls `Convolution::reset()` on both slots and was documented as audio-thread-safe. It is now serialised behind the same `messageThreadMutex` as the other host-callback entry points, and documented as message-thread-only. This adds no lock to the audio thread: `AudioProcessor::reset()` is a host *control* callback in the same family as `prepareToPlay()` - JUCE's VST3 wrapper calls it from `setProcessing(false)`, and its AU wrapper's `Reset()` calls `prepareToPlay()` (which allocates) immediately before it.

  Red-verified: the pre-fix engine crashes under `tests/AudioThreadConvolutionResetTests.cpp` (6 aborts/segfaults in 23 runs, both `SIGABRT` and `SIGSEGV`). The reset half of the fix alone brought that to 1 crash in 60 runs - the residual producer pair above; with both halves the test runs clean.
- **Knobs are keyboard-operable, with practical step sizes** (#31, closes #5). `FilmstripKnob` never opted back into keyboard focus — `juce::Slider` ships `setWantsKeyboardFocus(false)` in JUCE 8.0.14 — so Tab never reached the six knobs, the WCAG 2.4.7 focus ring in `paint()` could never show, and key events never fired. Even when focused, the stock `keyPressed` stepped by the raw parameter interval (0.1 over Mix's 100-unit range) and ignored Shift. `src/gui/KeyboardSteps.h` adds the suite-reusable WAI-ARIA-style stepping helper (Arrow 1 %, Shift+Arrow 0.1 % fine, PageUp/Down 10 %, Home/End extremes) with proportional-domain stepping and interval snapping preserved; `tests/gui/EditorAccessibilityTests.cpp` pins focusability of all six knobs plus the scale button, the coarse/fine/page/home-end stepping on Mix, and Ctrl/Cmd passthrough.

### Changed

- **#12's stale-overlap-tail regression test rebuilt, having been verified vacuous** (#34). Its previous form drove three 8192-sample blocks (loud/engaged, silent/"disengaged", silent/re-engaged), but `process()` treats the IR B branch as engaged when *either* end of Blend's smoothing ramp is above the epsilon - so the middle block still ran the convolver, and fed it sixteen IR lengths of silence, which decays the tail all by itself. It passed unchanged with the mechanism it asserts deleted outright. The replacement uses blocks shorter than Blend's 50 ms ramp and keeps the input loud while the ramp runs down, so the branch is genuinely frozen holding a fresh, high-energy tail before re-engagement; it fails at 30x the null tolerance without the flush. Two further tests pin that the flush itself is inaudible (a disengaged Blend still nulls bit-accurately against the input while a flush is running) and that re-engaging mid-flush introduces no sample-to-sample step beyond what either steady state produces on its own.

### Added

- **IR browser** (issue #1's final code-scope item): a per-slot **Browse...** button opens a full-editor overlay that lists every `.wav`/`.aiff` under a user-chosen IR library folder (recursive background scan on a dedicated thread, 2000-file cap, deterministic sort), with audition-on-select (arrowing through the list swaps IRs live), Return/double-click to load-and-close, Escape/scrim-click to dismiss, a case-insensitive substring filter, and full keyboard/AT operability (focus ring on the list, accessible row names, slot-specific button titles). The library folder persists in the plugin state (`irLibraryFolder` property, default `Music/Nave/Impulse Responses`). New backbone in `src/ir/IrLibrary.{h,cpp}` (pure scan helpers + restartable background scanner) and `src/gui/IrBrowserPanel.{h,cpp}` (suite-reusable overlay styled via `BasilicaLookAndFeel`), covered by 16 new tests (`tests/IrLibraryTests.cpp`, `tests/gui/IrBrowserPanelTests.cpp`). No bundled IR content ships with it - see issue #1's closing note on licensing-safe curation.

## [0.4.0] - 2026-08-19

The M3 GUI release: the functional slider/toggle/combo-box editor is replaced by the
photoreal skeuomorphic faceplate editor, following `basilica-audio/silentium`'s M3
pilot pattern (PR #23, merged after the pilot sign-off that gated it).

### Added

- **Photoreal skeuomorphic GUI (M3)** - replaces the functional slider/toggle/combo-box editor with a custom editor built from pre-rendered Blender assets (the suite's gui-pipeline renders, copied into `resources/gui/` and embedded via BinaryData so the repo stays self-contained): a stone/gunmetal faceplate with three engraved bays (tone, character, output - see `.scaffold/gui-assets/faceplate-nave-v1/layout-manifest.json`), brass filmstrip knobs (128 frames, -135deg..+135deg) for the six continuous parameters (LoCut, HiCut, IR Blend, Distance, Mix, Level), and dual IR-loader slots (A/B) wired to the processor's real IR-file-slot state. See `docs/gui-preview.png` for the rendered result.
- **Suite-reusable GUI component family** (`src/gui/`), ported from Silentium's M3 pilot: `FilmstripKnob`, `FilmstripToggle`, `AnalogMeter`, `BasilicaLookAndFeel` (gold serif labels with a WCAG-AA-verified backing chip), and `ImageDensity.h` (@1x/@2x asset tier selection).
- **Stepped window scaling** (100/150/200%, persisted as a `uiScaleStep` property on the APVTS tree, round-tripping through host session save/reload).
- New GUI test suite (`tests/gui/`): layout-manifest conformance, filmstrip frame math, meter ballistics, accessible names and WCAG contrast, editor construct/destroy, and an offscreen editor snapshot verified non-blank.

### Changed

- **The v0.3.0 plain-style editor controls are superseded by the photoreal editor and ship without dedicated on-screen controls in this asset wave**: the IR B Trim/IR B Delay knobs, the Blend Mode/IR Align/IR Gain Match/LoCut Slope/HiCut Slope combo boxes, and the IR B Polarity/IR A Min-Phase/IR B Min-Phase/Distance Air toggles. All eleven parameters remain fully host-automatable and reachable through the host's generic parameter view - the same interim policy sibling Silentium documented for its v0.4.0 engine parameters. Dedicated photoreal controls arrive with a later asset wave.

## [0.3.1] - 2026-07-31

Crash-fix patch release.

### Fixed

- **Cross-thread race in `CabConvolutionEngine` crashing hosts during automation** (#27). The engine's message-thread-only methods had two unsynchronized entry points - the host's `prepareToPlay()` thread and JUCE's async-updater message thread - which could concurrently call `juce::dsp::Convolution::loadImpulseResponse()`. Its background queue push is only safe from a single thread at a time; concurrent callers corrupted the queued command slots and the loader thread crashed with `std::bad_function_call` (reproduced twice in CI at 96 kHz under pluginval's Automation test). All message-thread-only methods are now serialized behind a mutex that the audio thread never touches - no realtime-safety or behavioral change. Red-verified: the unfixed engine reproduces the crash under a cross-thread reprepare/automation stress test; the fixed engine survives 30+ runs clean (`tests/CrossThreadReprepareTests.cpp`).

### Documentation

- New "Under the hood" engineering section, explicit latency statement, and known-limitations section in the manual; corrected the zero-latency claim to distinguish the stock JUCE engine (Crossfade) from the custom morph convolver path.

## [0.3.0] - 2026-07-27

"First-class cab engine". Nave becomes the only open IR loader whose two-IR blend is a true mic-position morph - comb-free at every blend value - and closes the gaps that kept it from being a flagship: sessions now embed their IR audio instead of only a file path, IR alignment is a measurement rather than a heuristic, and IR levels can be matched by loudness rather than by raw energy.

**Every new parameter defaults to a neutral value, so a v0.2 session or preset renders bit-identically after upgrading** - pinned by golden-render null tests, including a blend-engaged session with real IRs in both slots.

### Added

- **Mic-morph IR blending** (`blendMode` = Morph). Instead of crossfading two convolvers, the morph decomposes each IR into a minimum-phase magnitude and a bulk delay, interpolates those separately, and runs the resynthesised result through a single custom convolver. Because only one IR is ever in the signal path there is nothing to comb against - the failure every crossfading loader has at Blend 50%. Measured: a 7-sample-offset IR pair combs 82 dB when summed naively; morphed at 50/50 the magnitude tracks the original within 1.0 dB (99th percentile, below 8 kHz). Interpolating log-magnitude (a geometric mean) keeps shared resonances at full level instead of dipping; interpolating the bulk delay separately makes a Blend drag glide in time like a mic physically moving. Resynthesis runs on a coalescing worker thread; the audio thread never waits for it and never takes a lock. Morph minimum-phases both endpoints by construction, so Blend 0% is the minimum-phase IR A rather than raw IR A - which is why `blendMode` defaults to Crossfade and switching is an opt-in change of character.
- **`MorphConvolver`**, a custom uniformly-partitioned overlap-save convolver whose IR can be exchanged mid-signal without a click. One shared frequency-domain delay line of input spectra feeds two filter-spectra sets; publishing runs both against that shared history and crossfades the outputs, so there is no state reset at all. `juce::dsp::Convolution` cannot do this - its `loadImpulseResponse()` is a hard engine swap. Measured: nulls against direct time-domain FIR convolution below 1e-5 at IR lengths 1/173/255/256/257/512/1024/16384, exact zero latency, chunk-size invariance at the single-precision rounding floor.
- **IR audio embedded in the session** (state schema v2). Through v0.2 a saved project stored only the IR files' absolute paths, so moving the project, handing it to a collaborator, or opening it on another machine silently replaced the cabinet with a delta IR - no error, no visible sign. The audio is now stored gzip'd in the plugin state, with paths kept alongside as display and relocation metadata; embedded audio wins on load. Measured: a session whose IR files are deleted after saving reproduces the original render below -80 dBFS. IRs longer than 10 s per slot stay path-only.
- **Precise IR alignment** (`alignMode` = Precise, the default for new instances). Replaces the 20%-of-peak onset heuristic with FFT cross-correlation, sub-sample peak refinement, fractional-delay application, and automatic polarity detection. The heuristic fails exactly where it matters most - two captures of one cabinet whose transients rise at different rates cross a relative threshold at different points, so the "aligned" result still combs. Measured: offsets of 7, 37.25 and 0.5 samples all recovered within 0.1 samples; an inverted, delayed capture is detected and corrected, taking the 50/50 blend from -5.8 dB of cancellation to 0.0 dB against the ideal.
- **Loudness-matched IR normalisation** (`irGainMode` = Loudness). Scales each IR by its ITU-R BS.1770 K-weighted energy instead of raw energy, so A/B-ing two IRs compares tone rather than level. Measured: a bright short capture and a dark long one land within 0.5 dB of each other under white-noise excitation, against more than 1 dB apart under Energy mode.
- **Per-slot IR B controls**: `irBTrim` (-24 to +24 dB), `irBPolarity`, and `irBDelay` (+/-5 ms). The delay is dual-sided - the B branch delays by max(d, 0) and the A branch by max(-d, 0) - so both delay times are non-negative, both processors are skipped entirely at 0 ms, and the mapping stays continuous through zero.
- **Per-slot minimum-phase transform** (`irAMinPhase`, `irBMinPhase`), for mixing IRs captured by different vendors without phase cancellation. Never destructive: the raw IR is retained, so switching back restores the original exactly.
- **Distance Air** (`distanceAir`): the time-of-flight component of mic distance, 2.9 ms at Distance 100%, on top of the existing tonal model. Measured within 0.02 ms at 25/50/100%. Off by default.
- **24 dB/oct LoCut and HiCut** (`loCutSlope`, `hiCutSlope`). Measured: -24.40 dB one octave below a 400 Hz LoCut at 24 dB/oct, -12.42 dB at 12 dB/oct. Switching slope crossfades two independently primed filter chains over 10 ms.
- **Mono-in/stereo-out bus support**, so a mono DI fills a stereo bus instead of playing out of one side.
- **Two new factory presets**: "Mic Morph" and "Tight Stack".
- **New test suites**: `MorphConvolverTests`, `MorphEngineTests`, `MinPhaseTests`, `IrStateTests`, and `AllocationGuardTests` - the last replacing the global allocator to prove `process()` allocates nothing with every feature engaged.

### Changed

- **`getTailLengthSeconds()` now reports the longer loaded IR** instead of 0. Reporting 0 told the host the plugin had no tail, so bounce, freeze and bypass operations truncated a decaying cabinet the moment the source stopped.
- **Filter coefficient updates are allocation-free and run every 32 samples** rather than once per block. v0.2's `*state = *IIR::Coefficients<float>::make...` heap-allocated a ref-counted object on the audio thread on every engaged block; `ArrayCoefficients` returns a plain `std::array` by value and is assigned into storage allocated once in `prepare()`. Verified: restoring the v0.2 idiom produces 512 audio-thread allocations in the guard's measurement window, against zero now.
- **Blend, Mix, IR B Trim and IR B Polarity gains advance per sample** rather than being stepped once per block, removing zipper noise on fast moves at large block sizes. Static settings are unchanged.
- **Editor** gains the new controls in the existing plain style. The custom look-and-feel remains a later milestone.

### Fixed

- **`FractionalDelay` was indexing its four-tap Lagrange window one sample early**, so every delay in the engine was short by exactly one sample. Found by the Distance Air measurement.

### Notes on behaviour

- **Three switches briefly reset the convolution engine** when changed: IR Gain Match, the per-slot Min-Phase toggles, and IR Align. `juce::dsp::Convolution` has no crossfade hook - loading an IR resets it - and the dual-instance machinery that would hide this is deliberately scoped to the morph path only in this release. These are rare, stepped configuration changes, and v0.2 already reset audibly on every IR load. Click-free IR exchange is guaranteed on the morph path; every continuous control (Blend, Mix, Trim, Polarity, Delay, Distance, and the slope switch) stays click-free.
- **Loudness matching is exact for spectrally flat material and approximate for coloured program material**, since K-weighted IR normalisation equalises the weighted IR energy rather than the weighted output level.


## [0.2.0] - 2026-07-16

Deep-dive voicing pass (research-derived, sourced from manuals/forums/physics standards - not measured hardware, see `docs/design-brief.md`'s Honesty section) plus the suite's first M2 preset system implementation (pilot for the other 11 plugins), a German frame-string localisation, and an app icon. Also folds in a run of fixes/housekeeping commits merged after v0.1.0 that never got their own release.

### Changed

- **Distance's low-shelf taper is now front-loaded, not linear** (`docs/design-brief.md`'s "Distance" module spec): real proximity effect concentrates most of its audible change early in a mic's travel and saturates, rather than growing evenly - `CabConvolutionEngine`'s low-shelf cut now scales through an "ease-out" power curve (`1 - (1 - normalisedDistance)^1.8`) instead of plain-linear-in-dB. The high-shelf keeps its linear taper (a deliberate asymmetry - see `docs/architecture.md`'s "v0.2.0 Distance taper" note). **This is parameter-behavior-breaking pre-1.0**: a session with Distance at, say, 60% will sound different after this update, even though the parameter's own range/default are unchanged and no migration is needed (see the design brief's Versioning section).
- **Doc/manual wording**: replaced "air-absorption darkening" framing for Distance's high-shelf with a directivity-first explanation (`docs/manual.md`, `docs/architecture.md`, `README.md`) - the audible effect is real, but at typical reamping distances it's driven far more by loudspeaker directivity than literal atmospheric absorption.
- **LoCut/HiCut ranges (20-800 Hz / 2-20 kHz) are now explicitly documented as a deliberate keep**, not an unexamined default, after comparison against the closest structural reference plugin (Ignite Amps NadIR: 10-400 Hz / 6-22 kHz) - see `docs/architecture.md` and the new named regression test in `tests/EngineTests.cpp`. No range or default values changed.

### Added

- **M2 preset system** (`.scaffold/specs/preset-system-m2.md`, binding suite-wide spec - Nave is the pilot implementation): `src/presets/PresetManager` (factory presets embedded via BinaryData, user presets on disk, load/save/rename/delete, dirty-state tracking, prev/next navigation, single-file and zip-bank import/export, user-preset-wins-over-factory default resolution) and `src/presets/PresetBar` (the editor strip, docked at the top of the existing v0.1/v0.2 layout). Written with no Nave-specific coupling beyond a small config struct, documented as a sibling-plugin replication recipe in `docs/preset-system-notes.md`.
- **8 factory presets** (`presets/factory/*.json`, documented in `docs/presets.md`): Default, Tame the Fizz, Live Stage, Dark Vintage, Pushed Back in the Room, Touch of Room Mic, Even Blend, Parallel Cab (Blended Dry) - sourced starting points from `docs/design-brief.md`, tunable/auditionable, not claimed as hardware-matched.
- **German frame-string localisation**: `resources/i18n/de.txt`, selected automatically via `SystemStats::getUserLanguage()` for PresetBar's labels/menus/dialogs. Parameter/DSP terminology (LoCut, HiCut, Distance, Mix, Level, Hz, dB, %) is never translated, in this pass or any future one.
- **App icon wired into the plugin binaries** (`ICON_BIG` in `CMakeLists.txt`, pointing at the icon asset added in v0.1.0's branding pass) - previously only used in docs/README, not embedded in the built AU/VST3/Standalone.
- `docs/design-brief.md` and `docs/research-notes.md`: the sourced design brief and research notes this release's voicing/doc changes are derived from.
- Manual now notes that loading two different real-world IRs can land at different output levels because `Convolution::Normalise::yes` is an energy normalisation, not a perceptual loudness match - pointing at Level as the fix (`docs/manual.md`).
- New Catch2 coverage: Distance taper front-loading/monotonicity test, a fixed-point taper regression snapshot, a named LoCut/HiCut range-guard test, and 16 preset-system tests (`tests/PresetManagerTests.cpp` - round-trip, forward-tolerant import, wrong-plugin/wrong-format refusal, factory preset integrity, default resolution order, dirty-flag lifecycle, prev/next wrap-around, rename/delete guards, single-file and bank import/export).

### Fixed

Carried over from commits merged after the v0.1.0 tag that never shipped in a release:

- **`convolutionB` not reset on Blend's disengaged->engaged transition** (#12, PR #18): unlike LoCut/HiCut/Distance, IR B's convolution engine kept no history of its own bypass state, so its internal overlap-add tail could go stale (frozen, not decaying) while Blend was disengaged and then leak into the output the moment Blend re-engaged. `CabConvolutionEngine` now tracks `blendEngagedPreviously` and calls `convolutionB.reset()` on the same disengaged->engaged transition the other stages already handle.
- **Reloading IR A after IR B silently invalidated IR B's phase alignment** (#13, PR #18): `setImpulseResponse()`/`loadDefaultImpulseResponse()` recorded IR A's new onset as the phase-alignment reference but never re-ran IR B's alignment against it, leaving an already-loaded IR B aligned to a stale, overwritten onset (reintroducing comb-filtering on the next Blend crossfade). `CabConvolutionEngine` now retains a copy of IR B's raw, pre-alignment buffer and automatically re-aligns it whenever IR A's reference onset changes.

### Other

- Housekeeping merged between v0.1.0 and this release, honestly summarised rather than omitted: branding/icon assets added and embedded in README/manual (#9, #14), a tag-triggered signed release CI workflow (#10), a marketing-copy reframe from "symphonic metal" to "heavy music" (#15), and a README fix pointing at the Releases page instead of a stale "no releases yet" note (#17).

## [0.1.0] - 2026-07-14

### Added

- Project bootstrap: README, license, contributing guide, architecture and build docs, ADRs, and CI workflow.
- DSP core: initial working Nave signal path (Convolution -> LoCut -> HiCut -> Dry/Wet Mix -> Level) with unit tests.
- **IR Blend**: a second, independently loadable impulse response slot (IR B) and an `IR Blend` parameter that crossfades between IR A and IR B (e.g. two cabs, or two mic positions on the same cab). Defaults to 0% (IR A only), bit-identical to the v0.1 single-IR signal path.
- **Inter-IR phase alignment**: loading IR B automatically time-shifts it so its transient onset lines up with IR A's, preventing comb-filtering when the two are blended together (`src/dsp/IrAlignment.{h,cpp}`).
- **Distance**: a simulated mic-to-cab distance control (post-convolution, pre-LoCut/HiCut) combining a proximity-effect low-shelf cut and a high-frequency "air absorption" high-shelf cut, both scaling with the parameter. Defaults to 0% ("off"), the same explicit-bypass-at-the-extreme pattern used by LoCut/HiCut, so the default state stays a true passthrough.
- Editor: "Load IR B..."/"Default" controls and an IR B file-name label alongside the existing IR A controls, plus IR Blend and Distance knobs.
- Broadened Catch2 test coverage: sample-rate sweep (44.1-192 kHz) null and finite-output tests, mono/stereo/unsupported bus-layout tests, long-run (2000-block and 300-block-with-loaded-IRs) NaN/Inf stability soak tests, and full unit coverage for IR Blend, Distance, and IR-onset-alignment behaviour.
- `docs/manual.md`: a full user manual (signal flow, parameter reference, usage tips).

### Deferred

- **IR browser + bundled IR library** (tracked in issue #1, left open): shipping a curated, bundled set of cabinet IRs requires either licensed real-world captures (an asset-sourcing/licensing task, not a DSP task) or synthetic placeholder IRs that could be mistaken for real captures - neither was implemented in this pass. IR Blend, Distance emulation, and inter-IR phase alignment - the DSP-engineering parts of that issue - are implemented; see the issue comment for the full rationale.
