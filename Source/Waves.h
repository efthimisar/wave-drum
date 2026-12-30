#pragma once
// The waves: four built in, the files of the waves folder, and what was imported from the window.
#include <juce_audio_formats/juce_audio_formats.h>
#include <list>
#include <set>
#include <map>
#include "Drum.h"

class Waves
{
public:
    static juce::File home() { return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Prisma Audio/Wave Drum"); }

    static juce::File folder()
    {
        auto dir = home().getChildFile ("Waves");
        dir.createDirectory();
        // one folder dropped in whole: its subfolders are the folders
        for (;;)
        {
            const auto dirs = dir.findChildFiles (juce::File::findDirectories | juce::File::ignoreHiddenFiles, false);
            const auto files = dir.findChildFiles (juce::File::findFiles | juce::File::ignoreHiddenFiles, false);
            if (dirs.size() != 1 || ! files.isEmpty()) return dir;
            dir = dirs.getFirst();
        }
    }

    // Reads the names again. For the page: [[relative path, 1 if a single cycle], ...]
    juce::String scan()
    {
        const auto dir = folder();
        juce::WavAudioFormat wav;
        juce::Array<juce::var> list;
        std::vector<std::pair<juce::String, bool>> found;
        for (const auto& f : dir.findChildFiles (juce::File::findFiles | juce::File::ignoreHiddenFiles, true, "*.wav;*.WAV"))
        {
            std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (f.createInputStream().release(), true));
            if (r == nullptr || r->lengthInSamples < 1) continue;
            found.emplace_back (f.getRelativePathFrom (dir).replaceCharacter ('\\', '/'), r->lengthInSamples < 4096);
            list.add (juce::Array<juce::var> { found.back().first, found.back().second ? 1 : 0 });
        }
        setNames (dir, found);
        return juce::JSON::toString (juce::var (list), true);
    }
    void scanOnce()
    {
        const juce::ScopedLock sl (scanLock);
        if (! scanned) { scan(); scanned = true; }
    }

    juce::String read (const juce::String& path) const
    {
        const auto dir = folder();
        const auto f = dir.getChildFile (path);
        juce::MemoryBlock mb;
        if (! f.isAChildOf (dir) || f.getSize() > 64 * 1024 * 1024 || ! f.loadFileAsData (mb)) return {};
        return juce::Base64::toBase64 (mb.getData(), mb.getSize());
    }

    // a wave that only the page has: kept as a file, for when the window is closed
    void import (const juce::String& name, const juce::String& base64)
    {
        juce::MemoryOutputStream mo;
        if (name.isEmpty() || ! juce::Base64::convertFromBase64 (mo, base64) || mo.getDataSize() < drum::WTN * 2 || mo.getDataSize() % (drum::WTN * 2) != 0) return;
        const auto dir = home().getChildFile ("Imported");
        dir.createDirectory();
        const auto f = dir.getChildFile (juce::String::toHexString (name.hashCode64()) + ".wave");
        juce::MemoryOutputStream all;
        all.writeString (name);
        all.write (mo.getData(), mo.getDataSize());
        if (! f.replaceWithData (all.getData(), all.getDataSize())) return;
        const juce::ScopedLock sl (lock);
        if (files.count (name.toStdString()) == 0) { files[name.toStdString()] = { f }; imported.insert (name.toStdString()); sortNames(); }
        stale.insert (name.toStdString());
    }

    // sorted as the page shows them: loose ones first, then by folder
    std::shared_ptr<const juce::StringArray> names() const { const juce::ScopedLock sl (lock); return order; }
    bool has (const std::string& name) const { const juce::ScopedLock sl (lock); return name.empty() || drum::isBuiltIn (name) || files.count (name) > 0; }

    // render threads. The pointer is good until this thread asks for more than eight others
    drum::Table* table (const std::string& wanted)
    {
        thread_local std::list<std::pair<std::string, std::unique_ptr<drum::Table>>> recent;
        std::string name = has (wanted) && ! wanted.empty() ? wanted : "Basic";
        std::vector<juce::File> from; bool own = false;
        {
            const juce::ScopedLock sl (lock);
            if (stale.erase (name) > 0) recent.remove_if ([&] (const auto& r) { return r.first == name; });
            for (auto it = recent.begin(); it != recent.end(); ++it)
                if (it->first == name) { recent.splice (recent.begin(), recent, it); return recent.front().second.get(); }
            if (const auto it = files.find (name); it != files.end()) { from = it->second; own = imported.count (name) > 0; }
        }
        drum::Frames frames;
        if (from.empty()) frames = drum::builtIn (name);
        for (const auto& f : from)
        {
            juce::MemoryBlock mb;
            if (f.getSize() > 64 * 1024 * 1024 || ! f.loadFileAsData (mb)) continue;
            if (own)
            {
                juce::MemoryInputStream in (mb, false);
                in.readString();
                while (in.getNumBytesRemaining() >= drum::WTN * 2)
                {
                    drum::Vec v ((size_t) drum::WTN);
                    for (auto& x : v) x = (float) in.readShort() / 32767.0f;
                    frames.push_back (std::move (v));
                }
                continue;
            }
            auto got = drum::wavFrames ((const uint8_t*) mb.getData(), mb.getSize());
            if (got.empty()) continue;
            if (from.size() > 1) got.resize (1);
            for (auto& g : got) frames.push_back (std::move (g));
        }
        if (frames.empty()) frames.push_back (drum::Vec ((size_t) drum::WTN));   // unreadable: silent
        if (! from.empty() && ! own) drum::normalise (frames);
        recent.emplace_front (name, std::make_unique<drum::Table> (std::move (frames)));
        while (recent.size() > 8) recent.pop_back();
        return recent.front().second.get();
    }

private:
    // same names as the page makes: long files are one wave each, single cycles of a folder make sets of 64
    void setNames (const juce::File& dir, std::vector<std::pair<juce::String, bool>> list)
    {
        std::sort (list.begin(), list.end(), [] (const auto& a, const auto& b) { return a.first.compareNatural (b.first) < 0; });
        std::map<std::string, std::vector<juce::File>> now;
        std::vector<std::pair<juce::String, std::vector<std::pair<juce::String, juce::File>>>> sets;
        auto add = [&now] (juce::String n, std::vector<juce::File> f) { if (drum::isBuiltIn (n.toStdString())) n += " 2"; now[n.toStdString()] = std::move (f); };
        for (const auto& [path, single] : list)
        {
            const auto file = path.fromLastOccurrenceOf ("/", false, false), sub = path.contains ("/") ? path.upToLastOccurrenceOf ("/", false, false) : juce::String();
            const auto name = file.endsWithIgnoreCase (".wav") ? file.dropLastCharacters (4) : file;
            if (name.startsWith ("._")) continue;
            if (! single) { add (sub.isEmpty() ? name : sub + "/" + name, { dir.getChildFile (path) }); continue; }
            auto it = std::find_if (sets.begin(), sets.end(), [&sub] (const auto& s) { return s.first == sub; });
            if (it == sets.end()) { sets.push_back ({ sub, {} }); it = sets.end() - 1; }
            it->second.push_back ({ name, dir.getChildFile (path) });
        }
        for (const auto& [sub, l] : sets)
        {
            const auto base = sub.isNotEmpty() ? sub : l.size() > 1 ? l[0].first + " set" : l[0].first;
            for (size_t i = 0; i < l.size(); i += 64)
            {
                std::vector<juce::File> f;
                for (size_t j = i; j < std::min (l.size(), i + 64); ++j) f.push_back (l[j].second);
                add ((sub.isNotEmpty() ? sub + "/" : juce::String()) + (l.size() > 64 ? base + " " + juce::String (i / 64 + 1) : base), f);
            }
        }
        std::set<std::string> own;
        for (const auto& f : home().getChildFile ("Imported").findChildFiles (juce::File::findFiles, false, "*.wave"))
            if (juce::FileInputStream in (f); in.openedOk())
                if (const auto n = in.readString().toStdString(); ! n.empty() && now.count (n) == 0) { now[n] = { f }; own.insert (n); }
        const juce::ScopedLock sl (lock);
        files = std::move (now);
        imported = std::move (own);
        sortNames();
    }
    void sortNames()
    {
        juce::StringArray a { "Basic", "Digital", "Metal", "Vocal" }, loose, inFolders;
        for (auto& [n, f] : files) { const juce::String s = juce::String::fromUTF8 (n.c_str()); (s.contains ("/") ? inFolders : loose).add (s); }
        loose.sortNatural(); inFolders.sortNatural();
        a.addArray (loose); a.addArray (inFolders);
        order = std::make_shared<const juce::StringArray> (std::move (a));
    }

    mutable juce::CriticalSection lock;
    juce::CriticalSection scanLock;
    bool scanned = false;
    std::map<std::string, std::vector<juce::File>> files;
    std::set<std::string> imported, stale;
    std::shared_ptr<const juce::StringArray> order = std::make_shared<const juce::StringArray> (juce::StringArray { "Basic", "Digital", "Metal", "Vocal" });
};
