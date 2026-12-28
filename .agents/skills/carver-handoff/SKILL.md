---
name: carver-handoff
description: Prepare a concise restart note when the owner requests a Carver handoff, a fresh session or an end-of-task checkpoint.
---

# Prepare a Carver handoff

Use the live repository and [current record](../../../STATUS.md). Report in chat by default. A handoff request alone does not authorize a branch change, commit, cleanup, message to another person or new agent.

1. From the repository root, run `.\Carver.cmd brief` if available. Confirm the checkout, branch, HEAD and relevant staged, unstaged and untracked work. Separate the integration candidate from the actual checkout.
2. Find the specific report or log that supports the result. Distinguish prior evidence from checks run on this revision. Identify an unverified or stale result explicitly. Avoid rerunning a build solely to prepare a note.
3. Return a short restart note in the following form.

- **Task and owner** — ID, requested outcome, active writer or unclaimed.
- **Starting point** — checkout, branch, commit and relevant local edits.
- **Result** — changed files, check, observation and evidence path.
- **Risk** — pending work, unrelated changes to preserve or a concrete blocker.
- **Next action** — one bounded step and what would prove it complete.

For an authorized repository handoff, preserve unrelated entries in the record and its `## Current task` heading used by the command adapter. Update [the queue](../../../TASKS.md) only for a verified state change. Confirm the brief reflects the saved note.
