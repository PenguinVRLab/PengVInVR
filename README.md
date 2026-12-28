# PengVInVR by PenguinVR (early test version)

**JOIN THE NEW DISCORD!** We are eager to expand the community and get testers and feedback!
https://discord.gg/qZQw6GRY8j

A mod for PengVIn, made by PenguinVR (No relation), that puts the game in a VR headset: the world around you in first person, your hands on the character's arms, aiming with the
controller, punches, and reloading by hand. PengVIn itself is not changed.

**This is an early test version.** Expect rough edges, and keep a copy of your saves. For the single-player game only: do not go online with it.

## What it is, and what it is not

- **It is a mod: one library, `libpengvin_vr.so`,** which PengVIn loads through its own mod interface, with a list of its settings, a pair of glove models and a
  small start script beside it. It is not the game, not a port of it and not a copy of PengVIn, and it does nothing by itself.
- **It is not a changed copy of PengVIn, and it will stay a mod.** You keep the PengVIn you have, and update it the usual way: there is no second
  PengVIn to install or to wait for. The mod only uses what PengVIn offers every mod, so it goes along with PengVIn's updates instead of having to be
  rebuilt on top of each one.
- **It has nothing of the game in it:** no code, models, textures, sounds, text or other assets. The gloves and the training magazine are our own. The
  character's hands you see are the ones the game itself is drawing on your computer. What the mod knows of the game is where to look while it runs: addresses,
  function numbers and checksums.
- **It defeats no protection.** Nothing in it decrypts, unlocks or gets around copy protection, a licence check, an account check or anti-cheat, and it does not
  change the game's files. It works only on the game that is already running: the camera, the hands, the guns and the controls.
- **All of it is free.** There is no paid part, no paid add-on, and nothing kept back for supporters. The whole source is here, under the GPL.
- **It is only for your own, legally obtained copy of the game.** We do not supply the game, say where to get it, or help with copies that are not
  yours. Please do not ask for that here.

## What you need

- We tested with PengVIn 0.3.2; newer versions should work as long as they run that same game version. With any other game version, head look, aiming,
  punches and reloading by hand turn themselves off.
- Linux with an AMD graphics card (Vulkan 1.3). Tested on a Steam Machine and a Steam Deck, see [Tested hardware](#tested-hardware). NVIDIA has not been tried.
- A headset or AR glasses. For now RayNeo glasses only, see [AR glasses](#ar-glasses).
- A headset has to work with [WiVRn](https://github.com/WiVRn/WiVRn), such as a Quest 3: the app on the headset, and the flatpak `io.github.wivrn.wivrn` on
  the computer, both the same version. Pair the headset in WiVRn's own app once, before the first game. SteamVR through the system's OpenXR may work and has not been tried.

## Install

1. Get `PengVInVR-0.4.0.tar.xz` from this page's Releases, and unpack it into PengVIn's mods folder, so that there is a folder `~/.local/share/PengVIn/mods/pengvin-vr`. If you chose another mods folder in the launcher, use that one.
2. PengVIn Launcher, Mods: switch on **PengVInVR**. Its options appear there once the game has been started with it.
3. Start the game, and open Pause, Settings, PengVIn, Mods. Set **Headset** to *Headset (WiVRn)*: from then on the mod starts WiVRn by itself, for as long as the game runs. With AR glasses, leave it on *Automatic*.
4. Put the headset on and connect in the WiVRn app. The game is on a large screen in front of you.

For first-person VR switch these on as well, on the same page:

- **Head look** and **World projection**
- **Play with VR controllers**
- **Reload by hand**, if you want to. **Training mode** shows you how: a drawn pouch with magazines on your belt and, with Reload by hand on *Full*, words for the next step.

Then go to first person in the game. To take it off again, switch the mod off in the launcher, or delete the folder `pengvin-vr`.
To update, close the game and put the new folder in place of the old one; your settings are kept elsewhere.

**If it runs slowly:** the game draws as many pixels as your television has. In Pause, Settings, PengVIn set **Output resolution** to 2560x1440 or 1920x1080; a headset
shows no more than that anyway.

## AR glasses

The mod shows the game in AR glasses through PenguinLens, our bundled library that brings AR glasses support to our OpenXR games and emulators. PenguinLens currently
supports RayNeo glasses only, with plans to expand to every major manufacturer. Today it finds glasses by the USB ID of the RayNeo Air 3s (`1bbb:af50`), and it has been
tested with those on a Steam Deck. At least 11 other RayNeo models share that USB ID, among them the Air 2, Air 2s, Air 3, Air 3s Pro and Air 4.
They should be found the same way and should work as well, but we cannot say without testing them. PenguinLens is in the download: there is nothing else to install.

**What you see.** A large flat screen in front of you. Glasses show a much smaller part of your view than a headset does, so the picture is shrunk to fit them, and you see
all of it. That is the setting **Shrink the picture to fit AR glasses**, which is on at first. Off: the picture is larger than the glasses show, so its edges are out of
sight, but looking around with Head look feels quicker. The glasses know which way your head
turns, but not where it is: the screen stays put when you look away, and leaning toward it changes nothing.

**Start.**

1. On a Steam Deck, switch to Desktop Mode. Game Mode has not been tried.
2. Plug the glasses into the USB-C port.
3. Start the game and leave **Headset** on *Automatic*. The mod finds the glasses, switches them to 3D and shows the game in them.

You can also plug them in while the game runs. When the game ends, they go back to 2D. SteamOS needed no extra setup. Other Linux systems have not been tried: there you
may first have to allow your user to use the glasses over USB.

**What you play with.** A gamepad, the Steam Deck's own controls, or a keyboard and mouse. Glasses have no controllers, so the parts made for VR controllers do nothing:
your hands on the character, aiming by hand, punches with your fist, and reloading by hand.

**Head look.** Off at first. On: turning your head turns the game's view in first person, and the picture stays in front of your eyes.
While you aim, the view stops turning with your head, and the picture stays where it was until you stop aiming.
**World projection** adds nothing to it while **Shrink the picture to fit AR glasses** is on.

**Recentre.** Ctrl+F9, or L1, R1 and both stick clicks together on a gamepad. It puts the screen where you are looking. Use it when the screen has drifted to a side.

**Other glasses.** PenguinLens currently supports RayNeo glasses only. PenguinVR intends to add support for all major brands into PenguinLens in due time, but does not
currently have access to anything other than a RayNeo Air 3s. Anyone who wants to fork PenguinLens or otherwise help us add support for other devices is more than welcome to join
[our Discord](https://discord.gg/qZQw6GRY8j) to collaborate with us.

**If the glasses stay dark,** look in the mod's log, `.pengvin/logs/pengvin-vr.log` in the mods folder:

- `the glasses are not plugged in` or `no headset service is running`: the mod does not see them. Check the cable and the port.
- `the headset service does not start`: it sees them, but their driver did not start. `journalctl --user -u 'pengvin-vr-*'` tells more.
- Neither of these: your user may not be allowed to use the glasses over USB. The same `journalctl` command then shows `could not open the glasses over USB`.

## Controls

These are the default VR controls. They work once **Play with VR controllers** is switched on; it is off at first, and the game is then played with a gamepad, a mouse or a keyboard.
A connected gamepad keeps working beside them. The button names are those of a PlayStation pad, then the Xbox name where it differs.

| VR controller                  | Button                          | On foot                                                           |
| ------------------------------ | ------------------------------- | ----------------------------------------------------------------- |
| Right trigger                  | R2 / RT                         | Fire                                                              |
| Left trigger                   | L2 / LT                         | Aim                                                               |
| Right grip                     | R1 / RB                         | Nothing (R1 in menus and vehicles)                                |
| Left grip                      | L1 / LB                         | Weapon wheel while held. With Reload by hand on: grab             |
| Left stick                     | Left stick                      | Walk                                                              |
| Right stick                    | Right stick                     | Turn                                                              |
| Left stick click               | L3                              |                                                                   |
| Right stick, long click        | Weapon wheel toggle             | Wheel opens and stays open; pick with A or another click          |
| Left Menu button               | D-pad toggle                    | Left stick switches between walking and the D-pad                 |
| A, B, X, Y                     | Cross, Circle, Square, Triangle |                                                                   |
| A + B                          | Start                           | Pause                                                             |
| X + Y                          | Select                          |                                                                   |
| Both grips + both stick clicks | L1+R1+L3+R3                     | Recentre (also Ctrl+F9)                                           |

- **Aiming.** With *Aim with your hand* and head look on, raising the gun aims too.
- **D-pad.** Press the left controller's Menu button: a strong buzz, and the left stick is the D-pad. Press again: a weak buzz, and it walks again. Words in the headset tell you when the D-pad is on. On Valve Index controllers, press the left trackpad.
- **Weapon wheel.** Hold the right stick's click for a quarter of a second. Point at a weapon with the right stick, then press **A** to take it. You can let go of the stick first. A short click does nothing.
- **Grab.** With Reload by hand on, the left grip grabs: a magazine at the pouch, the slide over the gun, and anywhere else whatever is there to pick up (a short L1). With Reload by hand on *Full*, A opens the gun (X with the gun in your left hand).
- R3, which looks behind, is not on the VR controllers. A gamepad beside them still has it.

**Settings that change the controls:**

- **Weapon wheel on the right stick** (on at first). Off: the left grip is L1 and opens the wheel, also with Reload by hand, and the right stick's click does nothing.
- **Gun hand** (right at first). Left swaps the triggers and the grips; the sticks and buttons stay where they are.
- **Magazine pouch** (Side hip at first; Front of the belt; Both). Where on your belt you reach for ammunition with Reload by hand.
- **Punches** (the game's own punch, at first): with empty hands, on foot in first person, close a fist, which is grip and trigger together, and hit somebody.

**Reloading by hand.** It takes some getting used to, which is what **Training mode** is for: leave it on, and it draws the pouch and magazines on your belt and, with Reload by hand on *Full*, tells you each next step. The reload follows your gun-hand controller, not the gun you see. Squeeze the other hand's grip at the pouch on your belt to take a magazine, then bring it up to just under your gun hand. With **Pull the slide** on, an empty gun needs one more step: put your other hand just over the top of your gun hand, squeeze, pull straight back until it clicks, and let go. If the drawn gun and your hand don't line up, go by your hand. The drawn pouch and magazines are placeholders: the plan is for a later version to let you grab and handle the game's own models.

**Picking things up.** Reach out in front of you, and bend over for what is on the ground; the pouch stays at your belt when you do. A squeeze at the pouch takes a magazine, a squeeze away from the pouch and the gun picks up.

## Tested hardware

These are the two setups we play on, with our settings and the frame rate we measured in the game. Both run SteamOS and PengVIn 0.3.2, without frame generation.

|                     | Steam Machine                                             | Steam Deck                                   |
| ------------------- | --------------------------------------------------------- | -------------------------------------------- |
| Shown on            | Quest 3, through WiVRn                                    | RayNeo Air 3s, through PenguinLens           |
| **Frame rate**      | **About 30 fps, mostly 20 to 40**                         | **About 15 fps, mostly 14 to 16**            |
| Output resolution   | 3840x2160, drawn at 2560x1440                             | 1024x640                                     |
| Upscaler            | The game's own, Quality                                   | FSR 4 (INT8), Ultra Performance              |
| Console             | Series X                                                  | Series S                                     |
| Graphics            | Series S preset with our own changes, mostly medium       | Texture detail 25%                           |
| Distance and grass  | 100% and 80%                                              | 25% and 25%                                  |
| Ray tracing         | On, low                                                   | Load ray tracing off                         |
| Fast shaders        | Auto                                                      | On                                           |

On the Steam Machine a lower **Output resolution** should run faster: a headset shows no more than 2560x1440 anyway. We have not measured that yet.

## Known problems

- The frame rate: 20 to 40 pictures a second on a Steam Machine with the output at 3840x2160. See above.
- The first-person view is one picture for both eyes: the world is around you, without depth.
- Floating wrist watch a known issue
- With Reload by hand on, revolvers and shotguns still reload by themselves when empty. On *Easy*, every gun does.
- With bare hands instead of controllers only a pinch works, as the trigger. A Quest may change over to bare hands by itself; that can be turned off in its settings.
- **Black edges when you turn your head fast.** By the way: a wider field of view (*My own field of view*) can, technically, lessen them.
- AR glasses (RayNeo Air 3s) run at about 15 pictures a second on a Steam Deck, and with head look the view is slow to follow your head. See [AR glasses](#ar-glasses).
- Every picture takes a detour through main memory on its way to the headset: PengVIn gives a mod the picture as a copy, and the mod sends it back to the graphics card.
  That costs time on every picture, more with a larger **Output resolution**, and a faster graphics card will probably not help much. We are working on keeping the picture
  on the graphics card.

## When something is wrong

Ctrl+F8 saves pictures of a frame and Ctrl+F10 steps through camera tests: both are for finding faults. Press Ctrl+F10 until the view is as it was.

The mod's log is `.pengvin/logs/pengvin-vr.log` in the mods folder. What WiVRn said is in `journalctl --user -u 'pengvin-vr-*'`. Read a log before you share it: it may
hold the name of your headset and folders on your computer.

## Build

`make` builds the mod into `build/pengvin-vr`. It needs a C compiler and the headers of Vulkan and OpenXR: Debian 13's
(`gcc make libvulkan-dev libopenxr-dev`) do, Ubuntu 24.04's OpenXR 1.0.20 is too old. `make glasses` adds the glasses' driver; it needs podman and
the network.

## Licence and thanks

Copyright 2026, Patrick Carey. PengVInVR is free software under the GNU General Public License, version 3 or later: see `LICENSE`. There is no warranty.

- **PengVIn** (GPL-3.0-or-later): its mod interface `pengvin_mod.h` is used as it is, under its own MIT licence. Aiming uses the places and steps of
  its mouse code (`crates/rico/src/turn.rs`), and giving a gun those of its rush-hour route.
- **KLVS** and **Z-ROX** found the places in the game and the skeleton's layout behind "Your character's hands" for their mod Modmee, as told in PengVIn's **Villain Wear**
  (GPL-3.0-or-later). Which models are children, and where the game's camera is, come from Villain Wear too.
- **rage.tools**' vi-natives, **VISE** and **Kerosene** (both MIT) say what the functions behind punches and guns take.
- PengVInVR had already reached significant engineering milestones (Vulkan frame capture, OpenXR presentation, head-tracked world projection and motion-controller input) before we learned of another project with the same name. To clarify: this is an independently engineered codebase, affiliated with no project other than PenguinVR, and no code or file of theirs is in here.
- **Monado** (Boost) and **PenguinLens** (Boost) drive the glasses, **WiVRn** the headset. The licences of everything else that is built into the glasses' programs
  are in the download, in `glasses/licences`.
- **HandsKit** and **camkit** (MIT) draw the hands and do the camera's sums; the gloves are MIT (`gloves/LICENSE`); **cgltf** by Johannes Kuhlmann (MIT) reads them.

None of them made this mod or answers for it. It is not made, approved or supported by PengVIn, or by the makers or publisher of the game.
