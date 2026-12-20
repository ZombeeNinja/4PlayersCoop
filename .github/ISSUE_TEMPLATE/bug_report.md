---
name: Bug Report
about: Report a bug or crash in the 4 Players Co-op Mod
title: "[Bug]: "
labels: bug
---

## Description
A clear and concise description of what happened.

## Steps to Reproduce
List the steps from launch to the failure. For co-op, start with `Play-Coop.cmd`.
- **Exact step or scene where it happens:**
- **How often it happens:** (e.g., every time, 2 out of 5 attempts, or once so far)
- **Exit code, if shown:**

## Expected Behavior
What you expected to happen instead.

## Setup Details
Examples of compatible setups: 4PlayersCoop v2.1.0 + VODKA v0.7.3, or 4PlayersCoop v1.1.0 + LarpCity 1.2.4.

- **Exact 4PlayersCoop version:**
- **Host name and exact version:**
- **Game build:**
- **GPU model and driver version:**
- **Number of active clones when the issue happened:** (0 / 1 / 2 / 3)
- **Devices and player assignments:** (e.g., P1 keyboard, P2 PS4 controller, P3 Xbox controller)
- **Using Parsec / remote play?** (Yes / No)
- **Using Beta NPC / Story Character skins?** (Yes / No)

## Startup or Loading Crashes
Compare the two setups using the same host version, game build, and scene. Choose `Not tested` for any check you haven't run.

- **Does the host without 4PlayersCoop reach the same scene without crashing?** (Yes / No / Not tested)
- **Does the crash reproduce at the same point when launched with `Play-Coop.cmd`?** (Yes / No / Not tested)

## Logs
Attach only relevant excerpts from the same run. Remove personal paths and identifiers before posting.

- **4PlayersCoop v2.1.0:** `runtime/logs/play-coop-*.out.log`, `runtime/logs/play-coop-*.err.log`, and `runtime/logs/play-coop-*.shvi.log`. If the last file is missing, use `runtime/shvi/shvi.log` if it contains output from that run.
- **4PlayersCoop v1.1.0:** `profile/logs/play.log` and `runtime/shvi/shvi.log`.
- **Crash log:** Include an excerpt from `crashes.log` only if it exists for that run.
