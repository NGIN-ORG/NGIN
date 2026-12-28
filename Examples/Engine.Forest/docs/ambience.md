# Forest ambience

During interactive play, approach the footbridge and turn toward each bank. The brook grows louder as you descend, and its sound moves across the stereo field when you turn. Press **3** to compare the larger wilderness channel at Kingfisher Bend. **G** stops the wind in the canopy. **N** trades daytime birds for dusk crickets. **M** toggles the entire mix, including during an interactive camera tour.

Run `Engine.Forest --mute` to start silently. In that mode the player leaves the device closed until you unmute. The sound fades out on pause, loss of focus, minimization or a switch to voxels. Editor previews, verification, frame-limited runs, benchmarks, screenshots and image sequences never start an audio worker.

## How it works

The player generates original environmental sounds in 10 ms blocks at 48 kHz. Filtered noise supplies wind and running water. Short, irregular frequency sweeps and pulses make the calls. Each burst stays at its own terrain-relative point until it ends. The mixer uses camera orientation, distance and height for stereo placement and interpolates gains within each block.

Brook samples follow visible scene objects, including their parent transforms. Wilderness water uses the channel and waterline functions shared with terrain generation. The player copies listener values from the rendered frame. The audio thread owns its device and mix state and only reads the immutable route.

Windows uses the [shared WASAPI endpoint](https://learn.microsoft.com/en-us/windows/win32/coreaudio/rendering-a-stream). Linux resolves the system [ALSA PCM interface](https://www.alsa-project.org/alsa-doc/alsa-lib/group___p_c_m.html) at runtime and writes to the default device in nonblocking mode. No audio SDK, samples or service are bundled. Playback remains optional if no endpoint is available. If a device disconnects, restart the player after reconnecting it.

## Verification

Run `ctest --test-dir <forest-build> -R Forest.Ambience --output-on-failure`. The test uses in-memory samples only. It checks stereo reversal at the brook, hidden water, height attenuation, wilderness streams, daylight, dusk, wind, fades and two identical 14-second listener replays on the same build.

For an optional device check, run `ForestAmbienceTests --silent-device`. This opens the default endpoint and submits a single block of silence. Exit code 77 means the device is unavailable. The Linux probe uses a [thread-local diagnostic handler](https://www.alsa-project.org/alsa-doc/alsa-lib/group___error.html) so a missing device does not change logging for other threads.
