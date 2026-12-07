# Issue tracker: GitHub Issues, with local planning notes

A feature's spec and its slices live as GitHub Issues on
[trillek-team/trillek](https://github.com/trillek-team/trillek/issues), managed with the `gh` CLI. Planning that comes
before a spec (maps, their decision tickets and research) and the unscheduled backlog stay local markdown under
`.scratch/`, which git ignores.

## Specs and slices on GitHub

- **A spec is a parent issue**, titled by what the feature delivers (`A programmable airlock`), never by a phase number:
  that numbering lives only in local planning notes and means nothing to others. Its body is the spec, or past about
  100 lines an **index**: the problem, the solution, a Sections table, out of scope and notes. Each topic is then a
  comment on the parent (`## Spec: <topic>`), with its user stories next to its implementation decisions, and the
  index's table links each comment. Testing decisions get their own section.
- **A slice is a sub-issue** of the spec's parent issue, titled by what it builds. Its body opens with a `Spec:` line
  linking the parent and naming the section comments it implements, with the parts it needs in parentheses (`Spec:
  [spec](…/issues/1). Read: [Programs](…#issuecomment-…) (The Boot ROM), [Testing](…#issuecomment-…) (seam 5).`), so
  an implementer reads only those. The line after it says the ticket's Settled answers win over the spec, and that a
  linked section is opened only where they leave a question. Then **What to build**, **Settled** and **Acceptance
  criteria** (a checklist).
- **Blocking uses GitHub's native relationship** ("blocked by"), not a line in the body:
  `gh api repos/trillek-team/trillek/issues/<n>/dependencies/blocked_by -F issue_id=<blocker's id>`. Sub-issues are
  added with `gh api repos/trillek-team/trillek/issues/<parent>/sub_issues -F sub_issue_id=<id>`. Both take the
  issue's database `id`, not its number. Refer to another issue as `#<n>`.
- A spec or ticket that relies on a Framework capability (a loader, a shape type, a file format) names where in the
  Framework it was checked, so a claim like "a mesh collider from its `.obj`" is caught while slicing rather than
  mid-implementation.
- Links in an issue must resolve on GitHub: never link a `.scratch/` file. Name a planning decision or backlog item by
  its title instead.
- A slice is one session's work: build it on a branch, review it, merge it by pull request (`Closes #<n>`), and stop.
  The next slice is any open sub-issue whose blockers are all closed, lowest number first.
- When a slice is done, its implementer comments on the issue with a **Code** bullet: each file it added or reshaped
  and what it holds. The next slice's implementer reads those comments on the issues it is blocked by first, as the
  map of the code to change.
- Triage state is a label (see `triage-labels.md`). A spec and its slices are published `ready-for-agent`.

## When a skill says "publish to the issue tracker"

- A spec or its slices: create GitHub issues as above, with `gh issue create -R trillek-team/trillek` or `gh api`.
- Work that belongs to no feature goes to the local backlog: `.scratch/backlog/issues/<NN>-<slug>.md` with
  `Status: needs-triage`, and a row in the **Open** table of `.scratch/status.md`.
- Research findings go to `.scratch/<feature-slug>/research/<slug>.md`, next to the map they serve, not on a branch.

## When a skill says "fetch the relevant ticket"

`gh issue view <n> -R trillek-team/trillek --comments`. Then read the comments of the issues it is blocked by (their
**Code** bullets map the code), and only the parts of the spec sections its `Spec:` line names where its Settled
answers leave a question. Open the spec's parent issue only for context those sections lack. A local file path (a
backlog item, a map ticket) is read directly.

## Tracking follow-ups and known limitations

When an implementer flags a known limitation, deferred work or a crash risk, file it immediately: a sub-issue of the
feature's parent issue (`ready-for-agent` or `needs-triage`, with any blocked-by link) if it belongs to the feature,
otherwise a local backlog item. An unfiled follow-up is invisible and surfaces later as a surprise blocker.

## When a feature is done

When its parent issue's last sub-issue is closed:

1. Fold what lasts into the area's file under `docs/design/` (see its README): the rules a Player now meets and the
   numbers. What the feature left out was its scope and is dropped, unless it is hard to reverse, when it is an ADR.
2. File every follow-up still only in an issue's comments as a backlog item, and point the design file's **Open**
   section at it.
3. Add the feature under **Done** in `.scratch/status.md`, close the backlog items it drew in, and close the parent
   issue.

The local feature directory (its map, decision tickets and research) can then be deleted. So can a closed backlog
item: `status.md` keeps a line for it.

## The backlog

`.scratch/backlog/` holds everything wanted but not yet part of a feature: what's left to move from TEC, and ideas
ruled out of a feature. `.scratch/status.md` is its one index: every open item ordered by what to do next, with its
blocker, effort and value, plus what has shipped, the Framework issues Trillek waits on, and what from TEC is not
ported. Each item is `.scratch/backlog/issues/<NN>-<slug>.md` with `Status: needs-triage` until someone schedules it.
When an item becomes a feature or joins one, link the feature's parent issue from it and set its `Status:` to say so.

Work that belongs in the Framework goes to its GitHub issues (`gh issue create -R adam4813/game-framework`, labeled
`bug` or `enhancement` plus `needs-triage`), not here, and gets a line under the **Framework** heading of
`.scratch/status.md`. If Trillek has its own follow-up once the Framework change lands, that follow-up is a backlog
item with a `Blocked by: game-framework#NN` line.

## Wayfinding operations

Used by `/wayfinder`. Planning stays local: the **map** is a file with one **child** file per decision ticket.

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
- **Destination**: name the decisions, not the deliverable: "Nothing left to decide for the spec", followed by what
  the feature delivers. Writing the spec is what happens after the map, not part of its destination.
- **Handoff**: a map's last step is the handoff, not a ticket. When the frontier and **Not yet specified** are both
  empty, run `/to-spec`, then `/to-tickets`, in one unbroken session; both publish to GitHub as above. Never chart
  "assemble the spec" or "slice it" as a ticket or as fog: it decides nothing the conventions here don't already
  settle. A map collects what that session needs to know under a **Handoff notes** heading. What does vary per
  feature, such as which pieces land in the Framework and the order its PRs merge in, is a decision ticket of its own.

### Conventions every handoff follows

- **Two repos.** Framework slices go to the Framework's tracker, `d:/src/prototypes/pinball/.scratch/<feature>/issues/`,
  written without assuming Trillek. Trillek slices are GitHub sub-issues as above. Blockers across repos are named in
  the issue body (an absolute path or a `game-framework#NN`), since GitHub can't link them.
- **Specs.** One per repo. Implementation decisions state the final decided contract and name the resolved planning
  decisions for the why; slices link their spec section rather than repeating it.
- **Acceptance baseline.** Every slice: a clean Debug build with no new warnings. Every Trillek slice: a Flecs REST
  check and a screenshot. GTest on logic systems as a guideline, not a norm. A feature adds to this only where a
  decision ticket says so.
