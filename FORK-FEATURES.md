# What this fork adds

This fork is built on [vyksav/4PlayersCoop](https://github.com/vyksav/4PlayersCoop). The additions came out of local test builds 1–46 for VODKA v0.7.3. The fork has two branches:

| Branch | What it is | Status |
|---|---|---|
| `stable` | Test builds 1–43, before the merge with upstream v2.1.0 | Last version tested and working |
| `experimental` | The `stable` branch, plus a merge of upstream v2.1.0 and test builds 44–46 | Not fully tested in game |

`CHANGELOG.md` (under *Unreleased*) has every change in detail, and `CONTROLS.md` has the full control layout. The groups below summarise them.

---

## In both branches (test builds 1–43)

### Downing, reviving and the camera
- When P1 goes down, the game doesn't show WASTED. The camera moves to the next player still standing, so the team can revive P1. WASTED only shows when the whole team is down.
- Downed players lie in a real downed state that has a revive prompt. You crouch next to them to revive, and two or three helpers revive faster.
- Players who are down can no longer get stuck standing up, stay in god mode, or bleed out early. One player reviving two at once no longer freezes the game.
- **Second wind:** the last player standing revives a downed teammate by taking out 4 attackers.
- **Last player standing:** gets an over-the-shoulder camera, normal aiming and some aim assist.
- **Shared camera:** both players can turn it (camera sync), it moves to the last player standing without a jump, and the zoom has three steps.
- **Indoor camera:** stays out of walls and doors when you are inside buildings.
- **Car camera:** re-centres by itself, has three distance steps, and pulls back while someone aims from the car.
- A warning shows when a player is getting too far from the rest, instead of an abrupt stop.

### Aiming and shooting (P2–P4, and P1 in the shared camera)
- **Auto aim (lock-on):** prefers threats, then where you last aimed. Flick the right stick to change target. It skips downed people and people behind walls, and leaves bystanders alone.
- **Free-aim laser:** R3 switches it on and off, and the setting is remembered per player.
  - Aim assist slows the laser down over people: off, while firing, or always.
  - Aim speed and assist strength can be changed.
- **Shots:** go to vital spots (chest, then head). Damage can be changed, and hit markers show for each player: white for a hit, gold for a headshot, red for a kill.
- **Real gunshots:** each gun uses its own sound, flash and fire rate. This fixed the "pea-shooter" sound, broken fire rates and the 1-in-4 shots.
- **P1's game crosshair** is hidden in the shared camera.
- **Aiming from cars:**
  - Drive-by for P2–P4 drivers.
  - Passengers can lock on or free-aim, behind the car included, with the left stick choosing the side.
  - Markers at the screen edge show off-screen targets.
- Optional aim view window, enemy dot and player icons on the map.

### Moving and fighting (P2–P4)
- **Walking:** the stick walks directly (no pump-fake stutter). Tap A / Cross to run and hold it to sprint. Players can walk right up to cars and walls.
- **Getting into cars:** P2–P4 can get into cars normally, jack them, take the driver seat and get back in after getting out.
- **Cover:** take cover with R1 / RB.
- **Climbing:** vaulting and ladders.
- **Fighting:**
  - Punch combos.
  - Melee weapons that stay in hand.
  - Stealth takedowns.
- **Throwing:** grenades, molotovs and sticky bombs fly in a real arc that you aim with a drawn line.
- **Horn:** everyone can honk by holding L3.
- **Talking and world spots:** D-pad right talks to people nearby, or sits or leans at a spot. Prompts show over their heads.

### Weapons (P2–P4)
- **Weapon wheel:** hold L1 to open it, with a weapon picture for each slot. Tap L1 to switch to the next weapon. It also works in cars.
- **Exact weapons:** P2–P4 pick up guns from the ground and from bodies, custom and attachment guns included, and keep the guns they had. P1's guns can be handed over.
- **Car trunks:** take a copy of any gun P1 owns from the trunk of P1's car.
- **Ammo:** ammo counters for P2–P4 in the game's style, and you can give ammo to a teammate.
- **Pictures:** more than 40 weapon pictures in a GTA style, and a weapon text size setting.

### Police and crimes
- **Crimes by P2–P4:**
  - P2–P4 crimes raise the wanted level only if an officer sees them, or a witness gets to call it in.
  - Explosions count as crimes.
  - There are no police calls during missions.
- **Who the police target:** police go for whoever committed the crime, not just P1.
  - Soldiers and restricted areas target the whole team.
  - Police actually shoot at P2–P4.
  - Police cars stop and the officers get out.
- **Wanted level fixes:** the wanted level no longer follows a player who comes back after dying, and old bodies no longer count as new crimes.
- Nobody can lock onto or shoot characters the game treats as friendly.

### Team play
- **Pings:** mark an enemy, a spot or yourself for the whole team.
- **Score:** kill streaks, assists, a score card after a fight and team stats in a menu page.
- **Team challenges:** some fights come with a goal for the team. Reaching it fully heals everyone and gives more ammo.
- **Recover together:** health comes back after a while without being hurt, all the way when you are next to a teammate.
- **Catch up:** a player who fell behind can catch up to P1.
- **Teammate markers:** show at the screen edge with the distance.

### Settings and stability
- **New settings:** in the co-op menu and `coop.ini`: the control hints toggle, model saving for P2, and the GUI scale.
- **Crash fixes:**
  - Game calls that fail give back the script lock instead of freezing the game.
  - Many crashes are fixed (event guard, car seats, character swaps, the map at pause, revives).
- **Pause:** the mod pauses fully while the game's pause menu and map are open.

---

## Only in `experimental` (upstream v2.1.0 merge, test builds 44–46)

- **Merged upstream v2.1.0** where it doesn't overlap the features above:
  - Menu shortcut presets (default RB / R1 + D-pad Left).
  - Smoother coasting and braking for P2–P4 drivers.
  - A fix for the passenger-seat driver guard.
- **Tap LB / L1 to pick up a gun**, as in single player. B / Circle is now only for melee.
- **Drop a gun:** in the weapon wheel, point at a gun and press B / Circle. Anyone can pick it up.
- **Car weapon picker test:** drivers can also hold X / Square to open the weapon wheel.
- **Loot for P1** (`loot_bag`):
  - P2–P4 carry the cash, jewellery, marked bills and other pickups they walk over.
  - They can search bodies for cash (tap L1).
  - They stash the loot in the trunk of a car that's standing still.
  - P1 collects it by walking to that trunk.
- **Flying for P2–P4:** arcade controls for helicopters and planes.
  - RT climbs and LT descends.
  - The left stick flies forward or back and turns.
  - B / Circle switches flying on or off.
- **Bikes, scooters and bicycles for P2–P4:**
  - Riders can't be knocked off.
  - If a bike stalls, the mod pushes and steers it.
  - A rider who gets stuck next to the bike is seated after 4 seconds.
- **Ammo counter:** an empty gun shows 0, not a full magazine.

---

## Building

The test builds are made from `probe/`. The co-op logic is in `probe/story_probe.cpp`, which builds `story_probe.asi`. The host overlay is in `probe/coop_*.inl`, which builds `shvi_core.dll`. The regression tests are in `probe/build/coop_regression.cpp`, and they run as part of every build.
