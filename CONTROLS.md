# 4PlayersCoop v2.0.0 controls

[Back to the setup guide](README.md) · [Device assignments](#device-assignments) · [Vehicles](#vehicles) · [Testing](#testing) · [Fallback shortcuts](#fallback-shortcuts)

P1 is the native Story Mode protagonist. P2, P3 and P4 are co-op characters with their own controls. PlayStation labels assume the standard button layout exposed via VODKA's native DualShock 4 / DualSense HID reader or XInput.

## Host & camera shortcuts (VODKA v0.7.3)

- **F8**: open or close the 4PlayersCoop menu.
- **F6** or **Ctrl+6**: toggle Dynamic Camera (enabled automatically when the first clone spawns).
- **Shift+F6**: toggle VODKA's cursor lock.
- **F10**: open VODKA's in-game settings (graphics, controls, vehicle auto-centering).
- **Pause (`Esc` / `P` / `Start` / `Options`)**: only **P1** (on P1's assigned device) and **Keyboard** (`Esc` or `P`, regardless of which player owns the keyboard) can pause the game. P2–P4 controllers cannot trigger pause.
- VODKA's custom first-person FOV override is automatically inactive while 4PlayersCoop is loaded.

## Mod Menu

| Action | Keyboard | Xbox | PlayStation |
| --- | --- | --- | --- |
| Open or close | F8 | RB + D-pad Left (default) | R1 + D-pad Left (default) |
| Move up or down | Up / Down arrows | D-pad | D-pad |
| Select or change a setting | Enter | A | Cross |
| Back or close at root | Backspace | B | Circle |
| Browse highlighted NPCs (Beta picker) | Left / Right arrows | D-pad Left / Right | D-pad Left / Right |

**Menu shortcut** (P1 page, `menu_shortcut` in `coop.ini`) picks the controller buttons: RB/R1 + D-pad Left (default), LB/L1 + D-pad Left, LB/L1 + D-pad Down, RB/R1 + R3, L3 + R3, or keyboard only. F8 always works.

Movement stays live while the Co-op menu is open. Use the arrow keys or D-pad for navigation and WASD or the left stick for movement. Close the menu to restore buttons shared with navigation. **Testing** can temporarily transfer P1's controls.

## Device assignments

1. Connect controllers (Xbox / XInput and/or native USB/Bluetooth DualShock 4 / DualSense) and launch with `Play-Coop.cmd`. Avoid exposing a virtual Xbox copy of the same PlayStation controller alongside native HID.
2. In Story Mode, open **F8 → P1 → Device** to pick P1's device (for example, `Controller 1` or `Keyboard`). **Automatic** picks an available controller or falls back to the keyboard.
3. Open **P2 → Create P2**, then **P2 → Device**. Repeat for P3 and P4 as needed. Choose explicit devices for predictable seating (for example, with one DualShock 4 and a keyboard, assign `Keyboard` to P1 and `Controller 1` to P2, or vice versa).
4. To free a clone's device, select **Unassigned** or choose another device. **Automatic** lets the mod pick an unassigned device. Live controllers keep their logical slot even if another controller disconnects.

Assignments are saved to `coop-input.cfg` inside your VODKA `data` directory. A pending creation or revivable body can reserve a device. Wait for removal to finish or select **Retry removal** when offered. If a slot says **Waiting for task**, let the original request finish. **Restart required** means that slot cannot safely retry in this session.

## P1 Native Controls

With the standard camera, P1 uses the game prompts and VODKA's `bindings.ini` layout (editable live via `F10 → Controls`). These are the common defaults:

| Action | Keyboard and mouse | Xbox | PlayStation |
| --- | --- | --- | --- |
| Move / look | W A S D / mouse | Left / right stick | Left / right stick |
| Sprint / jump | Shift / Space | A / X | Cross / Square |
| Aim / fire | Right / left mouse button | LT / RT | L2 / R2 |
| Weapon wheel / reload | Tab / R | LB / B | L1 / Circle |
| Cover / interact | Q / E | RB / D-pad Right | R1 / D-pad Right |
| Enter or exit vehicle | F | Y | Triangle |
| Pause game | Esc or P | Start / Menu | Options |

## P1 Dynamic Camera Controls

Toggle **Dynamic camera** in the menu or press **F6** / **Ctrl+6**. On foot, with a supported weapon, P1 gains co-op auto-aim. Movement stays on W A S D or the left stick. Binoculars and vehicle controls retain their native behavior.

| Action | Keyboard and mouse | Xbox | PlayStation |
| --- | --- | --- | --- |
| Hold aim / fire | Right / left mouse button | LT / RT | L2 / R2 |
| Previous / next target while aiming | Q / E | LB / RB | L1 / R1 |
| Directional switch | Q / E | Flick right stick | Flick right stick |

## P2–P4 Keyboard & Mouse

| Action | Input |
| --- | --- |
| Move | W A S D |
| Walk / sprint | Hold Left Alt / Left Shift while moving |
| Jump | Space |
| Aim / fire | Right / left mouse button, or C / G respectively |
| Previous / next target | Hold right mouse button or C, then tap Q / E |
| Cycle weapon | Tab |
| Interact with a nearby pickup | E outside aim, with pickups enabled |
| Break free during a close attack | Space or E |
| Enter, carjack NPC, or exit vehicle | F |
| Pause game (host fallback) | Esc or P |

## P2–P4 Controller

| Action | Xbox | PlayStation |
| --- | --- | --- |
| Move / adjust pace | Left stick | Left stick |
| Sprint while moving | A | Cross |
| Crouch / stand (needed to revive) | Click L3 | Click L3 |
| Jump | X | Square |
| Aim / fire | LT / RT | L2 / R2 |
| Free aim (laser) / back to lock-on | Click R3 | Click R3 |
| Switch targets while aiming | Flick right stick | Flick right stick |
| Pick up the gun shown on screen (also from P1's trunk) | Tap LB | Tap L1 |
| Search a body for cash / stash the loot bag in the trunk you stand at | Tap LB | Tap L1 |
| Cycle weapon (nothing on offer) / weapon wheel | Tap LB / hold LB | Tap L1 / hold L1 |
| Drop the gun picked in the weapon wheel | B while holding LB | Circle while holding L1 |
| Punch or hit someone within reach | B, or RT without a gun | Circle, or R2 without a gun |
| Throw a grenade (aim first) | RT | R2 |
| Talk to the person, or use the spot, marked on screen | D-pad right | D-pad right |
| Set off sticky bombs (while aiming) | B | Circle |
| Climb the ladder you stand at | X | Square |
| Break free during a close attack | X or B | Square or Circle |
| Enter, carjack NPC, or exit vehicle | Y | Triangle |

### Auto-aim and Q/E

Aim to acquire an eligible human target. The lock stays on that target while valid. With **Friendly Fire** enabled, teammates are eligible too. Animals are excluded from co-op auto-aim.

Tap **Q** for the previous target or **E** for the next. Release the key before switching again. On a controller, flick the right stick left or right and return it to center between switches. **Only P1 with Dynamic Camera** uses the shoulder buttons to switch targets. For P2–P4, LB / L1 cycles weapons even while aiming.

**Free aim:** click **R3** (P1 with Dynamic Camera: R3, or middle mouse on keyboard) to swap lock-on for a free-aim laser in your player colour. The right stick swings it (up/down tilts), and it stops at whatever is in the line of sight, so you can shoot cars, objects or anything else. Click R3 again to go back to lock-on. Your choice is remembered. With lock-on, the laser also takes over when your target goes down, until you lower the gun.

**Reviving:** crouch next to a downed player for 3 seconds (P2–P4 click L3; P1 uses the game's own crouch). Set `revive_crouch = off` in `coop.ini` to revive by just standing close.

P2–P4 can switch on foot or as passengers with either camera. During a close attack, breaking free takes priority over switching with E. Release Ctrl before using keyboard aim or target switching.

## Vehicles

- **Entering & NPC carjacking**:
  - **P1** follows the game's native driving prompts. Near an ally-driven car, press `F`, `Y` or `Triangle` to enter a free passenger seat without displacing your teammate.
  - **P2–P4** press `F`, `Y` or `Triangle` near a vehicle. If the car is empty or driven by an **NPC**, P2–P4 take the driver seat (pulling the NPC driver out just like P1). If **P1 or another teammate** is driving or boarding the driver seat, P2–P4 take a free passenger seat.
- **Seat hold & voluntary wheel shuffle**:
  - When the driver exits a vehicle, passengers stay seated in their own seat instead of automatically taking over the wheel.
  - From the **front passenger seat**, if the driver seat is empty, press your accelerate control (`W` on keyboard without `Ctrl`, or `RT` / `R2` on gamepad without aiming) to move across to the wheel.
- **Driver camera control**:
  - Whoever is driving the vehicle (P1, P2, P3 or P4) controls the vehicle camera (`Right Stick` / `R3` on controller, or `Mouse` / `C` on keyboard/mouse).
  - If P1 is a passenger and holds aim (`LT`/`L2`/`RMB`), P1 locks onto the nearest threat in any direction, behind included (Passenger lock-on, P1 page). `LB`/`RB` (`Q`/`E`) switch target; fire shoots it. With Passenger lock-on off, P1 regains aim camera control until releasing aim instead.

| P2–P4 driver action | Keyboard | Xbox | PlayStation |
| --- | --- | --- | --- |
| Steer | A / D | Left stick | Left stick |
| Accelerate | W | RT | R2 |
| Brake, then reverse at low speed | S | LT | L2 |
| Handbrake | Space | A or RB | Cross or R1 |
| Strong acceleration on a straight | W with Left Shift | Press RT fully | Press R2 fully |
| Move vehicle camera / look behind | Mouse / C | Right stick / R3 | Right stick / R3 |
| Drive-by: lock onto nearest threat (hold) | — | LB | L1 |
| Drive-by: shoot (while holding LB / L1) | — | RB | R1 |
| Horn (hold; any seat) | H | Click L3 | Click L3 |
| Flying a helicopter / plane: climb / descend | W / S | RT / LT | R2 / L2 |
| Flying: fly ahead or back, turn | � | Left stick | Left stick |
| Switch flight mode on / off (standing still or in the air) | � | B | Circle |

P1 sounds the horn the same way (`L3`, or `H` as a passenger); at the wheel with the keyboard P1 uses the game's own horn key.

As a passenger, use your normal aim, fire, target switching and weapon cycling inputs. While aiming, the left stick (P1 on keyboard: `WASD`) points the gun around the car: up is ahead, down is behind; the right stick does the fine work. Hold `LB`/`L1` for the weapon wheel. At the wheel, where `LB`/`L1` aims, the weapon wheel is on X / Square or D-pad right: tap for the next gun, hold to choose (`L` on keyboard for the next weapon). In a car the wheel lists guns only. Drivers use the triggers for pedals.

## Testing

With the co-op host active, assign P1 a device and create at least one teammate. Open **Testing** and select **Control P2** (or another active player) or **Cycle next character**. Use the D-pad to navigate while the left stick moves the selected player. Select **Control P1** to return. This temporary handoff leaves saved assignments intact.

## Fallback shortcuts

**F8**, **F6**, and **Ctrl+6** are normal shortcuts. The following Ctrl combinations are enabled only when the menu system is unavailable. Simply closing the menu does not enable them.

| Shortcut | Action |
| --- | --- |
| Ctrl+0 | Cycle control when Testing is available |
| Ctrl+1 | Request creation in the first available slot |
| Ctrl+2 | Reunite the team |
| Ctrl+3 | Retry a failed removal, otherwise remove the highest-numbered active clone |
| Ctrl+7 / 8 / 9 | Cycle and save an available device for active P2 / P3 / P4 respectively, outside demo mode |
| Ctrl+Q / E / R | Request experimental NPC appearance borrowing (Beta) for P2 / P3 / P4 respectively, on foot |

## Known limitations

Clones implement a focused subset of native actions. Host remapping for P1 does not redefine the plugin's clone shortcuts. Device assignment, driver camera routing, pause isolation and live Testing depend on `vodka-coop.exe`. If **Dynamic camera unavailable** appears, P1 retains native controls. See [known issues](README.md#known-issues--limitations) for gameplay and compatibility limits.
