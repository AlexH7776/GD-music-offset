# Music Offset (Geode mod)

Shifts Geometry Dash level music by a set number of milliseconds to cancel out Bluetooth headphone delay. You can adjust it from the pause menu.

Targets **Geode 5.10.1** and **GD 2.2081** on Windows.

## Getting the .geode file (built by GitHub Actions)

1. Create a new GitHub repo, for example `music-offset`.
2. Upload everything in this folder, including the hidden `.github` folder. Dragging the whole folder into GitHub's "upload files" page works.
3. Open the repo's **Actions** tab and wait for "Build Geode Mod" to finish (about 5 minutes).
4. Open **Releases** and download `alexh7776.music-offset.geode`. It's the file itself, not a zip.
   The newest build is always at `https://github.com/<you>/<repo>/releases/latest`.
5. Put it in your GD mods folder and restart GD:
   `...\steamapps\common\Geometry Dash\geode\mods`

Every push to the default branch builds a new release.

## Using it

Pause in a level and press the green **ms** button. Use the step buttons or type a value.
**Positive values make the music play earlier**, which fixes Bluetooth lag. Start around 150 ms and adjust.

## How it works

- Hooks `FMODAudioEngine::setMusicTimeMS` and `loadAndPlayMusic`. While you're in a level (or in the editor, if that setting is on), it adds your offset to every seek of the level song.
- Hooks `PlayLayer::startMusic` as a fallback. If GD starts the song without a seek the mod can catch, the mod moves the song forward itself.
- Changing the value while paused moves the song by the difference right away.
- If GD asks for a position the song is already at (with the offset), the mod skips the seek, so it can't cause stutter.
