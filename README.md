# The Master

A master-channel mix analyser (VST3 / AU) by **Castle Danger Music Company**.

The Master listens to the finished mix, compares it with genre profiles (what records in the genre measure), and gives plain-English mixing advice, pointing at Castle Danger plugins where one does the job (Dominatrix, Cutthroat, Flatliner, Dead Air). On the **FIX IT** page, **AUTO FIX** applies the corrections itself (tone-match EQ, leveler, peak tamer, width / bass mono, hum notches, loudness into a true-peak limiter), and every correction can be overridden. It runs fully offline.

- **Measures:** integrated loudness, true peak, PLR (punch), loudness range, 10-band tonal balance, stereo width, correlation, mono low end, digital clipping, 50/60 Hz hum in the quiet parts
- **Genres:** Rock, Metal, Punk and Hard Rock, with **AUTO** (the closest genre match, naive-Bayes against the profiles) or a locked genre
- **The Verdict:** a 0-100 mix score plus FIX / CHECK / GOOD items, each with what to do and which plugin helps
- **Profiles:** factory pack compiled in (`Profiles/factory.json`), user packs layered on top. Admins update them in bulk with `TheMasterProfiler` or by capturing references inside the DAW. See `ADMIN.txt`.
- **FIX IT:** `Source/FixEngine.h` (the chain, transparent at neutral, constant latency) and `Source/Cure.h` (the AUTO FIX planner). The output is analysed too, so the report can show YOUR MIX vs AFTER FIXES; a second AUTO FIX fine-tunes loudness from the measured result. Overrides are ordinary automatable parameters; the AUTO plan is saved with the project so each section can be reverted.
- **MY PLUGINS:** `Source/Chain.h` prescribes a master-bus chain of Castle Danger plugins (Cutthroat, Dominatrix) with exact settings and a reason for each; `Source/CDLink.h` (Castle Danger Link, shared with the other plugins) finds them on 127.0.0.1, checks their order from level fingerprints, and sets their controls on APPLY; REFINE fine-tunes from the measured result. `Source/Tracks.h` does the same for The Servant on each track, from the mix profile only: it fits every track's real gain into the mix from the level fingerprints, shares the tone correction out to the tracks that make each band (steered by ROLE), trims a buried lead and compresses the tracks that make the peaks.
- **BALANCE first:** before any EQ or compression, The Master sets a static balance by role with The Servant's TRIM: the lead vocal on top, kick and snare punching through, bass and rhythm guitars under them, then the rest of the kit, backing vocals and keys. It's measured where each group actually plays, and the lead vocal where the band is loudest while it sings, so a vocal buried only in the choruses comes up. Moves of under 1.5 dB are left alone, and only the levels against each other change (nothing goes up more than 4 dB). Tone, unmasking and compression are then planned from the balanced mix.
- **Level before tone:** when BALANCE has nothing to say and one track makes most of the mix (a drum kit at 70 %), The Master trims that track first (up to 6 dB) when that gets the tone closer.
- **A master bus that never clips the drums:** with OUTPUT at -6 dB, Dominatrix is never turned up into its ceiling; Cutthroat shaves 3 dB at most; WIDTH stays at 130 % or under.
- **Overlord:** Overlord (Castle Danger's connection that lets Claude work in your DAW, repo etoney/overlord) joins Castle Danger Link. It asks for the report with `master-query` (the report, the prescription, every track plan, the bus and track status and the change log, as JSON) and runs the same steps as the buttons with `master-command`: prescribe, update, apply, refine, measure-again, start-over, genre, output, listen, and make-profile (a MY PROFILES profile from songs anywhere on the computer: The Master links them into its folder, never copying the audio). The report also lists MY PROFILES with how many songs were measured or couldn't be read. The same rules apply as for the buttons (no PRESCRIBE before 20 seconds of the song, no APPLY before PRESCRIBE, UPDATE first when plugins changed). Overlord is never counted as a plugin in the chain, and the editor follows whatever step it ran.
- Analysis runs on a background thread. Live playback never waits on it; offline bounces are analysed in full. The report is saved with the project.

> The factory profiles in 1.0.0 are **seed estimates**. Rebuild them from real reference songs with `TheMasterProfiler` (see `ADMIN.txt`).

See `controls.txt` for the user guide and `readme.txt` for installing.

## Building

Pushing to `main` runs GitHub Actions, which builds macOS (VST3 + AU, universal) and Windows (VST3), then:

- uploads the builds and the `TheMasterProfiler` admin tool as workflow artifacts, and
- pushes the release zips to the `downloads-macos` / `downloads-windows` branches.

A Linux job runs the headless checks in `test/snapshot.cpp`:

- analyser accuracy (LUFS at 44.1/48/96 kHz, true peak, LRA, pink-noise band balance, stereo, clipping, hum, no false hum)
- profile packs, the AUTO genre match, building and pooling references, import/export/restore
- the advice and plugin references
- every fix stage (transparency, EQ, limiter ceilings, bass mono, width, hum notch, peak tamer, leveler, match), the AUTO FIX planner, and AUTO FIX end to end (score before vs after, loudness on target, override + revert, save/restore)
- pass-through, background analysis, offline-bounce completeness, state save/restore

It also renders the editor to PNGs (the `gui-snapshots` artifact).

Local build:

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target TheMaster_VST3 TheMasterProfiler
```

Built with JUCE 8.0.15 (same as Dominatrix, Cutthroat, Torment, Possessed and Dead Air).

## Update checker

When the plugin window opens, the plugin checks <https://castledangermusic.com/wp-content/uploads/cdm/plugin-versions.json> on a background thread (at most once a day, shared by every Castle Danger plugin on the computer). If that file lists a newer version under the `master` key, a small **UPDATE** lamp appears on the Castle Danger plate; clicking it opens <https://castledangermusic.com/project/the-master-mix-system/#download>. The plugin never downloads or installs anything, and stays silent when offline. The code is `Source/CDUpdate.h`, identical in every Castle Danger plugin. (This lamp is separate from the main UPDATE button, which re-plans the chain.)

**Releasing:** after a new Mix System build is downloadable on the site, raise `master`'s `version` in `wp-content/uploads/cdm/plugin-versions.json` on the site (CD Connect `write_file`). Don't raise it before the download is live, or users will be sent to the old build.

To turn the check off on a machine, create an empty file named `no-update-check` in `~/Library/Application Support/Castle Danger/` (macOS) or `%APPDATA%\Castle Danger\` (Windows).
