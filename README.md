# Stepbox

A small groovebox for Android, inspired by the OP-Z. Not affiliated with Teenage Engineering.

<img src="docs/portrait.png" alt="Stepbox in portrait with labels: transport, Songs, Settings, patterns, effects, tracks, steps, sliders, keys" width="420">

## Features

- 8 drum tracks: kick, snare, clap, perc, hat, open hat, ride, crash
- 4 note tracks: bass (synth or baritone sax), lead, arp, chord
- 16 steps, 8 patterns, with CHAIN to play them in a row
- REC writes what you play onto the nearest step
- Hold effects: filter, repeat, crush
- Saved songs
- Recordings, as M4A or WAV
- Portrait and landscape

<img src="docs/landscape.png" alt="Stepbox in landscape with the same labels" width="700">

## Requirements

- Android 10 or newer, 64-bit ARM

## Install

1. On your phone, open [Releases](https://github.com/simplysanatori/stepbox/releases) and download `Stepbox.apk`.
2. Open the file. If Android asks, allow your browser or file app to install apps.
3. Install, then open Stepbox.

## Update

Stepbox checks GitHub for updates when you open it. Tap **Update** when one is ready. The first time, Android asks you to let Stepbox install apps.

**Automatic updates** in **Settings** turns the check off. **Check now** checks by hand.

## Controls

| Control | What it does |
|---|---|
| **PLAY** | Start or stop the loop |
| Track buttons | Pick the track to edit and play |
| **BASS** again | Switch between SYNTH and BARI |
| Step | Tap to turn on or off |
| Step + key | Hold a step, press a key: sets that step's note |
| **REC** | Writes the keys you play into the pattern |
| **A** to **H** | Switch pattern; swipe the letters for **E** to **H** |
| **CHAIN** | Play **A** to the last pattern with steps, then start over |
| **COPY**, then a letter | Copy this pattern over that one |
| **FILTER**, **REPEAT**, **CRUSH** | On while you hold them |
| **SONGS** | Saved songs and recordings |
| Gear | **Settings** and help |

All controls: [user guide](docs/USER_GUIDE.md).

## Songs and recordings

Both are on the **SONGS** page.

- **Save this song** saves all eight patterns, tempo, swing and sounds. Tap a song to open it.
- **Make a recording** records from **PLAY** to **STOP**. Files go to Music/Stepbox.

<img src="docs/songs.png" alt="The Songs page with two saved songs and one recording" width="320">

## Troubleshooting

- It stopped playing: leaving the app, a call or unplugging headphones stops it. Press **PLAY**.
- Won't install: a copy signed by someone else is in the way. Uninstall it first.

## More

- [AGENTS.md](AGENTS.md): building and internals, for developers and AI agents

## Support

https://ko-fi.com/sana748653

## Licence

MIT, see [LICENSE](LICENSE).

## How this was made

A friend asked for a groovebox on Android, so this is the product.
