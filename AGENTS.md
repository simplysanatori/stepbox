# Stepbox: technical notes

This holds the technical detail kept out of the README: layout of the code, how to build, and why things are the way they are.

## Code

- `native/engine.h`, `native/engine.cpp`: the synth, sequencer and effects. Portable C++17, no Android headers.
- `native/state.cpp`: the song as text for saving. Reads the current format (`stepbox 2`, line based, since 0.01) and the 0.1 format (one comma list, one pattern).
- `native/jni.cpp`: AAudio output stream and the JNI functions for `Engine.java`.
- `native/recorder.h`, `native/recorder.cpp`: audio capture for Make a recording. Portable.
- `native/export.h`, `native/export.cpp`: turns a captured WAV into the M4A or WAV in Music/Stepbox. Android only (NDK media).
- `native/songs.h`, `native/songs.cpp`: saved song files. Portable.
- `native/test_render.cpp`, `native/test_threads.cpp`, `native/test_record.cpp`: desktop checks, run by `build.sh`.
- `src/dev/sana/stepbox/`: the Java shell. `Main` handles lifecycle, audio focus, the headphones-unplugged broadcast and saving. `PadView` draws everything and turns touches into engine calls; it also holds the small `GearButton` class. `Settings` builds the settings, help and about pages and holds the shared page widgets. `Songs` builds the Songs page. `Takes` drives recording, export to MediaStore and playback. `Updater` is the update check and install. `Engine` is the JNI surface.

Features live in C++; the Java side only draws, forwards touches and makes platform calls (MediaStore, PackageInstaller, HTTP for the updater). The build uses the SDK and NDK tools directly, with no other dependencies.

## Building

Needs the Android SDK (platform android-36, build-tools 35.0.0), NDK 28.2.13676358, a JDK and a desktop C++ compiler with sanitizers.

```sh
./build.sh          # ../builds/Stepbox.apk (arm64) and Stepbox.apk.sha256
EMU=1 ./build.sh    # ../builds/Stepbox-emu.apk with x86_64 too, for the emulator
```

The EMU build also sets `BuildFlags.EMU`, which lets a test pass `--es updateUrl http://127.0.0.1:PORT/...` to `am start` to point the updater at a local server, and adds a network config that allows cleartext to 127.0.0.1 only. The release build has `BuildFlags.EMU = false`, so javac drops that code; check with `unzip -p ../builds/Stepbox.apk classes.dex | grep -c updUrl` (must print 0).

Environment: `ANDROID_HOME`, `BUILD_TOOLS`, `NDK_VERSION`, `STEPBOX_OUT` (default `../builds`).

The script runs the engine checks under address and undefined-behaviour sanitizers, and the thread check under the thread sanitizer, before it builds anything.

### Signing

`build.sh` signs with `STEPBOX_KEYSTORE` (default `stepbox.keystore` in the repo folder) and reads the password from the first line of `STEPBOX_KEYPASS_FILE` (default `../signing/stepbox.pass`). Both are ignored by git. If either is missing the build stops; it never makes a key on its own.

To build with your own key:

```sh
keytool -genkeypair -keystore stepbox.keystore -alias stepbox -keyalg RSA -keysize 2048 \
    -validity 10000 -dname "CN=Stepbox"
mkdir -p ../signing && printf '%s\n' 'your-password' > ../signing/stepbox.pass && chmod 600 ../signing/stepbox.pass
```

An APK signed with a different key can't install over the released one.

## Threads

- The audio thread runs `Engine::render()` from the AAudio callback. It owns the voices, the transport and the effects.
- The UI thread writes steps, sliders, mute and effects as atomics and sends notes through a 256-entry single-producer queue. If the queue is full, a release is still delivered through a pending-release bitmask, so a note can't stick.
- `prepare()` runs only while no stream is running. A fresh start drops queued events and silences the voices. A reopen after a device error keeps the voices and the play position.
- AAudio's error callback reopens on its own thread. Each stream has a generation number, so a late error can't close a newer stream.
- Undo snapshots live in the engine and are touched only by the UI thread.

## Sequencer

- Steps sound at `step * stepLength`, odd steps later by `(swing - 50) / 50` of a step.
- Gate lengths and the arp's second note use the real time to the next step, which swing makes uneven.
- Pattern switches are read at each step. Notes held over from the old pattern are released at the switch.
- Chain: the audio thread moves to `chainNext()` when step 1 comes round. It uses `compare_exchange`, so a letter tapped at the same moment wins. PLAY with chain on starts from A.
- With chain on, the UI passes the pattern an edit started on (`setStepIn`, `toggleStepIn`, `copyPattern(from, to)`), since the current one can change under a finger.
- Live REC is quantised on the audio thread: the note goes to whichever step sounds closest. If that step is still to come, its trigger is skipped once for that track. With chain on, a note just before the bar line goes to step 1 of the next pattern.

## Tracks and the pattern strip

- The engine and saved songs keep tracks in this order: kick, snare, hat, perc, bass, lead, arp, chord, clap, ride, open, crash. Add new ones at the end. `PadView.ORDER` sets where they sit on screen.
- A closed hat shortens the open hat's decay to 4 ms.
- BARI is a second voice on the bass track. Each note keeps the sound it started with.
- The strip shows four of the eight letters. A letter is chosen when the finger lifts, so a swipe doesn't switch pattern. A fifth of a letter is enough to flip. The strip is in the gesture exclusion rects, to keep the back swipe off it.
- When the pattern changes by itself (chain, opening a song) the strip moves to its half, unless a finger is on it or COPY is waiting.

## Colours

Each track's text colours were picked for at least 4.5:1 contrast: names on the dark cell, dark text on the selected colour, light text on the beat flash (the colour at 35 percent over the cell).

## Rotation

- The manifest uses `screenOrientation="fullUser"` and handles orientation and size changes itself, so the activity and the audio stream survive a rotation. The code doesn't request an orientation.
- `PadView` lays out from the view size minus the navigation bar and cutout insets, read ignoring visibility so a swipe that shows the bars doesn't move the controls. The background fills the inset strips.
- Any rotation releases every held key, step and effect. A display listener catches 90 to 270 and 0 to 180 flips, which change neither the size nor the configuration. `ACTION_CANCEL`, focus loss and pause release too.
- On the test emulator a sensor rotation waits until fingers are lifted, while a locked-rotation change happens at once. The release code covers both.

## Settings pages

- Settings, How to play and About are views inside `Main`, swapped with `setContentView`, not separate activities. The audio stream and the loop carry on while they're open.
- Opening a page calls `releaseAll()` on the pad.
- Back: `OnBackInvokedCallback` on Android 13 and up (`enableOnBackInvokedCallback` in the manifest), `onBackPressed` below. Help and About go back to Settings, Settings goes back to the pad.
- Framework widgets only, light or dark from the phone's night mode. A night mode change while a page is open rebuilds it. System bars show on the pages and hide on the pad.
- Links open with `ACTION_VIEW`; with no browser a toast shows the address.
- Haptics use `performHapticFeedback`, so no VIBRATE permission.
- `fontScale` is in `configChanges` too. A change rebuilds the open page in place; the loop and the page stay. A display size (density) change still recreates the activity.
- The very first open (no saved song in prefs) starts the starter beat playing in `onResume`.
- The Songs page is page 4. Opening it doesn't touch the loop. Leaving it stops recording playback.

## Songs

- One file per song in `files/songs/<id>.song`: a header (`stepbox song 1`, `name …`, `saved <ms>`) then the same text as `state2`. Ids are lower-case letters, digits and `-`; anything else is refused, so a name can't reach the path.
- Writes go to `<id>.tmp`, fsync, rename, fsync of the folder. A leftover `.tmp` is removed when the list is read. A file that won't parse shows as Unreadable song.
- Names cross JNI as UTF-8 bytes, since modified UTF-8 can't carry emoji. `cleanName` turns control characters into spaces, trims, and cuts at 60 code points without splitting one.
- Unsaved changes: `Engine::digest()` (FNV over tempo, swing, mutes, sounds and steps) against `songBase` in prefs, or against the starter song when nothing is saved. Prefs `songId`, `songName`, `songBase` track the song on screen.
- Opening releases every note, turns effects off, loads the state and clears undo.

## Recordings (Make a recording)

- `Recorder` owns a single-producer, single-consumer float ring (2^18 stereo frames, about 5 s at 48 kHz) and a writer thread. `render()` hands its output to `process()`, which only copies into the ring and moves atomics: no locks, allocation or I/O on the audio thread.
- Armed waits for the block where the transport starts (`Engine::blockStarted()`). Capture ends 2 s after the transport stops, at 10 minutes, on ring overrun, on a write error (disk full), or when the stream closes. The end reason comes back through `recCollect`.
- The writer converts to 16-bit, writes a WAV header with the stream's real sample rate, then patches the sizes. The take lives in `files/takes/` until export finishes. `Recorder::repair` fixes the header of a take left by process death; `Takes.recover()` exports it on the next start.
- Export runs on its own thread (`exportTake`): a straight copy for WAV, or AAC-LC 192 kbps stereo through `AMediaCodec` and `AMediaMuxer` for M4A. It tries the stream rate, then 48000 and 44100 with linear resampling, then reads the result back with `AMediaExtractor` (MIME, two channels, duration within 4096 frames). If M4A fails for any reason but space, Java saves a WAV instead.
- Java inserts into MediaStore `Music/Stepbox` with `IS_PENDING=1`, passes the fd to native, then clears pending. No storage permission is needed. The pending URI is kept in prefs so a half-written entry is removed after a crash. The temporary WAV is deleted only after the export checked out.

## Updater

- On every open (cold start, or `onStart` after the app was left), but not after rotation or a return from the file picker, share sheet, installer or settings screen (`Main.external`). The first check waits 1.5 s.
- `GET https://api.github.com/repos/simplysanatori/stepbox/releases/latest` with `User-Agent: Stepbox`, no token, the saved ETag, 10 s timeouts. 404 means up to date; 403 and 429 are quiet. Drafts and prereleases are ignored.
- Redirects are followed by hand, HTTPS only, to `github.com`, `api.github.com` and `*.githubusercontent.com`.
- The dialog waits while playing, recording, saving or listening. Later clears on the next open; Skip stores the tag and stays quiet until a different newer one.
- Download to `cacheDir`, at most 64 MB, after a free-space check, with progress and Cancel. Then: SHA-256 against `Stepbox.apk.sha256`, package name, versionCode above the installed one, and `hasSigningCertificate` with our certificate. Install through a `PackageInstaller` session with `USER_ACTION_REQUIRED`; the status comes back to `Main.onNewIntent`. The song is saved before the hand-over. Old downloads are removed on start.
- Settings: `autoUpdate` (default on). Off means no network unless Check now is tapped.

## Checking on a device or emulator

`adb shell dumpsys activity dev.sana.stepbox/.Main` prints one `stepbox:` line: stream count, play state, step, held notes, effects, view size, rotation, insets, touches and the open page. A rotation must not change the stream count.

## Saved state

`SharedPreferences` file `Main.xml` (named after the activity: don't rename `Main` or the package), key `state2`. Settings are booleans `keepScreenOn` (default on) and `haptics` (default off) in the same file. On first start 0.01 reads `state1` from 0.1 if `state2` is missing, and removes it on the next save. Bad numbers fall back to defaults and out-of-range values are clamped.

0.02 added tracks 9 to 12, patterns E to H, `chain` and `bari` without a new format number. A 0.01 song loads with those parts empty, and 0.01 ignores them in a 0.02 song. `digest()` mixes the 0.01 parts first, then only what differs from the defaults, so a song saved in 0.01 still counts as saved.

## Release files

`Stepbox.apk` (arm64 only), `Stepbox.apk.sha256` with the bare file name. versionCode goes up by one each release. Signed with APK Signature Scheme v2 and v3.

The updater needs every release to have:

- a published release, not a draft or prerelease, tagged `vX.YY` (for example `v0.02`);
- both assets with exactly those names;
- a higher versionCode than the last release;
- the same signing key.

The release notes show in the update dialog as plain text.
