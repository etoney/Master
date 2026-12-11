#pragma once
// THE MASTER - the other Castle Danger plugins on your tracks: DEAD AIR (noise / hum), FLATLINER
// (rides a lead that jumps around), LOW BLOW (kick/bass ducker), CUTTHROAT (clips drum peaks at the
// source) and DOMINATRIX (saturates a thin bass). Each one reports what it hears on its own track;
// The Master sets it from that, from the track's ROLE (its Servant's) and from the genre.
#include "Tracks.h"

namespace mst
{
struct HelperInfo
{
    juce::String id, kind, track, role;   // role: from The Servant on the same track, if there is one
    juce::var extra;                      // what the plugin reported
};

inline juce::String genreKey (const GenreProfile& g)
{
    const auto s = (g.id.isNotEmpty() ? g.id : g.name).toLowerCase().removeCharacters (" _-");
    return s;
}

inline TrackPlan makeHelperPlan (const HelperInfo& h, const juce::String& fallbackName)
{
    TrackPlan p;
    p.kind = h.kind; p.id = h.id; p.role = h.role;
    p.name = h.track.isNotEmpty() ? h.track : fallbackName;
    p.share = -1.0f;
    return p;
}

//------------------------------------------------------------------------------
// DEAD AIR: it learns the noise by itself. The Master picks how tight it closes, from the genre
// (metal and punk palm mutes want a hard stop, looser genres want tails), the part (a lead's
// sustain breathes, a rhythm part chugs) and how noisy the track really is.
// a track whose noise is too quiet to hear: Dead Air has nothing to remove there
constexpr double kCleanFloorDb = -75.0;
inline bool buzzKillClean (const juce::var& extra)
{
    const double floorDb = extra.getProperty ("floorDb", -120.0);
    return floorDb > -119.0 && floorDb < kCleanFloorDb;
}

inline TrackPlan planBuzzKill (const HelperInfo& h, const Features& mix, const GenreProfile& g)
{
    auto p = makeHelperPlan (h, "Guitar track");
    const auto G = genreKey (g);
    float rel = 0.40f;
    juce::String style = "a natural close for " + g.name;
    if (G == "metal")         { rel = 0.75f; style = "tight, so palm mutes stop dead, like " + g.name + " records"; }
    else if (G == "punk")     { rel = 0.65f; style = "tight, for fast stops and chugs in " + g.name; }
    else if (G == "hardrock") { rel = 0.60f; style = "fairly tight, for " + g.name + " riffs"; }
    else if (G == "rock")     { rel = 0.45f; style = "between tight and natural, for " + g.name; }

    if (roleIs (h.role, { "Lead" }))        { rel -= 0.15f; style << "; a little gentler on a lead so its sustain breathes"; }
    else if (roleIs (h.role, { "Bass" }))   { rel -= 0.10f; style << "; a little gentler on bass so the notes don't choke"; }
    else if (roleIs (h.role, { "Rhythm" })) { rel += 0.05f; }

    const double floorDb = h.extra.getProperty ("floorDb", -120.0);
    const double playDb = h.extra.getProperty ("playDb", -120.0);
    const double secs = h.extra.getProperty ("seconds", 0.0);
    const bool learned = (bool) h.extra.getProperty ("learned", false);
    const double snr = playDb - floorDb;
    if (learned && secs >= 2.0 && playDb > -100.0 && snr < 30.0) { rel += 0.10f; style << "; closing a bit sooner because this track is noisy"; }
    rel = juce::jlimit (0.10f, 0.90f, std::round (rel * 20.0f) / 20.0f);

    p.params["release"] = rel;
    p.params["listen"] = 0.0f;   // HEAR REMOVED off: never print the noise by mistake
    p.why.add ("RELEASE " + juce::String (juce::roundToInt (rel * 100.0f)) + "%: " + style + ".");
    if (buzzKillClean (h.extra))
    {
        p.why.add ("CLEAN: this track's noise sits at " + juce::String (juce::roundToInt (floorDb)) + " dBFS, far too quiet to hear, so Dead Air has nothing to remove here."
                   + (mix.humSeconds >= 1.0f ? juce::String (" The mix's " + juce::String (mix.humHz) + " Hz hum comes from another track.") : juce::String()));
        p.why.add ("HEAR REMOVED: OFF (so you never print the noise by mistake).");
        p.note = "RELEASE " + juce::String (juce::roundToInt (rel * 100.0f)) + "%  //  CLEAN, NOTHING TO REMOVE";
        return p;
    }
    if (mix.humSeconds >= 1.0f)
        p.why.add ("The mix has " + juce::String (mix.humHz) + " Hz hum in its quiet parts (" + juce::String ((int) mix.humSeconds)
                   + " s). Dead Air removes it here, at the source, so The Master doesn't have to notch the whole mix.");
    if (learned && playDb > -100.0)
        p.why.add ("This track's noise floor is " + juce::String (juce::roundToInt (floorDb)) + " dBFS, " + juce::String (juce::roundToInt (snr)) + " dB under your playing"
                   + (snr < 30.0 ? ": noisy, worth gating." : "."));
    else
        p.why.add ("Dead Air hasn't heard this track's noise yet: play a second of silence (nobody playing) and it learns it by itself.");
    p.why.add ("HEAR REMOVED: OFF (so you never print the noise by mistake).");
    p.note = "RELEASE " + juce::String (juce::roundToInt (rel * 100.0f)) + "%"
           + (learned && playDb > -100.0 ? "  //  NOISE " + juce::String (juce::roundToInt (floorDb)) + " dB" : juce::String ("  //  NOISE NOT LEARNED YET"));
    return p;
}

//------------------------------------------------------------------------------
// FLATLINER: rides the lead's level. It reports its own input level distribution (100 ms RMS, the
// parts that are playing): the 10th / 50th / 90th percentiles and the floor between phrases.
inline float leadSwingDb (const std::vector<float>& series)
{
    std::vector<float> act;
    float mx = 0; for (auto v : series) mx = std::max (mx, v);
    if (mx <= 0) return 0.0f;
    for (auto v : series) if (v > mx * 1e-4f) act.push_back (10.0f * std::log10 (v));   // within 40 dB of the loudest: playing
    if (act.size() < 30) return 0.0f;
    std::sort (act.begin(), act.end());
    return act[act.size() * 9 / 10] - act[act.size() / 10];
}

// A bus or track whose name says backing vocals ("BVox Bus", "BGV", "Harmonies", "Gang Vox").
inline bool backingName (const juce::String& n)
{
    for (auto* k : { "bvox", "bv ", "bgv", "back", "harm", "choir", "gang", "bus bv", "bv bus" })
        if (n.containsIgnoreCase (k)) return true;
    return n.trim().equalsIgnoreCase ("bv") || n.startsWithIgnoreCase ("bv");
}

// a guitar track or bus, by its name ("Lead GTR Bus", "Solo Guitar")
inline bool guitarName (const juce::String& n) { return n.containsIgnoreCase ("gtr") || n.containsIgnoreCase ("guitar"); }

// Flatliner, where it's needed: vocals that jump around, and a lead guitar whose solo does. Lead and backing are ridden apart, so the
// ride never lifts the backing vocals up to the lead when they sing alone:
//  - the lead: on its track, or on a LEAD bus when it's spread over several tracks (doubles, comps);
//  - the backing vocals, when there are several and their level swings: on a BACKING bus, gently.
struct FlatAdvice { juce::String where, why; bool backing = false, guitar = false; };

inline float swingOfSum (const std::vector<TrackInfo>& tracks, const std::vector<size_t>& idx)
{
    if (idx.empty()) return 0.0f;
    const size_t T = tracks[idx[0]].series.size();
    std::vector<float> sum (T, 0.0f);
    for (auto i : idx)
        if (tracks[i].series.size() == T)
            for (size_t k = 0; k < T; ++k) sum[k] += tracks[i].series[k];
    return leadSwingDb (sum);
}

// Flatliner goes on the TRACKS (applied to the clip with ARA, or first on the track), never on a bus:
// every track of the lead vocal, of the backing vocals, of the lead guitar that jumps around gets its
// own, and The Master sets them together (matchFlatlinerGroups) so parts on different tracks meet.
enum class FlatGroup { none, lead, backing, guitar };
inline FlatGroup flatGroupOf (const juce::String& role)
{
    if (roleIs (role, { "Lead Vocal" }) || role == "Lead") return FlatGroup::lead;
    if (roleIs (role, { "Backing" })) return FlatGroup::backing;
    if (roleIs (role, { "Lead Guitar" })) return FlatGroup::guitar;
    return FlatGroup::none;
}

inline std::vector<FlatAdvice> flatlinerAdvice (const std::vector<TrackInfo>& tracks)
{
    std::vector<FlatAdvice> out;
    for (auto g : { FlatGroup::lead, FlatGroup::backing, FlatGroup::guitar })
    {
        std::vector<size_t> idx;
        for (size_t i = 0; i < tracks.size(); ++i) if (flatGroupOf (tracks[i].role) == g) idx.push_back (i);
        if (idx.empty()) continue;
        const float groupSwing = swingOfSum (tracks, idx);
        for (auto i : idx)
        {
            const float own = leadSwingDb (tracks[i].series);
            if (groupSwing <= 10.0f && own <= 10.0f) continue;
            const float sw = std::max (groupSwing, own);
            const auto name = tracks[i].name.isNotEmpty() ? tracks[i].name : juce::String ("the track");
            juce::String why = "Its level swings " + juce::String (juce::roundToInt (sw)) + " dB"
                             + (idx.size() > 1 ? juce::String (" (with its ") + juce::String ((int) idx.size() - 1) + " other " + (g == FlatGroup::guitar ? "lead guitar" : (g == FlatGroup::backing ? "backing" : "lead")) + " track" + (idx.size() > 2 ? "s" : "") + ")" : juce::String())
                             + (g == FlatGroup::guitar ? ": low notes sink, bends and harmonics jump out. " : ". ")
                             + "Apply Flatliner to the clip (ARA), or put it first on the track"
                             + (g == FlatGroup::guitar ? " (after Dead Air, if it has one)" : "") + ", then press UPDATE.";
            if (g == FlatGroup::backing) why << " It levels it gently (3 dB at most), so it keeps its shape and stays under the lead.";
            if (idx.size() > 1) why << " The Master sets every " << (g == FlatGroup::guitar ? "lead guitar" : (g == FlatGroup::backing ? "backing vocal" : "lead vocal"))
                                    << " Flatliner together, so parts on different tracks meet at one level.";
            out.push_back ({ name, why, g == FlatGroup::backing, g == FlatGroup::guitar });
        }
    }
    return out;
}

// FLATLINER ON A LEAD GUITAR: keeps the solo on top. Low notes and legato runs come up, bends, pinch
// harmonics and picked accents come down. Slower than on a vocal (notes ring, and a fast ride would
// pump the sustain), a smaller range (the solo's shape is part of it), and the gate sits above the amp's
// hiss so the fader never lifts the noise between phrases.
inline TrackPlan planFlatlinerGuitar (TrackPlan p, const HelperInfo& h, const GenreProfile& g, float p10, float p50, float p90, float floor)
{
    const juce::String part = roleIs (h.role, { "Rhythm" }) ? "the part" : "the solo";
    const float swing = p90 - p10;
    const auto G = genreKey (g);
    float speed = 35.0f;
    if (G == "metal") speed = 40.0f; else if (G == "punk") speed = 30.0f;
    const bool steady = swing < 6.0f;
    const float range = steady ? 3.0f : juce::jlimit (3.0f, 6.0f, std::round (swing * 0.35f));
    const float target = juce::jlimit (-40.0f, 0.0f, std::round (p50 * 2.0f) / 2.0f);
    float gate = std::max (floor + 10.0f, -80.0f);
    gate = std::min (gate, p10 - 4.0f);
    gate = juce::jlimit (-80.0f, -20.0f, std::round (gate));
    p.params["ride"] = 1.0f; p.params["follow"] = 1.0f; p.params["target"] = target; p.params["range"] = range;
    p.params["speed"] = speed; p.params["gate"] = gate; p.params["output"] = 0.0f;
    p.why.add ("RANGE " + juce::String (juce::roundToInt (range)) + " dB: " + (steady
               ? part + " is already steady (it swings only " + juce::String (swing, 1) + " dB), so just a gentle ride."
               : part + " swings " + juce::String (swing, 1) + " dB between its quiet and loud notes; the ride keeps it on top without flattening its shape."));
    p.why.add ("SECTIONS ON: the ride follows where " + part + " has been sitting for the last few seconds, so a part that builds still builds.");
    p.why.add ("TARGET " + juce::String (target, 1) + " dB: where " + part + " sits on average, used only if you turn SECTIONS off.");
    p.why.add ("SPEED " + juce::String (juce::roundToInt (speed)) + "%: slower than on a vocal, so held notes and feedback ring out without pumping.");
    p.why.add ("GATE " + juce::String (juce::roundToInt (gate)) + " dB: the amp's noise between phrases sits around " + juce::String (juce::roundToInt (floor))
               + " dB; below the gate the fader freezes, so the hiss is never pushed up.");
    p.note = "GUITAR  //  RANGE " + juce::String (juce::roundToInt (range)) + " dB  //  SWING WAS " + juce::String (juce::roundToInt (swing)) + " dB";
    return p;
}

inline TrackPlan planFlatliner (const HelperInfo& h, const GenreProfile& g)
{
    auto p = makeHelperPlan (h, "Lead track");
    const double secs = h.extra.getProperty ("seconds", 0.0);
    if (secs < 5.0)
    {
        p.why.add ("Flatliner has only heard " + juce::String (secs, 1) + " s of this track. Play the song again, then press UPDATE.");
        p.note = "NOT ENOUGH HEARD YET";
        return p;
    }
    const float p10 = (float) (double) h.extra.getProperty ("p10", -40.0);
    const float p50 = (float) (double) h.extra.getProperty ("p50", -20.0);
    const float p90 = (float) (double) h.extra.getProperty ("p90", -12.0);
    const float floor = (float) (double) h.extra.getProperty ("floorDb", -80.0);
    const float swing = p90 - p10;
    const auto G = genreKey (g);

    float factor = 0.6f, speed = 50.0f;
    if (G == "metal")         { factor = 0.65f; speed = 55.0f; }
    else if (G == "hardrock") { factor = 0.60f; speed = 50.0f; }
    else if (G == "rock")     { factor = 0.55f; speed = 45.0f; }
    else if (G == "punk")     { factor = 0.50f; speed = 40.0f; }

    const bool steady = swing < 6.0f;
    const bool backingRide = roleIs (h.role, { "Backing" }) || backingName (h.track);   // the backing vocals: ridden gently
    // a lead guitar: notes ring and bend, so the hand moves slower, and the amp's noise sits higher
    const bool guitar = h.role.containsIgnoreCase ("Guitar") || (h.role == "Lead" && guitarName (h.track));
    if (guitar) return planFlatlinerGuitar (p, h, g, p10, p50, p90, floor);
    // SECTIONS on: the ride follows the vocal's own level over the last few seconds, so a louder chorus
    // stays louder; the range only has to even out the words, never whole sections
    const float range = steady || backingRide ? 3.0f : juce::jlimit (3.0f, 8.0f, std::round (swing * factor * 0.6f));
    const float target = juce::jlimit (-40.0f, 0.0f, std::round (p50 * 2.0f) / 2.0f);
    float gate = std::max (floor + 6.0f, -80.0f);
    gate = std::min (gate, p10 - 6.0f);
    gate = juce::jlimit (-80.0f, -20.0f, std::round (gate));

    p.params["ride"] = 1.0f;
    p.params["follow"] = 1.0f;
    p.params["target"] = target;
    p.params["range"] = range;
    p.params["speed"] = speed;
    p.params["gate"] = gate;
    p.params["output"] = 0.0f;

    p.why.add ("RANGE " + juce::String (juce::roundToInt (range)) + " dB: " + (backingRide && ! steady
               ? juce::String ("backing vocals swing ") + juce::String (swing, 1) + " dB; a gentle ride evens them out but keeps their shape, so they stay under the lead."
               : steady
               ? juce::String ("the lead is already steady (it swings only ") + juce::String (swing, 1) + " dB), so just a gentle ride."
               : juce::String ("the lead swings ") + juce::String (swing, 1) + " dB between its quiet and loud parts; " + g.name
                 + " keeps the words even, with some life left in them."));
    p.why.add ("SECTIONS ON: the ride follows where the vocal has been sitting for the last few seconds, so it evens out the words "
               "but a louder chorus stays louder and a quiet verse stays quiet.");
    p.why.add ("TARGET " + juce::String (target, 1) + " dB: where the lead sits on average, used only if you turn SECTIONS off. "
               "The Servant's TRIM does the balance against the band.");
    p.why.add ("SPEED " + juce::String (juce::roundToInt (speed)) + "%: " + (speed >= 55.0f ? "quick, to catch every word." : "natural, like a patient hand on the fader."));
    p.why.add ("GATE " + juce::String (juce::roundToInt (gate)) + " dB: the gaps between phrases sit around " + juce::String (juce::roundToInt (floor))
               + " dB; below the gate the fader freezes, so breaths and room noise aren't pushed up.");
    p.note = "RANGE " + juce::String (juce::roundToInt (range)) + " dB  //  SECTIONS  //  SWING WAS " + juce::String (juce::roundToInt (swing)) + " dB";
    return p;
}
// The Flatliners of one group (the lead vocal's tracks, the backing vocals', the lead guitar's), set
// together. A track that takes turns with the main one (a verse on one track, the chorus on another) is
// brought to the main one's level, so the parts meet; a double that sings along keeps its own balance
// (The Servant's TRIM sets that) and moves the same way as the main one.
inline float togetherShare (const TrackInfo& a, const TrackInfo& ref)
{
    if (a.series.size() != ref.series.size() || ref.series.size() < 30) return 1.0f;
    auto on = [] (const std::vector<float>& s) { float mx = 0; for (auto v : s) mx = std::max (mx, v); std::vector<bool> r (s.size()); for (size_t k = 0; k < s.size(); ++k) r[k] = mx > 0 && s[k] > mx * 3.2e-4f; return r; };
    const auto x = on (a.series), y = on (ref.series);
    size_t both = 0, mine = 0;
    for (size_t k = 0; k < x.size(); ++k) if (x[k]) { ++mine; if (y[k]) ++both; }
    return mine > 0 ? (float) both / (float) mine : 0.0f;
}

inline void matchFlatlinerGroups (std::vector<TrackPlan>& plans, const std::vector<HelperInfo>& helpers, const std::vector<TrackInfo>& tracks)
{
    auto helperOf = [&] (const juce::String& id) -> const HelperInfo* { for (auto& h : helpers) if (h.id == id) return &h; return nullptr; };
    auto trackOf = [&] (const juce::String& name) -> const TrackInfo* { for (auto& t : tracks) if (t.name.equalsIgnoreCase (name)) return &t; return nullptr; };
    for (auto g : { FlatGroup::lead, FlatGroup::backing, FlatGroup::guitar })
    {
        struct M { TrackPlan* plan; const HelperInfo* h; const TrackInfo* t; float p50; size_t active; };
        std::vector<M> ms;
        for (auto& p : plans)
        {
            if (p.kind != "flatliner" || p.rebel || p.params.empty() || p.name.containsIgnoreCase ("bus")) continue;
            const auto* h = helperOf (p.id);
            const auto* t = trackOf (p.name);
            if (h == nullptr || t == nullptr || flatGroupOf (t->role) != g) continue;
            size_t act = 0; float mx = 0; for (auto v : t->series) mx = std::max (mx, v);
            for (auto v : t->series) if (mx > 0 && v > mx * 3.2e-4f) ++act;
            ms.push_back ({ &p, h, t, (float) (double) h->extra.getProperty ("p50", -100.0), act });
        }
        if (ms.size() < 2) continue;
        // the main one: the track that plays the most
        size_t ref = 0;
        for (size_t k = 1; k < ms.size(); ++k) if (ms[k].active > ms[ref].active) ref = k;
        auto& R = ms[ref];
        R.plan->why.add ("GROUP: the main " + juce::String (g == FlatGroup::guitar ? "lead guitar" : (g == FlatGroup::backing ? "backing vocal" : "lead vocal"))
                         + " track; the other " + juce::String ((int) ms.size() - 1) + " meet its level.");
        for (size_t k = 0; k < ms.size(); ++k)
        {
            if (k == ref) continue;
            auto& m = ms[k];
            const float together = togetherShare (*m.t, *R.t);
            if (together < 0.3f)
            {
                const float off = std::round (juce::jlimit (-6.0f, 6.0f, R.p50 - m.p50) * 2.0f) / 2.0f;
                m.plan->params["output"] = off;
                m.plan->why.add ("OUTPUT " + juce::String (off > 0 ? "+" : "") + juce::String (off, 1) + " dB: this track carries other parts than " + R.t->name
                                 + " (they play together only " + juce::String (juce::roundToInt (together * 100.0f)) + "% of the time), so it's brought to "
                                 + R.t->name + "'s level and the parts meet.");
                if (std::abs (off) >= 0.5f) m.plan->note << "  //  OUTPUT " << (off > 0 ? "+" : "") << juce::String (off, 1) << " TO MEET " << R.t->name.toUpperCase();
            }
            else
            {
                m.plan->params["output"] = 0.0f;
                for (auto* k2 : { "range", "speed" }) if (R.plan->params.count (k2) > 0) m.plan->params[k2] = R.plan->params[k2];
                m.plan->why.add ("A double of " + R.t->name + " (they play together " + juce::String (juce::roundToInt (together * 100.0f))
                                 + "% of the time): same RANGE and SPEED, so the two move as one; The Servant's TRIM keeps their balance.");
            }
        }
    }
}

//------------------------------------------------------------------------------
// LOW BLOW: ducks the bass under each kick (the kick comes in on its sidechain).
// The clash comes from the Kick and Bass Servants: how close their levels are in the same low bands.
struct LowClash
{
    bool measured = false, found = false;
    int band = 1;                 // the low band where they fight most (0 SUB, 1 BASS, 2 LOW)
    int kickBand = 1;             // where the kick's thump sits
    float gapDb = 99.0f;          // level difference between kick and bass in that band (small = they fight)
    juce::String kickName, bassName;
};

inline LowClash findLowClash (const std::vector<TrackInfo>& tracks)
{
    LowClash c;
    const TrackInfo *kick = nullptr, *bass = nullptr;
    for (auto& t : tracks)
    {
        if (kick == nullptr && roleIs (t.role, { "Kick" })) kick = &t;
        if (bass == nullptr && roleIs (t.role, { "Bass" })) bass = &t;
    }
    if (kick == nullptr) for (auto& t : tracks) if (roleIs (t.role, { "Drums" })) { kick = &t; break; }
    if (kick == nullptr || bass == nullptr) return c;
    c.measured = true;
    c.kickName = kick->name.isNotEmpty() ? kick->name : juce::String ("the kick");
    c.bassName = bass->name.isNotEmpty() ? bass->name : juce::String ("the bass");
    auto db = [] (double p) { return (float) (10.0 * std::log10 (std::max (1e-14, p))); };
    float kMax = -200, bMax = -200;
    for (int b = 0; b < 3; ++b)
    {
        kMax = std::max (kMax, db (kick->bandPow[(size_t) b]));
        bMax = std::max (bMax, db (bass->bandPow[(size_t) b]));
        if (db (kick->bandPow[(size_t) b]) >= kMax) c.kickBand = b;
    }
    for (int b = 0; b < 3; ++b)
    {
        const float k = db (kick->bandPow[(size_t) b]), s = db (bass->bandPow[(size_t) b]);
        if (k < kMax - 10.0f || s < bMax - 10.0f) continue;          // only bands that matter to both
        const float gap = std::abs (k - s);
        if (gap < c.gapDb) { c.gapDb = gap; c.band = b; }
    }
    c.found = c.gapDb <= 10.0f;
    return c;
}

inline TrackPlan planLowBlow (const HelperInfo& h, const LowClash& clash, const GenreProfile& g)
{
    auto p = makeHelperPlan (h, "Bass track");
    const auto G = genreKey (g);
    float depth = 5.0f, release = 90.0f, hold = 15.0f;
    if (G == "metal")         { depth = 6.0f; release = 50.0f; hold = 5.0f; }
    else if (G == "punk")     { depth = 5.0f; release = 60.0f; hold = 10.0f; }
    else if (G == "hardrock") { depth = 5.0f; release = 70.0f; }
    else if (G == "rock")     { depth = 4.0f; release = 90.0f; }
    juce::String depthWhy = juce::String (juce::roundToInt (depth)) + " dB is typical for " + g.name;
    if (clash.measured)
    {
        if (clash.found && clash.gapDb < 3.0f) { depth += 1.0f; depthWhy << ", one more because " << clash.kickName << " and " << clash.bassName << " are almost exactly as loud in the same range"; }
        else if (! clash.found)                { depth = std::max (2.0f, depth - 2.0f); depthWhy << ", but they hardly overlap here, so a lighter touch"; }
    }

    // crossover: just above where the kick's thump sits
    float xo = 120.0f;
    juce::String xoWhy = "the usual split between the kick's thump and the bass's growl";
    if (clash.measured)
    {
        static const float xos[] = { 90.0f, 140.0f, 160.0f };
        static const char* where[] = { "in the sub (20-60 Hz)", "around 60-120 Hz", "around 120-250 Hz" };
        xo = xos[clash.kickBand];
        xoWhy = clash.kickName + "'s thump sits " + where[clash.kickBand] + ", so only the bass below " + juce::String (juce::roundToInt (xo)) + " Hz makes way; its growl stays";
    }

    // release: back before the next hit
    const double gap = h.extra.getProperty ("gapMs", 0.0);
    juce::String relWhy = "a natural recovery for " + g.name;
    if (gap >= 80.0)
    {
        release = juce::jlimit (30.0f, 200.0f, std::round ((float) gap * 0.3f));
        relWhy = "your kicks land about every " + juce::String (juce::roundToInt ((float) gap)) + " ms, so the bass is fully back well before the next one";
    }

    p.params["depth"] = depth; p.params["attack"] = 1.0f; p.params["hold"] = hold; p.params["release"] = release;
    p.params["sensitivity"] = 60.0f; p.params["mode"] = 0.0f; p.params["crossover"] = xo; p.params["lookahead"] = 1.0f; p.params["listen"] = 0.0f;

    if (clash.measured && clash.found)
        p.why.add (clash.kickName + " and " + clash.bassName + " fight " + juce::String (bandDefs()[(size_t) clash.band].label) + " ("
                   + bandDefs()[(size_t) clash.band].range + " Hz): their levels there are only " + juce::String (clash.gapDb, 1) + " dB apart.");
    else if (! clash.measured)
        p.why.add ("No Servant with ROLE Kick (or Drums) and Bass, so The Master can't measure the clash: genre settings. Put The Servant on both for a closer fit.");
    p.why.add ("DEPTH -" + juce::String (juce::roundToInt (depth)) + " dB: " + depthWhy + ".");
    p.why.add ("CROSSOVER " + juce::String (juce::roundToInt (xo)) + " Hz (LOWS ONLY): " + xoWhy + ".");
    p.why.add ("RELEASE " + juce::String (juce::roundToInt (release)) + " ms, HOLD " + juce::String (juce::roundToInt (hold)) + " ms: " + relWhy + ".");
    // Low Blow's "sidechain" means a kick arrived in the last 3 s: false whenever the song is stopped.
    // What matters is whether the kick reaches it at all, so a few seconds of kick heard counts too.
    const bool side = (bool) h.extra.getProperty ("sidechain", false) || (double) h.extra.getProperty ("kickSeconds", 0.0) >= 5.0;
    if (! side)
        p.why.add ("Low Blow hears no kick on its sidechain yet. Send the kick track to Low Blow's sidechain input (in Studio Pro: the sidechain button in Low Blow's window). Until then it leaves the bass alone.");
    p.note = "DEPTH -" + juce::String (juce::roundToInt (depth)) + " dB  //  " + juce::String (juce::roundToInt (xo)) + " Hz  //  REL " + juce::String (juce::roundToInt (release)) + " ms"
           + (side ? juce::String() : juce::String ("  //  NO KICK ON SIDECHAIN"));
    return p;
}

//------------------------------------------------------------------------------
// CUTTHROAT ON A DRUM TRACK: clip the hits that make the mix's peaks at the source. A clipper shaves
// the spike off each hit and keeps the punch, where a compressor softens it; The Servant's
// compressor on that track is switched off so the two don't double up.
inline bool wantsDrumClip (const TrackPlan& sv)
{
    return sv.kind == "servant" && sv.compOn && roleIs (sv.role, { "Kick", "Snare", "Drums" });
}

inline TrackPlan planTrackChop (const HelperInfo& h, const TrackInfo* t, const GenreProfile& g)
{
    auto p = makeHelperPlan (h, "Drum track");
    const bool kit = roleIs (h.role, { "Drums" });
    const auto G = genreKey (g);
    const double peak = h.extra.getProperty ("songPeakDb", -100.0);
    const double secs = h.extra.getProperty ("seconds", 0.0);
    if (secs < 5.0 || peak <= -90.0)
    {
        p.why.add ("Cutthroat on this track hasn't heard the song yet: press RESET on The Master, play the song, then UPDATE.");
        p.note = "NOT HEARD YET";
        return p;
    }
    float shave = 3.0f;
    juce::String shaveWhy = "a typical shave for a drum track";
    if (t != nullptr && t->transSeconds >= 5.0f)
    {
        shave = juce::jlimit (2.0f, 6.0f, std::round (t->transP95 * 0.3f * 2.0f) / 2.0f);
        shaveWhy = "its hits stick out " + juce::String (juce::roundToInt (t->transP95)) + " dB over its body";
    }
    if (G == "metal" || G == "punk") { shave = std::min (6.0f, shave + 1.0f); shaveWhy << ", a little deeper for " << g.name; }
    const float ceiling = juce::jlimit (-24.0f, 0.0f, std::round ((float) (peak - shave) * 10.0f) / 10.0f);

    p.params["mode"] = 0.0f; p.params["shape"] = kit ? 1.0f : 0.0f; p.params["inputDb"] = 0.0f; p.params["ceilingDb"] = ceiling;
    p.params["color"] = 0.0f; p.params["mix"] = 100.0f; p.params["outputDb"] = 0.0f; p.params["oversample"] = 1.0f;
    p.params["gainMatch"] = 0.0f; p.params["scraps"] = 0.0f;

    p.why.add ("CEILING " + juce::String (ceiling, 1) + " dB: " + juce::String (shave, 1) + " dB under this track's loudest hit (" + juce::String (peak, 1)
               + " dBFS), because " + shaveWhy + ". Only the spikes are shaved.");
    p.why.add (kit ? "SHAPE SOFT: rounds the hits of a full kit, so cymbals don't crunch."
                   : "SHAPE HARD: a clean, flat cut keeps the crack of each hit.");
    p.why.add ("MODE MASTER, COLOR 0: transparent; nothing below the ceiling changes. OVERSAMPLING 2x keeps it clean without much CPU.");
    p.why.add ("The Servant's compressor on this track is off: Cutthroat handles its peaks, with more punch than compressing them.");
    p.note = "CEILING " + juce::String (ceiling, 1) + " dB  //  SHAVES " + juce::String (shave, 1) + " dB  //  " + (kit ? "SOFT" : "HARD");
    return p;
}

//------------------------------------------------------------------------------
// DOMINATRIX ON THE BASS: a bass whose 250 Hz - 2 kHz is thin all but disappears on phones and small
// speakers. Saturation adds the harmonics that let it be heard there, without changing its level.
inline float bassHarmonicsDb (const TrackInfo& t)
{
    const double low = t.bandPow[0] + t.bandPow[1], harm = t.bandPow[3] + t.bandPow[4] + t.bandPow[5];
    if (low <= 1e-12) return 0.0f;
    return (float) (10.0 * std::log10 (std::max (harm, 1e-12) / low));
}
constexpr float kThinBassDb = -10.0f;   // below this the bass needs harmonics to be heard on small speakers

inline TrackPlan planTrackDom (const HelperInfo& h, const TrackInfo* t, const GenreProfile& g)
{
    auto p = makeHelperPlan (h, "Bass track");
    const auto G = genreKey (g);
    const bool heavy = G == "metal" || G == "punk" || G == "hardrock";
    float sat = 25.0f;
    juce::String why = "no Servant measurement on this track, so a moderate amount";
    if (t != nullptr)
    {
        const float hd = bassHarmonicsDb (*t);
        sat = juce::jlimit (15.0f, 45.0f, std::round (25.0f + (kThinBassDb - hd) * 3.0f));
        why = "its 250 Hz - 2 kHz sits " + juce::String (-hd, 1) + " dB under its lows" + (hd < kThinBassDb ? juce::String (", thin on small speakers") : juce::String (", already fairly audible"));
    }
    p.params["discipline"] = 0.0f; p.params["saturation"] = sat; p.params["satType"] = heavy ? 4.0f : 1.0f; p.params["analog"] = 0.0f;
    p.params["mix"] = 100.0f; p.params["width"] = 100.0f; p.params["bassMono"] = 0.0f; p.params["outputDb"] = 0.0f;
    p.params["ceiling"] = 2.0f; p.params["quality"] = 1.0f; p.params["match"] = 1.0f;
    p.why.add ("SATURATION " + juce::String (juce::roundToInt (sat)) + "% " + (heavy ? "WHIP" : "TUBE") + ": " + why + ". "
               + (heavy ? "WHIP adds the bite heavy bass needs to cut through guitars." : "TUBE adds warm, even harmonics."));
    p.why.add ("DISCIPLINE 0, CEILING OFF: no compression or clipping here (The Servant compresses the bass).");
    p.why.add ("MATCH ON: the level stays the same, so the mix balance doesn't move.");
    p.note = "SAT " + juce::String (juce::roundToInt (sat)) + "% " + (heavy ? "WHIP" : "TUBE") + "  //  MATCH ON";
    return p;
}

//------------------------------------------------------------------------------
// AFTERLIFE (reverb): the space, matched to the reference. On a vocal it's a plate that ducks under the
// words and starts after a tempo-locked pre-delay, so the words stay up front; on drums a tight room;
// on guitars a short room; on a bus or the whole mix, the reference's own space. DECAY comes from how
// long the reference songs ring after a stop (or the genre's usual space), shorter on drums and guitars;
// SEND from how wet the reference is against your mix. The delay is left exactly as you set it.
inline juce::String afterlifeRoleOf (const HelperInfo& h)
{
    if (h.role.isNotEmpty() && h.role != "Other") return h.role;
    const auto n = h.track;
    auto has = [&] (std::initializer_list<const char*> words) { for (auto* w : words) if (n.containsIgnoreCase (w)) return true; return false; };
    if (has ({ "bvox", "backing", "bckng", "harmony", "choir" })) return "Backing Vocals";
    if (has ({ "vox", "vocal", "voice", "vx", "sing" })) return "Lead Vocal";
    if (has ({ "drum", "kit", "snare", "kick", "tom", "room", "ovh", "overhead" })) return "Drums";
    if (has ({ "gtr", "guitar" })) return "Rhythm Guitar";
    if (has ({ "bass" })) return "Bass";
    if (has ({ "key", "synth", "pad", "piano", "organ" })) return "Keys / Pads";
    return "Mix";
}

struct SpaceTarget { float decay = 1.6f, tailDb = -24.0f; bool measured = false; };
inline SpaceTarget spaceOf (const GenreProfile& g)
{
    SpaceTarget t;
    if (g.hasSpace()) { t.decay = juce::jlimit (0.3f, 6.0f, g.spaceDecay); t.tailDb = g.spaceTailDb; t.measured = true; return t; }
    const auto G = genreKey (g);   // the usual space when the profile has no measured songs
    if (G == "metal")         { t.decay = 1.0f; t.tailDb = -28.0f; }
    else if (G == "punk")     { t.decay = 0.9f; t.tailDb = -28.0f; }
    else if (G == "hardrock") { t.decay = 1.3f; t.tailDb = -25.0f; }
    else if (G == "rock")     { t.decay = 1.5f; t.tailDb = -24.0f; }
    else                      { t.decay = 1.8f; t.tailDb = -22.0f; }
    return t;
}

inline TrackPlan planAfterlife (const HelperInfo& h, const Features& mix, const GenreProfile& g, int currentSpace)
{
    auto p = makeHelperPlan (h, "Reverb");
    const auto role = afterlifeRoleOf (h);
    p.role = role;
    const auto sp = spaceOf (g);
    const bool vocal = isLeadVocal (role) || roleIs (role, { "Lead Vocal", "Backing" }), back = roleIs (role, { "Backing" });
    const bool drums = roleIs (role, { "Kick", "Snare", "Drums" });
    const bool guitar = roleIs (role, { "Rhythm", "Lead Guitar" });
    const bool bass = roleIs (role, { "Bass" });
    const bool keys = roleIs (role, { "Keys" });

    // the space itself: a plate on vocals, a tight chamber on drums and guitars; a loaded IR is kept
    int space = currentSpace;
    juce::String spaceWhy;
    if (currentSpace != 8)   // 8 = LOADED IR: your own impulse response stays
    {
        if (vocal)                 { space = 5; spaceWhy = "IRON PLATE: the classic vocal reverb, dense and smooth, so the voice gets a tail without a room around it"; }
        else if (drums || guitar)  { space = 0; spaceWhy = "CHAMBER: a small, tight room that thickens " + juce::String (drums ? "the kit" : "the guitars") + " without washing them out"; }
        else                       { space = 6; spaceWhy = "MAUSOLEUM: a bright hall that sits behind the whole mix"; }
    }
    else spaceWhy = "LOADED IR: your own impulse response stays";

    // decay: the reference's space, shorter on drums and guitars so the hits and chugs stay tight
    const float factor = vocal ? 1.0f : (drums ? 0.6f : (guitar ? 0.7f : (keys ? 1.2f : 1.0f)));
    const float decay = std::round (juce::jlimit (0.3f, 6.0f, sp.decay * factor) * 10.0f) / 10.0f;
    juce::String decayWhy = sp.measured
        ? g.name + "'s songs ring for about " + juce::String (sp.decay, 1) + " s after a stop"
        : juce::String ("the usual space for ") + g.name + " (about " + juce::String (sp.decay, 1) + " s)";
    if (factor < 0.95f) decayWhy << ", shorter here so " << (drums ? "the hits" : "the chugs") << " stay tight";
    else if (factor > 1.05f) decayWhy << ", a little longer behind sustained keys";

    // pre-delay: tempo-locked, so the reverb lands in the groove behind the dry sound
    const double bpm = h.extra.getProperty ("bpm", 0.0);
    const double beatMs = bpm > 30.0 ? 60000.0 / bpm : 500.0;
    const double div = vocal ? 8.0 : (drums ? 16.0 : 8.0);   // 1/32 note on vocals and guitars, 1/64 on drums
    const float pre = (float) juce::jlimit (vocal ? 20.0 : 0.0, vocal ? 120.0 : 40.0, std::round (beatMs / div * 10.0) / 10.0);
    const juce::String preWhy = bpm > 30.0
        ? "a " + juce::String (div == 8.0 ? "1/32" : "1/64") + " note at " + juce::String (juce::roundToInt ((float) bpm)) + " BPM, so the tail starts in time with the song"
            + (vocal ? " and the words land dry and clear before it" : "")
        : juce::String ("the song's tempo isn't known yet (press play once), so a usual ") + (vocal ? "vocal" : "short") + " pre-delay";

    // how wet: a starting point per part, then up or down by how much wetter or drier the reference is
    float send = vocal ? (back ? 22.0f : 16.0f) : (drums ? 10.0f : (guitar ? 8.0f : (keys ? 20.0f : 12.0f)));
    juce::String sendWhy = "a usual amount for " + juce::String (vocal ? (back ? "backing vocals" : "a lead vocal") : (drums ? "drums" : (guitar ? "guitars" : (keys ? "keys" : "a reverb bus"))));
    if (mix.hasSpace())
    {
        const float wetter = juce::jlimit (-6.0f, 6.0f, sp.tailDb - mix.tailDb);   // + = the reference is wetter than your mix
        if (std::abs (wetter) >= 1.5f)
        {
            send = juce::jlimit (0.0f, 60.0f, send * std::pow (10.0f, wetter / 20.0f));
            sendWhy << (wetter > 0 ? ", more because " : ", less because ") << g.name << "'s tails are " << juce::String (std::abs (wetter), 1)
                    << " dB " << (wetter > 0 ? "louder" : "quieter") << " than your mix's";
        }
    }
    if (bass) { send = 0.0f; sendWhy = "reverb on the bass only muddies the low end; it stays dry"; }
    send = std::round (send * 10.0f) / 10.0f;

    p.params["rv_on"] = 1.0f; p.params["rv_space"] = (float) space; p.params["rv_decay"] = decay; p.params["rv_predelay"] = pre;
    p.params["rv_send"] = send;
    p.params["rv_lowcut"] = vocal ? 300.0f : (drums ? 250.0f : 300.0f);
    p.params["rv_highcut"] = vocal ? 9000.0f : (drums ? 8000.0f : 7000.0f);
    p.params["rv_duck"] = vocal && ! back ? 35.0f : 0.0f;
    p.params["dry"] = 100.0f;

    p.why.add (spaceWhy + ".");
    p.why.add ("DECAY " + juce::String (decay, 1) + " s: " + decayWhy + ".");
    p.why.add ("PRE-DELAY " + juce::String (juce::roundToInt (pre)) + " ms: " + preWhy + ".");
    p.why.add ("SEND " + juce::String (juce::roundToInt (send)) + "%: " + sendWhy + ".");
    p.why.add ("LOW CUT " + juce::String (juce::roundToInt (p.params["rv_lowcut"])) + " Hz, HIGH CUT " + juce::String (p.params["rv_highcut"] / 1000.0f, 1)
               + " kHz: the reverb stays out of the low end (no mud) and off the esses and cymbals.");
    if (p.params["rv_duck"] > 0.0f) p.why.add ("DUCK 35%: the reverb pulls back while the vocal sings and blooms in the gaps, so the words stay clear.");
    p.why.add ("DELAY: left as you set it (and your section lanes too).");
    if (! mix.hasSpace()) p.why.add ("Your mix had too few clean stops to measure its space: SEND is a starting point. REFINE after a listen.");
    p.note = "SEND " + juce::String (juce::roundToInt (send)) + "%  //  DECAY " + juce::String (decay, 1) + " s  //  PRE " + juce::String (juce::roundToInt (pre)) + " ms";
    return p;
}
} // namespace mst
