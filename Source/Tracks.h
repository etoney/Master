#pragma once
// THE MASTER - per-track corrections through The Servant, decided from the MIX profile only
// (no instrument profiles, no stem splitting).
//
//   1. Every linked Servant reports what its track sends to the mix, in The Master's 10 bands,
//      plus a level fingerprint (100 ms steps). The Master finds each track's real gain into the
//      mix (faders, buses, sends) by fitting the tracks' fingerprints to its own input.
//   1a. BALANCE: a static balance by role before any tone (lead vocal on top, kick and snare through,
//      bass and rhythm guitars under them), measured where each group plays. TRIMs on the Servants.
//   1b. Level before tone (only when BALANCE had nothing to say): when one track swamps the mix, a
//      TRIM on it comes first, so the other tracks' ranges come up without EQ boosts everywhere else.
//   2. Tone: where the mix misses the genre in a band, the correction is shared out among the
//      tracks that actually make that band, biggest contributor moves most. ROLES steer it:
//      kick and bass keep the low end, the lead keeps its presence.
//   3. Balance (TRIM): the vocals should carry a fair share of the 500 Hz - 4 kHz range, with the lead
//      on top of its backing vocals (a big stack only just under it).
//   4. Compression: if the mix's peaks stick out, the tracks that make the peaks get compressed.
#include "Cure.h"
#include <set>

namespace mst
{
struct TrackInfo
{
    juce::String id, name, role;
    std::array<double, kNumBands> bandPow {};   // mean power per band, as the track leaves its Servant
    double pow = 0, seconds = 0;
    std::vector<float> series;                  // linear power per 100 ms, aligned with the mix series
    // sibilance, measured by The Servant (dB of the "s" band over the whole signal, every 10 ms)
    float sibP50 = -45, sibP95 = -45, sibPerMin = 0, sibSeconds = 0, sibHz = 6500;
    // transients, measured by The Servant: how far its hits jump over its own body (95th percentile, dB)
    float transP95 = 0, transSeconds = 0;
    float lpf = 20000;                          // The Servant's own low-pass: nothing above it is worth boosting
};

struct TrackPlan
{
    juce::String kind { "servant" };            // or "buzzkill" / "flatliner" (Helpers.h)
    juce::String id, name, role;
    juce::String note;                          // one-line summary for the helpers
    bool rebel = false;                         // REBEL: The Master keeps its hands off (nothing is sent)
    float share = 0;                            // of the mix's total power
    float gainToMix = 1;
    std::array<float, kNumBands> eq {};         // dB per band
    float trimDb = 0, comp = 0, deess = 0, transAtk = 0, transSus = 0;
    float faderDb = 0;                          // BALANCE move for the track's fader (Overlord moves it; else it goes on TRIM)
    bool compOn = false, deessOn = false, transOn = false;
    juce::StringArray why;
    juce::StringArray bandNotes;                // The Freak on a track: a short reason per band
    std::map<juce::String, float> params;       // what goes to The Servant
    juce::String summary() const
    {
        if (rebel) return "REBEL: HANDS OFF";
        if (kind != "servant") return note;
        juce::StringArray s;
        int moves = 0; for (auto v : eq) if (std::abs (v) >= 0.5f) ++moves;
        if (moves > 0) s.add ("EQ " + juce::String (moves) + (moves == 1 ? " band" : " bands"));
        if (compOn) s.add ("COMP " + juce::String (juce::roundToInt (comp)) + "%");
        if (deessOn) s.add ("DE-ESS " + juce::String (juce::roundToInt (deess)) + "%");
        if (transOn && std::abs (transAtk) >= 1.0f) s.add ("ATTACK " + juce::String (transAtk > 0 ? "+" : "") + juce::String (juce::roundToInt (transAtk)) + "%");
        if (transOn && std::abs (transSus) >= 1.0f) s.add ("SUSTAIN " + juce::String (transSus > 0 ? "+" : "") + juce::String (juce::roundToInt (transSus)) + "%");
        if (std::abs (faderDb) >= 0.2f) s.add ("FADER " + juce::String (faderDb > 0 ? "+" : "") + juce::String (faderDb, 1));
        if (std::abs (trimDb) >= 0.2f) s.add ("TRIM " + juce::String (trimDb > 0 ? "+" : "") + juce::String (trimDb, 1));
        return s.isEmpty() ? juce::String ("no change") : s.joinIntoString ("  //  ");
    }
};

inline bool roleIs (const juce::String& r, std::initializer_list<const char*> names)
{
    for (auto* n : names) if (r.startsWithIgnoreCase (n)) return true;
    return false;
}

// the lead VOCAL (not a lead guitar). "Lead" alone is what a helper on a vocal bus reports.
inline bool isLeadVocal (const juce::String& role) { return roleIs (role, { "Lead Vocal" }) || role == "Lead"; }

// the most a vocal is cut in 500 Hz - 4 kHz for the mix's tone: below that the words get lost
inline double vocalCutCap (const juce::String& role, int band)
{
    if (band < 4 || band > 6) return 6.0;
    if (isLeadVocal (role)) return 2.0;
    if (roleIs (role, { "Backing" })) return 3.0;
    return 6.0;
}

// how willing a track of this role is to move in this band, in this direction
inline float roleFactor (const juce::String& role, int band, bool cut)
{
    const bool low = band <= 1, presence = band >= 4 && band <= 6;
    const bool bottom = roleIs (role, { "Bass", "Kick" });
    const bool lead = roleIs (role, { "Lead" });
    if (low) return cut ? (bottom ? 0.4f : 1.6f) : (bottom ? 2.0f : 0.3f);
    if (presence) return cut ? (lead ? 0.3f : 1.3f) : (lead ? 2.0f : 0.6f);
    return 1.0f;
}

// Non-negative fit: mix(t) ~ sum_i g_i * track_i(t). Lee-Seung multiplicative updates.
inline std::vector<double> fitGains (const std::vector<float>& mix, const std::vector<std::vector<float>>& tr)
{
    const size_t n = tr.size(), T = mix.size();
    std::vector<double> g (n, 1.0);
    if (n == 0 || T < 30) return g;
    std::vector<double> atb (n, 0.0);
    std::vector<std::vector<double>> ata (n, std::vector<double> (n, 0.0));
    for (size_t t = 0; t < T; ++t)
        for (size_t i = 0; i < n; ++i)
        {
            atb[i] += (double) tr[i][t] * mix[t];
            for (size_t j = 0; j < n; ++j) ata[i][j] += (double) tr[i][t] * tr[j][t];
        }
    for (int it = 0; it < 400; ++it)
        for (size_t i = 0; i < n; ++i)
        {
            double den = 0;
            for (size_t j = 0; j < n; ++j) den += ata[i][j] * g[j];
            if (den > 1e-30 && atb[i] > 0) g[i] *= atb[i] / den; else if (atb[i] <= 0) g[i] = 0;
        }
    for (auto& v : g) v = juce::jlimit (0.0, 100.0, v);
    return g;
}

} // namespace mst
#include "Unmask.h"
namespace mst
{
// A Servant on a bus (a drum bus, a vocal bus) hears tracks that have their own Servants. Planning
// it as a track would count them twice, and its ROLE ("Drums") would stand in for the kick. It shows
// up in the fingerprints: its level over time is the sum of a few other tracks, and so is its tone.
struct BusFound { size_t index; juce::StringArray carries; };

inline std::vector<BusFound> findBuses (const std::vector<TrackInfo>& tracks)
{
    std::vector<BusFound> out;
    const size_t n = tracks.size();
    if (n < 3) return out;
    const size_t T = tracks[0].series.size();
    if (T < 30) return out;
    for (auto& t : tracks) if (t.series.size() != T) return out;
    for (size_t c = 0; c < n; ++c)
    {
        std::vector<std::vector<float>> others;
        std::vector<size_t> idx;
        for (size_t j = 0; j < n; ++j) if (j != c) { others.push_back (tracks[j].series); idx.push_back (j); }
        const auto& y = tracks[c].series;
        double yy = 0; for (auto v : y) yy += (double) v * v;
        if (yy <= 0) continue;
        const auto g = fitGains (y, others);
        double res = 0;
        std::vector<double> part (others.size(), 0.0);
        for (size_t k = 0; k < T; ++k)
        {
            double f = 0;
            for (size_t j = 0; j < others.size(); ++j) { const double v = g[j] * others[j][k]; f += v; part[j] += v; }
            res += (y[k] - f) * (y[k] - f);
        }
        if (res / yy > 0.03) continue;
        double fitTot = 0; for (auto v : part) fitTot += v;
        juce::StringArray carries;
        std::array<double, kNumBands> pred {};
        for (size_t j = 0; j < others.size(); ++j)
        {
            if (fitTot > 0 && part[j] / fitTot >= 0.03) carries.add (tracks[idx[j]].name);
            for (int b = 0; b < kNumBands; ++b) pred[(size_t) b] += g[j] * tracks[idx[j]].bandPow[(size_t) b];
        }
        if (carries.size() < 2) continue;
        // the tone has to add up too (an overhead mic hears the kit, but not with the close mics' tone)
        double mx = 0; for (auto v : tracks[c].bandPow) mx = std::max (mx, v);
        bool toneOk = mx > 0;
        for (int b = 0; b < kNumBands && toneOk; ++b)
        {
            const double a = tracks[c].bandPow[(size_t) b];
            if (a < mx * 1e-3) continue;
            toneOk = std::abs (10.0 * std::log10 (std::max (1e-20, pred[(size_t) b]) / a)) <= 2.0;
        }
        if (toneOk) out.push_back ({ c, carries });
    }
    // Two tracks can't carry each other: doubled parts (three takes of the same riff) fit each other's
    // level and tone closely, so each looks like a bus of the others. Then none of them is a bus.
    std::set<size_t> drop;
    for (auto& a : out)
        for (auto& b : out)
            if (a.index != b.index && a.carries.contains (tracks[b.index].name) && b.carries.contains (tracks[a.index].name))
            { drop.insert (a.index); drop.insert (b.index); }
    out.erase (std::remove_if (out.begin(), out.end(), [&] (const BusFound& f) { return drop.count (f.index) > 0; }), out.end());
    return out;
}

struct TracksResult
{
    std::vector<TrackPlan> tracks;
    std::vector<UnmaskPair> unmask;              // who hides whom (UNMASK), for The Freak on the tracks
    std::array<float, kNumBands> residualEq {};   // what's left for The Master's own EQ
    juce::String note;
};

inline TracksResult planTracks (const Features& mix, const GenreProfile& g, std::vector<TrackInfo> tracks, const std::vector<float>& mixSeries,
                                const std::set<juce::String>& riddenByFlatliner = {}, const std::vector<KeyedFreak>& freaks = {},
                                bool balance = true, bool levelsOnFaders = false)
{
    TracksResult res;
    if (tracks.empty() || ! mix.valid) return res;
    const auto G = g.name;

    // 1) each track's real gain into the mix
    std::vector<std::vector<float>> ser;
    for (auto& t : tracks) ser.push_back (t.series);
    bool seriesOk = mixSeries.size() >= 30;
    for (auto& s : ser) seriesOk = seriesOk && s.size() == mixSeries.size();
    const auto gains = seriesOk ? fitGains (mixSeries, ser) : std::vector<double> (tracks.size(), 1.0);
    if (! seriesOk) res.note = "Not enough playback heard with the Servants linked to measure each track's fader; assuming they're all at 0 dB.";

    const size_t n = tracks.size();
    std::vector<std::array<double, kNumBands>> c (n);
    std::array<double, kNumBands> tot {};
    double all = 0;
    for (size_t i = 0; i < n; ++i)
        for (int b = 0; b < kNumBands; ++b)
        {
            c[i][(size_t) b] = gains[i] * tracks[i].bandPow[(size_t) b];
            tot[(size_t) b] += c[i][(size_t) b];
            all += c[i][(size_t) b];
        }

    std::vector<TrackPlan> plans (n);
    for (size_t i = 0; i < n; ++i)
    {
        plans[i].id = tracks[i].id; plans[i].name = tracks[i].name.isNotEmpty() ? tracks[i].name : "Track " + juce::String ((int) i + 1);
        plans[i].role = tracks[i].role;
        plans[i].gainToMix = (float) gains[i];
        double mine = 0; for (int b = 0; b < kNumBands; ++b) mine += c[i][(size_t) b];
        plans[i].share = all > 0 ? (float) (mine / all) : 0.0f;
    }

    const auto totBefore = tot; const double allBefore = all;
    // 1a) BALANCE: the faders before any tone. Every track's level against the others, by role, the way a
    //     mix engineer sets a static balance first: the lead vocal on top, kick and snare punching through,
    //     bass and rhythm guitars under them, the rest of the kit, backing vocals and keys behind. Measured
    //     where each group actually plays (100 ms steps); the lead vocal where the band is loudest while it
    //     sings, so a vocal buried only in the loud choruses counts,
    //     and a solo that plays alone isn't judged against the whole band. The lead vocal is its main track
    //     alone; its doubles (lead tracks that sing mostly along with it) sit 12 dB under it, so they
    //     thicken it and never take it over. Moves are faders (Overlord) or TRIMs on the Servants;
    //     everything after this (tone, unmasking, compression) is planned from the balanced mix.
    bool balanced = false;
    {
        enum { gKick, gSnare, gKit, gBass, gRhythm, gLeadGtr, gLeadVox, gBackVox, gKeys, gOther, gDouble, gN };
        static const char* gName[gN] = { "the kick", "the snare", "the rest of the kit", "the bass", "the rhythm guitars", "the lead guitar",
                                         "the lead vocal", "the backing vocals", "the keys", "this track", "a double of the lead" };
        // a double of the lead vocal sits this far under the main lead: it thickens the lead, never takes it over
        constexpr double kDoubleUnderLead = 12.0;
        // how much of the mix each group should make when everything plays at once (power, rock/metal):
        // the vocal on top, kick + snare as loud as the guitars together, the bass just under them
        static const double weight[gN] = { 0.12, 0.12, 0.08, 0.14, 0.20, 0.20, 0.26, 0.06, 0.04, 0.03, 0.0 };
        auto groupOf = [] (const juce::String& r) -> int
        {
            if (isLeadVocal (r)) return gLeadVox;
            if (roleIs (r, { "Backing" })) return gBackVox;
            if (roleIs (r, { "Kick" })) return gKick;
            if (roleIs (r, { "Snare" })) return gSnare;
            if (roleIs (r, { "Drums", "Toms", "Overheads", "Room", "Hi-Hat", "Hat", "Cymbal", "Percussion" })) return gKit;
            if (roleIs (r, { "Bass" })) return gBass;
            if (roleIs (r, { "Rhythm" })) return gRhythm;
            if (roleIs (r, { "Lead Guitar", "Lead GTR", "Solo" })) return gLeadGtr;
            if (roleIs (r, { "Keys", "Pads", "Synth", "Piano", "Organ" })) return gKeys;
            return gOther;
        };
        size_t T = 0;
        bool ok = balance && n >= 2;
        for (size_t i = 0; i < n && ok; ++i) { ok = tracks[i].series.size() >= 30 && (T == 0 || tracks[i].series.size() == T); T = tracks[i].series.size(); }
        if (ok)
        {
            std::vector<int> grp (n);
            std::array<std::vector<double>, gN> gp;                     // each group's power into the mix, per step
            for (auto& v : gp) v.assign (T, 0.0);
            std::array<int, gN> members {};
            for (size_t i = 0; i < n; ++i) grp[i] = groupOf (plans[i].role);

            // the main lead and its doubles: the lead track that sings the most is the main one; another
            // lead track that sings mostly while it does (60 % or more of its own time) is a double. The
            // vocal is judged on the main lead alone (a lead singing by itself mustn't be buried), and each
            // double is kept kDoubleUnderLead under it wherever they sing together.
            std::vector<double> doubleExtra (n, 0.0);
            int mainLead = -1;
            {
                auto activeOf = [&] (size_t i)
                {
                    std::vector<char> a (T, 0);
                    auto sorted = tracks[i].series;
                    std::sort (sorted.begin(), sorted.end());
                    const double loud = sorted[(size_t) (0.95 * (double) (T - 1))];
                    if (loud > 0) for (size_t k = 0; k < T; ++k) a[k] = tracks[i].series[k] >= loud * 0.01 ? 1 : 0;
                    return a;
                };
                std::vector<std::vector<char>> act (n);
                int best = 0;
                for (size_t i = 0; i < n; ++i)
                    if (grp[i] == gLeadVox)
                    {
                        act[i] = activeOf (i);
                        const int cnt = (int) std::count (act[i].begin(), act[i].end(), 1);
                        if (cnt > best) { best = cnt; mainLead = (int) i; }
                    }
                if (mainLead >= 0)
                    for (size_t i = 0; i < n; ++i)
                    {
                        if (grp[i] != gLeadVox || (int) i == mainLead) continue;
                        double both = 0, mine = 0, pd = 0, pm = 0;
                        for (size_t k = 0; k < T; ++k)
                        {
                            if (! act[i][k]) continue;
                            ++mine;
                            if (! act[(size_t) mainLead][k]) continue;
                            ++both;
                            pd += gains[i] * (double) tracks[i].series[k];
                            pm += gains[(size_t) mainLead] * (double) tracks[(size_t) mainLead].series[k];
                        }
                        if (mine < 30 || both < 0.6 * mine || pd <= 0 || pm <= 0) continue;
                        const double diff = 10.0 * std::log10 (pd / pm);   // the double against the main lead, dB
                        doubleExtra[i] = juce::jlimit (-18.0, 6.0, -kDoubleUnderLead - diff);
                        grp[i] = gDouble;
                    }
            }
            for (size_t i = 0; i < n; ++i)
            {
                ++members[(size_t) grp[i]];
                const double gk = grp[i] == gDouble ? std::pow (10.0, doubleExtra[i] / 10.0) : 1.0;
                for (size_t k = 0; k < T; ++k) gp[(size_t) grp[i]][k] += gk * gains[i] * (double) tracks[i].series[k];
            }
            // where a group plays: within 20 dB of its own loud parts
            std::array<std::vector<char>, gN> on;
            std::array<int, gN> onCount {};
            for (int gI = 0; gI < gN; ++gI)
            {
                on[(size_t) gI].assign (T, 0);
                if (members[(size_t) gI] == 0) continue;
                auto sorted = gp[(size_t) gI];
                std::sort (sorted.begin(), sorted.end());
                const double loud = sorted[(size_t) (0.95 * (double) (T - 1))];
                if (loud <= 0) continue;
                for (size_t k = 0; k < T; ++k) if (gp[(size_t) gI][k] >= loud * 0.01) { on[(size_t) gI][k] = 1; ++onCount[(size_t) gI]; }
            }
            std::array<double, gN> trim {};                              // dB, per group
            std::array<double, gN> err {};
            auto measure = [&]
            {
                // per step: the share each playing group should have (its weight among the groups playing)
                // against the share it has. The lead vocal is judged on its weakest quarter (buried in
                // places = buried), everything else on its typical (median) step.
                for (int gI = 0; gI < gN; ++gI)
                {
                    err[(size_t) gI] = 0;
                    if (gI == gDouble || onCount[(size_t) gI] < 30) continue;
                    std::vector<double> d;
                    d.reserve ((size_t) onCount[(size_t) gI]);
                    // the lead vocal is judged where the band is loudest while it sings (the choruses, where a
                    // vocal gets buried), not on its own quiet words (Flatliner and the compressor ride those)
                    double bandLoud = 0;
                    if (gI == gLeadVox)
                    {
                        std::vector<double> band;
                        for (size_t k = 0; k < T; ++k)
                            if (on[(size_t) gI][k])
                            {
                                double o = 0;
                                for (int h = 0; h < gN; ++h) if (h != gI) o += gp[(size_t) h][k] * std::pow (10.0, trim[(size_t) h] / 10.0);
                                band.push_back (o);
                            }
                        std::sort (band.begin(), band.end());
                        if (! band.empty()) bandLoud = band[(size_t) (0.75 * (double) (band.size() - 1))];
                    }
                    for (size_t k = 0; k < T; ++k)
                    {
                        if (! on[(size_t) gI][k]) continue;
                        if (gI == gLeadVox)
                        {
                            double o = 0;
                            for (int h = 0; h < gN; ++h) if (h != gI) o += gp[(size_t) h][k] * std::pow (10.0, trim[(size_t) h] / 10.0);
                            if (o < bandLoud) continue;
                        }
                        double tot = 0, w = 0;
                        for (int h = 0; h < gN; ++h)
                        {
                            tot += gp[(size_t) h][k] * std::pow (10.0, trim[(size_t) h] / 10.0);
                            if (on[(size_t) h][k]) w += weight[h];
                        }
                        const double mine = gp[(size_t) gI][k] * std::pow (10.0, trim[(size_t) gI] / 10.0);
                        if (tot <= 0 || mine <= 0 || w <= 0) continue;
                        d.push_back (10.0 * std::log10 ((mine / tot) / (weight[gI] / w)));
                    }
                    if (d.size() < (gI == gLeadVox ? 8u : 30u)) continue;
                    std::sort (d.begin(), d.end());
                    err[(size_t) gI] = d[(size_t) (0.5 * (double) (d.size() - 1))];
                }
            };
            for (int it = 0; it < 24; ++it)
            {
                measure();
                for (int gI = 0; gI < gN; ++gI)
                {
                    const double lo = gI == gLeadVox ? -4.0 : -10.0, hi = gI == gLeadVox ? 6.0 : 4.0;
                    trim[(size_t) gI] = juce::jlimit (lo, hi, trim[(size_t) gI] - 0.5 * err[(size_t) gI]);
                }
                // only the levels against each other matter: take out what every group moved together
                double sw = 0, sm = 0;
                for (int gI = 0; gI < gN; ++gI)
                    if (members[(size_t) gI] > 0 && onCount[(size_t) gI] >= 30) { sw += weight[gI]; sm += weight[gI] * trim[(size_t) gI]; }
                if (sw > 0) for (auto& v : trim) v -= sm / sw;
                trim[(size_t) gDouble] = trim[(size_t) gLeadVox];   // the doubles follow the lead
            }
            // keep the whole mix about where it was: nothing goes up more than it has to
            double top = 0;
            for (int gI = 0; gI < gN; ++gI) if (gI != gDouble && members[(size_t) gI] > 0 && onCount[(size_t) gI] >= 30) top = std::max (top, trim[(size_t) gI]);
            const double lift = juce::jmax (0.0, top - 4.0);
            // the doubles: the lead's move plus whatever puts each one kDoubleUnderLead under the main lead
            for (size_t i = 0; i < n; ++i)
            {
                if (grp[i] != gDouble) continue;
                const double t = std::round ((trim[(size_t) gLeadVox] - lift + doubleExtra[i]) * 2.0) / 2.0;
                if (std::abs (t) < 1.0) continue;
                balanced = true;
                const double gk = std::pow (10.0, t / 10.0);
                for (int b = 0; b < kNumBands; ++b) { tot[(size_t) b] -= c[i][(size_t) b] * (1.0 - gk); all -= c[i][(size_t) b] * (1.0 - gk); c[i][(size_t) b] *= gk; }
                auto& p = plans[i];
                if (levelsOnFaders) p.faderDb = (float) t; else p.trimDb = (float) t;
                p.why.add (juce::String (levelsOnFaders ? "BALANCE (FADER) " : "BALANCE ") + juce::String (t > 0 ? "+" : "") + juce::String (t, 1)
                           + " dB: a double of " + plans[(size_t) mainLead].name + ". Doubles sit about " + juce::String (kDoubleUnderLead, 0)
                           + " dB under the main lead where they sing together, so they thicken it and never take it over.");
            }
            for (int gI = 0; gI < gN; ++gI)
            {
                if (gI == gDouble || members[(size_t) gI] == 0 || onCount[(size_t) gI] < 30) continue;
                double t = std::round ((trim[(size_t) gI] - lift) * 2.0) / 2.0;   // half-dB steps
                if (std::abs (t) < 1.5) continue;                                // within 1.5 dB of its place: leave it
                balanced = true;
                const double was = -t;   // where it sat against its place before the move
                const double gk = std::pow (10.0, t / 10.0);
                for (size_t i = 0; i < n; ++i)
                {
                    if (grp[i] != gI) continue;
                    for (int b = 0; b < kNumBands; ++b) { tot[(size_t) b] -= c[i][(size_t) b] * (1.0 - gk); all -= c[i][(size_t) b] * (1.0 - gk); c[i][(size_t) b] *= gk; }
                    auto& p = plans[i];
                    if (levelsOnFaders) p.faderDb = (float) t; else p.trimDb = (float) t;
                    p.why.add (juce::String (levelsOnFaders ? "BALANCE (FADER) " : "BALANCE ") + juce::String (t > 0 ? "+" : "") + juce::String (t, 1) + " dB: " + gName[gI] + " sat about "
                               + juce::String (std::abs (was), 1) + " dB " + (was < 0 ? "under" : "over") + " " + (gI == gKit || gI == gRhythm || gI == gBackVox || gI == gKeys ? "their" : "its")
                               + " place in a " + G + " balance" + (gI == gLeadVox ? (mainLead >= 0 && members[(size_t) gDouble] > 0 ? " in the loudest parts, judged on the main lead without its doubles" : " in the loudest parts (where a vocal gets buried)") : "")
                               + ". Levels first, then tone: everything below is planned from the balanced mix.");
                }
            }
            if (balanced)
                for (size_t i = 0; i < n; ++i)
                {
                    double m = 0; for (int b = 0; b < kNumBands; ++b) m += c[i][(size_t) b];
                    plans[i].share = all > 0 ? (float) (m / all) : 0.0f;
                }
        }
    }

    auto want = planFixes (mix, nullptr, 0.0f, false, g).p.eq;
    if (balanced && all > 0 && allBefore > 0)
        for (int b = 0; b < kNumBands; ++b)
            if (tot[(size_t) b] > 0 && totBefore[(size_t) b] > 0)
            {
                const double moved = 10.0 * std::log10 ((tot[(size_t) b] / all) / (totBefore[(size_t) b] / allBefore));
                want[(size_t) b] = (float) std::round ((want[(size_t) b] - moved) * 10.0) / 10.0f;
            }

    // 1b) level before tone: when one track swamps the mix (a drum kit making 70 % of it), the bands the
    //     mix is light in are usually the other tracks' bands. Turning that one track down is one honest
    //     move instead of EQ boosts on everything else. Try a TRIM of 1-6 dB on the biggest track (not a
    //     vocal: step 3 balances those) and keep it only if it gets the mix's tone clearly closer.
    {
        auto toneErr = [&] (size_t i, double tDb)
        {
            const double k = 1.0 - std::pow (10.0, tDb / 10.0);
            double mine = 0; for (int b = 0; b < kNumBands; ++b) mine += c[i][(size_t) b];
            const double newAll = all - mine * k;
            double e = 0;
            for (int b = 0; b < kNumBands; ++b)
            {
                if (tot[(size_t) b] <= 0 || newAll <= 0) continue;
                const double newTot = tot[(size_t) b] - c[i][(size_t) b] * k;
                const double moved = 10.0 * std::log10 (std::max (1e-12, newTot / newAll) / (tot[(size_t) b] / all));
                const double d = want[(size_t) b] - moved;
                e += d * d;
            }
            return e;
        };
        size_t big = n;
        for (size_t i = 0; i < n; ++i)
        {
            if (isLeadVocal (plans[i].role) || roleIs (plans[i].role, { "Backing Vocals" })) continue;
            if (balanced) break;   // BALANCE already set the levels
            if (plans[i].share >= 0.35f && (big == n || plans[i].share > plans[big].share)) big = i;
        }
        if (big < n && all > 0)
        {
            const double e0 = toneErr (big, 0.0);
            double bestT = 0, bestE = e0;
            for (double t = -1.0; t >= -6.0 - 1e-9; t -= 0.5)
                if (const double e = toneErr (big, t); e < bestE) { bestE = e; bestT = t; }
            if (bestT <= -1.0 && bestE <= 0.7 * e0)
            {
                const double gk = std::pow (10.0, bestT / 10.0);
                double mine = 0; for (int b = 0; b < kNumBands; ++b) mine += c[big][(size_t) b];
                const double newAll = all - mine * (1.0 - gk);
                for (int b = 0; b < kNumBands; ++b)
                {
                    const double newTot = tot[(size_t) b] - c[big][(size_t) b] * (1.0 - gk);
                    const double moved = tot[(size_t) b] > 0 ? 10.0 * std::log10 (std::max (1e-12, newTot / newAll) / (tot[(size_t) b] / all)) : 0.0;
                    want[(size_t) b] = (float) std::round ((want[(size_t) b] - moved) * 10.0) / 10.0f;
                    tot[(size_t) b] = newTot;
                    c[big][(size_t) b] *= gk;
                }
                all = newAll;
                auto& p = plans[big];
                p.trimDb = (float) bestT;
                p.why.add ("TRIM " + juce::String (bestT, 1) + " dB: this track makes " + juce::String (juce::roundToInt (p.share * 100.0f))
                           + "% of the whole mix. Turning it down brings the other tracks' ranges up, so less EQ is needed anywhere ("
                           + juce::String (juce::roundToInt (100.0 * (1.0 - bestE / std::max (1e-9, e0)))) + "% closer to " + G + " on its own).");
                for (size_t i = 0; i < n; ++i)
                {
                    double m = 0; for (int b = 0; b < kNumBands; ++b) m += c[i][(size_t) b];
                    plans[i].share = all > 0 ? (float) (m / all) : 0.0f;
                }
            }
        }
    }

    // 2) tone: what the whole mix needs, shared out by who makes each band
    for (int b = 0; b < kNumBands; ++b)
    {
        const float W = want[(size_t) b];
        res.residualEq[(size_t) b] = std::abs (W) >= 0.5f ? W : 0.0f;    // unless the tracks can take it
        if (std::abs (W) < 0.5f || tot[(size_t) b] <= 0) continue;
        const bool cut = W < 0;
        std::vector<double> w (n, 0.0);
        double wsum = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const double s = c[i][(size_t) b] / tot[(size_t) b];
            if (s < 0.03) continue;                               // barely in this band: leave it alone
            // never boost what the track's own clean-up filters out (an amp sim's fizz above its low-pass)
            if (! cut && std::sqrt (bandDefs()[(size_t) b].lo * bandDefs()[(size_t) b].hi) > tracks[i].lpf * 0.85f) continue;
            w[i] = s * roleFactor (plans[i].role, b, cut);
            wsum += w[i];
        }
        if (wsum <= 0) continue;
        for (auto& v : w) v /= wsum;
        const double target = std::pow (10.0, W / 10.0) * tot[(size_t) b];
        auto result = [&] (double k)
        {
            double sum = 0;
            for (size_t i = 0; i < n; ++i)
            {
                const double capDb = cut ? vocalCutCap (plans[i].role, b) : 6.0;
                sum += c[i][(size_t) b] * std::pow (10.0, juce::jlimit (-capDb, 6.0, k * w[i]) / 10.0);
            }
            return sum;
        };
        double lo = cut ? -200.0 : 0.0, hi = cut ? 0.0 : 200.0;
        for (int it = 0; it < 60; ++it)
        {
            const double mid = 0.5 * (lo + hi);
            if (result (mid) < target) lo = mid; else hi = mid;
        }
        const double k = 0.5 * (lo + hi);
        for (size_t i = 0; i < n; ++i)
        {
            if (w[i] <= 0) continue;
            const double capDb = cut ? vocalCutCap (plans[i].role, b) : 6.0;
            const float x = (float) std::round (juce::jlimit (-capDb, 6.0, k * w[i]) * 10.0) / 10.0f;
            if (std::abs (x) < 0.5f) continue;
            plans[i].eq[(size_t) b] = x;
            const int pct = juce::roundToInt (100.0 * c[i][(size_t) b] / tot[(size_t) b]);
            plans[i].why.add (juce::String (bandDefs()[(size_t) b].label) + " " + (x > 0 ? "+" : "") + juce::String (x, 1) + " dB: this track makes "
                              + juce::String (pct) + "% of the mix's " + bandDefs()[(size_t) b].range + " Hz, which is " + (cut ? "heavy" : "light") + " for " + G + ".");
        }
        // what the tracks achieved; the rest goes to The Master's own EQ
        double after = 0;
        for (size_t i = 0; i < n; ++i) after += c[i][(size_t) b] * std::pow (10.0, plans[i].eq[(size_t) b] / 10.0);
        const float achieved = (float) (10.0 * std::log10 (after / tot[(size_t) b]));
        const float left = W - achieved;
        res.residualEq[(size_t) b] = std::abs (left) >= 1.0f ? std::round (left * 10.0f) / 10.0f : 0.0f;
    }

    // 2b) UNMASK: the loser makes a pocket where the winner lives. A Freak keyed by the vocal does it only
    //     while the vocal sings; until it's there (and hears its key), the Servant makes a smaller fixed one.
    //     The winner keeps its own range: no tone cut there.
    {
        res.unmask = findMasking (tracks, c, gains, seriesOk);
        std::set<int> touched;
        for (auto& u : res.unmask)
        {
            auto& p = plans[u.loser];
            const auto& d = bandDefs()[(size_t) u.band];
            bool covered = false;
            juce::String by;
            if (u.owner == Owner::leadVocal)
                for (auto& f : freaks) if (f.keyHeard && freakCovers (f.track, tracks[u.loser])) { covered = true; by = f.track; }
            touched.insert (u.band);
            if (covered)
            {
                p.why.add ("UNMASK " + juce::String (d.label) + ": " + overlapText (u) + ". The Freak on " + by + " cuts it "
                           + juce::String (juce::roundToInt (u.depth)) + " dB only while the vocal sings.");
                continue;
            }
            const float before = p.eq[(size_t) u.band];
            const float after = std::max (-6.0f, before - u.staticDepth);
            if (after > before - 0.25f) continue;   // already cut as far as it goes
            p.eq[(size_t) u.band] = std::round (after * 10.0f) / 10.0f;
            const auto tag = juce::String (d.label) + " ";
            for (int w = p.why.size(); --w >= 0;) if (p.why[w].startsWith (tag)) p.why.remove (w);
            p.why.add (juce::String (d.label) + " " + juce::String (p.eq[(size_t) u.band], 1) + " dB" + (before <= -0.5f ? " (" + juce::String (before, 1) + " for the tone, the rest to unmask)" : juce::String())
                       + ": UNMASK, room for " + ownerName (u.owner) + ": " + overlapText (u) + "."
                       + (u.owner == Owner::leadVocal ? " The Freak on this track, with the vocal on its sidechain, would cut it only while the vocal sings." : juce::String()));
        }
        // the winner keeps its own range
        for (auto& u : res.unmask)
            for (size_t i = 0; i < n; ++i)
            {
                if (ownerOf (plans[i].role) != u.owner || plans[i].eq[(size_t) u.band] >= 0.0f) continue;
                plans[i].eq[(size_t) u.band] = 0.0f;
                const auto tag = juce::String (bandDefs()[(size_t) u.band].label) + " ";
                for (int w = plans[i].why.size(); --w >= 0;) if (plans[i].why[w].startsWith (tag)) plans[i].why.remove (w);
                plans[i].why.add (tag + "left alone: it's this track's own range. The tracks that hide it make room instead (UNMASK).");
            }
        // what the tracks achieved now; The Master's EQ only finishes the tone move, never undoes a pocket
        for (auto b : touched)
        {
            const float W = want[(size_t) b];
            if (std::abs (W) < 0.5f || tot[(size_t) b] <= 0) { res.residualEq[(size_t) b] = 0.0f; continue; }
            double after = 0;
            for (size_t i = 0; i < n; ++i) after += c[i][(size_t) b] * std::pow (10.0, plans[i].eq[(size_t) b] / 10.0);
            const float left = W - (float) (10.0 * std::log10 (after / tot[(size_t) b]));
            const float r = W < 0 ? std::min (0.0f, left) : std::max (0.0f, left);
            res.residualEq[(size_t) b] = std::abs (r) >= 1.0f ? std::round (r * 10.0f) / 10.0f : 0.0f;
        }
    }

    // 3) balance, in 500 Hz - 4 kHz. Two questions, answered together so the moves don't stack:
    //    a) do the vocals as a whole (lead + backing) get buried under the band?
    //    b) does the lead sit on top of its backing vocals?
    {
        double lead = 0, back = 0, other = 0;
        int nBack = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const bool isLead = isLeadVocal (plans[i].role), isBack = roleIs (plans[i].role, { "Backing" });
            if (isBack && plans[i].share > 0) ++nBack;
            for (int b = 4; b <= 6; ++b) (isLead ? lead : (isBack ? back : other)) += c[i][(size_t) b];
        }
        float leadT = 0, backT = 0;
        juce::String leadWhy, backWhy;
        const double voc = lead + back;
        if (voc > 0 && other > 0)
        {
            const double share = voc / (voc + other);
            double targetShare = -1;
            if (share < 0.20) targetShare = 0.25;
            else if (share > 0.85) targetShare = 0.75;   // only a clearly overbearing vocal comes down: a buried one is far worse
            if (targetShare > 0)
            {
                const double a = targetShare * other / ((1.0 - targetShare) * voc);
                const float t = (float) juce::jlimit (-2.0, 3.0, 10.0 * std::log10 (a));
                leadT += t; backT += t;
                const juce::String what = back > 0 ? "the vocals (lead and backing together) make " : "the lead makes ";
                const juce::String why = what + juce::String (juce::roundToInt (share * 100.0)) + "% of the mix's 500 Hz - 4 kHz range; "
                                       + (back > 0 ? (t > 0 ? "they get buried" : "they sit too far on top") : (t > 0 ? "it gets buried" : "it sits too far on top"));
                leadWhy = why; backWhy = why;
            }
        }
        if (lead > 0 && back > 0)
        {
            // a stack of backing vocals (gang vocals, doubles, harmonies) is meant to be big: it only has
            // to sit a little under the lead. One or two backing parts sit further down.
            const double wantGap = nBack >= 4 ? 2.0 : 4.0;
            const double gapDb = 10.0 * std::log10 (lead / back);
            if (gapDb < wantGap)
            {
                const double need = wantGap - gapDb;
                const float up = (float) juce::jlimit (0.0, 1.5, need / 3.0);           // the lead comes up a little
                const float down = (float) juce::jlimit (0.0, 4.0, need - up);          // the backing does most of the work
                leadT += up; backT -= down;
                const juce::String why = "the backing vocals sit " + juce::String (std::abs (gapDb), 1) + " dB " + (gapDb < 0 ? "over" : "under")
                                       + " the lead in 500 Hz - 4 kHz; " + (nBack >= 4 ? "a stack of " + juce::String (nBack) + " backing parts should sit about 2 dB under it"
                                                                                    : "they should support it from about 4 dB below");
                leadWhy << (leadWhy.isEmpty() ? "" : "; and ") << why;
                backWhy << (backWhy.isEmpty() ? "" : "; and ") << why;
            }
        }
        leadT = juce::jlimit (-3.0f, 3.0f, leadT);
        backT = juce::jlimit (-4.0f, 3.0f, backT);
        for (auto& p : plans)
        {
            const bool isLead = isLeadVocal (p.role), isBack = roleIs (p.role, { "Backing" });
            const float t = isLead ? leadT : (isBack ? backT : 0.0f);
            const auto r = std::round (t * 10.0f) / 10.0f;
            if (balanced || std::abs (r) < 0.5f || ! (isLead || isBack)) continue;   // BALANCE already placed the vocals
            p.trimDb = r;
            p.why.add ("TRIM " + juce::String (r > 0 ? "+" : "") + juce::String (r, 1) + " dB: " + (isLead ? leadWhy : backWhy) + ".");
        }
        double bottom = 0, rest = 0;
        for (size_t i = 0; i < n; ++i)
            for (int b = 0; b <= 1; ++b) (roleIs (plans[i].role, { "Bass", "Kick" }) ? bottom : rest) += c[i][(size_t) b];
        if (bottom + rest > 0 && bottom / (bottom + rest) < 0.5 && bottom > 0)
            res.note << (res.note.isEmpty() ? "" : " ") << "Kick and bass make only " << juce::roundToInt (100.0 * bottom / (bottom + rest))
                     << "% of the low end; high-pass the other tracks (The Servant's CLEAN-UP) to give them room.";
    }

    // 4) compression: the tracks that make the mix's peaks
    {
        const float zPlr = g.z (fPlr, mix.plr);
        if (zPlr > 1.0f && seriesOk)
        {
            std::vector<size_t> idx (mixSeries.size());
            for (size_t t = 0; t < idx.size(); ++t) idx[t] = t;
            std::sort (idx.begin(), idx.end(), [&] (size_t a, size_t b) { return mixSeries[a] > mixSeries[b]; });
            const size_t top = std::max<size_t> (3, idx.size() / 10);
            double mixTop = 0; for (size_t k = 0; k < top; ++k) mixTop += mixSeries[idx[k]];
            for (size_t i = 0; i < n; ++i)
            {
                double inTop = 0, overall = 0;
                for (size_t k = 0; k < top; ++k) inTop += gains[i] * ser[i][idx[k]];
                for (auto v : ser[i]) overall += gains[i] * v;
                overall /= (double) ser[i].size();
                const double shareTop = mixTop > 0 ? inTop / mixTop : 0;
                const double peakiness = overall > 0 ? (inTop / (double) top) / overall : 0;
                if (shareTop >= 0.15 && peakiness >= 1.5)
                {
                    auto& p = plans[i];
                    p.compOn = true;
                    p.comp = std::round (juce::jlimit (25.0f, 55.0f, 25.0f + 10.0f * (zPlr - 1.0f)));
                    p.why.add ("COMP " + juce::String (juce::roundToInt (p.comp)) + "%: this track makes " + juce::String (juce::roundToInt (shareTop * 100.0))
                               + "% of the mix's loudest moments and spikes " + juce::String (10.0 * std::log10 (peakiness), 1) + " dB over its own average; the mix's peaks stick out for " + G + ".");
                }
            }
        }
        // a lead that jumps around
        for (size_t i = 0; i < n; ++i)
        {
            if (! isLeadVocal (plans[i].role) || ! seriesOk || riddenByFlatliner.count (plans[i].id) > 0) continue;   // Flatliner rides it instead
            // its swing while singing: slots within 40 dB of its loudest (not the silence between lines)
            float mx = 0; for (auto v : ser[i]) mx = std::max (mx, v);
            std::vector<float> act;
            for (auto v : ser[i]) if (v > mx * 1e-4f) act.push_back (10.0f * std::log10 (v));
            if (act.size() < 30) continue;
            std::sort (act.begin(), act.end());
            const float range = act[act.size() * 9 / 10] - act[act.size() / 10];
            if (range > 14.0f && ! plans[i].compOn)
            {
                plans[i].compOn = true; plans[i].comp = 35.0f;
                plans[i].why.add ("COMP 35%: the lead's level jumps " + juce::String (juce::roundToInt (range)) + " dB between its quiet and loud parts. (Flatliner rides it even more smoothly.)");
            }
        }
    }

    // 5) de-essing: tracks whose "s" sounds jump out (usually the lead vocal). Not drums or bass:
    //    cymbals and pick noise are supposed to be bright.
    {
        const float biteZ = g.z (fBand0 + 7, mix.band[7]);
        for (size_t i = 0; i < n; ++i)
        {
            const auto& t = tracks[i];
            if (roleIs (plans[i].role, { "Kick", "Snare", "Drums", "Bass" }) || t.sibSeconds < 5.0f) continue;
            const float spike = t.sibP95 - t.sibP50;
            if (spike < 10.0f || t.sibP95 < -9.0f || t.sibPerMin < 4.0f) continue;
            auto& p = plans[i];
            p.deessOn = true;
            p.deess = std::round (juce::jlimit (20.0f, 80.0f, 30.0f + 3.0f * (t.sibP95 + 9.0f) + 10.0f * juce::jmax (0.0f, biteZ)));
            p.why.add ("DE-ESS " + juce::String (juce::roundToInt (p.deess)) + "%: this track's \"s\" sounds jump " + juce::String (juce::roundToInt (spike)) + " dB above the rest of it, about "
                       + juce::String (juce::roundToInt (t.sibPerMin)) + " times a minute" + (biteZ > 1.0f ? juce::String (", and the mix's bite (4-8 kHz) is already hot for ") + G : juce::String())
                       + ". Only the top end above " + juce::String (t.sibHz / 1000.0f, 1) + " kHz is turned down, only during an \"s\".");
        }
    }

    // 5b) transients: drums get more snap when the mix is flat (or their own hits are soft), a kick that
    //     booms in a crowded low end gets a shorter tail, spiky picking on a rhythm part is softened when
    //     the mix's peaks already stick out. Never on a track whose hits are already hard.
    {
        const auto gk = (g.id.isNotEmpty() ? g.id : g.name).toLowerCase().removeCharacters (" _-");
        float boost = 15.0f;
        if (gk == "metal") boost = 30.0f; else if (gk == "hardrock") boost = 25.0f; else if (gk == "punk") boost = 20.0f;
        const float zPlr = g.z (fPlr, mix.plr);
        const float lowZ = (g.z (fBand0 + 0, mix.band[0]) + g.z (fBand0 + 1, mix.band[1]) + g.z (fBand0 + 2, mix.band[2])) / 3.0f;
        const float lowMidZ = g.z (fBand0 + 3, mix.band[3]);
        auto pct = [] (float v) { return (v > 0 ? "+" : "") + juce::String (juce::roundToInt (v)) + "%"; };
        for (size_t i = 0; i < n; ++i)
        {
            const auto& t = tracks[i];
            auto& p = plans[i];
            const bool known = t.transSeconds >= 5.0f;
            const bool drumHit = roleIs (p.role, { "Kick", "Snare" }), kit = roleIs (p.role, { "Drums" });
            if (drumHit || kit)
            {
                const float soft = kit ? 7.0f : 9.0f, hard = kit ? 14.0f : 16.0f;
                const bool tooHard = known && t.transP95 > hard;
                if (! tooHard && zPlr <= 1.0f && (zPlr < -0.5f || (known && t.transP95 < soft)))
                {
                    p.transAtk = zPlr < -1.5f ? boost + 15.0f : boost;
                    p.why.add ("ATTACK " + pct (p.transAtk) + ": " + (zPlr < -0.5f
                               ? "the mix's peaks sit only " + juce::String (mix.plr, 1) + " dB over its average (flat for " + G + "), so the hits get more snap at the source"
                               : "this track's hits only jump " + juce::String (juce::roundToInt (t.transP95)) + " dB over its body: soft for a " + p.role.toLowerCase())
                               + ". It lifts the first few ms of each hit, not the level.");
                }
                else if (! roleIs (p.role, { "Kick" }) && zPlr > 1.0f)
                {
                    p.transAtk = -15.0f;
                    p.why.add ("ATTACK " + pct (p.transAtk) + ": the mix's peaks stick out (" + juce::String (mix.plr, 1) + " dB over the average); taking a little off each hit here is cleaner than squashing the whole mix.");
                }
                if (roleIs (p.role, { "Kick" }) && (lowZ > 0.8f || gk == "metal"))
                {
                    p.transSus = lowZ > 0.8f ? -30.0f : -20.0f;
                    p.why.add ("SUSTAIN " + pct (p.transSus) + ": " + (lowZ > 0.8f ? juce::String ("the mix's low end is crowded for ") + G + ", so the kick's boom is shortened and the bass gets the space between hits"
                                                                                 : juce::String ("a tighter kick, like ") + G + " records"));
                }
                if (kit && lowMidZ > 0.8f)
                {
                    p.transSus = -20.0f;
                    p.why.add ("SUSTAIN " + pct (p.transSus) + ": the mix's low mids (250-500 Hz) are thick for " + G + "; less room ring from the kit clears them.");
                }
            }
            else if (roleIs (p.role, { "Rhythm" }) && known && t.transP95 > 14.0f && zPlr > 0.5f)
            {
                p.transAtk = -20.0f;
                p.why.add ("ATTACK " + pct (p.transAtk) + ": the picking jumps " + juce::String (juce::roundToInt (t.transP95)) + " dB over the chords' body and the mix's peaks already stick out; a softer pick attack lets the guitars sit under the drums.");
            }
            p.transOn = std::abs (p.transAtk) >= 1.0f || std::abs (p.transSus) >= 1.0f;
        }
    }

    // 6) what The Servant gets: the 6 biggest EQ moves on its tone bands (it has 6). Anything
    //    smaller goes back to The Master's own EQ, weighted by how much of the band this track makes.
    for (size_t i = 0; i < n; ++i)
    {
        auto& p = plans[i];
        std::vector<std::pair<float, int>> order;
        for (int b = 0; b < kNumBands; ++b) if (std::abs (p.eq[(size_t) b]) >= 0.5f) order.push_back ({ std::abs (p.eq[(size_t) b]), b });
        std::sort (order.begin(), order.end(), [] (auto& a, auto& b) { return a.first > b.first; });
        for (size_t k = 6; k < order.size(); ++k)
        {
            const int b = order[k].second;
            const double sh = tot[(size_t) b] > 0 ? c[i][(size_t) b] / tot[(size_t) b] : 0.0;
            res.residualEq[(size_t) b] += (float) (p.eq[(size_t) b] * sh);
            const auto tag = juce::String (bandDefs()[(size_t) b].label) + " ";
            for (int w = p.why.size(); --w >= 0;) if (p.why[w].startsWith (tag)) p.why.remove (w);
            p.eq[(size_t) b] = 0.0f;
        }
        if (order.size() > 6) order.resize (6);
        static const float defaultHz[6] = { 100.0f, 250.0f, 630.0f, 1600.0f, 4000.0f, 10000.0f };
        for (int k = 0; k < 6; ++k)
        {
            const juce::String t = "t" + juce::String (k + 1);
            if (k < (int) order.size())
            {
                const int b = order[(size_t) k].second;
                const float hz = std::sqrt (bandDefs()[(size_t) b].lo * bandDefs()[(size_t) b].hi);
                p.params[t + "f"] = hz;
                p.params[t + "g"] = p.eq[(size_t) b];
                p.params[t + "q"] = b == 0 || b == kNumBands - 1 ? 0.8f : 1.4f;
            }
            else { p.params[t + "f"] = defaultHz[k]; p.params[t + "g"] = 0.0f; p.params[t + "q"] = 1.0f; }
        }
        p.params["toneOn"] = order.empty() ? 0.0f : 1.0f;
        p.params["compOn"] = p.compOn ? 1.0f : 0.0f;
        p.params["comp"] = p.comp;
        p.params["trim"] = p.trimDb;
        p.params["deessOn"] = p.deessOn ? 1.0f : 0.0f;
        if (p.deessOn) p.params["deess"] = p.deess;
        p.params["transOn"] = p.transOn ? 1.0f : 0.0f;
        if (p.transOn) { p.params["transAtk"] = p.transAtk; p.params["transSus"] = p.transSus; }
        if (p.compOn)
        {
            // The Servant's compressor STYLE follows the ROLE (AUTO); The Master leaves a style you picked alone
            juce::String st = "GLUE: gentle and slow, it just holds the part together";
            if (roleIs (p.role, { "Kick", "Snare", "Drums" })) st = "PUNCH: lets each hit's crack through, then holds the body";
            else if (roleIs (p.role, { "Lead Guitar" }))     st = "SMOOTH: catches the loud notes early and lets go slowly, so the solo stays even";
            else if (roleIs (p.role, { "Lead", "Backing" })) st = "SMOOTH: catches the loud words early and lets go slowly, like vocal levelling";
            else if (roleIs (p.role, { "Bass" }))            st = "TIGHT: every note at the same level";
            p.why.add ("COMP STYLE " + st + " (AUTO, from the role).");
        }
        if (p.why.isEmpty()) p.why.add ("Already sits well in the mix. Nothing to change.");
    }
    res.tracks = std::move (plans);
    return res;
}
} // namespace mst
