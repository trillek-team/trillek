# Design

How the game plays today, area by area. Each file is the lasting record of the features built so far: the rules a
Player meets and the numbers they play by.

| File | Covers |
|---|---|
| [Building](building.md) | Structures and Parts, Build, Remove and Wire mode, the Part types, Part state and Doors |
| [Computers](computers.md) | Computers and Devices, wiring them, Focus, what a Computer keeps across a restart |
| [Multiplayer](multiplayer.md) | Offline, Hosting and the Dedicated Server, joining, Sessions, pausing online, the Save |
| [The hub](hub.md) | The world a new game starts in: the Seed, hub blocks, its Doors, Lamps and decor |
| [Interface](interface.md) | The Start screen, the Pause menu, Settings, the HUD, the cursor rule and the controls |

## How this fits with the other docs

- [The game brief](../game-brief.md) says where the game is going. These files say where it is.
- [`GLOSSARY.md`](../../GLOSSARY.md) defines each term. These files use the terms and don't define them again.
- [ADRs](../adr/) hold the hard-to-reverse technical decisions and their reasons. These files link to them.
- The backlog (`.scratch/status.md`, with an issue per item under `.scratch/backlog/`; see
  [the issue tracker](../agents/issue-tracker.md)) holds what is wanted and not built. Each file's **Open** section
  links its items there.

## Keeping it current

A feature's spec and slices (GitHub issues; see [the issue tracker](../agents/issue-tracker.md)) are a workspace for
building it. When its last slice is done, fold what lasts into the file for its area (new rules and new numbers), file
any follow-ups in the backlog, and close the spec's issue. What a feature left out is that plan's scope, not a lasting
decision: it goes nowhere, unless it is hard to reverse and had real alternatives, when it is an ADR. A change that
alters a rule here updates the file in the same commit.

Each file has two sections:

- **How it plays**: the current behavior, written as rules, not as the history of how it got there.
- **Open**: links to backlog items. Detail lives in the item, not here.
