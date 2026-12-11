#pragma once
// THE MASTER - "MY PLUGINS" mode: a prescription of Castle Danger plugins for the master bus,
// the exact settings for each, and a plain-English reason for every change.
#include "Cure.h"
#include "Helpers.h"
#include "Freak.h"

namespace mst
{
struct ChainChange
{
    juce::String plugin, param, label;   // plugin kind, parameter id, what the user sees ("OUTPUT")
    float from = 0, to = 0;              // 'from' is filled in when the plan is applied
    juce::String unit, why;
    bool hasFrom = false;
};

struct ChainStep
{
    juce::String kind, name, role;       // "chopshop", "Cutthroat", "Shaves the drum peaks..."
    std::map<juce::String, float> params;
    juce::StringArray notes;             // The Freak: a short reason per band, shown in the plugin
};

struct ChainPlan
{
    bool valid = false;
    juce::String genreName;
    double seconds = 0;
    std::vector<ChainStep> steps;             // in order, first to last (The Master always comes after them)
    std::vector<ChainChange> changes;
    bool masterEq = false;                    // The Master's own TONE MATCH EQ is part of the plan
    bool headroom = false;                    // made for -6 dB output (headroom for a separate mastering step)
    FixParams masterFix;                      // its built-in settings in this mode (EQ + safety limiter only)
    juce::StringArray onTracks;               // advice for individual tracks (Dead Air, Flatliner...)
    // track plugins The Master asks you to add: kind ("buzzkill", "flatliner", "lowblow"), the track
    // ("" = every guitar and bass track) and the reason (shown as the row's tooltip)
    struct TrackAdd { juce::String kind, track, why; };
    std::vector<TrackAdd> adds;
    void removeAdds (const juce::String& kind)
    {
        adds.erase (std::remove_if (adds.begin(), adds.end(), [&] (const TrackAdd& a) { return a.kind == kind; }), adds.end());
    }
    juce::StringArray cantFix;
    Features before;                          // what the plan was made from
    std::vector<TrackPlan> tracks;            // The Servant on each linked track, then Dead Air / Flatliner
    juce::String tracksNote;
    juce::StringArray leftOut;                // linked plugins the plan leaves out on purpose (on a bus): UPDATE can't add them

    const ChainStep* step (const juce::String& kind) const
    {
        for (auto& s : steps) if (s.kind == kind) return &s;
        return nullptr;
    }

    juce::var toVar() const
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("genre", genreName);
        o->setProperty ("seconds", seconds);
        juce::Array<juce::var> st;
        for (auto& s : steps)
        {
            auto* so = new juce::DynamicObject();
            so->setProperty ("kind", s.kind); so->setProperty ("name", s.name); so->setProperty ("role", s.role);
            auto* po = new juce::DynamicObject();
            for (auto& [k, v] : s.params) po->setProperty (k, (double) v);
            so->setProperty ("params", juce::var (po));
            if (! s.notes.isEmpty()) so->setProperty ("notes", s.notes.joinIntoString ("\n"));
            st.add (juce::var (so));
        }
        o->setProperty ("steps", st);
        juce::Array<juce::var> ch;
        for (auto& c : changes)
        {
            auto* co = new juce::DynamicObject();
            co->setProperty ("plugin", c.plugin); co->setProperty ("param", c.param); co->setProperty ("label", c.label);
            co->setProperty ("from", (double) c.from); co->setProperty ("to", (double) c.to); co->setProperty ("hasFrom", c.hasFrom);
            co->setProperty ("unit", c.unit); co->setProperty ("why", c.why);
            ch.add (juce::var (co));
        }
        o->setProperty ("changes", ch);
        o->setProperty ("masterEq", masterEq);
        o->setProperty ("headroom", headroom);
        FixPlan fp; fp.p = masterFix;
        o->setProperty ("masterFix", fp.toVar());
        o->setProperty ("onTracks", onTracks.joinIntoString ("\n"));
        {
            juce::Array<juce::var> ad;
            for (auto& a : adds) { auto* ao = new juce::DynamicObject(); ao->setProperty ("kind", a.kind); ao->setProperty ("track", a.track); ao->setProperty ("why", a.why); ad.add (juce::var (ao)); }
            o->setProperty ("adds", ad);
        }
        o->setProperty ("cantFix", cantFix.joinIntoString ("\n"));
        o->setProperty ("before", before.toVar());
        juce::Array<juce::var> tr;
        for (auto& t : tracks)
        {
            auto* to = new juce::DynamicObject();
            to->setProperty ("kind", t.kind); to->setProperty ("note", t.note); to->setProperty ("rebel", t.rebel);
            to->setProperty ("id", t.id); to->setProperty ("name", t.name); to->setProperty ("role", t.role);
            to->setProperty ("share", (double) t.share); to->setProperty ("trim", (double) t.trimDb); to->setProperty ("fader", (double) t.faderDb);
            to->setProperty ("comp", (double) t.comp); to->setProperty ("compOn", t.compOn);
            to->setProperty ("deess", (double) t.deess); to->setProperty ("deessOn", t.deessOn);
            to->setProperty ("transAtk", (double) t.transAtk); to->setProperty ("transSus", (double) t.transSus); to->setProperty ("transOn", t.transOn);
            juce::Array<juce::var> e; for (auto v : t.eq) e.add ((double) v);
            to->setProperty ("eq", e);
            to->setProperty ("why", t.why.joinIntoString ("\n"));
            if (! t.bandNotes.isEmpty()) to->setProperty ("bandNotes", t.bandNotes.joinIntoString ("\n"));
            auto* po = new juce::DynamicObject();
            for (auto& [k, v] : t.params) po->setProperty (k, (double) v);
            to->setProperty ("params", juce::var (po));
            tr.add (juce::var (to));
        }
        o->setProperty ("tracks", tr);
        o->setProperty ("tracksNote", tracksNote);
        o->setProperty ("leftOut", leftOut.joinIntoString ("\n"));
        return juce::var (o);
    }

    static ChainPlan fromVar (const juce::var& v)
    {
        ChainPlan c;
        if (! v.isObject()) return c;
        c.valid = true;
        c.genreName = v.getProperty ("genre", "").toString();
        c.seconds = v.getProperty ("seconds", 0.0);
        if (auto* st = v.getProperty ("steps", {}).getArray())
            for (auto& sv : *st)
            {
                ChainStep s;
                s.kind = sv.getProperty ("kind", "").toString(); s.name = sv.getProperty ("name", "").toString(); s.role = sv.getProperty ("role", "").toString();
                if (auto* po = sv.getProperty ("params", {}).getDynamicObject())
                    for (auto& p : po->getProperties()) s.params[p.name.toString()] = (float) (double) p.value;
                if (sv.hasProperty ("notes"))
                {
                    s.notes = juce::StringArray::fromLines (sv.getProperty ("notes", "").toString());
                    while (s.notes.size() < 6) s.notes.add ({});
                }
                c.steps.push_back (s);
            }
        if (auto* ch = v.getProperty ("changes", {}).getArray())
            for (auto& cv : *ch)
            {
                ChainChange x;
                x.plugin = cv.getProperty ("plugin", "").toString(); x.param = cv.getProperty ("param", "").toString(); x.label = cv.getProperty ("label", "").toString();
                x.from = (float) (double) cv.getProperty ("from", 0.0); x.to = (float) (double) cv.getProperty ("to", 0.0); x.hasFrom = cv.getProperty ("hasFrom", false);
                x.unit = cv.getProperty ("unit", "").toString(); x.why = cv.getProperty ("why", "").toString();
                c.changes.push_back (x);
            }
        c.masterEq = v.getProperty ("masterEq", false);
        c.headroom = v.getProperty ("headroom", false);
        c.masterFix = FixPlan::fromVar (v.getProperty ("masterFix", {})).p;
        c.onTracks = juce::StringArray::fromLines (v.getProperty ("onTracks", "").toString()); c.onTracks.removeEmptyStrings();
        if (auto* ad = v.getProperty ("adds", {}).getArray())
            for (auto& a : *ad)
                c.adds.push_back ({ a.getProperty ("kind", "").toString(), a.getProperty ("track", "").toString(), a.getProperty ("why", "").toString() });
        c.cantFix = juce::StringArray::fromLines (v.getProperty ("cantFix", "").toString()); c.cantFix.removeEmptyStrings();
        c.before = Features::fromVar (v.getProperty ("before", {}));
        if (auto* tr = v.getProperty ("tracks", {}).getArray())
            for (auto& tv : *tr)
            {
                TrackPlan t;
                t.kind = tv.getProperty ("kind", "servant").toString(); t.note = tv.getProperty ("note", "").toString(); t.rebel = (bool) tv.getProperty ("rebel", false);
                t.id = tv.getProperty ("id", "").toString(); t.name = tv.getProperty ("name", "").toString(); t.role = tv.getProperty ("role", "").toString();
                t.share = (float) (double) tv.getProperty ("share", 0.0); t.trimDb = (float) (double) tv.getProperty ("trim", 0.0);
                t.faderDb = (float) (double) tv.getProperty ("fader", 0.0);
                t.comp = (float) (double) tv.getProperty ("comp", 0.0); t.compOn = tv.getProperty ("compOn", false);
                t.deess = (float) (double) tv.getProperty ("deess", 0.0); t.deessOn = tv.getProperty ("deessOn", false);
                t.transAtk = (float) (double) tv.getProperty ("transAtk", 0.0); t.transSus = (float) (double) tv.getProperty ("transSus", 0.0); t.transOn = tv.getProperty ("transOn", false);
                if (auto* e = tv.getProperty ("eq", {}).getArray()) for (int b = 0; b < juce::jmin (kNumBands, e->size()); ++b) t.eq[(size_t) b] = (float) (double) (*e)[b];
                t.why = juce::StringArray::fromLines (tv.getProperty ("why", "").toString()); t.why.removeEmptyStrings();
                t.bandNotes = juce::StringArray::fromLines (tv.getProperty ("bandNotes", "").toString()); t.bandNotes.removeEmptyStrings();
                if (auto* po = tv.getProperty ("params", {}).getDynamicObject()) for (auto& p : po->getProperties()) t.params[p.name.toString()] = (float) (double) p.value;
                c.tracks.push_back (t);
            }
        c.tracksNote = v.getProperty ("tracksNote", "").toString();
        c.leftOut = juce::StringArray::fromLines (v.getProperty ("leftOut", "").toString()); c.leftOut.removeEmptyStrings();
        return c;
    }
};

inline juce::String plugDisplayName (const juce::String& kind)
{
    if (kind == "freak") return "The Freak";
    if (kind == "chopshop") return "Cutthroat";
    if (kind == "dominatrix") return "Dominatrix";
    if (kind == "servant") return "The Servant";
    if (kind == "buzzkill") return "Dead Air";
    if (kind == "flatliner") return "Flatliner";
    if (kind == "lowblow") return "Low Blow";
    if (kind == "afterlife") return "Afterlife";
    if (kind == "master") return "The Master";
    return kind;
}

// The prescription, from your mix as it was before any of these plugins were on the bus.
// headroom: aim the output at -6 dB peaks for a separate mastering step instead of a loud -1 dB master.
inline ChainPlan planChain (const Features& in, const GenreProfile& g, bool headroom = false)
{
    ChainPlan c;
    if (! in.valid) return c;
    c.valid = true;
    c.headroom = headroom;
    c.genreName = g.name;
    c.seconds = in.seconds;
    c.before = in;
    const auto G = g.name;
    auto change = [&] (const juce::String& plugin, const juce::String& param, const juce::String& label, float to, const juce::String& unit, const juce::String& why)
    {
        c.changes.push_back ({ plugin, param, label, 0.0f, to, unit, why, false });
    };

    const float zPlr = g.z (fPlr, in.plr), zLra = g.z (fLra, in.lra);
    const auto L = g.stat (fLufs);
    float gain = L.mean - in.lufs;                         // loudness still to find
    const bool squashed = zPlr < -1.5f;
    if (squashed) gain = std::min (gain, 0.0f);

    // ---- THE FREAK: dynamic EQ on the ranges that jump around (first, so the rest of the chain sees a steadier mix)
    {
        auto fp = planFreak (in, g);
        if (! fp.bands.empty())
        {
            juce::StringArray what;
            for (auto& b : fp.bands) what.add (juce::String (bandDefs()[(size_t) b.range].label));
            ChainStep s { "freak", "The Freak", "Dynamic EQ: cuts " + what.joinIntoString (", ") + " only in the moments they jump out, so nothing gets dulled the rest of the time." };
            s.params = fp.params;
            s.notes = fp.notes;
            c.steps.push_back (s);
            for (int i = 0; i < (int) fp.bands.size(); ++i)
            {
                const auto& b = fp.bands[(size_t) i];
                const auto n = "b" + juce::String (i + 1);
                const auto fq = b.freq >= 1000.0f ? juce::String (b.freq / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (b.freq)) + " Hz";
                change ("freak", n + "d", "BAND " + juce::String (i + 1) + " (" + juce::String (bandDefs()[(size_t) b.range].label) + ", "
                                          + (b.type == 2 ? "HIGH SHELF " : "") + fq + ") DEPTH", b.depth, "dB",
                        b.why + " Threshold " + juce::String (b.thr, 1) + " dB, so the range's ordinary ups and downs pass untouched.");
            }
            change ("freak", "amount", "AMOUNT", 100.0f, "%", "Every band at the depth set above. Turn it down if you want The Freak gentler overall.");
        }
    }

    // ---- CUTTHROAT: shave the peaks that stick out, so the rest of the chain can get loud cleanly
    float shave = 0.0f;
    // never more than 3 dB: past that the kick and snare audibly flatten (the rest is the glue's job)
    if (zPlr > 0.8f) shave = juce::jlimit (1.5f, 3.0f, in.plr - g.stat (fPlr).mean + 1.0f);
    else if (gain > 4.0f && ! squashed && ! headroom) shave = 2.0f;   // (shaving for loudness is the mastering step's job)
    if (shave > 0.0f)
    {
        ChainStep s { "chopshop", "Cutthroat", "Shaves the drum peaks that stick out, so Dominatrix can make the mix louder without squashing it." };
        const float ceiling = juce::jlimit (-24.0f, 0.0f, std::round ((in.samplePeak - shave) * 10.0f) / 10.0f);
        s.params = { { "mode", 0.0f }, { "shape", 1.0f }, { "inputDb", 0.0f }, { "ceilingDb", ceiling }, { "color", 0.0f },
                     { "mix", 100.0f }, { "outputDb", 0.0f }, { "oversample", 2.0f }, { "gainMatch", 0.0f }, { "scraps", 0.0f } };
        c.steps.push_back (s);
        const juce::String why = zPlr > 0.8f
            ? "Your peaks sit " + juce::String (in.plr, 1) + " dB over the average level; " + G + " is usually " + juce::String (g.stat (fPlr).mean, 1)
              + ". The ceiling goes " + juce::String (shave, 1) + " dB under your loudest peak (" + juce::String (in.samplePeak, 1) + " dBFS), so only the spikes get shaved."
            : "You need " + juce::String (gain, 1) + " dB more loudness. Shaving " + juce::String (shave, 1) + " dB off the loudest peaks first lets Dominatrix get there more cleanly.";
        change ("chopshop", "mode", "MODE", 0.0f, "MASTER", "Transparent mode for the master bus.");
        change ("chopshop", "shape", "SHAPE", 1.0f, "SOFT", "Soft knee rounds the peaks instead of cutting them flat: smoother on a full mix.");
        change ("chopshop", "ceilingDb", "CEILING", ceiling, "dB", why);
        change ("chopshop", "oversample", "OVERSAMPLING", 2.0f, "4x", "Stops clipping harmonics from folding back as harshness.");
        change ("chopshop", "color", "COLOR", 0.0f, "%", "No extra saturation here; Dominatrix handles the colour.");
    }

    // ---- DOMINATRIX: glue, tone colour, stereo, loudness into the -1 dB ceiling
    {
        ChainStep s { "dominatrix", "Dominatrix", headroom ? juce::String ("Glues the mix, adds colour, fixes the stereo picture, and holds the peaks at -6 dB so the mastering step has room.")
                                                     : "Glues the mix, adds colour, fixes the stereo picture, and brings it up to " + G + " loudness with a -1 dB ceiling." };
        // glue
        float discipline = 25.0f;
        juce::String whyDisc = "Gentle glue (0.5-2 dB of gain reduction) that most " + G + " masters have.";
        if (squashed) { discipline = 0.0f; whyDisc = "Your mix is already squashed (peaks only " + juce::String (in.plr, 1) + " dB over the average). No more compression."; }
        else if (zLra > 1.5f) { discipline = 50.0f; whyDisc = "Big level swings between sections (" + juce::String (in.lra, 1) + " LU, " + G + " is about " + juce::String (g.stat (fLra).mean, 1) + "). Firmer glue evens them out."; }
        else if (zPlr > 1.0f && shave == 0.0f) { discipline = 40.0f; whyDisc = "Peaks stick out more than " + G + " usually allows; firmer glue tames them."; }

        // colour, from the tone
        auto bz = [&] (int b) { return g.z (fBand0 + b, in.band[(size_t) b]); };
        const float top = (bz (6) + bz (7)) * 0.5f, low = (bz (1) + bz (2)) * 0.5f;
        float sat = 12.0f; int type = 3;   // CONSOLE: subtle summing glue
        juce::String whySat = "A touch of CONSOLE saturation for summing glue; your tone doesn't need more.";
        if (top >= 1.0f) { type = 0; sat = juce::jlimit (15.0f, 40.0f, 15.0f + top * 8.0f); whySat = "Presence/bite are hot (harsh) for " + G + ". TAPE saturation smooths and softens the top end."; }
        else if (top <= -1.0f) { type = 4; sat = juce::jlimit (15.0f, 40.0f, 15.0f - top * 8.0f); whySat = "Presence/bite are dull for " + G + ". WHIP saturation adds bite and edge."; }
        else if (low <= -1.0f) { type = 2; sat = juce::jlimit (15.0f, 35.0f, 15.0f - low * 7.0f); whySat = "The bass/low range is thin for " + G + ". IRON saturation adds weight to the low end."; }

        // stereo
        float width = 100.0f;
        juce::String whyWidth = "Stereo width is typical for " + G + ".";
        const float zW = g.z (fWidth, in.width);
        if (std::abs (zW) >= 1.2f)
        {
            width = std::round (juce::jlimit (60.0f, 130.0f, 100.0f * std::pow (10.0f, (g.stat (fWidth).mean - in.width) / 20.0f)));
            whyWidth = width > 100.0f ? "The mix is narrower than " + G + "; widening the sides (the lows below 120 Hz stay put)."
                                      : "The sides are louder than " + G + " usually has; narrowing a little makes it hold up in mono.";
        }
        if (in.correlation < 0.3f && in.lowCorrelation >= 0.9f && width > 80.0f) { width = 80.0f; whyWidth = "Left and right fight each other (correlation " + juce::String (in.correlation, 2) + "); narrowing makes it safer in mono."; }
        const bool bassMono = in.lowCorrelation < 0.9f;

        // loudness: OUTPUT drives Dominatrix's soft clipper into the -1 dB true-peak ceiling
        float out = gain;
        const float peakAfter = in.truePeak - shave + gain;
        if (peakAfter > -1.0f) out += juce::jmin (4.0f, (peakAfter + 1.0f) * 0.3f);   // the clipper eats some of the gain
        out = juce::jlimit (-12.0f, 12.0f, std::round (out * 10.0f) / 10.0f);
        juce::String whyOut = "Your mix is " + juce::String (in.lufs, 1) + " LUFS; " + G + " masters are about " + juce::String (L.mean, 1)
                            + ". OUTPUT pushes into the -1 dB ceiling to get there. Play the song again and press REFINE to land it exactly.";
        if (squashed) whyOut = "Already loud and squashed; no more drive.";
        if (gain > 12.0f) whyOut += " (Capped at +12 dB: turn the mix up before the master bus.)";
        if (headroom)
        {
            // peaks land just under -6 dBFS; no loudness push, the mastering step does that
            // never a boost here: DISCIPLINE, saturation and width all add level of their own, and any push
            // lands on the -6 dB ceiling as audible clipping on the drums. Only turn down if the peaks are over.
            out = juce::jlimit (-12.0f, 0.0f, std::round ((-6.3f - (in.truePeak - shave)) * 10.0f) / 10.0f);
            whyOut = "OUTPUT set so your peaks (" + juce::String (in.truePeak, 1) + " dBTP" + (shave > 0.0f ? ", after Cutthroat" : "") + ") land just under -6 dB. "
                     "Never turned up here: the -6 dB ceiling would clip the drums. Loudness is left for the mastering step, with 6 dB of headroom to work in.";
        }

        s.params = { { "discipline", discipline }, { "saturation", sat }, { "satType", (float) type }, { "analog", 0.0f }, { "mix", 100.0f },
                     { "width", width }, { "bassMono", bassMono ? 1.0f : 0.0f }, { "outputDb", out }, { "ceiling", headroom ? 1.0f : 0.0f }, { "quality", 1.0f }, { "match", 0.0f } };
        c.steps.push_back (s);
        static const char* satNames[] = { "TAPE", "TUBE", "IRON", "CONSOLE", "WHIP" };
        change ("dominatrix", "discipline", "DISCIPLINE", discipline, "%", whyDisc);
        change ("dominatrix", "satType", "SATURATION TYPE", (float) type, satNames[type], whySat);
        change ("dominatrix", "saturation", "SATURATION", sat, "%", "How much of that colour.");
        change ("dominatrix", "analog", "ANALOG", 0.0f, "%", "No tape hiss or wobble on the final master.");
        change ("dominatrix", "width", "WIDTH", width, "%", whyWidth);
        change ("dominatrix", "bassMono", "BASS MONO", bassMono ? 1.0f : 0.0f, bassMono ? "ON" : "OFF",
                bassMono ? "Below 120 Hz the channels differ (correlation " + juce::String (in.lowCorrelation, 2) + "). Kick and bass belong dead centre."
                         : "The low end is already centred.");
        if (headroom) change ("dominatrix", "ceiling", "CEILING", 1.0f, "-6 dB", "Leaves 6 dB of headroom for a separate mastering step (OUTPUT TARGET is set to -6 dB on The Master).");
        else          change ("dominatrix", "ceiling", "CEILING", 0.0f, "-1 dB", "-1 dB true peak is what Spotify, Apple Music and YouTube ask for.");
        change ("dominatrix", "outputDb", "OUTPUT", out, "dB", whyOut);
        change ("dominatrix", "match", "MATCH", 0.0f, "OFF", "MATCH must be off for the real loudness to come out.");
    }

    // ---- The Master itself: tone EQ (none of the linked plugins EQs) + a safety limiter at -1 dBTP
    {
        auto fx = planFixes (in, nullptr, 0.0f, false, g, headroom);
        FixParams mf;
        mf.on = true; mf.amount = 1.0f;
        mf.eqOn = fx.p.eqOn; mf.eq = fx.p.eq;
        mf.loudOn = true; mf.gainDb = 0.0f; mf.ceilingDb = headroom ? -6.0f : -1.0f;      // catches anything the EQ pushes over
        c.masterFix = mf;
        c.masterEq = fx.p.eqOn;
        const bool freak = c.step ("freak") != nullptr;
        if (fx.p.eqOn) change ("master", "eq", "TONE MATCH EQ", 1.0f, "ON", fx.whyEq + (freak ? juce::String (" (The Freak handles the ranges that jump around; this is the steady balance.)")
                                                                                       : juce::String (" (None of your linked plugins does static EQ, so The Master does this part.)")));
        change ("master", "loud", "SAFETY LIMITER", mf.ceilingDb, headroom ? "-6 dBTP" : "-1 dBTP",
                juce::String ("Catches any peak the EQ pushes over ") + (headroom ? "-6" : "-1") + " dBTP. With no gain it only acts on stray peaks.");
        c.cantFix = fx.cantFix;
    }

    // ---- advice for individual tracks
    if (in.humSeconds >= 1.0f)
    {
        c.onTracks.add ("DEAD AIR on the guitar and bass tracks: " + juce::String (in.humHz) + " Hz hum in the quiet parts. Fix it at the source, not on the master.");
        c.adds.push_back ({ "buzzkill", "", juce::String (in.humHz) + " Hz hum in the quiet parts: put Dead Air first on each guitar and bass track (right after the amp sim)." });
    }
    if (zLra > 1.5f)
        c.onTracks.add ("FLATLINER on the lead vocal if it's the part jumping in level.");
    c.onTracks.add ("THE SERVANT on your tracks (each sets its ROLE from the track name: check them), and The Master shares the tone, compression and level fixes out to the tracks that cause them.");
    return c;
}
} // namespace mst
