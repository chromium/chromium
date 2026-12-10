---
name: harness-doc-writer
description: >-
  Authors and refines Technical Design Documents and Execution Plans through
  fresh independent review. Use when asked to write or review a standalone
  design document or execution plan in a component harness. Don't use for
  orchestrating end-to-end multi-CL milestone implementation and chain review
  (use harness-project), or maintaining AGENTS.md links and harness rules (use
  harness-updater).
---

# Harness Document Writer

## Overview

Guides `<project>_agent` to author Designs and Execution Plans and validate them
with `chromium_design_reviewer`.

## Document Lifecycle

1. **Design First:** Author and finalize the Design first for architectural
   consensus.
2. **Plan Second:** After design approval, author the Execution Plan to split
   work into reviewable Gerrit CL milestones.
3. **Flexible Coupling:** For smaller refactors or self-contained tasks, design
   and execution planning may iterate concurrently.
4. **End-to-End Orchestration:** Once the design is approved, use
   [harness-project](../harness-project/SKILL.md) to drive Execution Plan
   authoring, stacked-branch milestones, and Big-Picture Chain Review.

______________________________________________________________________

## Authoring Workflow

### Phase 1: Preparation & Drafting

1. **Identify Target Type & Template:**
   - For a **Design**, follow [DESIGNS.md](../../DESIGNS.md).
   - For an **Execution Plan**, follow [PLANS.md](../../PLANS.md).
2. **Identify Target Paths:**
   - Place the file in the project's `_agents/designs/` or `_agents/plans/`
     directory, prefixed by creation date (`YYYY-MM-DD-<shortname>-design.md` or
     `-plan.md`) to avoid branch conflicts.
3. **Draft Proposal:**
   - Follow the template (Full or Brief Design per `DESIGNS.md`) and write prose
     in Simplified Technical English (ASD-STE100): active voice, at most 25
     words per descriptive sentence, at most 20 words per procedural step, and
     no semicolons.
   - For Execution Plans, specify milestone ordering, API or shim boundaries,
     and verification commands instead of exhaustive code dumps.
   - Use standard relative links or `src/`-root links (e.g.
     `/content/browser/...`), never `file://` URLs or `@/`.

### Phase 2: Fresh Review Gate

For high-stakes or cross-team designs, optionally run
[strategic-stress-test.md](references/strategic-stress-test.md) on demand first
(only when explicitly requested). Validate Designs and Plans against
[REVIEWS.md](../../REVIEWS.md):

1. **Spawn a Fresh Reviewer Each Round:** Start a fresh, stateless
   `chromium_design_reviewer` subagent on each round with the complete draft.
   Lead with an open-ended prompt asking for clarifying questions and simpler or
   clearer alternatives, adding specific concerns only as neutral secondary
   context (see
   [over-specific review prompts](../harness-project/SKILL.md#gotchas)).
2. **Clean-Pass Condition:** A Design or Plan passes when a fresh reviewer's
   **initial** review reports **no `Blocking` findings** (evaluated before
   making edits in that round). **`Changes requested`** findings (once applied)
   and **`Nits`** allow ending the loop after that round without another fresh
   review.
3. **Refine & Re-Run on Full Draft:** Update the draft to address `Blocking`
   findings, `Changes requested`, and helpful `Nits`, and prune accreted prose
   obvious to a competent Chromium engineer while keeping brief inline context
   on cross-references. If you delegate an STE rewrite, audit the diff to
   confirm technical details stayed intact. After addressing `Blocking`
   findings, making major architectural edits, or running an STE rewrite, spawn
   a fresh reviewer on the complete updated document.
4. **Record Intentional Trade-Offs:** When a finding stems from an intentional
   trade-off or verifiable codebase fact, record that rationale or evidence
   directly in the document (such as under Alternatives or Non-Goals) so future
   fresh reviewers have the context.
5. **Round Cap & Churn Escalation:** Cap at **4 rounds**. If `Blocking` findings
   remain at the cap, or **churn** occurs (a new `Blocking` finding targets an
   applied fix where reverting it would resolve the finding), stop and escalate
   the open findings and options to the human.

### Phase 3: Human Approval & Finalization

1. **Present to Developer (or Proceed in Project Runs):**
   - Pause for developer approval when authoring a standalone Design or
     Execution Plan.
   - Inside an approved-Design [harness-project](../harness-project/SKILL.md)
     run, proceed to milestone execution once a fresh `chromium_design_reviewer`
     pass has no `Blocking` findings (after applying any `Changes requested`),
     or escalate on round cap, churn, or Design flaws.
2. **Save & Format:**
   - Save using Phase 1 naming and run `git cl format`.
