#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <BinaryData.h>
#include <array>
#include <atomic>
#include <map>
#include "Drum.h"
#include "Waves.h"
#include "Kit.h"

using namespace juce;

// One rendered hit: interleaved 16-bit stereo.
struct Hit : ReferenceCountedObject
{
    using Ptr = ReferenceCountedObjectPtr<Hit>;
    double rate = 48000;
    std::vector<int16> data;
    int frames() const { return (int) data.size() / 2; }
};

struct Cell { Hit::Ptr hit; float gain = 0; };

struct Bank : ReferenceCountedObject
{
    using Ptr = ReferenceCountedObjectPtr<Bank>;
    std::array<Cell, 8> base;
    std::array<std::array<Cell, 16>, 8> steps;
};

struct Voice { Hit::Ptr hit; double pos = 0; float gain = 0; int delay = 0; };

class WaveDrum;

// A setting the host can turn. The 24 knobs always belong to the selected sound.
class HostParam : public AudioProcessorParameterWithID
{
public:
    HostParam (WaveDrum& p, int i, const String& id, const String& name, int stepCount, float def)
        : AudioProcessorParameterWithID (ParameterID { id, 1 }, name), owner (p), index (i), steps (stepCount), initial (def), value (def) {}
    float getValue() const override { return value; }
    void setValue (float v) override { value = jlimit (0.0f, 1.0f, v); turned = true; }
    float getDefaultValue() const override { return initial; }
    int getNumSteps() const override { return steps > 0 ? steps : AudioProcessorParameter::getNumSteps(); }
    bool isDiscrete() const override { return steps > 0; }
    String getText (float v, int) const override;
    float getValueForText (const String& t) const override { return jlimit (0.0f, 1.0f, t.getFloatValue()); }

    // from the kit to the host (message thread)
    void show (float v) { if (std::abs (v - value) > 1.0e-5f) { value = v; sendValueChangedMessageToListeners (v); } }

    WaveDrum& owner;
    const int index, steps;
    const float initial;
    std::atomic<float> value;
    std::atomic<bool> turned { false };
};

class WaveDrum : public AudioProcessor, private Timer, private Thread
{
public:
    enum { pSound = 0, pFirst = 1, pPlay = pFirst + kit::numKnobs, pRec, pDice };

    WaveDrum() : AudioProcessor (BusesProperties().withOutput ("Output", AudioChannelSet::stereo(), true)), Thread ("Wave Drum sounds")
    {
        auto add = [this] (const String& id, const String& name, int steps, float def)
        {
            auto* p = new HostParam (*this, (int) controls.size(), id, name, steps, def);
            controls.push_back (p);
            addParameter (p);
        };
        add ("sound", "Sound", 8, 0);
        for (int i = 0; i < kit::numKnobs; ++i)
            add (kit::knobs[i].key, kit::knobs[i].name, kit::knobs[i].steps, (float) state.knob (0, i));
        add ("play", "Play", 2, 0);
        add ("rec", "Rec", 2, 0);
        for (auto* m : { "Source", "Character", "Matter", "Filter" }) add (String ("random") + m, String ("Random ") + m, 2, 0);
        startThread (Thread::Priority::normal);
        startTimerHz (40);
        ask();
    }
    ~WaveDrum() override { stopTimer(); signalThreadShouldExit(); wake.signal(); stopThread (10000); }

    const String getName() const override { return "Wave Drum"; }
    void prepareToPlay (double sr, int) override { sampleRate = sr; for (auto& v : voices) v.hit = nullptr; }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == AudioChannelSet::stereo(); }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}
    bool hasEditor() const override { return true; }
    AudioProcessorEditor* createEditor() override;

    void processBlock (AudioBuffer<float>& out, MidiBuffer& midi) override
    {
        ScopedNoDenormals noDenormals;
        out.clear();
        const int n = out.getNumSamples();

        {
            const SpinLock::ScopedTryLockType l (lock);
            if (l.isLocked()) current = pending;
        }
        if (current == nullptr) return;
        auto& b = *current;

        const int a = auditionRequest.exchange (-1);
        if (a >= 0 && a < 8) start (b.base[(size_t) a], 0, 1.0f);

        // sequencer: follows the host; the plugin's Play button runs it when the host is stopped
        double bpm = lastBpm.load(), ppq = 0;
        bool hostRunning = false;
        if (auto* ph = getPlayHead())
            if (const auto pos = ph->getPosition())
            {
                if (auto t = pos->getBpm()) { bpm = *t; lastBpm = *t; hostBpm = *t; }
                if (auto q = pos->getPpqPosition()) { ppq = *q; hostRunning = pos->getIsPlaying(); }
            }

        // Play switches the sequencer on and off (some hosts, like Flow, always report "playing");
        // when the host runs we follow its position, otherwise our own clock
        const bool on = seqOn.load();
        // once the host has run with Play on, its Stop makes us wait: Play stays on and we go on with the host
        followed = on && (followed || hostRunning);
        const bool running = on && (hostRunning || ! followed);
        const bool own = running && ! hostRunning;
        if (own) { if (! wasOwn) ownPpq = 0; ppq = ownPpq; }
        const double perSample = bpm / 60.0 / sampleRate;
        if (! running) skip.fill (-1);

        // notes C1..G1 (36..43) play sounds 1..8; with Rec on they are also written, each on the nearest step
        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            const int k = msg.getNoteNumber() - 36;
            if (! msg.isNoteOn() || k < 0 || k >= 8) continue;
            start (b.base[(size_t) k], m.samplePosition, msg.getFloatVelocity());
            if (! running || ! recOn.load()) continue;
            const double at = (ppq + m.samplePosition * perSample) * 4.0;
            const auto step = (int64) std::floor (at + 0.5);
            if ((double) step > at) skip[(size_t) k] = step;   // it has just been heard: not again when the sequencer gets there
            const auto w = written.write (1);
            if (w.blockSize1 > 0) notes[(size_t) w.startIndex1] = { k, (int) (((step % 16) + 16) % 16), msg.getFloatVelocity() };
        }

        if (running)
        {
            const double first = ppq * 4.0, last = (ppq + n * perSample) * 4.0;   // in 16th notes
            for (int64 s = (int64) std::ceil (first - 1.0e-9); (double) s < last - 1.0e-9; ++s)
            {
                const int step = (int) (((s % 16) + 16) % 16);
                const int at = jlimit (0, n - 1, (int) (((double) s / 4.0 - ppq) / perSample));
                for (int k = 0; k < 8; ++k)
                {
                    if (skip[(size_t) k] == s) { skip[(size_t) k] = -1; continue; }
                    start (b.steps[(size_t) k][(size_t) step], at, 1.0f);
                }
                shownStep = step;
            }
            if (own) ownPpq = ppq + n * perSample;
        }
        else shownStep = -1;
        wasOwn = own;

        auto* L = out.getWritePointer (0);
        auto* R = out.getWritePointer (1);
        const float master = masterGain.load();
        for (auto& v : voices)
        {
            if (v.hit == nullptr) continue;
            const double ratio = v.hit->rate / sampleRate;
            const int len = v.hit->frames();
            const int16* d = v.hit->data.data();
            const float g = v.gain * master / 32767.0f;
            for (int i = v.delay; i < n; ++i)
            {
                const int j = (int) v.pos;
                if (j >= len - 1) { v.hit = nullptr; break; }   // others keep it alive
                const float f = (float) (v.pos - j);
                L[i] += g * ((float) d[2 * j]     + f * (float) (d[2 * j + 2] - d[2 * j]));
                R[i] += g * ((float) d[2 * j + 1] + f * (float) (d[2 * j + 3] - d[2 * j + 1]));
                v.pos += ratio;
            }
            v.delay = 0;
        }
    }

    // ---- the kit: changed by the page, the host or the notes ----

    // the page changed something: this is its whole state
    void setFromPage (const String& json, int sound, int seen)
    {
        const ScopedLock sl (stateLock);
        if (! state.parse (json, seen != revision)) return;   // it has not seen the last notes yet: they stay
        fresh = false;
        selected = jlimit (0, 7, sound);
        ask();
    }
    // what the page needs when something else changed the kit
    String forPage()
    {
        const ScopedLock sl (stateLock);
        return state.small (selected, revision);
    }
    String wholeForPage() { const ScopedLock sl (stateLock); return fresh ? String() : state.json(); }
    int getSelected() const { return selected; }
    void select (int sound) { const ScopedLock sl (stateLock); selected = jlimit (0, 7, sound); }
    void dice (int module)
    {
        const ScopedLock sl (stateLock);
        state.dice (selected, module, waves->names());
        changed();
    }
    void setPlaying (bool on) { seqOn = on; if (! on) recOn = false; }
    void setRecording (bool on) { recOn = on; if (on) seqOn = true; }

    String knobText (int index, float v)
    {
        if (index == pSound) return String (1 + roundToInt (v * 7));
        if (index < pPlay) return kit::text (index - pFirst, v, waves->names());
        return v > 0.5f ? "On" : "Off";
    }

    void getStateInformation (MemoryBlock& dest) override
    {
        MemoryOutputStream mo (dest, false);
        GZIPCompressorOutputStream z (mo);
        z.writeString (makeState());
    }
    void setStateInformation (const void* data, int size) override
    {
        MemoryInputStream mi (data, (size_t) size, false);
        GZIPDecompressorInputStream z (mi);
        const String s = z.readString();
        if (s.isNotEmpty()) loadState (s);
    }

    std::atomic<int> auditionRequest { -1 }, shownStep { -1 }, revision { 0 };
    std::atomic<bool> seqOn { false }, recOn { false };
    std::atomic<double> lastBpm { 98.0 }, hostBpm { 0.0 };
    SharedResourcePointer<Waves> waves;

private:
    void start (const Cell& c, int delay, float vel)
    {
        if (c.hit == nullptr || c.gain <= 0) return;
        Voice* slot = &voices[0];
        for (auto& v : voices)
        {
            if (v.hit == nullptr) { slot = &v; break; }
            if (v.pos > slot->pos) slot = &v;   // otherwise take the oldest
        }
        *slot = { c.hit, 0.0, c.gain * vel, delay };
    }

    // stateLock is held
    void changed() { fresh = false; ++revision; ask(); }
    void ask() { masterGain = (float) state.master(); needed = true; wake.signal(); }

    // message thread: what the host turned and what was played goes into the kit, and the kit back to the host
    void timerCallback() override
    {
        const ScopedLock sl (stateLock);
        auto turned = [this] (int i) { return controls[(size_t) i]->turned.exchange (false); };
        auto value = [this] (int i) { return controls[(size_t) i]->value.load(); };

        if (turned (pSound)) { const int s = roundToInt (value (pSound) * 7); if (s != selected) { selected = s; ++revision; } }
        else
        {
            const auto names = waves->names();
            bool any = false;
            for (int i = 0; i < kit::numKnobs; ++i)
                if (turned (pFirst + i) && std::abs (value (pFirst + i) - state.knob (selected, i, names)) > 1.0e-4)
                {
                    state.turn (selected, i, value (pFirst + i), names);
                    any = true;
                }
            if (any) changed();
        }
        if (turned (pPlay)) setPlaying (value (pPlay) > 0.5f);
        if (turned (pRec)) setRecording (value (pRec) > 0.5f);
        for (int i = 0; i < 4; ++i)
            if (turned (pDice + i) && value (pDice + i) > 0.5f) { dice (i); }

        const int ready = written.getNumReady();
        if (ready > 0)
        {
            const auto r = written.read (ready);
            r.forEach ([this] (int i) { const auto& x = notes[(size_t) i]; state.writeStep (x.sound, x.step, x.velocity); });
            changed();
        }

        controls[pSound]->show ((float) selected / 7.0f);
        const auto names = waves->names();
        for (int i = 0; i < kit::numKnobs; ++i)
            if (! controls[(size_t) (pFirst + i)]->turned) controls[(size_t) (pFirst + i)]->show ((float) state.knob (selected, i, names));
        controls[pPlay]->show (seqOn ? 1.0f : 0.0f);
        controls[pRec]->show (recOn ? 1.0f : 0.0f);
        for (int i = 0; i < 4; ++i) controls[(size_t) (pDice + i)]->show (0.0f);   // a press, not a switch
    }

    // ---- making the sounds, on their own thread ----
    void run() override
    {
        waves->scanOnce();
        while (! threadShouldExit())
        {
            if (! needed.exchange (false)) { wake.wait (500); continue; }
            kit::Plan plan;
            Bank::Ptr before;
            { const ScopedLock sl (stateLock); plan = state.plan(); before = latest; }

            Bank::Ptr b = new Bank();
            const double rate = sampleRate > 60000 ? sampleRate / 2 : sampleRate.load();
            std::map<std::string, Hit::Ptr> used;
            drum::Synth synth { rate, [this] (const std::string& n) { return waves->table (n); } };
            auto make = [&] (int k, const drum::Params& p, const Cell* old) -> Hit::Ptr
            {
                const std::string key = kit::keyOf (k, p) + std::to_string ((int) rate);
                if (auto it = used.find (key); it != used.end()) return it->second;
                if (auto it = hits.find (key); it != hits.end()) return used[key] = it->second;
                if (! waves->has (p.wt) && old != nullptr && old->hit != nullptr) return old->hit;   // its wave is gone: keep what was saved with the project
                const auto r = synth.render (kit::keys[k], p);
                Hit::Ptr h = new Hit();
                h->rate = rate;
                h->data.resize (r[0].size() * 2);
                for (size_t i = 0; i < r[0].size(); ++i)
                    for (size_t c = 0; c < 2; ++c) h->data[i * 2 + c] = (int16) std::floor (jlimit (-1.0f, 1.0f, r[c][i]) * 32767.0 + 0.5);
                return used[key] = h;
            };
            for (int k = 0; k < 8 && ! threadShouldExit(); ++k)
            {
                const auto& s = plan.sounds[(size_t) k];
                b->base[(size_t) k] = { make (k, s.base, before != nullptr ? &before->base[(size_t) k] : nullptr), (float) s.baseGain };
                for (int i = 0; i < 16 && ! threadShouldExit(); ++i)
                    if (s.on[(size_t) i])
                        b->steps[(size_t) k][(size_t) i] = { make (k, s.steps[(size_t) i], before != nullptr ? &before->base[(size_t) k] : nullptr), (float) s.gain[(size_t) i] };
            }
            if (threadShouldExit()) return;
            hits = used;
            const ScopedLock sl (stateLock);
            if (latest == before) publish (b);   // otherwise a project was loaded meanwhile
            else needed = false;
        }
    }

    // stateLock is held. Nothing may be freed on the audio thread: old objects stay until only we hold them
    void publish (Bank::Ptr b)
    {
        latest = b;
        auto keep = [this] (const Cell& c) { if (c.hit != nullptr) heldHits.addIfNotAlreadyThere (c.hit.get()); };
        for (auto& c : b->base) keep (c);
        for (auto& r : b->steps) for (auto& c : r) keep (c);
        heldBanks.add (b.get());
        { const SpinLock::ScopedLockType l (lock); pending = b; }
        b = nullptr;
        for (int i = heldBanks.size(); --i >= 0;) if (heldBanks.getObjectPointer (i)->getReferenceCount() == 1) heldBanks.remove (i);
        for (int i = heldHits.size(); --i >= 0;) if (heldHits.getObjectPointer (i)->getReferenceCount() == 1) heldHits.remove (i);
    }

    // ---- project state: the kit and its sounds, so that it plays the same even without the wave files ----
    String makeState()
    {
        const ScopedLock sl (stateLock);
        auto* o = new DynamicObject();
        const var root (o);
        std::map<Hit*, int> ids;
        Array<var> samples, base, baseGain, steps;
        auto id = [&] (const Cell& c)
        {
            if (c.hit == nullptr) return 0;
            auto& n = ids[c.hit.get()];
            if (n == 0)
            {
                n = (int) ids.size();
                auto* s = new DynamicObject();
                s->setProperty ("id", n);
                s->setProperty ("sr", c.hit->rate);
                s->setProperty ("data", Base64::toBase64 (c.hit->data.data(), c.hit->data.size() * 2));
                samples.add (var (s));
            }
            return n;
        };
        if (latest != nullptr)
            for (int k = 0; k < 8; ++k)
            {
                base.add (id (latest->base[(size_t) k]));
                baseGain.add (latest->base[(size_t) k].gain);
                Array<var> row;
                for (auto& c : latest->steps[(size_t) k]) row.add (c.hit != nullptr ? var (Array<var> { id (c), c.gain }) : var());
                steps.add (row);
            }
        o->setProperty ("sr", sampleRate.load());
        o->setProperty ("samples", samples);
        o->setProperty ("base", base);
        o->setProperty ("baseGain", baseGain);
        o->setProperty ("steps", steps);
        o->setProperty ("master", state.master());
        o->setProperty ("sound", selected.load());
        o->setProperty ("state", fresh ? String() : state.json());
        return JSON::toString (root, true);
    }

    void loadState (const String& text)
    {
        const var v = JSON::parse (text);
        if (! v.isObject()) return;
        const ScopedLock sl (stateLock);
        std::map<int, Hit::Ptr> library;
        if (auto* list = v["samples"].getArray())
            for (auto& s : *list)
            {
                MemoryOutputStream mo;
                if (! Base64::convertFromBase64 (mo, s["data"].toString())) continue;
                Hit::Ptr h = new Hit();
                h->rate = (double) s.getProperty ("sr", v["sr"]);
                h->data.resize (mo.getDataSize() / 2);
                std::memcpy (h->data.data(), mo.getData(), h->data.size() * 2);
                if (h->rate > 1000) library[(int) s["id"]] = h;
            }
        auto find = [&library] (const var& id) { auto it = library.find ((int) id); return it == library.end() ? Hit::Ptr() : it->second; };
        Bank::Ptr b = new Bank();
        for (int k = 0; k < 8; ++k)
        {
            b->base[(size_t) k] = { find (kit::item (v["base"], k)), (float) (double) kit::item (v["baseGain"], k) };
            for (int i = 0; i < 16; ++i)
                if (const var c = kit::item (kit::item (v["steps"], k), i); c.isArray()) b->steps[(size_t) k][(size_t) i] = { find (kit::item (c, 0)), (float) (double) kit::item (c, 1) };
        }
        const String kitText = v["state"].toString();
        fresh = ! (kitText.isNotEmpty() && state.parse (kitText));
        selected = jlimit (0, 7, (int) v.getProperty ("sound", selected.load()));
        for (auto* c : controls) c->turned = false;
        masterGain = (float) state.master();
        ++revision;
        if (library.empty()) ask(); else { needed = false; publish (b); }
    }

    std::vector<HostParam*> controls;
    std::atomic<double> sampleRate { 48000 };
    double ownPpq = 0;
    bool wasOwn = false, followed = false;
    std::array<Voice, 32> voices;
    std::array<int64, 8> skip { -1, -1, -1, -1, -1, -1, -1, -1 };
    struct Note { int sound, step; float velocity; };
    std::array<Note, 256> notes;
    AbstractFifo written { 256 };
    std::atomic<float> masterGain { 1 };
    SpinLock lock;
    Bank::Ptr pending, current;

    CriticalSection stateLock;   // the kit and the containers below
    kit::Kit state;
    std::atomic<int> selected { 0 };
    bool fresh = true;           // nothing set yet: the page then opens with what it last showed
    Bank::Ptr latest;
    ReferenceCountedArray<Bank> heldBanks;
    ReferenceCountedArray<Hit> heldHits;

    std::map<std::string, Hit::Ptr> hits;   // render thread
    std::atomic<bool> needed { false };
    WaitableEvent wake;
};

String HostParam::getText (float v, int) const { return owner.knobText (index, v); }

#if JUCE_MAC
void clearWebViewBackground (Component& web);   // WebViewMac.mm
#endif

class Editor : public AudioProcessorEditor, private Timer
{
public:
    explicit Editor (WaveDrum& p) : AudioProcessorEditor (p), plugin (p), web (options())
    {
        setOpaque (true);
        addAndMakeVisible (web);
       #if JUCE_MAC
        clearWebViewBackground (web);
       #endif
        setResizable (true, true);
        setResizeLimits (900, 650, 1920, 1375);
        getConstrainer()->setFixedAspectRatio (1110.0 / 798.0);
        setSize (1110, 798);
        web.goToURL (WebBrowserComponent::getResourceProviderRoot());
        lastAlive = Time::getMillisecondCounter();
        startTimerHz (30);
    }

    // what is seen until the page has drawn: the page's own colour, not white
    void paint (Graphics& g) override { g.fillAll (Colour (0xff111319)); }
    void resized() override { web.setBounds (getLocalBounds()); }

private:
    WebBrowserComponent::Options options()
    {
        return WebBrowserComponent::Options()
            .withBackend (WebBrowserComponent::Options::Backend::webview2)
            .withWinWebView2Options (WebBrowserComponent::Options::WinWebView2()
                                         .withUserDataFolder (File::getSpecialLocation (File::tempDirectory)))
            .withNativeIntegrationEnabled()
            // otherwise JUCE loads an empty white page before the window shows, and ours again after it
            .withKeepPageLoadedWhenBrowserIsHidden()
            .withResourceProvider ([] (const String& url) -> std::optional<WebBrowserComponent::Resource>
            {
                auto bytes = [] (const char* d, int n)
                {
                    return std::vector<std::byte> (reinterpret_cast<const std::byte*> (d), reinterpret_cast<const std::byte*> (d) + n);
                };
                if (url == "/" || url == "/index.html")
                {
                    auto page = String::fromUTF8 (BinaryData::index_html, BinaryData::index_htmlSize)
                                  + "<script src=\"icons.js\"></script><script src=\"bridge.js\"></script>";
                    return WebBrowserComponent::Resource { bytes (page.toRawUTF8(), (int) page.getNumBytesAsUTF8()), "text/html" };
                }
                if (url == "/bridge.js")
                    return WebBrowserComponent::Resource { bytes (BinaryData::bridge_js, BinaryData::bridge_jsSize), "text/javascript" };
                if (url == "/icons.js")
                    return WebBrowserComponent::Resource { bytes (BinaryData::icons_js, BinaryData::icons_jsSize), "text/javascript" };
                // icons are real files: WKWebView on macOS did not show them as data: URLs
                if (url.startsWith ("/icons/"))
                {
                    const auto name = url.fromLastOccurrenceOf ("/", false, false);
                    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
                        if (name == BinaryData::originalFilenames[i])
                        {
                            int size = 0;
                            if (auto* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size))
                                return WebBrowserComponent::Resource { bytes (data, size), "image/svg+xml" };
                        }
                }
                return std::nullopt;
            })
            .withNativeFunction ("alive", [this] (const Array<var>&, WebBrowserComponent::NativeFunctionCompletion done)
            {
                lastAlive = Time::getMillisecondCounter();
                done ({});
            })
            .withNativeFunction ("kit", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                if (a.size() > 2) plugin.setFromPage (a[0].toString(), (int) a[1], (int) a[2]);
                done ({});
            })
            .withNativeFunction ("load", [this] (const Array<var>&, WebBrowserComponent::NativeFunctionCompletion done)
            {
                sentRevision = plugin.revision;
                auto* o = new DynamicObject();
                o->setProperty ("state", plugin.wholeForPage());
                o->setProperty ("sound", plugin.getSelected());
                o->setProperty ("rev", sentRevision);
                done (var (o));
            })
            .withNativeFunction ("select", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                if (! a.isEmpty()) plugin.select ((int) a[0]);
                done ({});
            })
            .withNativeFunction ("dice", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                if (! a.isEmpty()) plugin.dice ((int) a[0]);
                done ({});
            })
            .withNativeFunction ("rec", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                plugin.setRecording (! a.isEmpty() && (bool) a[0]);
                done ({});
            })
            .withNativeFunction ("waves", [this] (const Array<var>&, WebBrowserComponent::NativeFunctionCompletion done) { done (plugin.waves->scan()); })
            .withNativeFunction ("wave", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                done (a.isEmpty() ? String() : plugin.waves->read (a[0].toString()));
            })
            .withNativeFunction ("import", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                if (a.size() > 1) plugin.waves->import (a[0].toString(), a[1].toString());
                done ({});
            })
            .withNativeFunction ("audition", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                if (! a.isEmpty()) plugin.auditionRequest = (int) a[0];
                done ({});
            })
            .withNativeFunction ("play", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                plugin.setPlaying (! a.isEmpty() && (bool) a[0]);
                done ({});
            });
    }

    void timerCallback() override
    {
        // the web view's process can die (white screen); load the page again, the sound is not affected
        const auto now = Time::getMillisecondCounter();
        if (! web.isShowing())
            lastAlive = now;
        else if (now - lastAlive > 12000)
        {
            lastAlive = now;
            sentStep = -2;
            sentRevision = -1;
            web.goToURL (WebBrowserComponent::getResourceProviderRoot());
        }

        const int step = plugin.shownStep.load();
        const double bpm = plugin.hostBpm.load();
        if (const int r = plugin.revision; r != sentRevision && sentRevision >= 0)
        {
            sentRevision = r;
            web.emitEventIfBrowserIsVisible ("kit", plugin.forPage());
        }
        const int flags = (plugin.seqOn ? 1 : 0) + (plugin.recOn ? 2 : 0);
        if (step == sentStep && bpm == sentBpm && flags == sentFlags) return;
        sentFlags = flags;
        sentStep = step;
        sentBpm = bpm;
        auto* o = new DynamicObject();
        o->setProperty ("step", step);
        o->setProperty ("bpm", bpm);
        o->setProperty ("on", plugin.seqOn.load());
        o->setProperty ("rec", plugin.recOn.load());
        web.emitEventIfBrowserIsVisible ("transport", var (o));
    }

    WaveDrum& plugin;
    int sentStep = -2, sentFlags = -1, sentRevision = -1;   // -1: the page has not asked for the kit yet
    uint32 lastAlive = 0;
    double sentBpm = -1;
    struct Web : WebBrowserComponent
    {
        using WebBrowserComponent::WebBrowserComponent;
        void paint (Graphics& g) override { g.fillAll (Colour (0xff111319)); }
    };
    Web web;
};

AudioProcessorEditor* WaveDrum::createEditor() { return new Editor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new WaveDrum(); }
