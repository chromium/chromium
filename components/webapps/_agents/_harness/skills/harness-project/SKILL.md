---
name: harness-project
description: >-
  Orchestrates multi-CL Chromium projects end-to-end across Design, Execution
  Plan, stacked-branch Milestone implementation, and holistic Big-Picture Chain
  Review. Use when driving a feature, refactor, or migration from problem
  framing or an approved design through a reviewable stacked CL chain. Don't
  use for single-CL fixes, standalone document drafting without execution
  orchestration (use harness-doc-writer), or maintaining AGENTS.md links and
  harness rules (use harness-updater).
---

# Harness Project Orchestrator

## Orchestration Model

Upfront Design approval unlocks autonomous planning, stacked-branch
implementation, and chain review. Keep planning and audits separate from edits:

1. **Explore:** Use a read-only subagent (or direct investigation) before
   locking assumptions.
2. **Implement:** Delegate milestone coding, builds, and tests to a
   write-enabled subagent, or the primary agent if none is available.
3. **Audit:** Run `chromium_design_reviewer` on Designs and Plans, and
   `code_reviewer` on diffs and the stack. Give substantive reviews the full
   artifact or diff, and ask for simpler or clearer alternatives and refactors.
   Route findings to the implementer instead of editing inside a reviewer.

## Phase 1: Collaborative Design & Human Gate

If invoked with an approved Design, skip to Phase 2. Otherwise, collaborate with
the human:

1. **Ground the Problem:** Anchor problem statements in concrete architectural
   defects, such as representable invalid states or repeated manual fixes.
2. **Verify Assumptions:** Use a read-only subagent (or direct investigation) to
   verify non-obvious IPC, threading, or platform assumptions.
3. **Draft and Critique:** Follow [DESIGNS.md](../../DESIGNS.md) and the Fresh
   Review Gate in [harness-doc-writer](../harness-doc-writer/SKILL.md) to draft
   the Design and run its fresh `chromium_design_reviewer` pass.
4. **Human Gate:** Stop for human review (and Gerrit review if uploaded) until
   approved.

## Phase 2: Autonomous Execution Planning

Once the Design is approved, author the Plan using [PLANS.md](../../PLANS.md)
and follow the Fresh Review Gate in
[harness-doc-writer](../harness-doc-writer/SKILL.md) with a fresh
`chromium_design_reviewer` pass (checking `PLANS.md` and
[REVIEWS.md](../../REVIEWS.md) milestone CL-split and testability criteria).
`Changes requested` (once applied), `Nits`, and open clarifying questions
outside `Blocking` do not require another fresh review round or pause autonomous
execution; skip human Plan review unless requested, and return to Phase 1 if
planning exposes a Design flaw or a simpler Design.

## Phase 3: Inner Loop: Serial Stacked-Branch Execution

Execute dependent milestones serially so each builds on a verified parent:

1. **Branch:** Branch Milestone 1 from `origin/main` (or the parent Design or
   Plan branch), and track each child branch via
   `git branch --set-upstream-to=<parent-branch>`.
2. **Implement:** Have a write-enabled subagent (or the primary agent if none is
   available) write code and tests, build (`autoninja`), run
   `tools/autotest.py -C out/<Dir> --run-all <test-files>`, and format
   (`git cl format`). Stage explicit file paths rather than `git add -u` or
   `git commit -a`.
3. **Commit & Presubmit:** Commit staged paths following the project's CL title
   and description conventions (see the project's dev skill or `AGENTS.md`),
   then run `git cl presubmit -u --force`.
4. **Escalate Stalls:** If an implementer stalls twice on the same obstacle, try
   a stronger model or take over directly.
5. **Code Review:** Run `code_reviewer` on the full `HEAD` diff for correctness,
   Design fit, refactors, and simpler or clearer alternatives. As secondary
   context, ask it to flag weakened or bypassed existing tests and dropped
   Design invariants or gotchas. Route fixes to the implementer until approved.
6. **Update Plan:** Update checkboxes, `Surprises & Discoveries`, and
   `Decision Log` after each milestone.

If a milestone hits structural friction or breaks a planned boundary, jump to
Phase 4 instead of improvising.

## Phase 4: Outer Loop: Big-Picture Chain Review

Trigger this audit when all milestones finish or when a milestone hits a
structural snag. Run `code_reviewer` at the chain tip to inspect `git log` and
`git diff` across stacked branches (optionally paired with
`chromium_design_reviewer`):

1. **Design Fit:** Does the Design hold against code reality, edge cases, memory
   footprint, binary size, and non-obvious Design invariants and gotchas?
2. **Simplicity & Alternatives:** Would a simpler or easier-to-understand
   architecture or earlier refactor improve the chain? Flag redundant guards,
   oversized abstractions, and duplicate helpers or test doubles added during
   fixes.
3. **Testability & Guards:** Does each milestone compile and pass tests across
   platforms, guard synced files (such as via lint blocks or tests), and
   preserve earlier fixes and existing test strength?
4. **Reviewability & Splits:** Can mixed CLs split into smaller mechanical and
   behavioral CLs while staying compilable? Do CL titles and descriptions follow
   project conventions (see the project's dev skill or `AGENTS.md`)?
5. **Documentation:** Are code comments, `README.md`, and `AGENTS.md` accurate
   and concise?

Continue vs. Stop rules:

1. **Continue Autonomously:** When review recommends simplifications, Plan
   edits, CL splits, guards, or doc fixes preserving the Design, update the
   Plan, amend or split branches, update `--set-upstream-to`, cascade-rebase
   children, re-run Phase 3 on affected milestones, and re-audit.
2. **Stop and Escalate:** If code reality invalidates the Design or review
   proposes a simpler or clearer Design, stop and present options. Also stop for
   major scope trade-offs, unresolvable blockers, or actions needing human
   authority (such as Gerrit replies or `CQ+2`).
3. **Stop and Hand Off:** Once the chain passes review, stop and present a
   sitrep of the verified branches for Gerrit upload.

## Phase 5: Gerrit Iteration, Rolling Rebases & Closeout

Keep Gerrit reviews fast and prevent rebase regressions:

1. **Pre-Upload Gate, Waves & Drafts:** Run a pre-upload read-only review before
   uploading patchsets (full diff for substantive edits). Send large chains in
   bottom-up waves by `OWNERS` boundary. Verify drafted Gerrit replies against
   diffs and leave them as drafts unless asked to publish.
2. **Preserve Votes:** Amend commits in-place or group minor owner cleanups into
   a tip CL to keep `Code-Review +1` votes intact.
3. **Rolling Rebases:** When prompted as bottom CLs land (avoid unprompted
   `git fetch`), reparent the next open branch onto `origin/main` and run
   `gclient sync -D` once on that base branch. Cascade-rebase children onto
   updated parents, re-verify builds and tests, and diff tip refactors against
   their parent CL to preserve earlier fixes.
4. **Closeout:** Set `completion_date` in the Plan and Design frontmatter and
   keep `id` and `date` at the creation date. Set Plan `status: completed` with
   `Outcomes & Retrospective`, and set Design `status: implemented` with a
   proportional `Implementation Retrospective`. Run
   [harness-updater](../harness-updater/SKILL.md) to verify links and freshness.

## Gotchas

- **Over-specific review prompts:** Prompts dominated by verification checklists
  or limited to an interdiff turn a fresh review into checkbox verification. If
  a prompt focuses on confirming the author's claims, the reviewer misses
  accumulated complexity and better designs. Instead: lead with an independent
  review of the full artifact or diff. Note specific items to check (such as
  reviewer feedback) as secondary context, without pre-answering them. Reserve
  narrow interdiff checks for trivial edits (comments, formatting, renames).
  - **Bad:** "Review to verify that X, Y, and Z were addressed: no new test
    seams, invariant A holds, and comments 1-3 are fixed. Report only
    regressions or missed items."
  - **Good:** "Review the full diff of `<branch>` against its goal. Flag
    defects, unnecessary complexity, and simpler or clearer architectural
    alternatives or refactors. Also check whether the change addresses the open
    reviewer comments."
