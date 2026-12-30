// Runs the plugin without a window: sounds, knobs, note recording, project state.
#include <juce_audio_processors/juce_audio_processors.h>
#include <iostream>
#include <thread>
using namespace juce;
AudioProcessor* JUCE_CALLTYPE createPluginFilter();

struct Head : AudioPlayHead
{
    double ppq = 0; bool playing = false;
    Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setBpm (120); p.setPpqPosition (ppq); p.setIsPlaying (playing); return p; }
};
static int failed = 0;
static void check (bool ok, const String& what) { std::cout << (ok ? "ok    " : "FAIL  ") << what << std::endl; failed += ! ok; }
static void wait (int ms) { Thread::sleep (ms); }   // the window's thread keeps running

struct Host
{
    std::unique_ptr<AudioProcessor> p { createPluginFilter() };
    Head head;
    Host() { p->setPlayHead (&head); p->setPlayConfigDetails (0, 2, 48000, 480); p->prepareToPlay (48000, 480); }
    AudioProcessorParameter& operator[] (const String& name) { for (auto* x : p->getParameters()) if (x->getName (99) == name) return *x; std::cout << "no " << name << "\n"; std::exit (2); }
    // plays blocks of 10 ms, returns the sound; a note at sample 0 of the first block
    std::vector<float> run (int blocks, int note = -1, float vel = 1)
    {
        std::vector<float> out;
        for (int b = 0; b < blocks; ++b)
        {
            AudioBuffer<float> a (2, 480); MidiBuffer m;
            if (b == 0 && note >= 0) m.addEvent (MidiMessage::noteOn (1, note, vel), 0);
            p->processBlock (a, m);
            for (int i = 0; i < 480; ++i) out.push_back (a.getSample (0, i));
            if (head.playing) head.ppq += 0.02;   // 120 bpm
        }
        return out;
    }
    MemoryBlock save() { MemoryBlock m; p->getStateInformation (m); return m; }
    var kit() { auto m = save(); MemoryInputStream mi (m, false); GZIPDecompressorInputStream z (mi); return JSON::parse (JSON::parse (z.readString())["state"].toString()); }
};
static float peak (const std::vector<float>& v) { float k = 0; for (auto x : v) k = std::max (k, std::abs (x)); return k; }
static float diff (const std::vector<float>& a, const std::vector<float>& b) { float k = 0; for (size_t i = 0; i < a.size(); ++i) k = std::max (k, std::abs (a[i] - b[i])); return k; }

static void tests()
{
    Host h;
    wait (2500);
    for (int k = 0; k < 8; ++k) { const float x = peak (h.run (300, 36 + k)); check (x > 0.02f && x <= 1.5f, "sound " + String (k + 1) + " without a window, peak " + String (x, 2)); }

    check (h.p->getParameters().size() == 31, "31 host settings");
    const auto before = h.run (300, 36);
    h["Pitch"].setValueNotifyingHost (1.0f); wait (700);
    const auto after = h.run (300, 36);
    check (diff (before, after) > 0.05f, "a knob changes the sound, text " + h["Pitch"].getText (1, 99));
    h["Pitch"].setValueNotifyingHost (0.5f); wait (700);
    check (diff (before, h.run (300, 36)) < 0.001f, "and back again is the same sound");

    h["Sound"].setValueNotifyingHost (2 / 7.0f); wait (300);
    h["Decay"].setValueNotifyingHost (0.9f); wait (300);
    h["Sound"].setValueNotifyingHost (0.0f); wait (300);
    check (std::abs (h["Decay"].getValue() - 0.9f) > 0.1f, "each sound has its own Decay");
    h["Sound"].setValueNotifyingHost (2 / 7.0f); wait (300);
    check (std::abs (h["Decay"].getValue() - 0.9f) < 0.01f, "sound 3 remembers its Decay");

    h["Material"].setValueNotifyingHost (2 / 8.0f); wait (200);
    h["Type"].setValueNotifyingHost (1.0f); wait (200);
    check (h["Type"].getText (h["Type"].getValue(), 99) != "Vowel", "no Vowel on Wood");
    for (auto* n : { "Source", "Character", "Matter", "Filter" })
    {
        const auto was = h.kit()["P"];
        h[String ("Random ") + n].setValueNotifyingHost (1.0f); wait (200);
        const auto now = h.kit()["P"];
        bool others = true;
        for (auto* k : { "k", "s", "o", "c", "p", "t", "r" }) others = others && JSON::toString (was[k]) == JSON::toString (now[k]);
        check (others && JSON::toString (was["h"]) != JSON::toString (now["h"]), String ("die ") + n + " changes only the selected sound");
        check (h[String ("Random ") + n].getValue() < 0.5f, "  and its button goes back");
    }

    // recording: host runs, loop of 2 beats per... step = 0.25 beat; notes a little early and a little late
    h.head.playing = true; h.head.ppq = 0;
    h["Rec"].setValueNotifyingHost (1.0f); wait (200);
    check (h["Play"].getValue() > 0.5f, "Rec starts the pattern");
    h.head.ppq = 4 + 0.25 * 3 - 0.04; h.run (1, 43, 0.5f);   // early for step 4
    h.head.ppq = 4 + 0.25 * 9 + 0.04; h.run (1, 43, 1.0f);   // late for step 10
    wait (300);
    auto kit = h.kit();
    String row; for (int i = 0; i < 16; ++i) row << (int) kit["seq"]["r"][i];
    check (row == "0001000001000000", "notes land on the nearest step: " + row);
    check (std::abs ((double) kit["vel"]["r"][3] - 0.5) < 0.02, "with their velocity");
    h["Rec"].setValueNotifyingHost (0.0f); wait (100);
    h.head.ppq = 4; h.run (1, 43); wait (200);
    row.clear(); kit = h.kit(); for (int i = 0; i < 16; ++i) row << (int) kit["seq"]["r"][i];
    check (row == "0001000001000000", "Rec off writes nothing");

    // an early note must be heard once, not twice
    Host e; wait (2500);
    for (int i = 0; i < 1; ++i) { e.head.playing = true; e.head.ppq = 0; e["Rec"].setValueNotifyingHost (1.0f); wait (200); }
    e.head.ppq = 0.25 * 11 - 0.02; const auto once = e.run (40, 42);
    Host f; wait (2500); f.head.playing = true; f["Play"].setValueNotifyingHost (1.0f); wait (200);
    f.head.ppq = 0.25 * 11 - 0.02; const auto plain = f.run (40, 42);
    check (diff (once, plain) < 0.001f, "an early note is heard once while recording");

    // the host's Stop: silent, Play stays on, goes on in phase. The beat position keeps moving (Flow)
    {
        Host s; wait (2500);
        auto stopped = [&s] (int blocks, int note = -1) { std::vector<float> v; for (int b = 0; b < blocks; ++b) { const auto x = s.run (1, b == 0 ? note : -1); v.insert (v.end(), x.begin(), x.end()); s.head.ppq += 0.02; } return v; };
        s["Play"].setValueNotifyingHost (1.0f); wait (200);
        check (peak (s.run (100)) > 0.02f, "Play with the host stopped: own clock");
        s.head.playing = true; s.head.ppq = 0; check (peak (s.run (100)) > 0.02f, "host plays: follows it");
        s.head.playing = false; stopped (300);   // tails
        check (peak (stopped (200)) == 0.0f, "host stops: silent");
        check (s["Play"].getValue() > 0.5f, "Play stays on");
        s["Rec"].setValueNotifyingHost (1.0f); wait (200);
        const auto row0 = JSON::toString (s.kit()["seq"]);
        check (peak (stopped (100, 43)) > 0.02f, "notes are still heard while waiting"); wait (200);
        check (JSON::toString (s.kit()["seq"]) == row0, "but Rec writes nothing");
        check (s["Rec"].getValue() > 0.5f, "and Rec stays on");
        s["Rec"].setValueNotifyingHost (0.0f); wait (200); stopped (300);
        Host t; wait (2500); t["Play"].setValueNotifyingHost (1.0f); wait (200);
        s.head.playing = t.head.playing = true; s.head.ppq = t.head.ppq = 9.5;
        check (diff (s.run (100), t.run (100)) < 0.001f, "host plays again: goes on in phase");
        s.head.playing = false; stopped (300);
        s["Play"].setValueNotifyingHost (0.0f); wait (200); stopped (1);
        s["Play"].setValueNotifyingHost (1.0f); wait (200);
        check (peak (s.run (100)) > 0.02f, "Play pressed again with the host stopped: own clock");
    }

    // project
    h["Play"].setValueNotifyingHost (0.0f); h.head.playing = false; wait (700); h.run (400);
    const auto saved = h.save();
    const auto was = h.run (300, 38);
    Host g; g.p->setStateInformation (saved.getData(), (int) saved.getSize()); wait (300);
    check (diff (was, g.run (300, 38)) < 0.001f, "a reopened project sounds the same");
    check (std::abs (g["Decay"].getValue() - h["Decay"].getValue()) < 0.001f && std::abs (g["Sound"].getValue() - 2 / 7.0f) < 0.01f, "with its knobs and its sound");
    g["Pitch"].setValueNotifyingHost (g["Pitch"].getValue() > 0.5f ? 0.1f : 0.9f); wait (700);
    check (diff (was, g.run (300, 38)) > 0.01f, "and its knobs work");

    Host n; wait (2500); MemoryBlock fresh = n.save();
    Host o; o.p->setStateInformation (fresh.getData(), (int) fresh.getSize()); wait (300);
    check (peak (o.run (300, 36)) > 0.02f, "an untouched project opens with sound");
    std::cout << (failed ? String (failed) + " failed" : String ("all passed")) << std::endl;
}

int main()
{
    ScopedJuceInitialiser_GUI gui;
    std::thread t ([] { tests(); MessageManager::getInstance()->stopDispatchLoop(); });
    MessageManager::getInstance()->runDispatchLoop();
    t.join();
    return failed ? 1 : 0;
}
