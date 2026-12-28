# RecompDS

TwinNative and TwinRemaster in one app. It turns Nintendo DS games you own into native ARM64 code on the handheld itself, and plays them on two
screens: with a remastered picture (sun shadows, contact shading, rounder models, painted textures and 3D that fills a wide display), or as the DS
drew them, up to 8 times as fine. Made for the AYN Thor; works on other ARM64 devices with Android 11 or later (one display shows both screens).

Add a `.nds` file, tap it, play. The first start compiles the game. No PC, no game list, and no keys, BIOS or firmware files are needed.

**Status: early.** The two parts it is made of have been played on an AYN Thor. The combined app has so far been tested on a PC only.

## Get the APK

- **Windows:** install Android Studio and open it once. Then right-click `build-apk.ps1` and choose Run with PowerShell. It writes `RecompDS.apk` here.
- **GitHub:** put the contents of this folder in a repository. Actions builds the app; open the repository's Releases page on the handheld and
  tap `RecompDS.apk`. Later builds install over it and keep the saves.
- **By hand:** open the `android` folder in Android Studio and run it. Studio offers to install NDK 28.2.

## Coming from TwinNative or TwinRemaster

RecompDS installs beside both and has its own games and saves. Nothing in the other two apps is changed.

- **From TwinNative:** Settings > Data > Back up there, then add the games here and choose Settings > Data > Restore a backup. Saves, save states, cheats and
  settings come along. If TwinNative keeps its games in a folder of your own, you can also choose that same folder here: then both apps use the same saves,
  so don't have a game open in both.
- **From TwinRemaster:** hold a game there, *Create remastered file*, and add the `.twinhd` here. The game, its save, its textures and its picture settings are in it.

## How it differs from Peanuts Native

Switch games are 64-bit ARM code, so Peanuts can patch them and run most instructions as they are. DS games are
32-bit ARM code for two processors, and need every instruction translated:

1. `aot/rom.c` unpacks the two programs and all overlays from the ROM.
2. `aot/discover.c` finds the code by following calls, branches, jump tables and pointers.
3. `aot/a64.c` translates it straight to ARM64 machine code. There is no C compiler step, so it takes seconds.
4. `aot/pack.c` stores the result and loads it as executable memory.
5. `runtime/` is the DS: memory, 2D and 3D graphics, sound, timers, cartridge, saves, and the BIOS calls.

Code the search misses, or that a game changes or decrypts while it runs, is interpreted, so the game carries on.
Missed addresses are remembered and compiled at the next start.

## The library

The app opens with a short animation, which a touch or any button skips; **Settings > General > Opening animation** turns it off. **Opening sound** and **Tap sound** next to it take a sound file of your own.

Cards show box art, the last thing that was on a game's screen, or a picture you choose. Box art comes from [GameTDB](https://www.gametdb.com), asked for once a game by
the four-letter code in its header; nothing else is sent, and with another choice under **Settings > General > Game cards show** the app never goes online. The games played last are in a row on top; all of them below it can be searched, sorted
(A–Z, recent, most played), marked as favourites and renamed. **Settings > Data** adds a whole folder of games and makes a backup of all saves,
states, cheats and settings. X (or a long press) on a game opens its options: its own settings, cheats, cover, and save files
(`.sav`, as other DS emulators use). A copy of the save is kept at each start when it changed (the last 15), under Earlier saves.

A launcher for games can start one with `dev.recompds/.LibraryActivity`, the action `android.intent.action.VIEW` and the ROM's `content://` address.

### Where games are kept

Inside the app, or with **Settings > Data > Where games are kept** in a folder of your choice, on the device or an SD card. Each game has a folder there: `game.nds` (the copy),
`game.twp` (the compiled code), `game.sav`, `states`, `saves` (earlier ones), cheats and settings. Choosing one moves everything over; nothing is deleted before all of it is copied.
Android asks for "All files access" for this. Compiled code in such a folder is checked before it runs, and compiled again if anything else changed it.

## Playing

Back opens the menu: resume, save state, load state, Remaster on or off, settings, screenshot, quit. Settings changed there are for the game being played; the library's own Settings are
what every game starts from. Fast forward, swapping the screens and closing the lid are on buttons (Settings > Controls), and cheats are under a game's options in the library.

The D-pad or left stick moves through the menus, A chooses and B goes back.


Buttons as labelled, the bottom screen by touch, the left stick as the D-pad. All of them can be changed, for all games or one. Back opens the menu.

| Button | Does |
| --- | --- |
| R2 | fast forward, 2x to 6x or without a limit |
| L2 | rewind, up to 2 minutes (off until you turn it on) |
| R3 | swap the screens |
| L3 | blow into the microphone |
| any you like | quick save and load, close the lid, screenshot |

**Save states** (8 slots, one quick, one kept on leaving if you want) hold the whole console, including the game's save. They are tied to this
version of RecompDS, so the game's own save is the one to rely on. **Cheats** are Action Replay codes. The program of a game is compiled beforehand, so codes that
rewrite it, not its data, may do nothing.

**Graphics**: the screens can be enlarged at 4:3, by whole pixels or to fill the display; moved up or down on each display; and with one display laid out side by side,
one large, one above the other, or one at a time. Filters: sharp, smooth, LCD grid, scanlines, and the DS's paler colours.

**Console** is what games see of its owner: name, message, language, birthday, colour, and a clock that can run ahead or behind.

## Picture

TwinNative draws the picture, with everything under **Settings > Graphics**. **Remaster** is a switch on top of that, for all games or one: in **Settings > Remaster**, and in the
game's menu (or on a button of your choice), where it changes over at once for that game. Frame rate, screen shaders, filters and quick pictures work the same with it on or off.

### Remaster

**Settings > Remaster**, also in the menu while a game stands behind it:

- **Remaster**: on or off.
- **Detail**: normal (the display's own resolution), high or highest. With "Lower it when needed" on, the resolution eases off in small steps while the graphics chip can't
  keep up. A larger one is tried again and again, and kept if the pictures still come in time; what held is remembered for the game. "Show speed: Everything" says which size it is
  and why it isn't larger ("170% failed: 6 late", for instance).
- **Textures**: original, smooth or painted. They are enlarged by the graphics chip in the frame that first shows them, and kept as PNG.
- **Round off text and sprites.**
- **Sun shadows**, **contact shading**, **rounder models**, and **widescreen**, a switch each. For wide screen on the large display in a game with its 3D on the
  bottom screen, such as Animal Crossing, swap the screens.
- **Load range** (Normal, Far, Farthest): how far out a game's trees, houses and people are there. One setting for all games and for every way of leaving things out that is known; each game may have its own. It is held back by itself where a game would get slower.
- **HUD at the screen's edges**, for widescreen: counters, timers and the like near the corners of the DS's upper screen go out to the display's own. What is in the middle, wide or
  part of the scene stays, and so does the lower screen, which is touched.

Hold a game in the library, then *Create remastered file*, for one `.twinhd` with the game, the textures made so far, the picture settings and the save. It holds the
game itself: keep it to yourself.

**Your own textures:** a `.twinhd` is a `.zip`. Take `textures/<name>-painted.png` (or `-smooth`), edit it, and put it back as `textures/<name>.png`, without the ending, at
1, 2, 4 or 8 times the original's size. Then add the file again. Keep `game.nds` first in the zip.

What to expect: the sun's direction is a guess for games without a profile, and their own blob shadows stay. The sky, a camera's cut and whether a place is indoors (a roof, or walls all round, even when the room is cut open towards you) are told from the scene itself, in any game; indoors there is no sun. What stands still keeps its shadow while the game leaves it out off screen; the shadow of something the game sends for the first time comes in softly. At the sides is what the game really has there: more of its 3D, and of the maps
its 2D layers are windows on (levels, skies, patterns), as the DS would show them if it were wider. A window that wipes one scene over another, or a circle that closes, goes on at the sides as it does on the screen. Where a game itself checks whether a sprite or an enemy is off screen, the compiler finds that check and widens it (`aot/widen.c`). When a game asks the DS whether a model is in view, the answer is that of the wide
picture, so models are there up to the edge. A game that works that out by itself does so with how wide its camera sees; that number is found when the game makes its projection from it, and widened for all but the projection (`runtime/aspect.c`). One that takes the screen's four corners back to its ground and draws what stands on the squares between them is handed corners further out (`aot/widen.c`). One that keeps no such number may still leave some out. A logo, a dialogue or a menu page is told from what goes on, and not
repeated. Where there is nothing to show at the sides, as in a video, they are plain: the picture's own colours at its edge where they are even, else black. The picture is never stretched. Games that show 3D on both screens in turn get no frames in between. Where the graphics chip has no OpenGL ES 3, 3D is drawn as the DS does.

### With Remaster off

**Settings > Graphics**:

- **3D resolution**, 1x to 8x. The 3D scene is drawn again from the game's own models, not stretched. 2D graphics (text, menus, sprites) stay at the DS's resolution.
- **Frame rate.** A DS game counts frames, so running it at more of them would speed it up. "Smooth" keeps its speed and draws moments between two
  of its 3D frames instead, up to 60 or 120 a second. The picture is then later by one of the game's 3D frames (about 1/30 s in a 30 fps game).
  With Remaster on, menus, maps and sprites that move beside or before such 3D are drawn on their way as well.
  With Remaster on, pictures go out at even intervals, and when 120 can't be made in time it draws 60 instead, which looks smoother than an uneven number between; it tries 120 again later.
- **Lower it when needed** takes a smaller resolution while a scene would not run smoothly at the chosen one. Above 6x more is drawn than the Thor's screens can
  show; it still makes edges cleaner.
- **Textures**: the pictures on 3D shapes (ground, trees, walls) as they are, smooth, or smooth with crisp outlines. Needs the graphics chip and shows from 2x on.
- **Soften 2D graphics** rounds off their stairs (Scale2x).
- **Screen shader**: LCD panel, CRT television, glow, vivid, sharpen, old handheld, or your own shader, at 25 to 100% strength, on both screens or one. It covers
  2D and 3D alike, at the display's own resolution, and takes the filter's place. Needs the graphics chip.

- 3D is drawn by the graphics chip (OpenGL ES 3 with shader framebuffer fetch, which Adreno chips have) or the processor. The chip's version (`runtime/hires_gl.c`) follows the
  processor's arithmetic: over random scenes with everything a DS polygon can be, about 0.03% of pixels differ. Without such a chip, or if anything goes wrong, the processor draws.

### How it works

`runtime/hires.c` notes what each frame is made of: the polygons as the game sent them, their matrices, and the 2D layers of each pixel. It decides which moment is drawn, and between two
of the game's scenes it moves corners and matrices along. Then either `hires_gl.c` draws that as the DS would, or `hd_mesh.c` rebuilds the scene in front of the camera, `hd_scene.c` follows
the camera and decides about the sun, and `hd_gl.c` draws it. Both end in the same last pass: shader, filter, and the display's own buffer.

This runs beside the machine (`runtime/hires.c`) and changes nothing in it, so it cannot affect a game's logic or saves. Fast forward runs as many frames in each sixtieth of a second as the device can hold evenly, up to the chosen speed, and draws only the last of them. Its sound is
shortened without changing the pitch.

Drawn as the DS does, games that show 3D on both
screens at once keep the DS's picture.

### Your own shader

**Settings > Data > Choose your own shader** takes a text file with one GLSL ES 3 function, then pick it under Screen shader. Either

```glsl
vec3 effect(vec2 uv) {              // uv: 0 to 1 across the screen
    return at(uv).rgb * (0.9 + 0.1 * sin(uv.y * from.y * 6.283));
}
```

with `at(uv)` for the picture, `from` for its size in pixels, `to` for the display's and `time` in seconds; or a Shadertoy-style `mainImage` that reads only
`iChannel0`. RetroArch's shaders (.slang, .glslp) are a different format and do not load. What is wrong with a shader shows under "Show speed: Everything", and the game goes on without it.

## On the AYN Thor

- The bottom screen goes only to the handheld's own second display, never to a TV or a screen recording.
- A round of the machine begins where games read the buttons and the touch screen (line 192, when the DS has shown a picture) and ends when the next picture is
  complete, so a press shows in the first picture it can change.
- The machine goes with the display's refresh: a DS makes 59.83 pictures a second, a display 60, and by itself the wait for the next refresh would go up and down
  every six seconds. Games then run 0.3% fast, which the sound and the game's clock make up for. Without a steady 60 (or 120) Hz it keeps the DS's own pace.
- Pictures go straight to each display, and a newer one replaces one still waiting (`direct.h`). In Android's usual queue every picture is shown in turn, and on the lower
  display, which refreshes no faster than the DS draws, what once waits keeps waiting. **Quick pictures** in the graphics settings turns this off. "Show speed: Everything" shows
  how old the buttons are when each display takes the picture made from them.
- Android can keep a game on the small cores when it is not the top app. A busy game moves itself to the large ones, and Android 13's
  performance hints ask for higher clocks when frames take long.
- Closing the lid puts Android to sleep, which pauses the game and writes its save, as on a DS.
- After a crash the app offers the log, which names the block of game code it happened in. Every 10 seconds the log also notes
  speed and late frames. The log of the run before is kept.

## Known gaps

- At 1x, and with the processor chosen, 3D is drawn by the CPU. High resolutions then cost battery and may be too much for busy scenes.
- No Wi-Fi or local multiplayer, no DSi-only games, and the microphone only knows blowing.
- Textures are filtered, not repainted by AI. 2D art keeps its pixels, or is rounded off, not redrawn.
- No RetroAchievements, RetroArch shader presets, on-screen buttons, or import of cheat databases.
- Timing is approximate (one cycle an instruction).
- Copy-protection checks in retail games are untested.

## Tests

`make test` on Linux, with clang, lld, llvm, zlib, Mesa's EGL and OpenGL ES, and Pillow: random code compiled against interpreted, every generated instruction
against LLVM's assembler, overlays, save chips, save states and rewind, cheat codes, the enlarged picture against the DS's, the graphics chip's against the processor's (Mesa's software one will do), the remastered picture against the DS's, its camera and sun, and its frames in between, damaged files, and a homebrew program on the whole machine. `build/play` (`make build/play`) plays a game of yours from a script and looks for flicker, sudden changes of the light, and where the time goes. On a PC the ARM64 code
runs in a simulator (`tests/a64sim.c`); on an ARM64 machine it runs directly.

## Credits

The tap in the opening animation is "Bubble Pop 06" by Universfield.

`runtime/` and `tests/rom/` come from [dsnative](https://github.com/owenqyzhang/dsnative) (MIT, see LICENSE.dsnative) with changes:
the entry points for compiled code, longer overlay checks, and save chip detection. `rom.c` and `discover.c` follow its Python tools.
The rest is MIT too, from TwinNative and TwinRemaster. No code or artwork from [Peanuts Native](https://github.com/igawa6/peanuts-native) (GPL-3.0) or
[WatermelonDS](https://github.com/SapphireRhodonite/WatermelonDS) (GPL-3.0) is used: how the Thor treats displays and cores was learned from the first one's notes, and the second one's
settings and library were the model for the ones here. Not affiliated with Nintendo; bring your own dumps.
