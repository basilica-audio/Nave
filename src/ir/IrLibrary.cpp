#include "IrLibrary.h"

#include <algorithm>

namespace basilica::ir::IrLibrary
{
    juce::File defaultDirectory()
    {
        return juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                    .getChildFile ("Nave")
                    .getChildFile ("Impulse Responses");
    }

    juce::File bundledCacheDirectory()
    {
        auto root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);

       #if JUCE_MAC
        // JUCE 8.0.14 maps userApplicationDataDirectory to "~/Library" on
        // macOS (juce_Files_mac.mm), not to "~/Library/Application Support",
        // so the platform's actual convention has to be spelled out here.
        // On Windows the same enum already yields %APPDATA%, and on Linux
        // ~/.config, both of which are the right place as they stand.
        root = root.getChildFile ("Application Support");
       #endif

        return root.getChildFile ("Basilica Audio")
                   .getChildFile ("Nave")
                   .getChildFile ("Bundled Impulse Responses");
    }

    bool isImpulseResponseFile (const juce::File& file)
    {
        // hasFileExtension() takes a semicolon-separated list and matches
        // case-insensitively (JUCE 8.0.14 juce_File.h), so this single call
        // covers .wav/.WAV/.aif/.aiff and every case mix in between.
        return file.hasFileExtension ("wav;aif;aiff");
    }

    juce::Array<juce::File> scan (const juce::File& root,
                                  int maxFiles,
                                  const std::function<bool()>& shouldAbort)
    {
        juce::Array<juce::File> results;

        if (! root.isDirectory() || maxFiles <= 0)
            return results;

        for (const auto& entry : juce::RangedDirectoryIterator (root, true, "*", juce::File::findFiles,
                                                                     juce::File::FollowSymlinks::noCycles))
        {
            if (shouldAbort != nullptr && shouldAbort())
                return {}; // aborted scans yield nothing, never a partial listing

            const auto file = entry.getFile();

            // Two hidden checks, deliberately: entry.isHidden() honours the
            // platform's own convention (the hidden attribute on Windows,
            // leading dot on POSIX - JUCE 8.0.14 juce_File), but leading-dot
            // names are additionally skipped on EVERY platform. Windows does
            // NOT consider dotfiles hidden, yet IR libraries copied from a
            // Mac routinely carry AppleDouble "._cab.wav" sidecar files
            // (resource-fork metadata, not audio) that would otherwise show
            // up as phantom library entries there - caught by exactly this
            // cross-platform divergence failing the scan test on Windows CI.
            if (entry.isHidden() || file.getFileName().startsWith ("."))
                continue;

            if (! isImpulseResponseFile (file))
                continue;

            results.add (file);

            if (results.size() >= maxFiles)
                break;
        }

        // Deterministic, platform-independent listing order: the OS's raw
        // directory-iteration order is explicitly unspecified (and differs
        // between APFS/NTFS/ext4), so the browser sorts rather than trusting
        // it. Full-path compare keeps files grouped by their subfolder.
        std::sort (results.begin(), results.end(),
                   [] (const juce::File& a, const juce::File& b)
                   {
                       return a.getFullPathName().compareIgnoreCase (b.getFullPathName()) < 0;
                   });

        return results;
    }
}
