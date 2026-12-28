# Wave Drum
Prisma Audio wavetable drum synth: VST3 + Standalone, macOS Apple Silicon.

- The interface and the sound rendering are the web page in `UI/`; `Source/Plugin.cpp` plays the hits.
- MIDI notes C1 to G1 (36 to 43) play sounds 1 to 8.
- The 16-step sequencer follows the host tempo and transport; Play runs it when the host is stopped.
- Every push to `main` builds the plugin with GitHub Actions (artifact `Wave-Drum-mac`).
