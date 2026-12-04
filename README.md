# Mars LFG

> *Mars is hiring.* A first-person survival game on a Martian claim, built in four days by Steve Martineau (Prophète) and a crew of AI agents.

**Play it / get it on itch.io: https://prophetieproduction.itch.io/mars-lfg**

[![Mars LFG cover](https://img.itch.zone/aW1nLzMyMjg4MTM3LnBuZw==/original/xskrb2.png)](https://prophetieproduction.itch.io/mars-lfg)

![Fuelling the return ship (in-game)](https://img.itch.zone/aW1hZ2UvNTM2Njc1MS8zMjI4ODE0My5wbmc=/original/xnOged.png)

*In-game: fuelling the return ship. More screenshots and the trailer are on the itch.io page.*

## What it is

You are Elias, alone on **AP-1**, a small industrial claim on Mars. The rest of the crew is leaving, the capsule is your bed, and the radio is already talking. Your job: wake the ice drills, make fuel at the refinery, keep the truck and your suit running, fill the return ship, and **lift off before the storm closes the window**. No clock on screen: you read the sky, listen to the radio and decide when to leave.

- Windows, first person, Unreal Engine 5.9.
- Three shifts: **Exploration** (fair weather), **Survival** (recommended), **Extreme** (the storm is there from day one).
- English and French, remappable keys, gamepad supported.
- Made for the **2026 Epic AI MegaJam** (12 to 15 November 2026). Subtitle: *Steve's Cut*.

## Versions

| Version | What it is | Download |
|---|---|---|
| **v0.64** | **Stable.** The playable build: start to mission report. | [v0.64 release](https://github.com/ProphetieProduction/Mars-LFG/releases/tag/v0.64) |
| **v0.69 (beta)** | Work in progress: storm and weather pass, textured rocks and city, new truck cab, rescue and map. May be rougher than the stable. | [v0.69 pre-release](https://github.com/ProphetieProduction/Mars-LFG/releases/tag/v0.69) |

The builds are Windows 64-bit zips, attached to the GitHub Releases of this repository (they are far too large for git). The same builds are on [itch.io](https://prophetieproduction.itch.io/mars-lfg).

## How to run it (Windows 10/11, 64-bit)

1. Download the zip of the version you want from Releases and unzip it.
2. Double-click `MegaJam2026.exe` (the internal project name is still *MegaJam2026*). No installation needed.
3. The game is not code-signed, so Windows SmartScreen may warn you: choose *More info*, then *Run anyway*.
4. Pick a language and a shift in *New game*.

Basic controls (everything is remappable in *Settings > Keys*): WASD (or ZQSD) to move, mouse to look, Space to jump, Shift to sprint, `E` to use, `Tab`/`C` for the wrist computer (Garf), `R` to answer the radio, `F` to deploy a kit or blueprint, `M` for the map, `F5`/`F9` to quick save/load. Full tables are on the itch.io page.

## What works, and what does not (yet)

Honest status, since this was a four-day jam build:

- Works: the whole loop from the capsule to lift-off and the mission report, the three shifts, the truck (driving, fuel, wipers), drills and refinery, ice-to-fuel chain, suit air, the storm and the dust wall in Extreme, radio stations and voices (EN/FR), save/load, settings, gamepad.
- Measured on the author's PC with PresentMon on v0.64: about 69 fps average, 54 fps 1% low, over a ten-minute capture. Your mileage will vary.
- Rough edges: some HD 3D assets sit on the ground badly (they can look like they float), the jump animation is basic, a few city buildings are still untextured, and parts of the v0.69 beta were still waiting for in-game validation when the jam ended.
- Not in this repository: the Unreal `.uasset` content (meshes, textures, audio, maps, about 1.7 GB). See *Building from source* below.

## How it was made

One designer, a crew of AI agents, and no studio. **Steve Martineau** (Prophète, Prophétie Production) gave the vision and the taste, and decided what stayed in. The agents did the building:

- **Claude Code** wrote most of the game code (C++), the interface, the texts and the layout.
- **Grok Build / Grok CLI** ran parallel code passes in the last two days (truck, worker robots, suit animation hooks, weather, air and rescue, site map, fixes).
- **Grok Bot** ran the studio agents that coordinated the work (architecture, art direction, writing, declarations). They are part of the **Grok Engine**, the studio's agent workshop: see [prophetieproduction.com](https://prophetieproduction.com).
- Art, sound and video came from generative tools declared on the itch.io page: Tripo, Hyper3D Rodin and Meshy (3D), Blender (procedural scripts, in `Project/Outils/Blender`), ElevenLabs through fal (voices, sound effects, music), Google Lyria (music), Kling (animated portrait loops), ComfyUI (portraits), Grok Imagine (images and clips).

All AI use is disclosed on the [itch.io page](https://prophetieproduction.itch.io/mars-lfg) (tools, what each one made, and what was sourced).

## Repository layout

```
Project/
  MegaJam2026.uproject      Unreal Engine 5.9 project file
  Source/MegaJam2026/       The game, in C++ (gameplay, world, sky and storm, UI, audio, tests)
  Config/                   Engine, game and input settings
  Content/Data/             Game data in JSON: site plan, radio, voices, storm, calendar, texts (en/fr), credits
  Content/Fonts/            Font licences (the font files ship inside the builds)
  Outils/                   Python / PowerShell tools used to build and import assets (Blender, Unreal, packaging)
```

## Building from source

You need Unreal Engine 5.9 on Windows. This repository holds the code, configuration, data and tooling. The binary `.uasset` content, the UI images and the fonts are **not** in git (size, and this repo only takes text). The imported 3D, audio, UI images and fonts are only shipped inside the playable builds. So to **play**, use the builds in Releases. To **read how it works**, start with `Project/Source/MegaJam2026/` (`MJGameMode.cpp`, `MJWorld.cpp`, `MJSky.cpp`, `MJMission.h`).

The tools in `Project/Outils/` are the scripts as they were used during the jam. Some still point to the jam machine's folder layout (`C:\MarsLFG\...`); adjust the paths before running them.

## Credits

- Built by **Prophétie Production**: Steve Martineau (Prophète) and his agents. Code written by Claude in Claude Code, with Grok Build passes at the end.
- **Inspired by SpaceX.**
- In-world company: **G.a.r.f.i.e.l.d.** Enterprises Ltd. (fictional).
- Unreal Engine 5.9 and template mannequin animations: Epic Games (Unreal Engine EULA). Typefaces Chakra Petch and Share Tech Mono, SIL Open Font License 1.1.
- Thanks to Epic Games and everyone behind MegaJam 2026, and to the jam partners for the tools they offered: Tripo, Meshy, Hyper3D Rodin, Rokoko, fal, PBRgen, We Love Indies, Reallusion, Anthropic and SpaceXSI.

## Links

- Game: https://prophetieproduction.itch.io/mars-lfg
- Studio site: https://prophetieproduction.com

## License

No open-source license has been chosen yet. Until one is added, all rights are reserved by Steve Martineau (Prophétie Production): you can read the code here, and play the game from the builds, but please do not redistribute them.
