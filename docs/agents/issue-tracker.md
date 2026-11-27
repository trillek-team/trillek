# Issue tracker: Local Markdown

Issues and specs for this repo live as markdown files in `.scratch/`. There is no remote, so there are no GitHub
issues, labels or assignees; every one of those becomes a line in the file.

## Conventions

- One feature per directory: `.scratch/<feature-slug>/`
- The spec is `.scratch/<feature-slug>/spec.md`. Past about 100 lines, it is an **index**: the problem, the solution,
  a Sections table (one row per topic: link + what it covers), out of scope and notes. Each topic lives in
  `.scratch/<feature-slug>/spec/<topic>.md` with its user stories next to its implementation decisions; testing
  decisions get their own section.
- A ticket's `Spec:` line links the index and names the sections it implements, with the parts it needs in
  parentheses (`Spec: [spec](../spec.md). Read: [Player](../spec/player.md) (Respawning), [Testing](../spec/testing.md).`),
  so an implementer reads only those. The line after it says the ticket's Settled answers win over the spec, and that
  a linked section is opened only where they leave a question.
- A spec or ticket that relies on a Framework capability (a loader, a shape type, a file format) names where in the
  Framework it was checked, so a claim like "a mesh collider from its `.obj`" is caught while slicing rather than
  mid-implementation.
- Implementation issues are one file per ticket at `.scratch/<feature-slug>/issues/<NN>-<slug>.md`, numbered from
  `01`, never a single combined tickets file
- A slice is one session's work: build it, review it, commit it, set its `Status:` to `done`, and stop. Slices are
  numbered in dependency order, so the next one is always the lowest-numbered slice not `done`.
- A `done` slice's Comments open with a **Code** bullet: each file it added or reshaped and what it holds. The next
  slice's implementer reads the Comments of the slices it is blocked by first, as the map of the code to change.
- Triage state is recorded as a `Status:` line near the top of each issue file (see `triage-labels.md` for the role
  strings)
- Comments and conversation history append to the bottom of the file under a `## Comments` heading
- Research findings go to `.scratch/<feature-slug>/research/<slug>.md`, next to the map or spec they serve, not on a
  branch

## When a feature is done

A feature directory is a workspace, not an archive. When its last slice is `done`:

1. Fold what lasts into the area's file under `docs/design/` (see its README): the rules a Player now meets and the
   numbers. What the feature left out was its scope and is dropped, unless it is hard to reverse, when it is an ADR.
2. File every follow-up still only in a ticket's Comments as a backlog item, and point the design file's **Open**
   section at it.
3. Add the feature under **Done** in `.scratch/status.md`, and close the backlog items it drew in.

The feature directory can then be deleted. So can a closed backlog item: `status.md` keeps a line for it.

## The backlog

`.scratch/backlog/` holds everything wanted but not yet part of a feature: what's left to move from TEC, and ideas
ruled out of a phase. `.scratch/status.md` is its one index: every open item ordered by what to do next, with its
blocker, effort and value, plus what has shipped, the Framework issues Trillek waits on, and what from TEC is not
ported. Each item is `.scratch/backlog/issues/<NN>-<slug>.md` with `Status: needs-triage` until someone
schedules it. When an item becomes a feature or joins a phase, link it from there and set its `Status:` to say so.

Work that belongs in the Framework goes to its GitHub issues (`gh issue create -R adam4813/game-framework`, labeled
`bug` or `enhancement` plus `needs-triage`), not here, and gets a line under the **Framework** heading of
`.scratch/status.md`. If Trillek has its own follow-up once the Framework change lands, that follow-up is a backlog
item with a `Blocked by: game-framework#NN` line.

## When a skill says "publish to the issue tracker"

Create a new file under `.scratch/<feature-slug>/` (creating the directory if needed). Work that belongs to no feature
goes to `.scratch/backlog/issues/`, with a row added to the **Open** table of `.scratch/status.md`.

## When a skill says "fetch the relevant ticket"

Read the file at the referenced path. The user will normally pass the path or the issue number directly. Then read the
Comments of the tickets it is blocked by (their **Code** bullets map the code), and only the parts of the spec
sections its `Spec:` line names where its Settled answers leave a question. Open the spec index only for context those
sections lack.

## Tracking follow-ups and known limitations

When an implementer flags a known limitation, deferred work or a crash risk, open a ticket for it immediately:
`Status: ready-for-agent` or `needs-triage` as appropriate, in the feature's `issues/` if it belongs there, otherwise
in the backlog. Add a `Blocked by: NN` line if it cannot start until another ticket completes. An unfiled follow-up is
invisible and surfaces later as a surprise blocker.

## Wayfinding operations

Used by `/wayfinder`. The **map** is a file with one **child** file per ticket.

- **Map**: `.scratch/<effort>/map.md` (the Notes / Decisions-so-far / Fog body). Its path marks it as the map; it
  carries no label line.
- **Child ticket**: `.scratch/<effort>/issues/NN-<slug>.md`, numbered from `01`, with the question in the body. A
  `Type:` line records the ticket type (`research`/`prototype`/`grilling`/`task`); a `Status:` line records
  `claimed`/`resolved`.
- **Blocking**: a `Blocked by: NN, NN` line near the top. A ticket is unblocked when every file it lists is `resolved`.
- **Frontier**: scan `.scratch/<effort>/issues/` for files that are open, unblocked, and unclaimed; first by number
  wins.
- **Claim**: set `Status: claimed` and save before any work. There is no assignee; the status is the claim.
- **Resolve**: append the answer under an `## Answer` heading, set `Status: resolved`, then append a context pointer
  (gist + link) to the map's Decisions-so-far in `map.md`.
- **Destination**: name the decisions, not the deliverable: "Nothing left to decide for the Phase N spec", followed by
  what the phase delivers. Writing the spec is what happens after the map, not part of its destination.
- **Handoff**: a map's last step is the handoff, not a ticket. When the frontier and **Not yet specified** are both
  empty, run `/to-spec`, then `/to-tickets`, in one unbroken session. Never chart "assemble the spec" or "slice it" as
  a ticket or as fog: it decides nothing the conventions below don't already settle, and earlier phases copied it
  forward from map to map. A map collects what that session needs to know under a **Handoff notes** heading. What
  does vary per phase, such as which pieces land in the Framework and the order its PRs merge in, is a decision ticket
  of its own.

### Conventions every phase's handoff follows

- **Two repos.** Framework slices go to the Framework's tracker, `d:/src/prototypes/pinball/.scratch/<feature>/issues/`,
  written without assuming Trillek. Trillek slices go to `.scratch/<effort>/slices/NN-<slug>.md`, kept apart from the
  map's decision tickets in `issues/`. Blockers across repos are absolute paths.
- **Specs.** One per repo, in the index-plus-topics layout above when past about 100 lines. Implementation decisions
  state the final decided contract and link the resolved tickets for the why; slices link their spec section rather
  than repeating it.
- **Acceptance baseline.** Every slice: a clean Debug build with no new warnings. Every Trillek slice: a Flecs REST
  check and a screenshot. GTest on logic systems as a guideline, not a norm. A phase adds to this only where a
  decision ticket says so.
