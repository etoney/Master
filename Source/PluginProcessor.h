#pragma once
#include <set>
#include <juce_audio_processors/juce_audio_processors.h>
#include "Advisor.h"
#include "Cure.h"
#include "Chain.h"
#include "CDLink.h"
#include "SongProfiles.h"

// Lock-free hand-off from the audio thread to a low-priority analysis thread, so the
// master bus never waits on an FFT. Audio passes through untouched (zero latency).
class AnalysisWorker : private juce::Thread
{
public:
    AnalysisWorker();
    ~AnalysisWorker() override;

    void configure (double sampleRate);              // from prepareToPlay
    // audio thread. Live playback never waits (if the analyser fell behind, audio is skipped);
    // an offline bounce (mayWait) waits for room, so a faster-than-real-time render is analysed in full.
    void push (const float* l, const float* r, int n, bool mayWait);
    void requestReset() { resetRequested.store (true); }
    void getSnapshot (mst::Features& out) const { const juce::SpinLock::ScopedLockType sl (snapLock); out = snapshot; }
    int getSnapshotVersion() const { return snapVersion.load(); }
    double getSampleRate() const { return sr.load(); }
    // for tests: wait until everything pushed so far is analysed and a fresh snapshot is out
    bool waitUntilIdle (int timeoutMs);

private:
    void run() override;
    void drain();

    juce::AbstractFifo fifo { 1 << 18 };
    std::vector<float> bufL, bufR;
    mst::MixAnalysis analysis;
    std::atomic<double> sr { 0.0 }, pendingSr { 0.0 };
    std::atomic<bool> resetRequested { false };
    std::atomic<juce::int64> pushed { 0 }, consumed { 0 };
    mst::Features snapshot;
    mutable juce::SpinLock snapLock;
    std::atomic<int> snapVersion { 0 };
    std::atomic<juce::int64> snapConsumed { 0 };
    std::vector<float> scratchL, scratchR;
};

class MasterProcessor : public juce::AudioProcessor,
                        private juce::AudioProcessorValueTreeState::Listener
{
public:
    MasterProcessor();
    ~MasterProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "The Master"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    juce::AudioProcessorValueTreeState apvts;

    // ---- analysis: 'worker' hears your mix as it comes in, 'postWorker' hears the result
    // after the fixes (reset whenever a fix setting changes, so it always matches them)
    AnalysisWorker& getWorker() { return worker; }
    AnalysisWorker& getPostWorker() { return postWorker; }
    void resetAnalysis();
    // what the report should show: the live analysis, or the one saved with the project
    // until enough new audio has come in. after = the corrected output.
    mst::Features getDisplayFeatures (bool& fromSavedProject) const;
    mst::Features getAfterFeatures() const { mst::Features f; postWorker.getSnapshot (f); return f; }
    bool isFixOn() const { return apvts.getRawParameterValue ("fixOn")->load() > 0.5f; }
    // OUTPUT: -6 dB leaves headroom for a separate mastering step (default); -1 dB = a finished, loud master
    bool headroomMode() const { return apvts.getRawParameterValue ("headroom")->load() < 0.5f; }
    float outputCeilingDb() const { return headroomMode() ? -6.0f : -1.0f; }

    // ---- AUTO FIX
    // Works out the corrections from what's been heard and sets every fix control.
    // Returns an empty string or the reason it couldn't.
    juce::String applyAutoFix();
    enum Section { secEq = 0, secDyn, secStereo, secHum, secLoud };
    void revertToAuto (Section);              // undo your overrides in one section
    bool isOverridden (Section) const;        // differs from what AUTO FIX set
    const mst::FixPlan& getPlan() const { return plan; }
    mst::FixParams currentFixParams() const;
    mst::FixChain& getChain() { return chain; }
    static juce::StringArray fixParamIds();

    // ---- MY PLUGINS mode: The Master prescribes Castle Danger plugins for the master bus,
    //      then sets their controls over Castle Danger Link when you press APPLY.
    struct Peer
    {
        juce::String id, kind, name, version;
        juce::var params, env, extra;
        juce::uint32 seen = 0;
    };
    struct StepStatus
    {
        juce::String kind, name, role, peerId;
        bool linked = false;         // a plugin of this kind is in the session
        int position = -1;           // where it actually sits in The Master's chain (0 = first), -1 = not detected
        bool orderOk = false;        // detected and in the prescribed order
        bool rebel = false;          // REBEL on: The Master leaves it as you set it
    };
    struct LogEntry { juce::String plugin, title, detail; bool confirmed = false; juce::String peerId; };
    struct TrackStatus { juce::String peerId, kind { "servant" }, name, role, summary; float share = -1; bool linked = false, planned = false; };
    std::vector<TrackStatus> trackStatus() const;   // linked Servants, Dead Air plugins and Flatliners + what the prescription does to each
    static bool isTrackKind (const juce::String& k) { return k == "servant" || k == "buzzkill" || k == "flatliner" || k == "lowblow" || k == "afterlife"; }
    // a plugin sitting on a track: the track-only kinds, plus a Cutthroat or Dominatrix whose DAW track
    // name matches a Servant's track (on a drum track / the bass), as opposed to the master bus
    bool isTrackPeer (const juce::String& id) const;
    bool isRebel (const juce::String& id) const;   // REBEL on: The Master hands off
    void updateTrackProperties (const TrackProperties& props) override { const juce::ScopedLock sl (nameLock); myTrackName = props.name.value_or (juce::String()); }
    juce::String getMyTrackName() const { const juce::ScopedLock sl (nameLock); return myTrackName; }

    bool isPluginMode() const { return pluginMode; }
    void setPluginMode (bool b) { pluginMode = b; }
    std::vector<Peer> getPeers() const;
    std::vector<StepStatus> chainStatus() const;   // the prescription vs what's actually on the bus
    bool chainOrderKnown() const;                  // enough audio has played to check the order
    juce::String prescribe (bool fromFrozen = false);   // freezes the analysis, makes the prescription
                                                   // (fromFrozen: re-plan from the analysis the last one was made from)
    // track plugins linked or gone since the prescription: the main button becomes UPDATE
    bool chainOutdated() const;
    // UPDATE: re-plan the tracks and bus from the same analysis (no need to play again), re-apply if it was applied
    void requestUpdate (std::function<void (const juce::String&)> done);
    // START OVER: every Mix System plugin back to neutral, the prescription cleared and the measuring restarted,
    // so the next PRESCRIBE hears your mix as it really is (not through the last prescription)
    void startOver();
    // PRESCRIBE as the button does it: the Servants that are listening finish first (each decides
    // its own resonances and clean-up), then The Master prescribes. 'done' gets prescribe()'s answer.
    void requestPrescribe (std::function<void (const juce::String&)> done, bool fromFrozen = false);
    bool isWaitingForServants() const { return pendingPrescribe != nullptr; }
    juce::String applyChain();                     // sends the settings (needs every prescribed plugin linked)
    juce::String refineChain();                    // after a play-through: fine-tune from what came out
    void outputTargetChanged();                    // OUTPUT -6 / -1 dB flipped: re-plan the loudness part from the stored analysis
    int getChainStage() const { return chainStage; }   // 0 nothing, 1 prescribed, 2 applied
    const mst::ChainPlan& getChainPlan() const { return chainPlan; }
    const std::vector<LogEntry>& getLog() const { return chainLog; }
    std::atomic<int> linkVersion { 0 };
    bool isListening() const { return apvts.getRawParameterValue ("listen")->load() > 0.5f; }
    std::atomic<float> inPeak { 0.0f };

    // ---- OVERLORD (Castle Danger's connection for Claude) over Castle Danger Link
    // Overlord asks for the report with "master-query" and runs the same steps as the buttons with
    // "master-command" (prescribe, apply, refine, update, measure-again, start-over, genre, output, listen).
    // Nothing changes on its own: every command is something the user asked Claude for.
    juce::var linkReport() const;
    juce::String nextStepName() const;            // what the main button says: PLAY YOUR SONG / PRESCRIBE / APPLY / REFINE / UPDATE
    std::atomic<int> remoteVersion { 0 };         // bumped after an Overlord command, so the editor catches up

    // ---- genres
    mst::ProfileLibrary& getLibrary() { return library; }
    // your own profiles: a folder of songs each (Profiles/My Profiles/<name>)
    mst::SongFolders& getSongFolders() { return songs; }
    void refreshSongProfiles();                       // pick up new / changed folders now (also done 4x a second)
    bool createSongProfile (const juce::String& name, juce::File& folderOut);
    juce::String getGenreChoice() const { return genreChoice; }   // "auto" or a genre id
    void setGenreChoice (const juce::String& id) { genreChoice = id; }

    // Which profile the report compares against, plus the detector's guesses
    struct Target { int index = -1; bool automatic = true; std::vector<mst::GenreGuess> guesses; };
    Target resolveTarget (const mst::Features&) const;

private:
    void parameterChanged (const juce::String&, float) override;
    void onLinkMessage (const juce::var&);
    void onOverlordMessage (const juce::var&, const juce::String& from);
    void linkTick();
    juce::String resolvePeer (const juce::String& kind) const;
    std::vector<juce::String> detectChain() const;   // peer ids feeding The Master, first .. last
    void rebindTrackPlan (const juce::String& id, const juce::String& kind, const juce::String& track);
    void sendSet (const juce::String& peerId, const std::map<juce::String, float>& params, const juce::String& note);
    struct LinkTimer : juce::Timer { std::function<void()> fn; void timerCallback() override { fn(); } };
    juce::String servantOnSameTrack (const Peer& helper) const;   // by track name, else by level fingerprint
    std::function<void (const juce::String&)> pendingPrescribe;
    int finishSeq = 0;
    juce::uint32 finishSentMs = 0;
    std::set<juce::String> finishWaiting;
    LinkTimer finishTimer;

    bool pluginMode = true;   // MY PLUGINS first; BUILT-IN FIXES is the alternative
    int chainStage = 0;
    // BALANCE on the faders: Overlord (Claude) moves them and says so; until then the moves go on TRIM at APPLY
    std::set<juce::String> fadersMoved;          // Servant ids whose fader Overlord set for this plan
    double overlordSeenMs = -1.0e9;              // last message from Overlord
    bool overlordHere() const { return juce::Time::getMillisecondCounterHiRes() - overlordSeenMs < 10.0 * 60.0 * 1000.0; }
    mst::ChainPlan chainPlan;
    std::vector<LogEntry> chainLog;
    std::map<juce::String, Peer> peers;
    // level fingerprints over the whole analysis (100 ms steps, linear power): The Master's input
    // and every linked plugin's output, to work out each track's real gain into the mix
    std::map<juce::int64, float> myHist;
    std::map<juce::String, std::map<juce::int64, float>> peerHist;
    juce::CriticalSection nameLock;
    juce::String myTrackName;         // the channel The Master sits on (the master bus); other channels are tracks
    juce::StringArray autoRebelled;   // "kind|track" of plugins The Master switched to REBEL itself (once each)
    juce::StringArray everAsked;
    // POLISH (Overlord): controls you fine-tuned after the mix, "kind|track|param" in lower case. The Master never
    // sends a new value to them; the rest of the mix is brought back to the reference around them.
    juce::StringArray polishLocks;
    bool polishLocked (const juce::String& peerId, const juce::String& param) const;      // "kind|track" of every plugin a prescription asked you to add (asked once = asked)
    static void mergeEnv (std::map<juce::int64, float>& hist, const juce::var& env, const char* key, bool keepSilence = false);
    cdlink::EnvTap env;
    std::unique_ptr<cdlink::Endpoint> link;
    LinkTimer linkTimer;
    void setParam (const juce::String& id, float value);
    void applySection (Section, const mst::FixParams&);

    AnalysisWorker worker, postWorker;
    mst::FixChain chain;
    mst::FixPlan plan;
    int maxBlock = 512;
    std::vector<float> monoR;
    mst::ProfileLibrary library;
    mst::SongFolders songs;
    int songsVersionSeen = -1;
    juce::String genreChoice { "auto" };
    mst::Features savedFeatures;   // restored from the project

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterProcessor)
};
