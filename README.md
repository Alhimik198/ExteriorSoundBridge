# Exterior Sound Bridge

An SKSE plugin for Skyrim SE 1.5.97 and AE: indoors you hear the real sounds of the street, and at a door in the street you hear the room behind it. Nothing is faked. This is a **probe** build: it keeps the space behind the door alive, muffles its sounds the way a wall would, and writes down what that space is making.

На русском: [README.ru.md](README.ru.md).

**Play on a test save only.** The street loader reaches into cells, AI and physics.

## Trying it
1. Turn the ExteriorSoundBridge mod on in MO2.
2. Walk from the street into a house (the Bannered Mare, say), stand there a minute or two, walk out.
3. Load a save inside a house, stand there, walk out.
4. Stand in the street by the Bannered Mare's door a minute or two with no menu open, go in, come out.
5. The log: `Documents\My Games\Skyrim Special Edition\SKSE\ExteriorSoundBridge.log`. The run before it lies beside it, `ExteriorSoundBridge.prev.log`.

## The menu
Needs SKSE Menu Framework or Elerium Menu Framework, section **Exterior Sound Bridge**:
- **Sound**: whether what is behind the door is heard at all, the volume of the street, of the room and by kind, the muffling, the room's echo by kind, and the language. Heard at once, saved once a slider is let go.
- **State**: the mode, what is behind the door, NPCs, lines, weather, the last sounds from there.

The menu's settings live in `SKSE\Plugins\ExteriorSoundBridge.user.ini` and are read over the main INI. In MO2 the new file turns up in `overwrite`. The button "Back to the values in the INI" undoes the changes. Without a framework the same keys work from `ExteriorSoundBridge.ini`; an INI left over from an older version has none of the newer keys, so their defaults are used.

## Language
English, and Russian with `sLanguage=Russian` in `[General]` or the radio button at the foot of the Sound page. The log is always English.

## Settings worth knowing
- `sMuffleCurve` in `[Sound]`: how the muffling falls as you walk away from the door, as points of `distance:part`, the part a multiplier of `fMuffleHz`. Empty is the same muffling everywhere. `0:1.0, 1500:0.7, 4000:0.45` lets less and less through the deeper into the house you go. Put it in `ExteriorSoundBridge.user.ini`: a new build overwrites the main INI, and the menu keeps what is in the user's file.
- `fReverbSteps`, `fReverbSpeech`, `fReverbWork`, `fReverbAmbience`: the room's echo on each kind apart, in the menu too.
- `fOwnerRadius`, `fRoomHalf`, `fTalkDistance`, `fFooting`: distances that were nailed into the code before 0.4.0.
- `fStreetReach` in `[Sound]`: how far into the room the street carries when `sLoudnessCurve` is empty. Full at the door, straight down to nothing at this distance; a sound whose own model reaches further keeps its own. The default is half the street the plugin loads.
- `fDoorNear`, `fDoorFar`, `fDoorFarPart` in `[Sound]`: the way in, from the doorway to the player. The street's loudness is two things multiplied -- how much of the street reaches the doorway, and how much of the doorway reaches you. Full until `fDoorNear`, down to `fDoorFarPart` at `fDoorFar` and no lower, so the street never leaves a large room.
- `sLoudnessCurve` in `[Sound]`: how loudness falls with distance, in the same `distance:part` points. Empty is the plugin's own: full at the door, straight down to nothing at the distance each sound's own model says it carries. Left to X3DAudio, this is an inverse square over the whole three-by-three street, under which nothing of the street can be heard whatever the sliders say.
- `bWeatherInSkyDome` in `[Sound]`, on by default: an interior that shows the real sky plays the weather itself, and ours is never played there, but one that shows a sky dome only was found to play nothing at all -- so ours plays there. Set it to 0 if your build does play its own and you hear it twice.
- `bProbeFilter` in `[Probe]`, off by default: watch what XAudio2 is told about filters. It answered its question in 0.5.2 -- the engine never sets a voice's own filter, and never fails to set the filter of a way out -- so turn it on only to ask again.
- `ExteriorSoundBridge.user.ini` is read over the main INI for **every** key, not only the menu's, and saving from the menu edits that file key by key: your own lines and comments survive both a save and a new build. It patches the function table the game's voices share, so it is a probe and not for a release; set it to 0 if anything goes wrong with sound.

## Reading the log
- `wall` in a `STREET` line: the cutoff the wall was letting that sound through, its part of the room's echo, and the `level` the distance was allowed to leave of it. With `sMuffleCurve` set, it falls as the player walks away from the door. The cutoff is reckoned against the sound's own sample rate, printed at the end of the same line: XAudio2 takes no cutoff above a sixth of it, so `fMuffleHz` above 5333 does nothing to a sound kept at 32 kHz.
- `filter:` how often the engine set a voice's own filter and the filter of a way out, and how many of those calls failed. Nothing of the muffling reaches a sound except through these two calls.
- `mode:` our own loader, or listening only.
- `street: loaded`, `ground found`: the street is up and its physics has started.
- `room: attached`, `room: ready`: the room behind the door is loaded and alive; `not loaded`: the room's and the street's coordinates overlap.
- `REPORT street` or `REPORT room` every 10 seconds: people with 3D, in the high process, who walked; animation events; the sounds of the street and of the room; the cost in ms.
- `street steps and hits A/B`: B footsteps and hits of the street reached the engine, A of them got a sound.
- `beyond their own reach N`: N of the street's sounds were made, but the player is farther away than their own attenuation carries. Fires and streams across town belong here by right.
- `earshot A/B`: B of the street's other sounds were asked about, A were in earshot.
- `speech: lines N`: N lines of street NPCs reached the check of distance. `talks near the player A/B`: B times the game asked how far apart two talkers and the player were, A times the player was within 3000.
- `weather`: the weather and its part, the sky's mode (1 = interior), the loops with their volume. `silent`: a loop isn't playing.
- `STREET`: one sound of the street: its name, place, distance, owner, voice flags.

Animation events above zero with no street sounds mean the NPCs are alive and the engine is dropping the sound.

## Living with other mods
Next to Open World (SeamlessSkyrim), Threshold and No Room Loading our own loader stays off: the plugin only listens to the street those keep. If the game's code at a hook site isn't what it should be, the loader is off as well, and the log says why.

## Building
`build.bat [clean]`. Needs VS 2022 (14.44), vcpkg with spdlog, and CommonLibSSE-NG in `..\donors`. The mod is deployed to two MO2 builds: `ESB_DEPLOY_DIR` (SE 1.5.97) and `ESB_DEPLOY_DIR_AE` (SKYRIM AEGIS, 1.6.1170, the main test build); `none` turns one off. The INI is overwritten every build -- the plugin only reads it, and the menu writes `ExteriorSoundBridge.user.ini` beside it. `tests.bat` builds and runs the tests of the pieces that need no game.

Licensed GPL-3.0-or-later, see LICENSE and THIRD_PARTY_LICENSES.md.
