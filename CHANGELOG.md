# Changelog

All notable changes to 4PlayersCoop are documented here, following [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added

- **Flying for P2-P4** (arcade): at the controls of a helicopter or plane, RT / R2 climbs, LT / L2 descends, the left stick flies ahead or back and turns, a full trigger goes faster. It comes on by itself for a helicopter standing on skids and for any model flown before in the session; B / Circle switches it on or off by hand (planes standing on wheels need that the first time).
- **Bikes, scooters and bicycles for P2-P4**: riders are no longer knocked off by bumps; if the game's driving leaves the bike standing with the throttle held, the mod pushes and steers it; getting on a small vehicle that stalls beside it seats the rider after 4 s.
- **Ammo counter**: an empty gun no longer shows a full magazine with 0 in reserve.
- **Loot for P1**: with shared pickups on, P2-P4 now carry what they walk over (cash, jewellery, marked bills and other pickups) in a bag instead of sending it to P1 straight away, and can search bodies for cash with a tap on LB / L1. Standing at the back of a car that is standing still, a tap on LB / L1 stashes the bag in its trunk; P1 gets everything by walking to that trunk. `loot_bag = off` goes back to pickups going to P1 at once. Things gone with a holder who leaves are put back on the ground.
- **Tap LB / L1 to pick up** the gun shown on screen (also from P1's trunk), as in the game. B / Circle is only for fighting now; with nothing on offer the tap still goes to the next weapon. The keyboard keeps E.
- **Drop a gun**: hold LB / L1 for the weapon wheel, point at a gun and press B / Circle. It lands in front with its rounds and anybody can pick it up.
- **Car weapon picker test**: drivers can also hold X / Square for the weapon wheel (tap for the next gun), next to D-pad right. In a car the wheel and the tap list guns only.
- **Merged v2.1.0** from GitHub where it does not overlap this build: menu shortcut presets (`menu_shortcut`, P1 page; default stays RB / R1 + D-pad Left, L3 + R3 no longer opens the menu unless chosen), smoother coasting and braking for P2-P4 drivers, and a driver who chose a passenger seat no longer keeping the wheel reserved. Its own drive-by, passenger aim and weapon arsenal were left out: this build already has its own. Controller rumble for drivers needs a full VODKA build and is not in test zips.
- **Throws fly in a real arc**: the mod moves the thrown thing along the line drawn while aiming, with bounces off walls and the ground. Before, the game's physics dropped it in front of the thrower. No aim help and no lock-on while holding something to throw.
- **Throwing animation** (experimental, `throw_animation`): the game is asked to do the throw itself first; when nothing leaves the hand the mod throws as above, without an animation.
- **Explosions by P2-P4 are a crime** of their own (two stars), noticed from farther away than shots.
- **Who you would talk to** is shown over their head with the button, and so are spots to sit or lean. What is said appears as text over the speaker.
- **Witnesses**: what P2-P4 do only brings the police if an officer sees it or a bystander who saw it gets to call it in (about 8 seconds; a message says so). A caller who goes down does not call.
- **Fixed** the wanted level following a P2-P4 player who comes back after dying, and old bodies counting as new crimes when passing them again.
- **Real grenades in the air** (experimental): the thing in hand is let go of and flies, bounces and goes off where it lies. A thin ring shows where it lands.
- **Talking and using spots** (experimental): D-pad right talks to the person in front, or else sits down or leans on whatever is near.
- **Enemy dot** (`target_dot`) in place of the aim view window: red on an enemy, white on anybody else.
- **Fixed** missing hit markers for P2-P4: shots the game confirmed late, free aim with limited ammo, and blows.
- **Fixed** some guns showing up as just "Weapon" in messages and the menu. Looking for guns on the ground costs less.
- **Weapon wheel in cars**: passengers hold L1 as on foot, drivers hold D-pad right (tap for the next gun).
- **Left stick aims around the car** for passengers, P1 included: up is ahead, down is behind. In lock-on it picks whoever is on that side.
- **Aim view** (`aim_view`, P1 page): a small window beside the crosshair enlarges what is being aimed at; off screen it draws who is there.
- **Smaller ammo counters** for P2-P4 under the game's own and in its style, none for P1. In a car they go away a few seconds after shooting.
- **Removed the red aim dots from the map** (`aim_dot`). Map icons are now really taken off the map when not needed.
- **Smoother driving with the mod's car camera**, which follows the car's real position in each frame. With everybody in one car the name tags stand still beside the map.
- **Fixed** P2-P4 being sent to the back of a car, or the bed of a truck, when P1 waited in the passenger seat of a car nobody was driving.
- **Fixed** a bat or other weapon just picked up being swapped for the pistol a moment later.
- **Fixed** "break free" showing up in ordinary fist fights, and things without a name in the weapon wheel.
- **Ladders**: P2-P4 climb the ladder they stand at with X / Square (B / Circle lets go).
- **Fighting**: B / Circle or R2 throws a chain of blows, the third one hard. Bats, knives, hammers and the like stay in hand and hit harder. Crouched behind somebody who does not know, one blow is enough. **Fixed** punches next to a person being taken as "break free", which only shoved them.
- **Grenades, molotovs and sticky bombs** for P2-P4: aiming draws the arc and where it lands, R2 throws, aim and B / Circle sets off sticky bombs.
- **Bigger ammo counters**: rounds in the magazine, what is left besides, a line that runs down and a picture of the weapon.
- **31 more weapon pictures**, such as revolver, AK, sawed-off, bat and molotov.
- **Player icons on the map** (`player_icons`), and **fixed** the aim dot, which was there but had no picture.
- **Smoother driving**: the follow camera keeps its distance on uneven frames, turning back behind the car no longer pushes and lets go, and name tags in cars no longer shake.
- **Fixed** getting out of a car when the button was pressed more than once: each press started it over, and one froze the game.
- **Fixed** the last player standing hardly hurting anybody: shots now count for whoever the crosshair is on or right next to, and the gun stays up while turning.
- **Team pings**: mark an enemy, a spot or yourself for everybody (D-pad up; P1 holds Share/View or presses T). Auto aim goes for a marked enemy first.
- **Second wind**: the last player standing gets a downed teammate back up by taking out 4 attackers.
- **Kill streaks, a score card after a fight, and team stats** for the session in the new Team play menu page.
- **Markers at the screen edge** for teammates out of view, with the distance; red when they are down.
- **Give ammo** to the teammate next to you (D-pad down) and **catch up** to P1 after falling behind (hold D-pad left).
- Reviving goes faster with two or three helpers.
- **Team challenges**: some fights come with a goal for the whole team, such as 4 headshots or 2 takedowns each. Making it gives everybody full health and more ammo (`team_challenges`).
- **Recover together**: after 6 seconds without being hurt, health comes back, all the way next to a teammate; P2-P4 alone get half (`team_heal`).
- **Fixed two games starting at once** when Play-Coop.cmd was opened twice, which ran the PC out of memory.
- **Fixed police never shooting at P2-P4**: officers aiming at them now fire and hit.
- **Assists** count in the score card and the team stats.
- **Aim help leaves bystanders alone**: the last player standing locks on to people who are after the team; anybody else only when aimed at directly.
- **Police cars stop** near a player on foot and the officers get out, instead of driving past; with P1 down they are also sent from further off.
- **Aim assist strength** (`aim_assist_strength`: normal, strong, max; also on the P1 page), strong by default.
- **No more bleeding out on the ground**: a player the game leaves wounded on the ground is properly down and can be revived.
- **Smooth camera hand-over**: going between the shared view and the last player standing glides instead of jumping, and no longer turns to somebody by itself.
- **Free aim assist** (`aim_assist`: firing, always, off; also on the P1 page): the laser only slows down over people and drifts onto them while shooting.
- **Fixed** automatic guns sounding like a slow semi-automatic: the game cut their fire sound off after every bullet the mod fired and kept the next ones silent, because it saw nobody holding the trigger. It now keeps running while a player fires, as in single player.
- **Fixed** a faulting game call when a gun had to be refilled by the mod.
- **Fixed** guns staying empty while aiming: the mod reads the real magazine and reloads when it is empty. The gun is not raised again until that is done, which used to break the reload off.
- **Fixed** a crash right after somebody far away was shot: one of the game's own scripts asked whether they lay wounded, and the game did not check that they were fully there.
- **Auto aim moves on by itself**: when somebody goes down or out of sight, the gun stays put for a moment and then locks onto the next one near where it points. Whoever is after the team comes first; after a fight, bystanders are left alone. Raising the gun again within 3 seconds goes by where it last pointed. Flick the right stick to choose.
- **P1's game crosshair is hidden** while P1 aims in the shared view.
- **Hit markers** at each player's own crosshair or laser, as a thin X: white for a hit, gold for a shot at the head, red for a kill.
- **Guns keep their own time**: the mod now asks the gun itself whether it is ready instead of guessing its pace. The game silently drops a trigger pull that comes too early, which broke up the fire rate and the sound.
- **Calmer free aim**: small stick pushes aim finely, a full push turns slower than before, and the laser glides between near and far things and onto people instead of jumping. `aim_speed = 100` in `coop.ini` changes the speed (25 to 300 percent).
- **Steadier shared camera**: turning is spread evenly over uneven frames, and the view trails running players by a constant distance, so they no longer shake on screen.
- **Fixed** stutter and a likely freeze: the check for people lying wounded failed on far-away people, hundreds of times a minute. It is now safe, and any game call that keeps failing is left alone for 10 seconds.
- **R3 switches between auto aim and the laser**: the laser only shows in free aim. With nobody to lock onto, auto aim shows a faint crosshair instead.
- **R3 free aim is remembered** for each player, also after a restart (`aim_P1`, `aim_P2`... in `coop.ini`).
- **Vital spots**: shots go to the chest, then the head once the aim has been on somebody for 0.3 seconds, in lock-on and free aim, on foot and in cars. Shotguns and shots past 45 m stay on the chest. Shots at the head do 2.2 times the damage.
- **Fire rate**: guns keep a steady pace at any frame rate, start from faster defaults, and the mod learns each gun's own speed from shots the game fires itself (saved in `coop.ini` as `fire_rate_...`).
- **Gun damage**: about 3 pistol or rifle hits, 4 SMG hits, or one close shotgun blast for an ordinary person. `gun_damage = 100` in `coop.ini` changes it (25 to 400 percent). For P2-P4 this needs Infinite Ammo on.
- **Aiming on foot**: locks onto people in front of you, never turns you round by itself, and skips people who are down or behind a wall. Free aim starts where you face, and shots go to whoever the laser is nearly on.
- **Aiming from cars**: locks onto whoever is chasing or fighting you and stays there, not on passers-by. The free-aim laser turns with the car. Flick the right stick for the next target.
- **Fixed** a crash when the world unloads after a character change was pressed several times: dropped requests are now given back to the game, and pressing again for the same character is ignored.
- **Fixed** (likely cause) a crash when two players went for the same car seat: the one sent to another seat now gets out of the first try before being seated.
- **Pause menu and map**: the mod stands by completely while the game is paused, its own HUD included.
- **Fixed** (likely cause) a freeze when one player revived two at once: players now get up one at a time, about 1.5 s apart, and P2–P4 in two steps.
- **Single-player targeting rules**: nobody can lock onto or shoot people the game itself treats as friendly (mission partners, companions), unless they attack the team. Teammates still follow the friendly fire setting.
- **Horn for everyone**: hold L3 in any seat (`H` on keyboard).
- If a mod tick gets stuck, the host log now says where (`a mod tick has been stuck`).
- **Fixed** a freeze while aiming, walking or in the shared camera: lines through the world are now queued for the game's physics step instead of worked out in the middle of it.
- **Fixed** a crash right after P1 was killed by one big hit: P1 is brought back a tick later, not while the game is still working out the hits.
- P2–P4 cannot get out of a car while still pulling its driver out, and the host skips three more spots where the game crashed on something that had just gone (`coop event guard`).
- **Soldiers and restricted places** go for the whole team: a wanted level that no crime explains makes everyone a target, not only who shot.
- **Missions**: P2–P4 crimes do not call the police while one runs.
- **Weapon text size** (`weapon_text`: normal, large, huge) for the pick-up card, car trunk and weapon wheel.
- **Fixed** the aim dot freezing the game: the host now makes the marker, as the game's own call fails inside scripts that own nothing.
- A game call that fails no longer freezes the game: the host gives back the script lock it left behind (`gave back the script lock`).
- **Aim dot** (`aim_dot`): a red dot on the map where somebody in a car is aiming.
- **Fixed** the plain pop-gun sound after a reload: a gun whose magazine was still empty was taken for one that cannot fire for real, and got stand-in bullets until it was swapped. It is now refilled and fired again.
- **Fixed** P1 being impossible to hurt after a revive: the protection used while P1 is down could stay on.
- **The police go for whoever did it**: with a wanted level, officers near the team target the player who committed the crime instead of P1, and are sent back when they drift to P1. When several players did something they are shared out; when the culprit is down they take who is left.
- **P2–P4 crimes bring the police** (`clone_crimes`): shooting in public, hurting or killing bystanders and officers, and stealing occupied cars raise P1's wanted level when somebody sees it. A bystander takes a few seconds to call it in. Missions that rule out the police still do.
- **Last-stand aim assist**: bringing the gun up snaps to whoever is nearest the crosshair and follows them until the stick takes over; after that the stick slows down over people.
- **Fixed** exact weapons never arriving for P2–P4: the game dropped the request in silence because it named no weapon. Each give now logs whether the inventory took it, and a refused one falls back to the old loadout.
- **Car trunks**: standing at the back of P1's car, P2–P4 can take any gun P1 owns; D-pad left/right browses, up/down jumps to the next kind, B/Circle takes one, attachments included. It is a copy, so P1 keeps the gun. (Cars hold no guns in the game: they are in P1's own storage.)
- **Fixed** P2–P4 never getting copies of P1's guns or guns picked in the menu: the game took the request for a copy out of an inventory and dropped it.
- **Any gun on the ground** is offered to P2–P4 (car trunks and racks too), not only models someone was seen holding. Taking one copies that very gun, attachments included.
- **Fixed** a freeze when P2 joined: looking for guns took a handle for every object on the map and used up the game's table. Only guns get one now.
- **Refused guns**: when the game will not add a gun to what P2–P4 carry, the whole set is handed over at once instead, the new gun included.
- **Fist picture** redrawn.
- **Exact weapons for P2–P4**: they now get the very gun they pick up, custom guns included, and keep the ones they had (the old way swapped it for a look-alike and threw away the rest). The host adds `coop weapons`; without it the old loadouts are used. The team arsenal hands over P1's own guns, and the Weapon menu lists every gun by kind.
- **Weapon wheel** with many guns shows one per kind; R1 steps through that kind.
- **Real gunshots**: P2–P4 with infinite ammo, and P1 in the shared camera, fire the gun itself instead of a spawned bullet, so each gun has its own sound and flash. A gun that will not fire this way falls back to the old bullet.
- **Car camera re-centres** behind the car when nobody has moved a look stick for about two seconds, also when a teammate drives.
- **Camera zoom on foot**: Share/View steps close, normal, far (`camera_zoom`, saved).
- **Indoor camera**: wall checks start at the players, cover the sides and ceiling, and also work in buildings the game does not call interiors. With players in different rooms the camera stays with P1.
- **Last player standing**: if P1 is down, the remaining player gets an over-the-shoulder camera and a plain crosshair, with no laser or lock-on. If P1 is the one left, the game's own aiming is untouched.

- **Crash guard**: the game could crash when a character reacted to an event that had just been destroyed (two reports, same spot). That one reaction is now skipped, and the mod's commands no longer overlap the game's event handling. Logged as `coop event guard`.
- **P1 car aim**: holding L2 as a passenger free-aims the laser with the right stick, behind included, with the same seated aim pose P2 has; R3 switches to lock-on. `car_aim = game` brings back the game's own passenger aim.
- **P2–P4 weapon pickups**: a gun on the ground or on a body shows its picture and name; B/Circle takes it and equips it. The game only lets the mod hand out loadouts, so it is the same model when one has it, else the one for its kind. A gun from a pickup shared through P1 is given to the player who touched it too.
- **Weapon pictures redrawn** as clean white stencils with real gun proportions.
- **P2–P4 walk with the stick**, tap A/Cross to run, hold it to sprint (full stick used to run).
- **Cover**: logs whether the game's cover took; if it did not, P2 goes to the spot and crouches instead.
- **Control hints** option (P1 page of the Co-op menu, `control_hints`): hides the P2–P4 controls card and wheel tip.
- **Weapon wheel pictures** are now real images (original art in `runtime/shvi/coop_icons`, replaceable `.tga` files); `wheel_art = off` shows names only. The overlay (`shvi_core.dll`) gained `UI_DRAW_IMAGE`.
- **Cover search** now looks in every direction, at two heights, for anything solid within 4 m (it never found a wall before).

- **P2–P4 cover**: R1/RB (Q on keyboard) takes cover at the wall, car or prop in front; aiming pops out to shoot and goes back in; R1 again or push the stick to leave.
- **Weapon wheel pictures**: each slot shows a drawing of the weapon kind and its name; the centre shows the one being picked, large.
- **Fixed** P2–P4 running with a stop-start "pump fake": the walk direction now turns smoothly and the walk task is only re-issued for a real change.
- **Fixed** P1's aim from a car: uses the game's drive-by (proper aim and shooting poses, P1 draws a gun if unarmed); the laser no longer stops on our own car, so you can aim behind; shots leave from outside the car.

- **P2–P4 walk directly** (`clone_walk = straight`): no path search per step, so they respond at once and walk right up to cars and walls; `path` restores the old walk.
- **Weapon wheel**: P2–P4 hold L1 to open a wheel of their weapons, pick with the right stick, let go to equip; tap L1 still steps to the next one.
- **Team arsenal** (`team_arsenal`): P2–P4 are given the same kinds of guns P1 carries.
- **Controls card**: shown for 15 s when P2–P4 join; Start/Options toggles it on foot.
- **Car camera distance**: in a shared car, Options/Share (P1: Share/View) steps the camera normal → pulled back → far; it pulls back by itself while anyone aims from the car.
- **Fixed** P2–P4 staying up in god mode when the game left them downed instead of dead (they now go down properly, so revive and WASTED work).
- **Indoor camera** also stops in front of doors and props, and keeps walls out from between it and each player.

- **Free aim from cars**: R3 switches riders and P2–P4 drivers between lock-on and a free-aim laser; the right stick puts it anywhere, behind included (a driver's stick stops turning the camera while they aim).
- **Off-screen target markers**: a lock-on target or laser end off screen shows as a marker on the screen edge on its side (bottom = behind).
- **Camera follows only real look input**: the shared camera takes the game camera's turning only while its owner moves their look stick, not the game's own drift.
- **P2–P4 walk up to things**: moving toward a car, wall or prop now goes straight up to it instead of pathing around it.

- **P2–P4 drive-by at the wheel**: hold L1 to lock onto the nearest threat in any direction, R1 to shoot, while still steering.
- **P1 passenger lock-on** (`passenger_lockon`, P1 page): riding while a teammate drives, hold aim to lock onto the nearest threat, even behind; LB/RB switch.
- **Indoor camera**: inside buildings the Dynamic camera sits closer and moves in front of walls.
- **Fixed** a crash when the whole team went down (P1 was killed while still in the knocked-out pose).

- **P2–P4 tap to run**: one tap of A/Cross keeps the player running until the stick is let go; holding still works.
- **P2–P4 vault and climb**: jump vaults or climbs what is in front, and is a normal jump in the open.
- **Lone passenger takes the wheel**: P2–P4 left alone in the front passenger seat slide over to drive.
- **Glide into the car camera**: getting in a car together blends from the shared camera to the game's car camera instead of cutting.
- **Shared camera control is now the default** (`camera_control = shared`).
- **Fixed** P1 could not turn the Dynamic camera right; P2–P4 never found an empty car to get into (only cars with a driver counted); P2–P4 now walk up and open the door instead of appearing in the seat.

- **R3 free aim**: click R3 (P1 with Dynamic camera, or P2–P4; middle mouse for P1 on keyboard) to swap lock-on for a free-aim laser drawn in the player's colour. The right stick swings it, a line-of-sight probe stops it at the first thing hit, and shots go there, so cars and props can be shot. R3 again returns to lock-on.
- **Crouch to revive (`revive_crouch`, default `on`)**: P2–P4 click L3 to crouch (sprint is now A / Cross only); a downed player is revived by a teammate crouching next to them for 3 s.

- **Revive GUI**: a marker over each downed player shows `P1 DOWN` / `P2 DOWN`, the auto-revive countdown or a stand-close hint, and a progress bar while a teammate revives them; a banner announces when P1 is down.
- **Revive P2–P4 by standing next to them** for 3 seconds (any mode), getting them up where they fell instead of teleporting them to P1.
- **Downed P1 pose (`p1_down_pose`, default `on`)**: P1 is knocked out on the ground (`TASK_KNOCKED_OUT`) while down and gets up on revive.
- **Too-far warning**: when the group spreads past 20 m from its centre (the Dynamic camera stops zooming out at 24 m), a banner and a `TOO FAR` marker name the player who strayed.

### Changed

- **Fresh aim targets the closest visible threat**: aiming again (P1–P4), or losing the current target, locks the closest target on screen (enemies already fighting slightly first); off-screen targets only when nothing is visible. Before, it took the target nearest the direction the player last faced.
- **Target switching follows the screen**: switching left/right steps to the next visible target in on-screen order, instead of ordering every ped in range (including ones behind the camera), which made it skip people.
- **Whole team down ends in WASTED**: when the last teammate died while P1 was down, P1 was stood up as if the teammates had been removed (the dead clone had not yet been moved to the bodies list that tick).
- **No low-health heartbeat while P1 is down**: P1 (invincible while down) is held at 55% health instead of 10%.
- **Going down in or on a vehicle**: P1 gets off a bike, scooter or a car they drive and then lies knocked out; riding with a teammate at the wheel they stay seated.
- **Too-far warning in any camera mode**: P2–P4 are warned past 30 m from P1 (and past the Dynamic camera's framing limit), and told "can't go further" when they push the stick and stop dead more than 15 m from P1. The stop distance is logged (`blocked while moving, N m from P1`).
- **P2–P4 punch whoever is in reach**: unarmed R2 now attacks the closest ped within 3.5 m instead of walking off after the lock-on target.
- **P2–P4 carjacking**: a car with a driver is preferred over an empty one up to 3 m nearer, so walking up to a car in traffic targets it rather than a parked car beside it. Weapon cycling is logged (`weapon cycle owned=...`).
- **Free-aim laser** starts at the gun muzzle and lights the spot it hits with a coloured in-world light.
- **Free-aim laser redrawn**: a smooth glowing beam (no more blocky dashes) that brightens towards the target, ending in a round dot with a dark ring and four ticks so it reads on any background.
- **Free-aim slows over people**: turning speed drops to about a third while the line crosses a person and eases back to normal past them.
- **P2–P4 melee on B / Circle**: with someone within 3 m, B / Circle (and R2 while unarmed) puts the gun away and fights with fists; the gun comes back out afterwards. With nobody in reach, B / Circle still picks things up.
- **Guns come back after a revive**: a clone that died lost its guns and could only hold fists (seen as an unnamed "Weapon"); reviving, or pressing LB / L1 with no guns, gives the loadout back. Fists are no longer counted as a gun when cycling.
- **Crouch-revive for P1 notices GTA VI's crouch**: P1 counts as crouching when their head is well below its standing height (the game's ducking flag never fired).
- **Vehicle button diagnostics**: every Triangle / Y press is logged with the clone's vehicle state, and a clone the game reports in a car with no car boards instead of doing nothing. "No car close enough" is shown when nothing is in reach.
- **P2–P4 find the car next to them in busy streets**: vehicle and ped searches only read the first 256 vehicles / 128 peds in the game's lists; busy areas hold more, so a car right beside a player could be missed ("nearest=0" in the log). The lists are now sized from the game's count.
- **P1 aiming no longer turns the shared camera**: the Dynamic camera follows how far the game camera turned each frame, and ignores P1's look stick while P1 aims (lock-on or free aim).
- **Camera control: Shared** (P1 page in the Co-op menu, `camera_control = shared`): P2–P4's right sticks also turn the Dynamic camera while they are not aiming.
- **Saved between sessions**: each player's story character (`character_P2` ...), the Dynamic camera on/off choice, camera control, and the P2–P4 pickup toggles.
- **Break-free no longer uses the immediate task clear**, the call that faulted and froze the game during car entry.
- **Revive markers for P2–P4 show when only P1 is standing**: the overlay was skipped while no teammate was alive.
- **Freeze while a clone broke into a parked car**: cancelling a car entry used `CLEAR_PED_TASKS_IMMEDIATELY`, which faulted mid break-in and froze the game; it now uses the ordinary clear.
- **P2–P4 parked cars start**: the clone driver now turns the engine on, and the window is no longer smashed when the doors can be unlocked.
- **P1 revive no longer loops**: the knock-out is cleared with `CLEAR_PED_TASKS_IMMEDIATELY`, and for 3 s after a revive the game's lingering "downed" state is healed instead of starting a new knockdown.
- **NPC aggro is load-balanced**: attackers are spread over the standing players by distance plus 10 m per attacker already on that player, so a group of enemies splits across the team instead of all staying on P1. Provoked neutral NPCs fighting within 30 m now count too. A summary (`story_probe: aggro fighters=...`) is logged every 5 s during fights.

- **P1 last stand (`p1_last_stand`, default `on`)**: while any of P2–P4 is alive, P1 goes down instead of dying, so the game never shows WASTED. A downed P1 is protected (`SET_ENTITY_INVINCIBLE`) and frozen. Dynamic Camera drops P1 from the framing and follows the living players, turning itself on if it was off. The next living player (lowest slot) gets the camera look input. P1 is revived by a teammate standing within 2.5 m for 3 seconds, by **Revive P1** on the P1 menu page, or after 5 seconds with Auto revive. If the whole team goes down, P1 is released to the game's normal death flow. A fatal one-shot is caught with `RESURRECT_PED` when possible.
- **NPC aggro sharing (`npc_aggro`, default `on`)**: every 0.5 s, NPCs that are in combat (`IS_PED_IN_COMBAT`) and hostile to the co-op group (`GET_RELATIONSHIP_BETWEEN_PEDS` dislike/hate) are pointed at the nearest living co-op player (`REGISTER_TARGET` + `TASK_COMBAT_PED`). Hysteresis and a per-NPC cooldown stop targets from flickering. `GET_CURRENT_TARGET_FOR_PED` is deliberately avoided: it faults on ordinary NPCs while holding the script lock, which freezes the game. Aggro sharing switches itself off if any of its native calls fails. NPCs aimed at a downed P1 or a dead teammate switch to someone still standing.

## [2.1.0]

Stable release for VODKA v0.7.3. Includes the gameplay changes tested in v2.0.3-beta and v2.0.4.

### Added

- Drive-by shooting, weapon cycling and shared-vehicle rumble for P2–P4 drivers, plus assisted aiming for P1 passengers.
- Controller shortcut for Dynamic Camera and six menu shortcut presets. P2–P4 keep previous weapons when receiving new ones.

### Fixed

- Improved coasting, braking, reboarding, on-foot turns and targeting. Drivers retain camera control while P1 aims or uses the 2D phone.
- Reduced repeated aiming tasks and prevented stale cleanup after seat changes to lower crash risk.

## [2.0.4]

Beta for VODKA v0.7.3. The stable release at the time was v2.0.2.

### Fixed

- P2–P4 retain camera control while driving, including when P1 carries a throwable. P1 can still aim from a passenger seat.
- Releasing the accelerator keeps the car on course. Braking uses vehicle speed to avoid switching into reverse too early.
- Reduced a recurring crash risk during co-op combat by avoiding repeated aim tasks on foot and in vehicles. Changing seats now discards pending aim cleanup from the previous seat.

## [2.0.3-beta]

> **Pre-release testing build:** Community preview toward `v2.1.0`. `v2.0.2` was the stable release during testing.

### Added

- **Controller Dynamic Camera toggle (`LB/L1 + R3`)**: toggle Dynamic Camera directly from any controller without opening the Co-op Menu.
- **Configurable Menu shortcut (`Menu shortcut` in F8 menu / `menu_shortcut` in `coop.ini`)**: six presets (`LB/L1 + D-pad Left` [new default, avoids GTA VI focus meter `L3+R3` and VISE's `RB/R1 + D-pad Left`], `RB/R1 + D-pad Left`, `LB/L1 + D-pad Down`, `RB/R1 + R3`, `L3 + R3`, and `Keyboard (F8)`).
- **Driver drive-by shooting for P2–P4**: hold `LB/L1` (or `RMB` on keyboard) to aim with the auto-aim reticle, press `RB/R1` or `B/Circle` while aiming (or `LMB`/`G` on keyboard) to fire with real finite ammunition & reload tracking when Infinite Ammo is off, and press `X/Square` (`Tab` on keyboard) to cycle firearms.
- **Persistent multi-weapon clone arsenal**: granting additional weapons/loadouts to P2–P4 from the menu now accumulates them instead of erasing the previous weapon.
- **Assisted auto-aim for P1 passenger**: when a clone (P2–P4) drives a shared vehicle, P1 uses the same auto-aim + reticle system as P2–P4 (while keeping throwables like C4 native and preserving P1's weapon wheel when holding `LB/L1` or `Tab`), keeping camera control with the driver.
- **Shared-vehicle driver rumble (`vodka-v0.7.3-coop.patch`)**: mirrors native vehicle vibration (`motor_targets`) to the clone driver's controller (XInput or PlayStation HID) while driving a shared vehicle with P1.

### Fixed

- **Re-boarding shared vehicle bug (`v2.0.2`)**: fixed P2–P4 getting placed in the back seat (or conflicting with `exclusiveDriver`) when exiting the driver seat with P1 as passenger and re-boarding the empty driver seat.
- **Driver camera control when P1 opens the phone in a shared vehicle**: cuts native look routing so P2's right stick no longer moves P1's 3D phone, and adds right-stick/mouse orbit + Look Behind (`R3`) directly to the phone chase camera.
- **Auto-aim accuracy on prone, crouching, and seated targets**: resolves real torso bones for all human NPCs (and head bone `SKEL_Head` for targets seated inside vehicles), excludes occupants of the shooter's own vehicle, and prioritizes nearby on-foot pedestrians over passing traffic.
- **P2–P4 on-foot reversal responsiveness**: tightened walk-task refresh to `35 ms` with direct straight-walk heading on sharp reversals (`> 1.2 rad`).

### Known limitations (beta)

- While P1 sits as a passenger and a clone drives, GTA VI's native passenger camera may still zoom slightly at low speeds, and P1 does not play the lean-out arm animation while native drive-by controls are suppressed.

## [2.0.2]

### Added

- **2D Phone Overlay in Dynamic Camera (`coop_phone_bridge.inl`)**: captures GTA VI's live `512×1024` cellphone render target in D3D12 and renders it as a crisp 2D picture-in-picture overlay (with 2×2 RGSS supersampling, rounded bezel, and UNORM + HDR/scRGB support) in the bottom-right corner while Dynamic Camera stays active, plus automatic fallback to pausing Dynamic Camera if no capture arrives.
- **In-vehicle 2D phone chase view**: when P1 opens the phone inside a shared vehicle in `2D Overlay` mode, holds the vehicle's chase camera pose (with render-frame velocity extrapolation) and displays the 2D phone overlay so the driver can keep driving without GTA VI switching to first-person phone view.
- **Menu setting `Phone (Dynamic Cam)`**: persisted in `coop.ini` (`phone_camera_mode`) with `2D Overlay` (default), `Pause Camera`, and `Off` modes.

### Fixed

- **P2–P4 breaking into parked cars**: secondary players now unlock locked parked vehicles (`GET_VEHICLE_DOOR_LOCK_STATUS` / `SET_VEHICLE_DOORS_LOCKED`) and remove the driver-side window (`REMOVE_VEHICLE_WINDOW`) when entering unoccupied locked cars instead of failing to open them.
- **P2–P4 boarding P1's vehicle**: prioritizes an available passenger seat in the protagonist's vehicle within 10 m unless another car is right next to the clone (< 3 m).
- **Morality / crime penalties in PvP**: disables wanted-level escalation on the shared player relationship group (`SET_RELATIONSHIP_GROUP_AFFECTS_WANTED_LEVEL`), omits P1 as bullet owner on assisted shots targeting allied clones with Friendly Fire enabled, and suppresses crime triggers during close-range clone combat (`SUPPRESS_CRIME_THIS_FRAME`).

## [2.0.1]

### Fixed

- **DX12 overlay FPS drop (`shvi-idle-overlay.patch`)**: decoupled the ScriptHook VI overlay command-allocator ring from the swap-chain buffer count (using a 6-slot ring), eliminating multi-millisecond `WaitFence` GPU stalls on `Present()` when HUD bars and player tags are active (~7–9.5 ms/frame down to ~0.1–0.3 ms/frame).
- **Dynamic Camera smoothness**: synchronized camera `dt` with `GET_FRAME_TIME()` (with microsecond wall-clock fallback), tightened player tracking while keeping zoom smooth, reset stale camera poses after exiting shared vehicles or large teleports, and replaced the 6-second idle-cam poke with a balanced 20-second pulse that suppresses orbit jitter.
- **P2–P4 vehicle driving**: switched full-throttle driving to GTA VI's straight full-throttle temp action (`34`, matching P1 top speed without overwriting steering), switched foot braking to `24` (leaving handbrake `6` strictly for handbrake input), converted `SET_VEHICLE_STEER_BIAS` to speed-attenuated radians with rate-limited turn-in and fast centering for both keyboard and controllers, fixed reverse double-steering and 0 ms speed-measurement glitches, and kept stationary/coasting temp actions alive so ambient traffic AI cannot hijack the wheel.
- **P2–P4 on-foot movement**: added smooth analog walk-speed mapping (`0.25`–`2.0` + `3.0` sprint) with smoothed pace ramping and tighter navmesh lookahead (`4.5 m`) so clones move freely around walls and tight spaces.
- **Driver camera in Testing mode**: kept driver camera routing aligned with the active Testing device while preserving P1 free-aim camera control from passenger seats.

## [2.0.0]

> **Compatibility note:** `v2.0.0` migrates 4PlayersCoop from LarpCity 1.2.4 to **VODKA v0.7.3** (`x86-64-v3`). It is not compatible with LARP v1.2.4; LARP users should stay on [v1.1.0](https://github.com/vyksav/4PlayersCoop/releases/tag/v1.1.0).

### Added

- Full migration to **VODKA v0.7.3** (`skuza-oss/vodka` `bd9b7c28`) with an `x86-64-v3` fat-LTO co-op host (`vodka-coop.exe`) and updated `Play-Coop.cmd` / `scripts/launch-coop.ps1` supporting both portable and installed VODKA configurations (`launcher-config.json`).
- Simultaneous **XInput + native PlayStation HID** (DualShock 4 / DualSense) controller routing with stable slot retention across reconnects and isolated motor targets.
- **Idle overlay optimization** (`shvi-idle-overlay.patch`) for ScriptHook VI core, skipping unnecessary DX12 overlay passes when nothing is drawn.
- **Driver-owned vehicle camera control**: whichever player (P1–P4) drives the vehicle moves the vehicle camera (`Right Stick` / `R3` or `Mouse` / `C`), while P1 retains aim camera control when free-aiming from a passenger seat.
- **Pause isolation**: only P1 (on P1's assigned device) and Keyboard (`Esc` / `P`, even when assigned to another player) can open the pause menu; P2–P4 controllers cannot pause the game.
- **Passenger seat hold & voluntary wheel shuffle**: passengers remain in their seat when the driver exits and can move voluntarily to a vacant driver seat from the front passenger seat by pressing accelerate (`W` or `RT`/`R2`).
- **P2–P4 NPC carjacking**: boarding a vehicle driven by an NPC targets the driver seat and pulls the NPC out just like P1, while ally-driven or ally-reserved vehicles always place teammates in free passenger seats.
- **Story Characters skin swapping**: direct 64-bit ModelKey spawning for Jason and Lucia (with accurate protagonist default labels and in-place spawning) plus async PersChar + ModelKey fallback for unlocked story characters.
- `F6` shortcut for Dynamic Camera (`Shift+F6` preserves VODKA's cursor lock) and live movement while the Co-op Menu is open.
- Automated Rust unit tests (`gameinput::`, `first_person_fov::`) integrated into the release build alongside all CTest suites (`shvi_tests`, `trainer_logic`, `overlay_warp_*`, `coop_regression`).

### Changed

- Clones now spawn directly in formation during creation instead of teleporting after spawn, avoiding a game-thread stall on VODKA.
- VODKA's custom first-person FOV scene hook is reserved for ScriptHook VI in co-op mode so Dynamic Camera installs cleanly on startup.
- Paired Windows x64 and Corresponding Source packaging (`scripts/upstream.json`, `prepare.py`, `stage.py`, `build.py`, `bundles.py`, `package-release.py`) now targets VODKA v0.7.3 with consolidated patches, vendored Rust dependencies, and updated third-party notices (`VODKA`, `libdeflate`, `Opus`).

### Fixed

- Fixed a VODKA deadlock/crash when borrowing an NPC's appearance (`Change appearance (NPC) [Beta]`) by skipping the blocking task-teardown path in `SET_ENTITY_COORDS_NO_OFFSET` (`keepTasks=true`) and transforming the clone in-place at its own position.
- Fixed the NPC appearance picker (`Beta`) missing nearby NPCs past ped pool index 128, double-confirming on controller open, or dropping fast keyboard taps, and increased scan radius to 35 m.
- Fixed inverted Jason/Lucia model-key constants so Story Characters labels and spawns match the active protagonist.
- Fixed P1 displacing a clone driver or taking over the wheel automatically when a clone driver exits a shared vehicle.
- Fixed P2–P4 boarding NPC-driven vehicles as passengers instead of carjacking the NPC driver.

## [1.1.0]

### Added

- Configurable health bars for P1–P4 on the side HUD, overhead or both. Bars can be hidden independently of player tags.
- Ammo Display with total ammunition, reload, unarmed and empty states. Optional Infinite Ammo gives P2–P4 unlimited reserve while retaining reloads.
- Persistent Friendly Fire and manual or automatic P2–P4 revival settings. Manual revival is the default.
- Q/E target switching for keyboard and mouse players in P2–P4, on foot and as passengers.
- Solo Dynamic Camera and single-device Testing through the standard launcher.
- Paired Windows x64 and Corresponding Source packaging with pinned dependencies, automated regression checks, file inventories, checksums and shared build provenance.

### Changed

- Dynamic Camera starts with the first clone and restores the original camera after the last removal. Manual overrides apply during the current session.
- The Mod Menu has a new visual design with compact headings and separators that group player controls, display settings, gameplay options and secondary features. Player numbers stay consistent across creation, removal, revival, Testing, tags and targeting.
- Downed clones leave the active team. Their bodies remain available for revival or removal while present. After P1 respawns, team reunion, revival and camera recovery happen in stages.
- The launcher verifies the host, ScriptHook core and plugin as a matched set using co-op ABI 1.8 and package hashes.

### Fixed

- Restored keyboard access at startup and for P1 with a controller selected. Assigning keyboard and mouse to a clone now excludes P1 immediately, including after creation and shortcut changes.
- Device shortcuts respect reservations and save assignments. Disappeared actors release devices while pending spawns and revivable bodies keep theirs.
- Creation now guards against duplicate late spawns, allows retries after confirmed failures and isolates unresolved requests to their original slot.
- Removal immediately excludes departing clones from play and indicators, waits for a valid script context and supports retries and late confirmation. Cleanup diagnostics include timing and ownership information.
- Borrowed NPCs regain their original behavior and relationships. Story character removal checks identity. Appearance changes track the outgoing actor until cleanup completes.
- Player tags stay visible while the menu is open. Overlay fallback keeps the menu usable when possible and releases input if rendering stops.
- Auto-aim tracks crouching teammates, skips animals and ranks eligible teammates and NPCs consistently. Directional switching no longer skips NPCs or repeats while the stick is held. Friendly Fire targeting handles crowded areas and standard-camera interactions.
- P1 releases aim on equipment changes and retries unconfirmed aim poses. On-foot firing works independently of the pose and uses the weapon muzzle when available.
- Clone firing now checks native ammunition consumption before applying assisted damage, including the last round. It guards against duplicate hits and ammo deductions, blocks empty or unreadable stock with Infinite Ammo off and avoids refills on equip retries.

## [1.0.0]

See the [original release notes](https://github.com/vyksav/4PlayersCoop/releases/tag/v1.0.0).
