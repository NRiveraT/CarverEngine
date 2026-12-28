---
name: carver-review
description: Review a specified Carver diff, branch or proposal for concrete defects and missing evidence. Use for requested reviews and milestone checks.
---

# Review a Carver change

Work from the Carver repository. Keep the review read-only unless the owner also requests implementation. Use the current request to bound the review.

1. Identify the exact target. For two refs, resolve both commits and inspect their diff. For a working tree, check staged, unstaged and untracked files separately. A branch tip omits unsaved work. For a plan, distinguish assumptions from measured results.
2. Start at the changed entry point. Follow the smallest affected path to its caller, data owner and test. Use the relevant section of the [standard](../../../ENGINEERING.md). Check preservation of existing saves, project boundaries, object lifetimes, undo, and limits where the change affects them.
3. Match evidence to that revision and configuration. Treat existing baseline failures separately from newly introduced regressions. Follow the [test precautions](../../../tests/AGENTS.md). If a test could alter authored files, use verified disposable inputs or report the missing evidence.
4. Lead with defects ordered by impact. For each, give the file and line or plan section, trigger, consequence and smallest confirming test. State whether it blocks the next step. If no defects are substantiated, say so and name any untested area.

Keep the report concise. Avoid repeating the plan, copying logs or recommending a redesign without a concrete failure.
