# Technical Design Documents (Designs)

<!--
**Agent Preamble:**

> **CRITICAL:** Before reading this document or authoring a design, you MUST
> read the project's `AGENTS.md` file (if it exists) to understand the
> architecture, style, and boundaries. Also review the general coding workflow
> at `agents/prompts/common.md`.
-->

This document describes the requirements for authoring a Technical Design
Document in Chromium.

## Purpose of a Design

A Design document is strictly about **architecture**. Its purpose is to explore,
define, and document the structure, data models, component boundaries,
invariants, and technical trade-offs of a proposed system *before* any
implementation planning or coding begins.

A Design document answers the questions:

- "What problem are we solving?"
- "How do the components fit together, and what are the key invariants?"
- "What were the alternative approaches, and why were they rejected?"
- "What non-obvious integration hazards or edge cases must the implementer
  know?"

**A Design Document is NOT an Execution Plan.** It does not contain step-by-step
file editing instructions or CL milestones. Assume a reasonably capable
plan-creator and implementation agent will work through standard code mechanics;
keep **Section 2 (Proposed Architecture)** focused on architectural concepts and
decisions rather than exhaustive C++ header dumps, and use **Section 8 (Detailed
Implementation Breakdown)** to capture concrete class sketches and non-obvious
implementation callouts.

## Lifecycle and Workflow

In standard Chromium engineering:

1. **Design First:** The Design document is authored, independently reviewed
   using [REVIEWS.md](REVIEWS.md), iterated, and approved by the user/team
   *first*.
2. **Plan Second:** Only after architectural consensus is reached via the Design
   document should an Execution Plan (see [PLANS.md](PLANS.md)) be authored.

## Authoring a Design

When asked to author or propose a technical design, conduct thorough research of
the existing repository context and generate a comprehensive markdown document.
Ensure your design is objective and addresses the constraints of the system.

Write prose for human readers in Simplified Technical English (ASD-STE100). If a
Simplified Technical English skill is available, use it.

**Tailoring for Scale:** Choose the scale tier that fits the scope of the
change:

1. **Full Design (default):** Use for major features, cross-cutting or high-risk
   changes, and anything in between or uncertain. Keep all template sections,
   and mark inapplicable sections **N/A** with a brief, one-sentence reason (for
   example, *"N/A: No new UI or user-facing strings; accessibility is
   unaffected"*) so security, privacy, enterprise, accessibility, and rollout
   checks stay covered.
2. **Brief Design** (for small-to-medium refactors or internal changes with no
   security, privacy, enterprise, UI, or rollout impact): Keep the required
   frontmatter and only the core sections: `Context and Goals` (with
   `Non-Goals`), `Proposed Architecture` (with diagram when helpful, and key
   invariants), `Alternatives Considered`, `Testing Plan`,
   `Detailed Implementation Breakdown` (contract or behavioral deltas, key
   files, and non-obvious gotchas), plus `Implementation Retrospective` once
   implemented. Add a brief, one-line scope note under `Context and Goals`
   confirming no security, privacy, enterprise, UI, or rollout impact, and
   include any omitted section that does apply.

### File Naming and Location

All new design documents must be placed in the project's `designs/` subdirectory
(e.g., `path/to/project/_agents/designs/` or `_harness/designs/`). They must use
lowercase letters, hyphens for separation, and be prefixed with their creation
date (`YYYY-MM-DD`). They must follow the naming convention:
`YYYY-MM-DD-feature-name-design.md` (e.g.,
`2026-08-25-feature-flagging-design.md`). Keep the `id` and `date` frontmatter
fields set to this creation date so filenames and cross-links remain stable.
When `status` becomes `"implemented"`, add `completion_date: "YYYY-MM-DD"` to
the frontmatter.

### Required Structure

Full Designs follow the template below, while Brief Designs omit inapplicable
sections per **Tailoring for Scale** above. All Design documents must abide by
Chromium Gitiles-flavored markdown rules (using standard relative links or links
from the `src/` repository root like `/content/browser/...`, never `file://`
URLs or `@/` in markdown):

```markdown
---
id: "YYYY-MM-DD-feature-name"
title: "Design: [Feature Name]"
project: "path/to/project"
author: "user@chromium.org"
status: "draft"
date: "YYYY-MM-DD"
bug: "crbug.com/1234567"
---

<!--
**Agent Preamble:**
> **CRITICAL:** Before reading this design or writing any code, you MUST read
> the project's AGENTS.md (if it exists).
> Keep `id` and `date` set to the creation date. When `status` becomes
> `"implemented"`, add `completion_date: "YYYY-MM-DD"` to the frontmatter.

**Execution Plans:**
*   `plans/YYYY-MM-DD-feature-name-plan.md` (Optional: Link to plans once created)
-->

## 1. Context and Goals

**Problem formulation:** What is the specific problem you are trying to solve?
Describe the current state and its deficiencies.

**Background:** Discuss motivation, link to mocks, screenshots, related
features, etc.

**Goals:** What are the objective requirements for a successful design?
*   Goal 1

**Non-Goals:** Explicitly state what this design will *not* attempt to solve to
prevent scope-creep.
*   Non-goal 1

## 2. Proposed Architecture

High-level architecture overview, component responsibilities, state machines,
and invariants. How does this align with subsystem boundaries (e.g.
Browser/Renderer Mojo boundary, DEPS constraints)? Keep this section focused on
architectural design rather than low-level code mechanics; defer detailed class
sketches and caller-specific integration gotchas to Section 8. Orient diagrams
top-down (for example, `flowchart TD`) or split wide diagrams so they fit
narrow viewports without horizontal scrolling.

### Platforms Affected
*   [ ] Windows
*   [ ] Mac
*   [ ] Linux
*   [ ] ChromeOS
*   *Android Form Factors:*
    *   [ ] Android (Smartphones/Tablets)
    *   [ ] Chrome Custom Tabs (CCT)
    *   [ ] Android WebView
*   [ ] iOS

### Process & Thread Model
*   Which Chrome processes will this code run in? (Browser, Renderer, GPU,
    Network, Utility, etc.)
*   Does it introduce new IPCs (Mojo)?
*   Does it perform work on the main threads? If so, how do we avoid blocking
    them?

### Data Models & Schemas

Summarize the conceptual shape of key domain data, persistent storage schemas,
preferences, or core state enums/structs.

### API Surface & Mojo Interfaces

Summarize high-level component boundaries and any `.mojom` interface changes.
(Full C++ class specs or method signatures, if needed to clarify contracts,
belong in Section 8.)

## 3. Alternatives Considered

Explore at least one viable alternative. Describe approach and state trade-offs
(e.g. simplicity, readability, memory footprint, security sandboxing,
performance).

## 4. Core Principle Considerations

### Speed & Efficiency
*   **Main Thread Impact:** Does this add work to browser/renderer main threads?
*   **Startup & Critical Paths:** Is it on the critical path of startup,
    navigation, or rendering?
*   **Memory Footprint:** Expected RAM usage (Small <=100K, Medium <1MB,
    Large >=1MB).
*   **Binary Size:** Expected impact on download/install size.
*   **Other Resources:** Disk I/O, CPU, battery, Mojo IPC frequency.
*   *AI Workloads:* (If applicable) Are there heavy/frequent AI workloads?

### Security
*   **Threat Model:** Sketch the threat model.
*   **Rule of Two:** Does it run in a sandboxed process if it parses untrusted
    data?
*   **Attack Surface:** New dependencies, IPC entry points, etc.

### Stability & Simplicity
*   Stability concerns and how they are addressed (e.g., crash keys, safe
    cleanup).
*   Simplicity of the design to avoid technical debt.

## 5. Privacy, Enterprise & A11y

### Privacy
*   Does it collect/transmit user data to Google?
*   Does it use unique/stable identifiers?
*   How does it behave in Incognito mode? (No traces on disk).
*   Does it require a Privacy Design Document (PDD)?

### Enterprise
*   Is this a breaking change for enterprises (removes API, changes UI)?
*   Do we need an Enterprise Policy to disable/configure this?

### Accessibility (A11y)
*   Does this introduce new UI?
*   Link to Greenlines/A11y Test Plan if applicable.

## 6. Metrics & Rollout Plan

### Success & Regression Metrics
*   Histograms (UMA) and User Actions to track success.
*   Metrics to monitor for regressions (performance, crashes).

### Rollout & Finch
*   Is it gated behind a `base::Feature`?
*   Finch experiment plan (platforms, stages).

## 7. Testing Plan
*   Unit tests (`unit_tests`), Browser tests (`browser_tests`).
*   Mocking strategy.
*   Startup dialog gate (`--no-first-run` if applicable).

## 8. Detailed Implementation Breakdown

Detailed subsystem-by-subsystem breakdown for the plan-creator and implementer.
This section does **not** need to be only a table—use subsections, prose, and
targeted C++ class/interface sketches to document:
*   Primary subsystems and files modified or created, and the rationale for each.
*   Concrete class/API sketches where helpful.
*   **Non-obvious implementation details & gotchas:** Tricky lifetime handoffs,
    existing `CHECK`/`DCHECK` invariants in callers, legacy compatibility
    constraints, or subtle state-machine interactions uncovered during design.

## 9. Future Work & Technical Debt
*   Existing tech debt being addressed.
*   New tech debt incurred (e.g., temporary flags) and plan to pay it down.
*   Deferred work.

## 10. Implementation Retrospective

_(When `status` becomes `"implemented"`, summarize key architectural lessons
and differences between the initial design and landed code.)_
```
