#include "PluginProcessor.h"
#include "ir/IrContentIndex.h"
#include "ir/IrLibrary.h"
#include "params/ParameterIds.h"
#include "presets/IrReference.h"

#include <catch2/catch_test_macros.hpp>

#include <thread>

// NAVE-12 / suite thread audit: no triggerAsyncUpdate() from a non-message
// thread, and the library index must not read files that cannot match.
namespace
{
    struct TempDir
    {
        TempDir()
            : root (juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getChildFile ("nave-thread-handoff-tests")
                        .getNonexistentSibling())
        {
            REQUIRE (root.createDirectory().wasOk());
        }
        ~TempDir() { root.deleteRecursively(); }
        juce::File root;
    };
}

TEST_CASE ("A parameter change from a non-message thread does not arm the AsyncUpdater", "[thread][state]")
{
    NaveAudioProcessor processor;

    // The startup preset arms one update on the message thread; drain it.
    for (int i = 0; i < 100 && processor.isReconfigurePending(); ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);

    REQUIRE_FALSE (processor.isReconfigurePending());

    // Stand-in for host automation delivered on the audio thread.
    std::thread worker ([&processor]
    {
        auto* parameter = processor.apvts.getParameter (ParamIDs::irAMinPhase);
        parameter->setValueNotifyingHost (1.0f);
    });
    worker.join();

    // Queued through the atomic flag only: the AsyncUpdater itself must not
    // have been triggered from the worker.
    CHECK (processor.isReconfigurePending());

    // The message-thread poller drains it.
    for (int i = 0; i < 100 && processor.isReconfigurePending(); ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);

    CHECK_FALSE (processor.isReconfigurePending());
}

TEST_CASE ("A parameter change on the message thread still reconfigures", "[thread][state]")
{
    NaveAudioProcessor processor;
    processor.apvts.getParameter (ParamIDs::irAMinPhase)->setValueNotifyingHost (1.0f);

    for (int i = 0; i < 100 && processor.isReconfigurePending(); ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);

    CHECK_FALSE (processor.isReconfigurePending());
}

TEST_CASE ("IrContentIndex hashes only files of the expected size", "[ir-library]")
{
    TempDir dir;

    // Twenty same-looking files of different sizes plus the target.
    for (int i = 0; i < 20; ++i)
        REQUIRE (dir.root.getChildFile ("other" + juce::String (i) + ".wav")
                     .replaceWithText (juce::String::repeatedString ("x", 10 + i)));

    const auto target = dir.root.getChildFile ("target.wav");
    REQUIRE (target.replaceWithText (juce::String::repeatedString ("y", 500)));
    const auto digest = basilica::presets::contentHashOfFile (target);

    basilica::ir::IrContentIndex index;
    index.setSearchRoots ({ dir.root });

    // Unknown size: every candidate is read.
    CHECK (index.findByContentHash (digest).getFullPathName().toStdString() == target.getFullPathName().toStdString());
    CHECK (index.getHashedFileCount() == 21);

    // Known size: only the one file of that size is read.
    index.clearCache();
    CHECK (index.findByContentHash (digest, target.getSize()).getFullPathName().toStdString() == target.getFullPathName().toStdString());
    CHECK (index.getHashedFileCount() == 1);
}

#if ! JUCE_WINDOWS
TEST_CASE ("scan terminates on a symlink cycle", "[ir-library]")
{
    TempDir dir;
    const auto sub = dir.root.getChildFile ("sub");
    REQUIRE (sub.createDirectory().wasOk());
    REQUIRE (sub.getChildFile ("cab.wav").replaceWithText ("x"));
    REQUIRE (dir.root.createSymbolicLink (sub.getChildFile ("loop"), true));

    const auto results = basilica::ir::IrLibrary::scan (dir.root);
    CHECK (results.size() >= 1);
    CHECK (results.size() <= 2);
}
#endif
