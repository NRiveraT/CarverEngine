# Working on Carver

Open **CarverEngine** as the workspace root. Start a new session there to pick up project instructions. The [working agreement](AGENTS.md) and [engineering standard](ENGINEERING.md) apply to humans, Codex and Claude Code. The repository holds the durable record.

## Find the right information

| Need | Start here |
|---|---|
| Resume work | `.\Carver.cmd brief`, then [current task](STATUS.md) or [queue](TASKS.md) if needed |
| Locate code and owners | [Architecture](ARCHITECTURE.md) and the relevant source files |
| Understand a choice | [Decisions](DECISIONS.md) and [roadmap](ROADMAP.md) |
| Change implementation or fixtures | [Source rules](src/AGENTS.md) or [test rules](tests/AGENTS.md) |
| Create or review character motion | [Animation procedure](.agents/skills/carver-animation/SKILL.md), [exercises](.agents/skills/carver-animation/references/exercises.md) and [clip checks](.agents/skills/carver-animation/references/carver.md) |
| Run a check | [Command guide](tools/workflow/README.md) and `.\Carver.cmd --help` |

## Scope a change

Write down the behavior, affected files and smallest check. For a change spanning subsystems, add the dependency order, compatibility risk and rollback point to the active task. Keep the plan there until the change lands. Capture a durable decision only when it affects later work.

A useful task request is “Check why actor 257 disappears. Inspect both discovery and creation. Prove creation, placement and cold reopen on a disposable project. Preserve all existing definitions and report any remaining limit.”

## Choose the smallest useful check

Run from the repository root in PowerShell. Match the build to the source under review. The local command adapter uses Python 3.12+ and Git. Native builds also need the local Windows toolchain and configured dependencies.

| Change | Start with | Evidence to retain |
|---|---|---|
| Documentation | Follow changed links and verify example command names with `.\Carver.cmd --help` | Resolved paths, relevant command output |
| Local workflow | `.\Carver.cmd self-test` | Result and affected behavior |
| Existing regression | `.\Carver.cmd build checks` then `.\Carver.cmd run-tests` | Named cases, valid controls, source inventory |
| Read-only inspection | `.\Carver.cmd inspect-level MiningPlazaV3 --id shape:3` | Typed ID, revision and authored values |
| Limits | `.\Carver.cmd limits C02 C49` | Reviewed source changes plus a separate boundary test |
| Editor or runtime | Use the matching native checks in the command guide | Actual edit, undo, save or gameplay assertions appropriate to the change |

## Finish and resume

Review the scoped diff including new files. Record the check, outcome, evidence path and residual risk. Keep unrelated changes out of commits. A failed control or missing sample leaves the result inconclusive. Update STATUS.md for the next session when handing off implementation. Update TASKS.md only when evidence changes a task's state. No separate transcript is required.

## Optional shortcuts

| Purpose | Codex | Claude Code | Shared procedure |
|---|---|---|---|
| Review the requested change | `$carver-review` | `/carver-review` | [Review](.agents/skills/carver-review/SKILL.md) |
| Prepare a short restart note | `$carver-handoff` | `/carver-handoff` | [Handoff](.agents/skills/carver-handoff/SKILL.md) |
| Author or review character motion | `$carver-animation` | `/carver-animation` | [Animation](.agents/skills/carver-animation/SKILL.md) |

Review and handoff default to reporting in chat. For character motion, follow the animation procedure even when no shortcut was typed. If project skills are unavailable, open the linked procedure directly. The same instructions apply. Keep personal data, credentials and machine-specific settings out of shared Markdown.

## Maintaining the guidance

Keep the essentials in [AGENTS.md](AGENTS.md). The [Claude entry point](CLAUDE.md) imports it on Windows. Store specialized rules close to the affected files. Each Claude skill points to the same procedure used by Codex. Edit the shared procedure once. A Markdown rule guides a reviewer. Enforce a repeatable invariant with a test.

This layout follows the [AGENTS.md convention](https://agents.md/), [Codex project instructions](https://learn.chatgpt.com/docs/agent-configuration/agents-md), [Codex skills](https://learn.chatgpt.com/docs/build-skills), [Claude Code project instructions](https://code.claude.com/docs/en/memory) and [Claude Code skills](https://code.claude.com/docs/en/skills).
