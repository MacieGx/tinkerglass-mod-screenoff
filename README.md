# Screen off

A [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) mod for goggles that lie on the bench for
hours: when DJI's screensaver starts (30 s without a press), the display goes off instead. Any button
brings it back.

**Alpha.** Tried on one Goggles N3 (`zv300`, firmware 01.00.0900, 2026-12-18): the display goes dark with
the screensaver and a button brings it back. Not checked there: every button, hours in the dark, and that
it stays lit with a video or an aircraft. It also builds for the Goggles 3 (`zv902`, 01.00.1600), where it
has never run.
After an install the mod only *logs* what it would do, until you turn on **Switch the display off**.

| Setting | Default | |
|---|---|---|
| `enabled` (Switch the display off) | off | off: only log lines, nothing is sent to the display |
| `limit` (Light up again after) | 0 s | a safety net for tests: the display comes back by itself after this time; 0: never |

Both work at once, without a restart of the UI.

## How it works

**When.** The mod has no idle timer. It follows DJI's idle manager, which does not count while there is a
video, an aircraft, a playback, an upgrade or analog, and goes dark in its SCREENSAVER state only.

**How dark.** It calls the switch DJI's own UI uses when the goggles are taken off and put on
(`DeviceDisplay::BackLightControl`, 2 = off, 3 = on). `dji_glasses` then does the work in its own process
and SELinux domain. Nothing is stored: no property, setting, file or calibration.

**Back.** The mod interposes DJI's state change, so the light is asked for inside the same call that
handles the press. A look twice a second does the same should the hook not be called. "On" is sent
twice. What brings it back:

| | |
|---|---|
| a button, the touchpad | DJI leaves the screensaver |
| video, aircraft, analog, playback | DJI's manager becomes busy; an aircraft is also asked for directly |
| an app's picture or window (PC Display, the console) | within half a second; that screensaver then stays lit, also when the app closes |
| goggles taken off and put on | DJI's own off and on, sent after ours |
| DJI's sleep countdown, suspend, anything unknown | lit: only SCREENSAVER is dark |
| the setting turned off, the time limit | within a second |
| a new `dji_glasses` after a crash | the mod sends "on" once, 5 s after the first frame, if `enabled` is on |

**The first press is not held back by this mod.** DJI counts a press before it hands it on, and hands it
to the screensaver's dialog, which has the focus. Swallowing it here would also swallow the wake-up.
Whether that press does nothing else on the N3 is one of the things to check.

If a symbol is missing, the mod names it in the log and does nothing.

### Why not another way

| Way | Display | Why (not) |
|---|---|---|
| **DJI's backlight switch** | light off, panel still driven | DJI's own path in both directions, nothing stored. Goggles 3: brightness register 0 |
| `duss_hal_display_panel_set_sleep` | panel asleep, video output off | saves more, but nobody in DJI's UI library uses it, and waking has to rebuild the output |
| `duss_hal_display_panel_set_power` | panel supplies off | the most, but waking initialises the panel anew; a failure leaves it dark |
| brightness level 0 | darkest level | DJI's setting is saved |
| a black picture | Goggles 3 (micro-OLED): its pixels are dark. N3 (LCD): the backlight burns on | next to nothing on the N3 |
| telling DJI the goggles are off the head | light off | also starts DJI's suspend timer (3 min), which would end a test |

On an LCD the backlight is most of what the display draws, so this is the larger part of the possible
saving. How much that is in watts has not been measured. Radio, processor and fan run on.

## What is known

| | Goggles 3 | Goggles N3 |
|---|---|---|
| idle manager: object, state, states 0 / 1 / 3 | seen on hardware | seen on hardware (the analog mod's port) |
| its state change can be interposed | read in the library | not known; polling covers it |
| the switch's name, 2 = off, 3 = on | seen in DJI's log, register 0 and back | the same: works on hardware, and DJI's own code passes the same values |
| a new `dji_glasses` starts lit by itself | seen in DJI's log for several starts, not for all | not known |
| the first press goes to the screensaver only | read in the library | not known |
| this mod | host tests only | display off and a button press tried on hardware |

## Build and test

In a platform checkout next to this one:

```sh
TG_PLATFORM=zv300 ./tg dev pack --dir=../tinkerglass-mod-screenoff     # out/tinkerglass-mod.zip
git clone ../tinkerglass-mod-screenoff mods-external/screenoff
npx tsx --test mods-external/screenoff/test/screenoff.test.ts
```

The tests run the decisions (`logic.h`) through a million random steps, and `screenoff.c` itself against a
stand-in for DJI's UI library, loaded as the N3 loads it: complete, without the state change to hook, and
without the switch.

## First test on a Goggles N3

The order matters: nothing can go dark before step 4.

1. **The UI library, on the PC.** Reads only. Keep DJI's files out of this repository.

   ```sh
   mkdir -p ~/n3-ui && cd ~/n3-ui
   adb pull /system/lib64/libew_gls.so . ; adb pull /system/bin/dji_glasses .
   <this repository>/tools/check-ui.sh libew_gls.so dji_glasses
   ```

   Go on only if no line says `MISSING`, DJI's own use shows `0x2` then `0x3`, and the messages include
   "setting backlight off" and "on".

2. **Install with the setting off** (the web app takes `out/tinkerglass-mod.zip`; Developer mode, as it is
   untrusted). `./tg logs --mod=screenoff` must say `ready, off: only logs what it would do`.

3. **Watch only.** Leave the goggles for a minute, until the screensaver shows, then press a button.
   Expected: `idle state 0 -> 1`, `would switch the display off`, and on the press `idle state 1 -> 0` and
   `would switch the display on`, without `(seen by polling only)`. Note:
   - whether the press also did something in the UI behind the screensaver;
   - whether the screensaver comes at all with USB connected (DJI may count the PC as busy, state 3);
   - whether it goes on to another state (2, 5) when the goggles lie still for 10 minutes;
   - with a video, analog or PC Display on: no `would switch the display off`.

4. **Dark for 10 seconds.** `./tg config screenoff limit=10 enabled=1`, then do not touch the goggles. The
   display must go dark with the screensaver and come back by itself after 10 s.

5. **The button.** `./tg config screenoff limit=60`. Let it go dark and press a button at once. Repeat with
   each button, then 10 times.

6. **The other ways back**, still with `limit=60`: `./tg config screenoff enabled=0` while dark; open the
   console from the PC while dark; switch an aircraft on; put the goggles on.

7. **No limit.** `./tg config screenoff limit=0`, an hour on the bench, then a button. The last one: restart
   the UI while dark (`./tg stop`), which must come up lit.

### If the display stays dark

In this order; the goggles themselves keep running all the time.

1. Press a button, wait a second, press again.
2. `./tg config screenoff enabled=0`
3. `./tg stop` (DJI's own UI starts again)
4. Hold the power button and switch the goggles off and on. Nothing of this mod is stored in the display.
   If tinkerglass starts at power-on, turn the setting off as in 2, or the mod goes on as before.

## Licence

AGPL-3.0-or-later.
