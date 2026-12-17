# Stepbox user guide

## Screen

Top to bottom: transport buttons, **SONGS** and the gear, patterns and effects, tracks, steps, sliders, keys. In landscape each group is one row and the keys show two octaves side by side. In portrait the rows wrap and the two octaves are stacked, the higher one on top. The screen follows your phone's rotation lock.

The first time you open Stepbox, the starter beat plays straight away. Press **STOP** to stop it.

## Tracks

KICK, SNARE, CLAP, PERC, HAT, OPEN, RIDE and CRASH are drums. BASS, LEAD, ARP and CHORD play notes.

- OPEN is the open hat. HAT cuts it off.
- BASS has two sounds, SYNTH and BARI, a baritone sax. With BASS selected, tap it again to switch.
- ARP plays the root, third, fifth and octave of its note, two notes per step.
- CHORD plays a triad and holds it until the next chord on that track.
- The selected track is the one the steps, sliders, **MUTE**, **CLEAR** and keys work on. Stepbox remembers it.

## Steps

- Tap a step to turn it on or off. It uses the last key you pressed on that track.
- Hold a step and press a key to give that step that note. Slide along the keys to try others.
- On note tracks, each step shows its note. A `'` means the upper octave.
- The outlined step is the one playing. Steps 1, 5, 9 and 13 are lighter and numbered.

## Patterns

- **A** to **H** switch pattern. The new one starts on the next step, and the loop keeps its place.
- Four letters show at a time. Swipe them for **E** to **H**, and back. The bars underneath show which half you're on.
- A dot on a letter means that pattern has something in it. A dot on a bar means the half you can't see does.
- **CHAIN** plays from A to the last pattern with steps in it, then starts over. Empty patterns in between play as silent bars. **PLAY** starts at A.
- Tap a letter while chained to jump there; the chain goes on from it. Turn **CHAIN** off to stay on one pattern.
- **COPY**, then a letter: copies the pattern you're on over that one. You can swipe to the other half first. Press **COPY** again to cancel.
- Patterns are shared by all tracks. Mute and the sliders are per track, not per pattern.

## REC

**REC** writes notes into the pattern. Turn it on and press **PLAY**. Keys you press go into the selected track on the nearest step. A note played just before a step goes on that step and isn't played twice. One REC pass is one undo. With **CHAIN** on, notes go into whichever pattern is playing.

To save the sound itself as a file, use **Make a recording** on the Songs page (see Recordings below).

## Sliders

- **TEMPO**: 60 to 200 BPM.
- **SWING**: 50 percent is straight. Higher values push every second step later, up to half a step at 75.
- **TONE**, **DECAY**, **LEVEL**: for the selected track.

Drag or tap anywhere on a slider. While your finger is on **TONE**, **DECAY** or **LEVEL**, it shows the value, for example TONE 45%.

## Effects

**FILTER** sweeps down while held and back up when you let go. **REPEAT** loops the last half beat. **CRUSH** lowers the sample rate and bit depth. They're on only while you hold them; that's what the outline and HOLD mean.

## Undo

**UNDO** steps back through step edits, **CLEAR**, **COPY** and REC passes, up to 32. Opening a saved song clears it. It doesn't undo sliders or mute.

## Keys

Two octaves. With two fingers on one note track, the newest key sounds; lift it and the other one comes back. A key you're holding keeps playing on its track if you pick another track.

## Settings

The gear opens **Settings**. The loop keeps playing. Opening it lets go of held keys, steps and effects. Back, or the arrow at the top, goes back one page.

- **Keep screen on**: on by default.
- **Haptic feedback**: a short tick on steps, buttons and keys. Off by default.
- **Automatic updates**: on by default. Stepbox checks GitHub for a new version when you open it. Off means it only checks when you tap **Check now**.
- **Check now**: checks for an update straight away and shows your version.
- **Load starter pattern**: replaces every track in the pattern you're on with the starter beat. **UNDO** brings yours back.
- **Reset sounds**: tone, decay and level on all 12 tracks go back to their defaults. This can't be undone.
- **How to play**: a short help page.
- **About**: version, Ko-fi and source code links.

Both song rows ask first.

## Songs

**SONGS** opens the Songs page. The loop keeps playing; Back returns to the pad.

- **Save this song**: asks for a name and saves patterns A to H, tempo, swing, sounds, mutes, CHAIN and the BASS sound. Saving with a name that's already used asks before replacing it.
- Tap a saved song to open it. If the song on screen has changes that aren't saved, Stepbox offers to save it first. Opening stops the loop and clears UNDO.
- The ⋮ button on a song renames or deletes it.

## Recordings

**Make a recording** records from **PLAY** to **STOP** and saves a sound file.

1. On the Songs page, tap **Make a recording**. You're back on the pad and **SONGS** shows ARMED.
2. Press **PLAY**. Recording starts with the loop, and **SONGS** turns red and shows the time.
3. Press **STOP**. Stepbox keeps two more seconds so the last notes ring out, then saves the file.

If the loop is already playing when you tap **Make a recording**, recording starts the next time you press **PLAY**. To cancel, open **SONGS** and tap **Make a recording** again.

- Recordings go to Music/Stepbox, so other apps can open them. A recording stops at 10 minutes.
- **Format**: M4A (small, good for sharing, the default) or WAV (full quality, large). If an M4A can't be made, Stepbox saves a WAV and says so.
- Leaving the app, a call or unplugging headphones ends the recording and keeps it. If Stepbox is closed while recording, it saves what it had the next time you open it.
- Tap a recording to listen; tap again to stop. The loop stops while you listen. The ⋮ button renames, shares or deletes it.

## Updates

Stepbox checks for a new version each time you open it. If there is one, it asks: **Update**, **Skip this version** or **Later**. Later asks again the next time you open Stepbox. Skip stays quiet until a newer version comes out.

**Update** downloads the new version, checks it's the real Stepbox and asks Android to install it. The first time, Android asks you to let Stepbox install apps; the next screen has the switch. Your songs, recordings and settings stay.

Stepbox contacts GitHub (api.github.com and its download servers) for updates only. It uses two permissions: internet, for the update check, and installing apps, for the update itself. With **Automatic updates** off it doesn't go online unless you tap **Check now**.

## What stops the sound

- Leaving the app, a phone call or another app playing: the loop stops. Press **PLAY** to go on.
- Unplugging headphones: the loop stops.
- Rotating the phone lets go of held keys, steps and effects. The loop keeps playing.

## Saving

The song on screen saves when you leave the app: all eight patterns, tempo, swing, sliders, mute, CHAIN, the BASS sound, the selected track and pattern. Settings save straight away.

## Troubleshooting

- No sound: turn up media volume, then check the track isn't muted (grey name with a line under it).
- Notes cut short on a track: the pattern also plays that track. Mute it or clear it while you play.
- Won't install: a copy signed by someone else is installed. Uninstall it first. Its song is lost.

## Reporting a problem

Open an issue at https://github.com/simplysanatori/stepbox/issues with your phone model, Android version, and what you pressed before it went wrong.
