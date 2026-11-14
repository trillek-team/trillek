# Games and Shared Modules sit side by side at the repo root

**Superseded** by [ADR 0006](0006-features-own-their-roles.md) on 2026-11-14: code is now organized by feature under
`src/`, with role-specific halves in each feature's `server/` and `client/` directories.

The repo has three sibling top-level directories: `shared/`, `client/`, and `server/`. There is no `src/` wrapper and no
`common` library. Each directory has its own `CMakeLists.txt` and tests, and can hold its own `GLOSSARY.md` and
`docs/adr/` if it grows a distinct context.

A Module goes in `shared/` only when both Games need it; otherwise it lives in the Game that uses it. A Module two Games
need is promoted rather than duplicated, the same boundary rule the Framework uses.

Root-level targets keep the shape familiar from legacy TEC and make per-target docs and ownership obvious. A `src/`
wrapper would add a level of nesting with nothing else beside it.
