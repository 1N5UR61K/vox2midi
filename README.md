# Vox2Midi

Turn sound into MIDI. Hum a melody or beatbox a groove and get notes out, live or from an audio file.

Ships as a **VST3** (put it on an audio track) and a **Standalone** app.

## Modes

**Melody**: monophonic pitch tracking (YIN) turns singing, humming, whistling or any single-note instrument into MIDI notes.
- Snap to key and scale (10 scales), octave shift.
- Optional pitch bend, so the synth follows slides and vibrato. Set your synth's bend range to match.
- **Mono** on: one note at a time. Off: each note starts just before the last one ends (legato), so a synth set to legato or portamento glides between them.
- Gate, Confidence, Stability and Release control how eagerly notes trigger and end. Dynamic or fixed velocity.

**Chord**: harmonic salience with overtone removal finds the notes of chords played on guitar, keys or several voices, and names the chord.
- **Listen** teaches it your instrument: play single notes one at a time (it keeps the last 5). It learns how the overtones sound, so it can tell them apart from real chord notes. Saved with the state.

**Beat**: onset detection (spectral flux) plus a spectral snapshot of each hit. 16 pads in 4 sets of 4 (arrows beside the pads). Click a pad's name to rename it.
- Works out of the box for kick, snare and hat sounds.
- **Training:** click *Train* on a pad, make your sound 5–10 times, then click *Stop*. Once two or more pads are trained, hits are matched to your own sounds (nearest neighbour). Training is saved with the plugin or project state.
- Each pad has its own MIDI note and an input on/off (*In*). *Any* sends every sound to one pad.
- **Beat loop:** a 2 or 4 bar step loop that records what you play (on the grid when Quantize is on), with Overdub, Refresh (starts at the top of the next loop) and Play loop. What the loop plays is written to the take too.
- Defaults to MIDI channel 10 (GM drums).

## The take

Everything played while the clock runs is kept in the take (one per mode) and shown under the controls.
- **Space** starts and stops, **T** taps the tempo, **Ctrl+Z / Ctrl+Y** undo and redo (also the arrow buttons).
- Click a note to select it, Ctrl+click to add to the selection, drag to move it, drag its edges to resize it (on the grid when Quantize is on). **Ctrl+D** duplicates, **Shift+Up/Down** moves an octave, **Del** deletes, **Ctrl+A** selects all.
- Wheel scrolls (Shift+wheel sideways), Ctrl+wheel zooms at the cursor. Show 1 to 64 bars exactly.
- Melody has a velocity / pitch-bend lane: draw to change values (hold Ctrl for steps of 10).
- **Snap** fits the view to the selection or to the whole bars in view. **Crop** keeps only the whole bars in view; recording goes on right after it. **Clear** empties the take (undoable).

**Getting the MIDI out**
- **Live:** MIDI is sent from the plugin's MIDI output (VST3), or to the MIDI output chosen in the standalone app's *Options → Audio/MIDI Settings*. On macOS and Linux the standalone app also creates a virtual port called **"Vox2Midi Out"**.
- **The take:** drag the take tile into your DAW (the selection, or the whole take), or *Save…*. Long takes are saved to `Documents/Vox2Midi/Takes` automatically.
- **Audio file to MIDI:** click *Load audio…* (wav, aiff, flac, ogg, mp3; files play as you pick them). The waveform shows its tempo and key; click the tempo to use it. Drag its ends to trim, drag the gain, then *Convert*. The notes go into the take, where you can edit them, and into a .mid you can drag out.

Tempo detection is the same as the Recursive sampler's (spectral flux in 24 bands, autocorrelation, comb over 1–4 beats). Key detection is a chromagram matched to the Krumhansl key profiles.
### DAW notes
- Reaper, Bitwig, Cubase, Studio One, FL Studio: route the plugin's MIDI output to an instrument track.
- **Ableton Live** does not pass MIDI out of audio-effect plugins. Use the drag-and-drop clips, or run the standalone app into a virtual MIDI port.
- **Windows** has no built-in virtual MIDI ports. To feed the standalone app's live MIDI into a DAW, install a loopback driver such as loopMIDI and select it as the MIDI output.

## Building

Requirements: CMake ≥ 3.22 and a C++17 compiler (Xcode, Visual Studio 2022, or GCC/Clang). JUCE 8 is downloaded automatically, or used from `./JUCE` if present.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Outputs:
- `build/Vox2Midi_artefacts/Release/VST3/Vox2Midi.vst3`: copy to your VST3 folder (`C:\Program Files\Common Files\VST3`, `~/Library/Audio/Plug-Ins/VST3`, or `~/.vst3`).
- `build/Vox2Midi_artefacts/Release/Standalone/`: the app.

Linux needs: `libasound2-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxcomposite-dev libxext-dev libfreetype-dev`.

The GitHub Actions workflow in `.github/workflows/build.yml` builds Windows, macOS (universal) and Linux on every push and uploads the binaries.

## Tests

```bash
./build/Vox2MidiTests_artefacts/Release/Vox2MidiTests                  # detection engines, synthetic audio
./build/Vox2MidiHostTests_artefacts/Release/Vox2MidiHostTests \
    build/Vox2Midi_artefacts/Release/VST3/Vox2Midi.vst3                  # file converter + hosted VST3, end to end
./build/Vox2MidiUiTests_artefacts/Release/Vox2MidiUiTests [folder]      # processor + editor, saves pictures to [folder]
```

## Code map

| Path | What |
|---|---|
| `Source/dsp/YinPitch.h` | YIN pitch detector (newest-sample aligned, for low latency) |
| `Source/dsp/MelodyEngine.h` | audio → notes: gating, median-pitch stability, hysteresis, scale snap, bend |
| `Source/dsp/BeatEngine.h` | onset detection, feature extraction, built-in kick/snare/hat classifier |
| `Source/dsp/ChordEngine.h` | chord notes and names, Listen (learned overtones) |
| `Source/dsp/AudioAnalysis.h` | tempo and key of an audio file |
| `Source/Take.*` | the take: notes, chord names, bends, undo, editing |
| `Source/dsp/DrumModel.h` | trainable nearest-neighbour model and its (de)serialisation |
| `Source/PluginProcessor.*` | parameters, routing, live recording, state |
| `Source/OfflineConverter.*` | audio file → .mid with the same engines |
| `Source/PluginEditor.*`, `Source/ui/` | UI |
| `Source/StandaloneApp.cpp` | standalone app that keeps the input unmuted |

## Licensing note

JUCE 8 is dual-licensed: AGPLv3, or a commercial JUCE licence (there is a free tier below a revenue cap). If you plan to sell Vox2Midi closed-source, you'll need a JUCE licence. "VST" is a Steinberg trademark, and distributing VST3 plugins comes with Steinberg's VST3 licence terms.
