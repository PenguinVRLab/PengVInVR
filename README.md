# PengVInVR by PenguinVR (early test version)

**JOIN THE NEW DISCORD!** We are eager to expand the community and get testers and feedback!
https://discord.gg/qZQw6GRY8j

A mod for PengVIn, made by PenguinVR, that puts the game in a VR headset: the world around you in first person, your hands on the character's arms, aiming with the
controller, punches, and reloading by hand. PengVIn itself is not changed.

**This is an early test version.** Earlier builds of it have been played by one player, on a Steam Machine with a Meta Quest 3, and twice on a Steam Deck with AR glasses.
The VR controls and the magazine pouch as they are in this version have only run in our tests, not in the game. Expect rough edges, and keep a copy of
your saves. For the single-player game only: do not go online with it.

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

- PengVIn with the game's version 1.0.2.1. The mod was made with PengVIn 0.3.2; newer ones have not been tried. With another version of the game the parts
  that change the game stay off, and its log says so.
- Linux with an AMD graphics card (Vulkan 1.3). NVIDIA has not been tried.
- A headset that works with [WiVRn](https://github.com/WiVRn/WiVRn), such as a Quest 3: the app on the headset, and the flatpak `io.github.wivrn.wivrn` on
  the computer, both the same version. Pair the headset in WiVRn's own app once, before the first game. SteamVR through the system's OpenXR may work and has not been tried.

## Install

1. Get `PengVInVR-0.4.0.tar.xz` from this page's Releases, and unpack it into PengVIn's mods folder, so that there is a folder `~/.local/share/PengVIn/mods/pengvin-vr`. If you chose another mods folder in the launcher, use that one.
2. PengVIn Launcher, Mods: switch on **PengVInVR**. Its options appear there once the game has been started with it.
3. Start the game, and open Pause, Settings, PengVIn, Mods. Set **Headset** to *Headset (WiVRn)*: from then on the mod starts WiVRn by itself, for as long as the game runs.
4. Put the headset on and connect in the WiVRn app. The game is on a large screen in front of you.

For first-person VR switch these on as well, on the same page:

- **Head look** and **The world around you, in first person**
- **Play with VR controllers**
- **Reload by hand**, if you want to. **Training mode** shows you how: a drawn pouch with magazines on your belt, and words for the next step.

Then go to first person in the game. To take it off again, switch the mod off in the launcher, or delete the folder `pengvin-vr`.
To update, close the game and put the new folder in place of the old one; your settings are kept elsewhere.

**If it runs slowly:** the game draws as many pixels as your television has. In Pause, Settings, PengVIn set **Output resolution** to 2560x1440 or 1920x1080; a headset
shows no more than that anyway.

## Controls

These are the default VR controls. They work once **Play with VR controllers** is switched on; it is off at first, and the game is then played with a gamepad, a mouse or a keyboard.
A connected gamepad keeps working beside them. The button names are those of a PlayStation pad, then the Xbox name where it differs.

| VR controller | Is | In the game, on foot |
| --- | --- | --- |
| Right trigger | R2 / RT | fire |
| Left trigger | L2 / LT | aim. With *Aim with your hand* and head look on, raising the gun aims too |
| Right grip | R1 / RB | nothing by itself, so that holding the gun never takes cover. In menus and vehicles it is R1 |
| Left grip | L1 / LB | weapon wheel, while held. **With Reload by hand on** it grabs: the magazine at the pouch on your belt, the slide on top of the gun, and away from both whatever is there to pick up (a short L1). In menus it is L1 |
| Left stick | left stick, or the D-pad | walk |
| Right stick | right stick | turn; points at a weapon in the weapon wheel |
| **Right stick, clicked** | **D-pad on, D-pad off** | the left stick is the D-pad until the next click |
| Right stick, click held | L1 / LB | the weapon wheel |
| Left stick, clicked | L3 | |
| A, B, X, Y | cross, circle, square, triangle / A, B, X, Y | With Reload by hand on *Full*, A opens the gun |
| **A and B together** | Options / Menu (Start) | pause |
| **X and Y together** | Create / View (Select) | |
| Menu, on the left controller | Options / Menu (Start) | pause |
| Both grips and both stick clicks | | puts the view in front of you again. So does Ctrl+F9 |

**The D-pad.** Click the right stick once, shortly: a strong buzz, and the left stick is the D-pad. Click again, a weak buzz, and it walks again. Words in the headset say which it is.

**The weapon wheel.** Hold the right stick's click for a quarter of a second. The wheel opens and stays open: point at a weapon with the right stick, then press **A** to take
it. You can let go of the stick first; the wheel keeps pointing where you pointed. Clicking the stick again, or pulling the right trigger, takes it too.

R3, which looks behind, is not on the VR controllers. A gamepad beside them still has it.

**What changes them:**

- **Weapon wheel on the right stick** (on at first). Off: every click of the right stick is the D-pad's, and the left grip is L1 also with Reload by hand, wherever there is nothing to grab.
- **Gun hand** (right at first). Left swaps the triggers and the grips; the sticks and buttons stay where they are.
- **Magazine pouch** (Side hip at first; Front of the belt; Both). Where on your belt you reach for ammunition with Reload by hand.
- **Punches** (the game's own punch, at first): with empty hands, on foot in first person, close a fist, which is grip and trigger together, and hit somebody.

**Reloading by hand:** take a magazine from the pouch on your belt with the grip, at your left hip as it comes, and push it up into the gun.
The pouch stays at your belt when you bend over. **To pick something up, reach in front of you,** and bend over for what is on the ground:
a squeeze at the pouch takes a magazine, a squeeze away from the pouch and the gun picks up. With **Pull the slide**
on, a gun that was empty wants one thing more: put your left hand over the top of it, squeeze, pull back until it clicks, and let go.

## Known problems

- The frame rate: 20 to 40 pictures a second on a Steam Machine with the output at 3840x2160. See above.
- Two of the first ten sessions ended in a crash, and it is not known whether the mod or PengVIn caused them. Save often.
- Most of the game's guns have not been tried with the reload by hand. A gun it does not know keeps the game's own reload.
- The first-person view is one picture for both eyes: the world is around you, without depth.
- A wrist watch or another thing on the character's arm can float beside it.
- With bare hands instead of controllers only a pinch works, as the trigger. A Quest may change over to bare hands by itself; that can be turned off in its settings.
- Missions, cars and cutscenes have hardly been tried. In a car the game is played as with a gamepad.
- **Black edges when you turn your head fast.** In first person the game draws just as wide as your headset sees, with nothing to spare at the sides. Turn faster than
  the game draws its next picture and you see black there; the lower the frame rate, the more of it. The cure is to draw wider than you can see: at 120 degrees
  about 6 would be spare on each side, enough at 30 pictures a second for turns of up to roughly 180 degrees a second. It costs sharpness, about a fifth, and
  perhaps some speed. This version does not do it, and *My own field of view* ends at 110 degrees, too little to help.
- AR glasses (RayNeo Air 3s, through PenguinLens, whose driver is in the download) have been tried in two plays on a Steam Deck, at about 15 pictures a second. The picture is shrunk to fit what they
  show, and with head look the view is slow to follow your head. *Shrink the picture to fit AR glasses* turns that off: looking around feels quicker, and the edges of the picture are out of sight.

## When something is wrong

Ctrl+F8 saves pictures of a frame and Ctrl+F10 steps through camera tests: both are for finding faults. Press Ctrl+F10 until the view is as it was.

The mod's log is `.pengvin/logs/pengvin-vr.log` in the mods folder. What WiVRn said is in `journalctl --user -u 'pengvin-vr-*'`. Read a log before you share it: it may
hold the name of your headset and folders on your computer.

## Build

`make` builds the mod into `build/pengvin-vr`. It needs a C compiler and the headers of Vulkan and OpenXR: Debian 13's
(`gcc make libvulkan-dev libopenxr-dev`) do, Ubuntu 24.04's OpenXR 1.0.20 is too old. `make glasses` adds the glasses' driver; it needs podman and
the network. The tests and the design notes are not part of this version.

## Licence and thanks

Copyright 2026, Patrick Carey. PengVInVR is free software under the GNU General Public License, version 3 or later: see `LICENSE`. There is no warranty.

- **PengVIn** (GPL-3.0-or-later): its mod interface `pengvin_mod.h` is used as it is, under its own MIT licence. Aiming uses the places and steps of
  its mouse code (`crates/rico/src/turn.rs`), and giving a gun those of its rush-hour route.
- **KLVS** and **Z-ROX** found the places in the game and the skeleton's layout behind "Your character's hands" for their mod Modmee, as told in PengVIn's **Villain Wear**
  (GPL-3.0-or-later). Which models are children is from the same place.
- **rage.tools**' vi-natives, **VISE** and **Kerosene** (both MIT) say what the functions behind punches and guns take.
- Another project is also called PengVInVR (`rad:z3nwqcWHhXVBbzqwudq2hJQ27RD6U`). The two are separate; no code or file of theirs is in here.
- **Monado** (Boost) and **PenguinLens** (Boost) drive the glasses, **WiVRn** the headset.
- **HandsKit** and **camkit** (MIT) draw the hands and do the camera's sums; the gloves are MIT (`gloves/LICENSE`); **cgltf** by Johannes Kuhlmann (MIT) reads them.

None of them made this mod or answers for it. It is not made, approved or supported by PengVIn, or by the makers or publisher of the game.
