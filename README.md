# Vox2Midi

Turn sound into MIDI. Hum a melody or beatbox a groove and get notes out, live or from an audio file.

Ships as a **VST3** (put it on an audio track) and a **Standalone** app.

## Modes

**Melody**: monophonic pitch tracking (YIN) turns singing, humming, whistling or any single-note instrument into MIDI notes.
- Snap to key and scale (10 scales), octave shift.
- Optional pitch bend, so the synth follows slides and vibrato. Set your synth's bend range to match.
- Gate, Confidence, Stability and Release control how eagerly notes trigger and end.
- Dynamic or fixed velocity.

**Beat**: onset detection (spectral flux) plus a spectral snapshot of each hit. Four pads: Kick, Snare, Hi-Hat, Perc.
- Works out of the box for kick, snare and hat sounds.
- **Training:** click *Train* on a pad, make your sound 5–10 times, then click *Stop*. Once two or more pads are trained, hits are matched to your own sounds (nearest neighbour), and Perc becomes usable. Training is saved with the plugin or project state.
- Per-pad MIDI note, plus sensitivity, retrigger time and note length.
- Defaults to MIDI channel 10 (GM drums).

**Getting the MIDI out**
- **Live:** MIDI is sent from the plugin's MIDI output (VST3), or to the MIDI output chosen in the standalone app's *Options → Audio/MIDI Settings*. On macOS and Linux the standalone app also creates a virtual port called **"Vox2Midi Out"**.
- **Record:** click *Record*, perform, click *Stop*, then drag the clip from the *Result* tile into your DAW (or *Save .mid…*).
- **Audio file to MIDI:** click *Load audio…* (wav, aiff, flac, ogg, mp3), then *Convert*. Drag the result into your DAW. This uses the current mode, settings and trained sounds. The file's tempo is the host's BPM (120 in the standalone app).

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
```

## Code map

| Path | What |
|---|---|
| `Source/dsp/YinPitch.h` | YIN pitch detector (newest-sample aligned, for low latency) |
| `Source/dsp/MelodyEngine.h` | audio → notes: gating, median-pitch stability, hysteresis, scale snap, bend |
| `Source/dsp/BeatEngine.h` | onset detection, feature extraction, built-in kick/snare/hat classifier |
| `Source/dsp/DrumModel.h` | trainable nearest-neighbour model and its (de)serialisation |
| `Source/PluginProcessor.*` | parameters, routing, live recording, state |
| `Source/OfflineConverter.*` | audio file → .mid with the same engines |
| `Source/PluginEditor.*`, `Source/ui/` | UI |
| `Source/StandaloneApp.cpp` | standalone app that keeps the input unmuted |

## Licensing note

JUCE 8 is dual-licensed: AGPLv3, or a commercial JUCE licence (there is a free tier below a revenue cap). If you plan to sell Vox2Midi closed-source, you'll need a JUCE licence. "VST" is a Steinberg trademark, and distributing VST3 plugins comes with Steinberg's VST3 licence terms.
