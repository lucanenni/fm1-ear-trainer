# FM-1 Ear Trainer

An ear-training mode (intervals, chord qualities, scale degrees) built on top of
[Felucca](https://github.com/hugelton/Felucca), the open-source multi-engine synth firmware for
the M-VAVE FM-1. See [`fm1-ear-trainer-spec.md`](fm1-ear-trainer-spec.md) for the full spec this
project follows.

> **Status: work in progress, Phase 2 of 4 — not yet installed or tested on real hardware.**
> Everything below has only been run on the host (unit tests) and in the browser emulator. There
> is no firmware release yet, no `.fwsc` package, and no installation instructions for a real
> FM-1. Treat this as an early preview, not something to flash onto your device. See
> [Project status](#project-status) below for what's done and what isn't.
>
> This is an unofficial, community derivative. It is **not affiliated with, endorsed by, or
> supported by M-VAVE** or Hügelton Instruments. "FM-1" is a trademark of its respective owner.

## Try it in the browser

No FM-1 needed — a browser build of the (unmodified) Felucca firmware, now with the Trainer mode
wired in, runs entirely client-side via WebAssembly:

**→ [lucanenni.github.io/fm1-ear-trainer](https://lucanenni.github.io/fm1-ear-trainer/)**

Click "Switch on", hold **ENV** for about a second to enter the Trainer (hold it again to exit,
from anywhere). Controls once inside: **PLAY** replays the question, **REC** plays/reveals the
correct answer, **OCT-/OCT+** change the level, the **SELECT** encoder switches exercise
(interval / chord / degree / melody / progression / scale / pitch), the **ALGORITHM** encoder sets
the session length (10/20/50/infinite), the **PRESETS** encoder picks the timbre (electric piano /
organ / piano / pad), **KNOB 1** sets the tempo, **KNOB 2** the feedback-replay volume (separate
from the question's own, fixed volume), and **KNOB 3** the display language (English / Italian) —
each flashed on screen as it's turned. **SAVE** resets the per-exercise statistics, with a
confirmation: press it once to arm ("RESET STATS? PRESS SAVE AGAIN"), then again within a few
seconds to actually reset. Past each exercise's predefined levels, one more holds a **custom** set
of items: **EDIT** opens it (jumping there if needed) and shows one item at a time, **KNOB 4**
scrolls between them, and **FX** toggles the current one on/off (at least one always stays on);
**EDIT** again goes back to playing. Answer by playing the note(s) on the keybed ("Suonando") or,
for interval/chord/degree/pitch, press **GLO** to switch to "Scegliendo": **KNOB 4** scrolls the
current level's possible answers and **FX** submits the highlighted one (melody always stays
Suonando — there's nothing to pick from a list for a sequence of notes; progression and scale
always stay Scegliendo — there's no single keybed "answer" for naming a whole progression or
mode). **SCL** switches the absolute note names shown in feedback (a chord's root, an interval's
or degree's reference note, or the pitch exercise's reference note) between letters (C D E…) and
solfège (Do Re Mi…). Intervals have a fourth, extended level with compound intervals up to the
15th (two octaves), on top of the three within-an-octave ones. **ARP** switches how a question
moves on once answered: automatically after a short fixed pause (the default), or manually — **FX**
then advances from the feedback screen to the next question whenever you're ready. Once a
fixed-length session ends, its summary (score, average response time, most-missed item) stays on
screen until **PLAY** starts a new one. The screen also shows a per-exercise Elo-like skill rating,
and the keybed lights up to follow the question as it plays and, once you've answered, to show the
correct key(s).

This demo build (`felucca/build/emu/`) is compiled from the `main` branch; the live page may lag
behind the latest commit until it's rebuilt and redeployed to the `gh-pages` branch.

## Project status

- **Phase 0 — groundwork**: done. [`docs/RECON.md`](docs/RECON.md): why Felucca over FM1 Open,
  the real controls (14 buttons, 7 encoders, 27 keys), the proposed Trainer control mapping.
- **Phase 1 — exercise core + tests**: done. [`trainer/`](trainer/): the exercise logic (pure
  C99, no hardware or Felucca dependency, host-testable — `trainer/tests/run_tests.sh`).
- **Phase 2 — emulator interface**: done. The Trainer is reachable from `MENU > TRAINER`
  in Felucca's own browser emulator (`felucca/web/emu/`); see above.
- **Phase 3 — hardware build and install**: *not started*. No `.fwsc` package has been
  built, and nothing has been flashed to or tested on a real FM-1. The real-hardware build
  (`felucca/build.sh`) needs a few more wiring changes first (see the note in the Phase 2 commit
  message) and, obviously, a device to test on.
- **Phase 4 — polish**: done. A per-exercise Elo-like rating, flash persistence with
  retry-on-wrong, a multi-note melody exercise, keybed LED feedback, fixed-length sessions
  (10/20/50/infinite) with an end-of-session summary, an advanced chord level (sevenths:
  maj7/dom7/min7/m7b5/dim7) and degree level (all 12 chromatic degrees, not just the 7 diatonic
  ones), adjustable sound settings (timbre, tempo, feedback volume, all persisted), and a
  selectable English/Italian display language (spec 3.8), English by default.
- **Beyond Phase 4 — finishing the spec's remaining items** (still software-only, Phase 3
  unaffected): a reset-statistics gesture (spec 3.5 —
  hold **SAVE** twice to confirm), a custom level per exercise (3.5 — **EDIT**/**KNOB 4**/**FX**),
  a "Scegliendo" answer mode (3.3 — **GLO**/**KNOB 4**/**FX**, interval/chord/degree/pitch only),
  selectable note names (3.8 — **SCL**, letters or solfège), the three post-MVP exercises (3.2 —
  harmonic progression recognition, scale/mode recognition, and a pitch reference exercise that
  supports both Suonando and Scegliendo), an extended interval level up to the 15th (3.1.1's
  optional compound intervals), and a configurable auto/manual question advance (3.4 step 5 —
  **ARP** to switch, **FX** to advance in manual mode) are all done.

## Building it yourself

```bash
cd felucca
./build.sh                 # firmware build (needs the JieLi toolchain + AC79 SDK: see BUILDING.md)
sh web/emu/build.sh         # browser build (needs Emscripten + Python/Pillow/fontTools for ./build.sh's gen step)
sh ../trainer/tests/run_tests.sh   # the trainer core's own tests (needs only a C99 compiler)
```

`felucca/BUILDING.md` has the full prerequisites.

## License

Felucca itself (vendored in [`felucca/`](felucca/), forked from
[hugelton/Felucca](https://github.com/hugelton/Felucca); see
[`felucca/UPSTREAM.md`](felucca/UPSTREAM.md) for the exact commit) is GPL-3.0-only for the app,
MPL-2.0 for `firmware/bsp`, MIT for `firmware/engines` — see `felucca/LICENSE`,
`felucca/LICENSING.md` and `felucca/LICENSES/`. The Trainer additions
([`trainer/`](trainer/), `felucca/firmware/src/trainer_*.c`) are released under the same terms as
the app they extend, GPL-3.0-only.
