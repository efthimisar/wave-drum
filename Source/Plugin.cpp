#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <BinaryData.h>
#include <array>
#include <atomic>
#include <map>

using namespace juce;

// One rendered hit: interleaved 16-bit stereo, as sent by the page.
struct Hit : ReferenceCountedObject
{
    using Ptr = ReferenceCountedObjectPtr<Hit>;
    std::vector<int16> data;
    int frames() const { return (int) data.size() / 2; }
};

struct Cell { Hit::Ptr hit; float gain = 0; };

struct Bank : ReferenceCountedObject
{
    using Ptr = ReferenceCountedObjectPtr<Bank>;
    double rate = 48000;
    float master = 1;
    std::array<Cell, 8> base;
    std::array<std::array<Cell, 16>, 8> steps;
};

struct Voice { Hit::Ptr hit; double pos = 0; float gain = 0; int delay = 0; int sound = -1; };

class WaveDrum : public AudioProcessor
{
public:
    WaveDrum() : AudioProcessor (BusesProperties().withOutput ("Output", AudioChannelSet::stereo(), true)) {}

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

        // notes C1..G1 (36..43) play sounds 1..8
        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            if (msg.isNoteOn())
            {
                const int k = msg.getNoteNumber() - 36;
                if (k >= 0 && k < 8) start (b.base[(size_t) k], k, m.samplePosition, msg.getFloatVelocity());
            }
        }

        const int a = auditionRequest.exchange (-1);
        if (a >= 0 && a < 8) start (b.base[(size_t) a], a, 0, 1.0f);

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
        const bool own = on && ! hostRunning;
        if (on)
        {
            if (own) { if (! wasOwn) ownPpq = 0; ppq = ownPpq; }
            const double perSample = bpm / 60.0 / sampleRate;
            const double first = ppq * 4.0, last = (ppq + n * perSample) * 4.0;   // in 16th notes
            for (int64 s = (int64) std::ceil (first - 1.0e-9); (double) s < last - 1.0e-9; ++s)
            {
                const int step = (int) (((s % 16) + 16) % 16);
                const int at = jlimit (0, n - 1, (int) (((double) s / 4.0 - ppq) / perSample));
                for (int k = 0; k < 8; ++k)
                    start (b.steps[(size_t) k][(size_t) step], k, at, 1.0f);
                shownStep = step;
            }
            if (own) ownPpq = ppq + n * perSample;
        }
        else shownStep = -1;
        wasOwn = own;
        running = on;

        auto* L = out.getWritePointer (0);
        auto* R = out.getWritePointer (1);
        const double ratio = b.rate / sampleRate;
        for (auto& v : voices)
        {
            if (v.hit == nullptr) continue;
            const int len = v.hit->frames();
            const int16* d = v.hit->data.data();
            const float g = v.gain * b.master / 32767.0f;
            for (int i = v.delay; i < n; ++i)
            {
                const int j = (int) v.pos;
                if (j >= len - 1) { v.hit = nullptr; break; }   // the message thread keeps it alive
                const float f = (float) (v.pos - j);
                L[i] += g * ((float) d[2 * j]     + f * (float) (d[2 * j + 2] - d[2 * j]));
                R[i] += g * ((float) d[2 * j + 1] + f * (float) (d[2 * j + 3] - d[2 * j + 1]));
                v.pos += ratio;
            }
            v.delay = 0;
        }
    }

    // ---- message thread ----

    // The page sends new samples plus which sample each pad and step uses.
    void setBank (const String& json)
    {
        const var v = JSON::parse (json);
        if (! v.isObject()) return;

        if (auto* list = v["samples"].getArray())
            for (auto& s : *list)
            {
                MemoryOutputStream mo;
                if (! Base64::convertFromBase64 (mo, s["data"].toString())) continue;
                Hit::Ptr h = new Hit();
                h->data.resize (mo.getDataSize() / 2);
                std::memcpy (h->data.data(), mo.getData(), h->data.size() * 2);
                library[(int) s["id"]] = h;
            }

        std::map<int, Hit::Ptr> used;
        auto find = [this, &used] (int id) -> Hit::Ptr
        {
            auto it = library.find (id);
            if (it == library.end()) return nullptr;
            used[id] = it->second;
            return it->second;
        };

        Bank::Ptr b = new Bank();
        b->rate = (double) v["sr"];
        b->master = (float) (double) v["master"];
        for (int k = 0; k < 8; ++k)
        {
            b->base[(size_t) k] = { find ((int) v["base"][k]), (float) (double) v["baseGain"][k] };
            for (int i = 0; i < 16; ++i)
            {
                const var c = v["steps"][k][i];
                if (c.isArray()) b->steps[(size_t) k][(size_t) i] = { find ((int) c[0]), (float) (double) c[1] };
            }
        }

        // nothing may be freed on the audio thread: old objects stay until only we hold them
        for (auto& [id, h] : library) graveyard.addIfNotAlreadyThere (h.get());
        {
            const ScopedLock sl (stateLock);
            library = used;
            settings = v["state"].toString();
            last = v; // the saved state is only built when the host asks for it
        }
        {
            const SpinLock::ScopedLockType l (lock);
            pending = b;
        }
        banks.add (b.get());
        for (int i = banks.size(); --i >= 0;) if (banks.getObjectPointer (i)->getReferenceCount() == 1) banks.remove (i);
        for (int i = graveyard.size(); --i >= 0;) if (graveyard.getObjectPointer (i)->getReferenceCount() == 1) graveyard.remove (i);
    }

    // everything needed to restore the sounds without opening the window
    String makeState()
    {
        const ScopedLock sl (stateLock);
        auto* src = last.getDynamicObject();
        if (src == nullptr) return {};
        DynamicObject::Ptr full = new DynamicObject();
        for (const auto& p : src->getProperties()) full->setProperty (p.name, p.value);
        Array<var> all;
        for (auto& [id, h] : library)
        {
            auto* o = new DynamicObject();
            o->setProperty ("id", id);
            o->setProperty ("data", Base64::toBase64 (h->data.data(), h->data.size() * 2));
            all.add (var (o));
        }
        full->setProperty ("samples", all);
        return JSON::toString (var (full.get()), true);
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
        if (s.isNotEmpty()) setBank (s);
    }

    String settings;
    std::atomic<int> auditionRequest { -1 }, shownStep { -1 };
    std::atomic<bool> seqOn { false }, running { false };
    std::atomic<double> lastBpm { 98.0 }, hostBpm { 0.0 };

private:
    void start (const Cell& c, int sound, int delay, float vel)
    {
        if (c.hit == nullptr || c.gain <= 0) return;
        Voice* slot = &voices[0];
        for (auto& v : voices)
        {
            if (v.hit == nullptr) { slot = &v; break; }
            if (v.pos > slot->pos) slot = &v;   // otherwise take the oldest
        }
        *slot = { c.hit, 0.0, c.gain * vel, delay, sound };
    }

    double sampleRate = 48000, ownPpq = 0;
    bool wasOwn = false;
    std::array<Voice, 32> voices;
    SpinLock lock;
    CriticalSection stateLock;
    var last;
    Bank::Ptr pending, current;
    std::map<int, Hit::Ptr> library;
    ReferenceCountedArray<Bank> banks;
    ReferenceCountedArray<Hit> graveyard;
};

// The waves folder: the page lists the names once and reads a file only when a sound uses it.
static File wavesRoot()
{
    return File::getSpecialLocation (File::userMusicDirectory).getChildFile ("Prisma Audio/Wave Drum/Waves");
}

static File wavesDir()
{
    auto dir = wavesRoot();
    dir.createDirectory();
    // one folder dropped in whole: its subfolders are the folders
    for (;;)
    {
        const auto dirs = dir.findChildFiles (File::findDirectories | File::ignoreHiddenFiles, false);
        const auto files = dir.findChildFiles (File::findFiles | File::ignoreHiddenFiles, false);
        if (dirs.size() != 1 || ! files.isEmpty()) return dir;
        dir = dirs.getFirst();
    }
}

// [[relative path, 1 if a single cycle], ...]
static String listWaves()
{
    const auto dir = wavesDir();
    WavAudioFormat wav;
    Array<var> list;
    for (const auto& f : dir.findChildFiles (File::findFiles | File::ignoreHiddenFiles, true, "*.wav;*.WAV"))
    {
        std::unique_ptr<AudioFormatReader> r (wav.createReaderFor (f.createInputStream().release(), true));
        if (r == nullptr || r->lengthInSamples < 1) continue;
        Array<var> item;
        item.add (f.getRelativePathFrom (dir).replaceCharacter ('\\', '/'));
        item.add (r->lengthInSamples < 4096 ? 1 : 0);
        list.add (var (item));
    }
    return JSON::toString (var (list), true);
}

static String readWave (const String& path)
{
    const auto dir = wavesDir();
    const auto f = dir.getChildFile (path);
    MemoryBlock mb;
    if (! f.isAChildOf (dir) || f.getSize() > 64 * 1024 * 1024 || ! f.loadFileAsData (mb)) return {};
    return Base64::toBase64 (mb.getData(), mb.getSize());
}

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
            .withNativeFunction ("bank", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                if (! a.isEmpty()) plugin.setBank (a[0].toString());
                done ({});
            })
            .withNativeFunction ("load", [this] (const Array<var>&, WebBrowserComponent::NativeFunctionCompletion done) { done (plugin.settings); })
            .withNativeFunction ("waves", [] (const Array<var>&, WebBrowserComponent::NativeFunctionCompletion done) { done (listWaves()); })
            .withNativeFunction ("wave", [] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                done (a.isEmpty() ? String() : readWave (a[0].toString()));
            })
            .withNativeFunction ("audition", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                if (! a.isEmpty()) plugin.auditionRequest = (int) a[0];
                done ({});
            })
            .withNativeFunction ("play", [this] (const Array<var>& a, WebBrowserComponent::NativeFunctionCompletion done)
            {
                plugin.seqOn = ! a.isEmpty() && (bool) a[0];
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
            web.goToURL (WebBrowserComponent::getResourceProviderRoot());
        }

        const int step = plugin.shownStep.load();
        const double bpm = plugin.hostBpm.load();
        if (step == sentStep && bpm == sentBpm) return;
        sentStep = step;
        sentBpm = bpm;
        auto* o = new DynamicObject();
        o->setProperty ("step", step);
        o->setProperty ("bpm", bpm);
        o->setProperty ("running", plugin.running.load());
        o->setProperty ("on", plugin.seqOn.load());
        web.emitEventIfBrowserIsVisible ("transport", var (o));
    }

    WaveDrum& plugin;
    int sentStep = -2;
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
