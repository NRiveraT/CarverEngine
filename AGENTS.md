# Carver working agreement

The owner's current request sets scope. This file is shared by Codex and Claude. Work in the Carver checkout that owns the task.

## Start small

1. For engineering work, run `.\Carver.cmd brief` from the repository root. If unavailable, read [STATUS.md](STATUS.md) and the relevant [TASKS.md](TASKS.md) row. A question or review does not start the next task.
2. Confirm the branch, base, staged, unstaged and untracked changes. Preserve other people's work. One writer per checkout. Use short branches outside Temp. Never clean, switch or merge a dirty checkout to simplify a check.
3. Identify the expected behavior and smallest useful test. Open the owning code and relevant guidance only. Use local commands for repeatable work. Keep full logs local. The owner decides creative questions, Fable normally integrates and Codex checks milestones. Avoid duplicate implementation and external transfers.

## Agent use and token budget

Work solo by default. Use normal mode with Ultracode off. Prefer high reasoning effort for difficult decisions. Follow the session's delegation permissions.

- Routine fixes, implementation, builds and tests stay with the main agent. Only the assigned writer edits files, integrates and commits.
- For investigation, use a targeted local check or existing evidence first. Delegate only when it saves time or context. Use at most two read-only helpers per investigation. Use a second only for an independent question.
- For an independent review, use one read-only reviewer. If Codex or Fable is already checking that milestone, count that review and skip a duplicate.
- Get explicit owner approval for a large parallel audit or Ultracode. Agree on scope and agent budget first.

Give each helper one question, the relevant paths or revision and a stopping point. Ask for a short finding with evidence and any uncertainty. Helpers use the existing checkout and cannot delegate. Reuse findings until inputs change. Avoid automatic retries. When usage runs low, skip optional helpers and checkpoint.

## Engineering rules

Follow the [Carver Engineering Standard](ENGINEERING.md) for design, code and review. Read the applicable section before changing behavior. Use established engine terminology and existing APIs. Explain departures with evidence. Keep game content and rules in the selected project. Prefer one source of truth.

- Keep scalable budgets configurable. Preserve format, device, arithmetic and automation safeguards. Report refusals and quality changes.
- Identify level elements by kind and ID within their level. Keep protected data inspectable. Apply authorized changes through the editor's validation and undo path. Never test destructive operations on originals.
- For character animation, read the [animation skill](.agents/skills/carver-animation/SKILL.md) before authoring, fitting or reviewing a move. Verify the rig and reference. Label creative assumptions and missing evidence. Only claim in-game results observed in Play.
- When editing [source](src/AGENTS.md) or [tests](tests/AGENTS.md), follow that directory's guidance even from the root. Consult [architecture](ARCHITECTURE.md) for ownership and [decisions](DECISIONS.md) for settled tradeoffs.

## Verification and finish

Use [the command guide](tools/workflow/README.md) for builds and checks. Until move tests are isolated, use `.\Carver.cmd run-tests` on a matching build. Avoid raw CTest and test binaries against authored data. Check documentation links and examples for documentation-only changes.

Review the scoped diff. Report the behavior, result, evidence path and remaining risk. At an implementation handoff, update the [restart record](STATUS.md) and advance the queue only against evidence. Preserve your work on the authorized branch or identify what remains uncommitted.

## Code review rules

Prioritize data loss, cross-project writes, stale revisions, broken compatibility and gameplay regressions. Cite a file, trigger, effect and test for each finding. Separate observed failures from hypotheses. See [contributing](CONTRIBUTING.md) for the review and handoff shortcuts.
