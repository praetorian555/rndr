# Audio

Basic sound for games: load a clip, play it with volume, pan and pitch, loop it, route it through a volume bus,
pause everything. Two-dimensional only. Clips are decoded into memory; a stream is fed by the caller while it plays,
which is how a video's sound gets in. It is on by default (`RNDR_AUDIO`) and plays through WASAPI on Windows and
AAudio on Android.

The public types live under `include/rndr/audio/`:

| Type | What it is |
|---|---|
| `AudioClip` | Decoded PCM: interleaved f32 frames, mono or stereo, at a fixed rate. The `Bitmap` of audio. |
| `AudioSystem` | What a game holds. Owns the clips, plays sounds, runs the output device. |
| `AudioMixer` | The engine under `AudioSystem`: voices, commands, the mix. Has no thread; drive it yourself to test. |
| `AudioDevice` | The platform half: a thread that pulls stereo f32 from a callback and pushes it to the endpoint. |

A stream has no type of its own: `AudioSystem::CreateStream` hands back an `AudioStreamHandle`, and the stream lives in
the mixer next to the clips.

---

## Using it

```cpp
#include "rndr/audio/audio-system.hpp"

auto audio_result = Rndr::AudioSystem::Create();
if (!audio_result.HasValue())
{
    // ErrorCode::NoAudioDevice on a machine with no output. A game can carry on silently from here.
    return;
}
const Opal::ScopePtr<Rndr::AudioSystem> audio = std::move(audio_result.GetValue());

// A clip that fails to load leaves an invalid handle, and Play on an invalid handle does nothing, so a game that
// does not care why can skip the check.
const Rndr::AudioClipHandle jump = audio->LoadClip("assets/audio/jump.wav").GetValueOr({});
const Rndr::AudioClipHandle music = audio->LoadClip("assets/audio/theme.ogg").GetValueOr({});

audio->SetBusVolume(1, 0.6f);
const Rndr::SoundHandle theme = audio->Play(music, {.loop = true, .bus = 1});

// Later, from gameplay:
audio->Play(jump, {.volume = 0.8f, .pan = -0.3f, .pitch = 1.1f});
audio->SetMasterVolume(0.5f);
audio->PauseAll();   // pause menu
audio->ResumeAll();
audio->Stop(theme);
```

Nothing needs to be called every frame. The audio thread runs on its own; the main thread only queues commands.

### Failures

Nothing in the audio API throws. Anything that can fail for a reason outside the caller's control - a file that is
not there, a file that is not what its extension claims, a machine with no output device - returns
`Opal::Expected<T, Rndr::ErrorCode>`, and the reason is logged at error level so the code does not have to carry
the detail. Forge reports the same way; see the error handling section of [docs/forge.md](forge.md).

The codes in use here are `FileNotFound`, `UnsupportedFormat` (a real file of a kind no decoder here
handles: six channels, a compressed WAV, an extension nobody reads), `CorruptData`, `NoAudioDevice`,
`OutOfResources` (every clip slot is live), `InvalidArgument` and `PlatformError`.

Two things deliberately do not report anything. A bad `AudioMixerDesc` - a zero sample rate, a zero capacity - is a
bug in the calling code rather than a runtime condition, so it asserts in a debug build and is clamped in a release
one. And `Play` and the per-sound setters were never fallible in the reporting sense: `Play` hands back an invalid
handle when it cannot start, and every setter on a handle that no longer names a live sound quietly does nothing.

Canvas reports the same way: audio was the first user of `Rndr::ErrorCode`, Forge moved onto it, and Canvas
followed, so a code added for one subsystem is visible to the others.

### Clips

`File::LoadAudioClip` reads `.wav` (PCM 8/16/24/32-bit and 32-bit float, plain or `WAVE_FORMAT_EXTENSIBLE`) and
`.ogg` (Vorbis). Both refuse more than two channels rather than downmix. `File::DecodeAudioClip` runs a decoder on
a file already in memory, which is how the decoder tests avoid the disk.

`AudioClip::Create` is the only way to get a clip with samples in it; the default constructor gives the empty state
that `IsValid()` reports. An `AudioClip` is plain data until `AudioSystem::CreateClip` takes it - the system owns
the sample memory from then on and hands back an `AudioClipHandle`. `LoadClip` does both steps and reports
whichever of the two failed. `DestroyClip` stops every sound on the clip and frees it once the audio thread is
provably done reading it; it is safe to call while sounds are playing.

Clips are resampled to the mix rate on the way through (linear interpolation), so a 44.1 kHz file plays correctly
through the default 48 kHz mix. Decoding to the mix rate ahead of time is still the better choice for anything
played often.

### Sounds

`Play` returns a `SoundHandle` and the sound starts on the next audio callback. Handles are generational: once the
sound ends or is stopped, the handle is stale and every call that takes it - `Stop`, `SetVolume`, `Pause`, ... - is
a no-op. A game can keep a handle around and never check it. `IsPlaying` is true while the voice is alive, which
includes paused and not-yet-started.

`Play` returns an invalid handle, and logs why, when the clip handle is stale, the command queue is full, or every
voice is busy with sounds it may not take one from. It is not an error worth a code: a sound that did not start is
ordinary in a busy frame, and the caller has nothing different to do about it.

`PlaySoundDesc` and the setters take `volume` (linear gain, `1` is unity), `pan` in `[-1, 1]` (constant-power; acts
as balance on a stereo clip), `pitch` as a rate multiplier (clamped to `[1/16, 16]`), `loop`, `start_paused`,
`priority` and a `bus` index. Gain changes and stops are ramped over 2 ms so they do not click.

### Priority and stealing

There are `max_voices` (default 64) voices and a busy fight wants more, so a sound takes a voice from a sound that
matters less. A sound already on its way out goes first. Failing that, only sounds of equal or lower `priority`
(default 128) are candidates - a higher priority is never interrupted - and among them the lowest priority goes,
then the quietest, then the one that has been playing longest. A paused sound is never taken: it is silent now and
wanted back when it resumes. With nothing to take, `Play` refuses.

A stolen sound ends: its handle is stale immediately, exactly as if it had finished, so a game holding one needs no
new check. What it was playing keeps mixing for one 2 ms ramp while the new sound fades in, so the swap is a
crossfade and not a click. `GetStolenVoiceCount` counts the sounds this has happened to - a number that climbs
fast means `max_voices` is too low or something is playing more copies of one sound than anyone can hear.

### Streams

A stream is a sound whose samples arrive while it plays: a ring buffer of interleaved f32 frames, mono or stereo, at
the mix rate. The caller decodes into it from a thread of its own and the audio thread drains it. It is for sound that
is not all there up front - a video's, a long track decoded as it goes - and is the one part of the system a second
thread calls into.

```cpp
const Rndr::AudioStreamHandle stream = audio->CreateStream({.channel_count = 2}).GetValueOr({});
// Paused until there is something to play, or it starts dry. A high priority keeps it from being stolen.
const Rndr::SoundHandle sound = audio->PlayStream(stream, {.start_paused = true, .priority = 255});

// The decode thread, as often as it likes:
const Rndr::u64 taken = audio->WriteStream(stream, interleaved_frames);  // as many as fit; the rest go next time

// The main thread:
audio->Resume(sound);
const Rndr::u64 heard = audio->GetStreamPosition(stream);  // the frame at the speaker now
```

Frames are at `GetSampleRate()`. Nothing resamples a stream - a caller whose source runs at another rate converts it,
or creates the system at the source's rate. `capacity_frames` is how far ahead of playback the writer can get, half a
second when left at zero; `WriteStream` takes what fits and says how much, and `GetStreamFreeFrames` says ahead of time.

`PlayStream` plays it as an ordinary sound: the handle takes `Pause`, `SetVolume`, `Stop` and the rest. Pitch and loop
do not apply, and a stream plays one sound at a time - a second `PlayStream` is refused until the first sound has
ended, its 2 ms stop ramp included. Pausing holds the read position. A stopped stream keeps what was written, and the
next `PlayStream` carries on from there.

**Running dry.** When the writer falls behind, the sound plays silence for what is missing and carries on once frames
arrive. `GetStreamUnderrunCount` counts the dry spells, once each however long they last. Running out at the end of
the material is not one when the writer says so: `EndStream`, called after the last `WriteStream`, marks what has been
written as the end, and the sound plays out to silence without a count. The next `WriteStream` or `FlushStream` takes
the mark back, so a seek after the end starts counting again. Stopping the sound once `GetStreamQueuedFrames` reaches
zero does not stand in for it: the mix that empties the ring comes up short, and counts, before the caller can see it
empty.

**Seeking.** `FlushStream` drops everything written and not yet played; what is written after it plays next. It is the
writer's call, or any thread's while nothing writes. The audio thread drops the frames at its next mix, so for one
mix they still count against the free frames.

**Position.** `GetStreamPosition` is the frame reaching the speaker, counted from the first frame ever written to the
stream - flushed ones included - so a writer that notes the time of the first frame after a seek, and how many frames
it had written by then, can turn a position back into a time. It is the clock a video's frames are shown against: it
takes in what the device holds and has not played, holds still while the stream is paused, stopped or dry, and
moves smoothly between audio callbacks rather than in steps of one.

**Lifetime.** `DestroyStream` stops the sound and frees the ring once the audio thread is done with it, the way
`DestroyClip` does. The writer must have stopped writing to the stream first - nothing guards a write racing the
free.

### Buses and master volume

There are `k_audio_bus_count` (8) buses. Bus 0 is the default; what the rest mean is up to the game - SFX, music,
voice, UI. A sound's gain is `volume * bus_volume * master_volume`. Bus and master volume are applied on the audio
thread without going through the command queue, so they take effect on the next callback even when the queue is
full.

---

## How it works

```
main thread                                       audio thread (WindowsAudioDevice)
-----------                                       ---------------------------------
AudioSystem / AudioMixer                          WASAPI event loop
  Play, Stop, SetVolume, ...  --SPSC queue-->       drain commands
  CreateClip, DestroyClip                           mix every active voice into the endpoint buffer
  IsPlaying, GetActiveVoiceCount  <--atomics--      finished generations, mix epoch
```

The split is strict. Voice state belongs to the audio thread and is only changed by the commands it drains. Clip
storage belongs to the main thread. Master and bus volumes and the per-voice "finished" generations are atomics.
The audio thread never allocates, locks or blocks.

**Streams.** The ring is single-producer single-consumer: the writer owns the write end and the audio thread the read
end, both atomic frame counts that only grow, so neither side waits on the other. A flush is a third count the writer
sets to its write end; the audio thread moves its read end up to it at the start of the next mix. The end of the
material is a fourth, which the writer sets to its write end in `EndStream` and back to none with its next write or
flush; a mix that comes up short with its read end at that count marks the stream dry without counting. The ring's memory
is freed on the main thread two mixes after `DestroyStream`, as a clip's is.

**Stream position.** The device tells the mixer, with every buffer, how many frames it already holds ahead of it and
when it measured that (`AudioRenderTiming`). Each mix records which output frames played which stream frames - one
run per mix, since a stream is read by one voice from the start of the buffer - and keeps the last 64 runs. From the
output frame at the speaker it finds the stream frame there, how long until the stream moves if the speaker is in a
silence, and how far it may move before running out of what has been mixed. It publishes those with the time under a
sequence lock, and `GetStreamPosition` moves on from them at the mix rate.

**Voice slots.** The main thread allocates a voice slot when `Play` is called - so it can hand back a handle at
once - and bumps the slot's generation. The audio thread writes that generation into an atomic when the voice ends.
A slot is free when the two agree. That one atomic per voice is the whole of `IsPlaying`.

**Clip lifetime.** `DestroyClip` queues a stop for every voice on the clip and records the mix epoch (a counter the
audio thread bumps after every callback). The slot is reclaimed on the main thread once two more mixes have
completed: by then the command has been drained and the callback that drained it has finished. Reclaiming happens
lazily inside `CreateClip` and `DestroyClip`, so the sample memory is only ever freed on the main thread and there
is no per-frame call.

**Command queue.** `Opal::ChannelSPSC`, capacity from `AudioSystemDesc::command_queue_capacity` (1024). The main
thread uses `TrySend` and never blocks on the audio thread; when the queue is full - over a thousand calls between
two callbacks, roughly 10 ms apart - the command is dropped with a warning and `GetDroppedCommandCount` goes up. A
dropped `Play` hands its voice back and returns an invalid handle; a dropped `DestroyClip` leaves the clip live so
it can be tried again.

**The Windows device.** `WindowsAudioDevice` opens the default render endpoint in shared, event-driven mode, asking for
stereo f32 at the mix rate with `AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM`, so Windows converts to whatever the endpoint
runs at and the mixer never has to adapt. All COM work happens on the audio thread; the thread that builds the
device never needs `CoInitializeEx`. `AudioDevice::Create` waits for the thread's first attempt at the stream and
reports `NoAudioDevice` or `PlatformError` if it failed, logging the `HRESULT`. When the endpoint disappears - headphones unplugged, default device changed -
the thread reopens against the new default every half second; the mixer's state is untouched, so playback carries
on. The thread asks MMCSS for "Pro Audio" scheduling, best effort. What the device holds ahead of a buffer comes from
the stream's `IAudioClock` - frames written less what the endpoint has played by now - and from the padding where
the stream has no clock.

**The Android device.** `AndroidAudioDevice` opens a shared AAudio stream of stereo f32 at the mix rate and runs the
callback from AAudio's data callback, so AAudio's thread is the audio thread there and the rate is converted by
the system. A stream that comes out in any other format is refused. AAudio reports a lost output - headphones
unplugged, a Bluetooth headset connecting - as a disconnected stream, which may not be closed from its own callback,
so a thread of the device's waits for that, closes the stream and opens one on the new default every half second.
What it holds ahead of a buffer comes from `AAudioStream_getTimestamp`, and from frames written less frames read
until the stream has played enough to have a timestamp. AAudio is an NDK system library from API 26; rndr's minimum
is 29.

---

## Tests

`[audio]` is headless and deterministic: the decoders against WAV images built in the test and the OGG fixture
under `assets/audio/`, and the mixer driven directly - `Play`, then `Mix` into a buffer, then look at the samples.
The stream cases write frames that carry their own index, so the output says which frame it came from, and hand
`Mix` a made-up device timing to check the position against. `[audio-device]` opens the real endpoint, plays through
it and checks timing, a stream fed from a second thread included. It skips on a machine with no output
device, which from the outside looks like a pass; set `RNDR_TEST_REQUIRE_AUDIO=1` to make that a failure.

    ./build/builder/windows-debug/bin/rndr_test.exe "[audio]"
    RNDR_TEST_REQUIRE_AUDIO=1 ./build/builder/windows-debug/bin/rndr_test.exe "[audio-device]"

On Android the same cases run from `adb shell` in the `rndr_test` executable an Android build makes with
`--exceptions -Dtests=true`; the decoder cases need the OGG fixture pushed with it, so a run without it filters
to `"[audio-device],Mixer*"`.

`audio-sample` is a window that makes noises: Space for a panned blip, O for the OGG fixture, M for a looping chord
on its own bus, Up/Down for master volume, P to pause everything.

---

## Not here yet

- **Streaming from disk.** Every clip is decoded whole. Five minutes of stereo at 48 kHz is 110 MB as f32. A
  stream can carry long music, but the decoding thread that feeds it is the caller's.
- **3D.** No listener, no distance attenuation, no spatial pan. A game can compute pan and volume from positions
  and set them per sound.
- **Effects and sends.** No filters, no reverb, no bus-to-bus routing beyond a single gain per bus.
- **Linux.** `AudioDevice::Create` is where a backend would be picked, and Linux has none, so `RNDR_AUDIO` is off
  there; the mixer does not care.
- **A lost output on Android, checked.** The reopening is written as Windows' is but has not been through a
  disconnection on a device yet.
