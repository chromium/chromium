# High-Altitude Strategic Stress Test

Optional, on-demand review pass for stress-testing whether a Chromium Design is
pursuing the right architectural direction before committing to detailed
technical review or implementation. Run only when explicitly requested.

## 1. When to Use (and Skip)

- **Use when:** A proposal has high stakes, crosses team or subsystem
  boundaries, or carries multi-year maintenance risk (such as new browser-wide
  subsystems, major layering shifts, or new public or web-exposed surfaces).
- **Skip when:** Working on routine features, scoped internal refactors,
  Execution Plans, or individual CL diffs. Standard technical review handles
  those directly.

## 2. Review Altitude

- **Focus on:** Problem urgency, user and developer value, ownership and charter
  boundaries, convergence versus fragmentation, opportunity cost, and long-term
  sustainability.
- **Defer to `chromium_design_reviewer`:** Low-level C++ class sketches, Mojo
  field names, callback wiring, and per-file implementation details belong in
  [Phase 2: Fresh Review Gate](../SKILL.md).

## 3. Context Preparation

Before invoking reviewers, build a concise shared context brief grounded in the
repository:

1. Read the complete Design and any linked companion docs.
2. Search the repository for sibling subsystems, existing primitives, and
   `OWNERS` boundaries relevant to the proposal.
3. Summarize the proposal's core claim, affected layers, key dependencies, and
   open trade-offs without steering reviewers toward a preferred conclusion.

## 4. Independent Review Lenses

Run generic fresh, read-only subagents in parallel (distinct from
`chromium_design_reviewer`, which auto-loads technical `REVIEWS.md` lenses)
using the shared context brief and the full Design. Pick 3–4 relevant lenses by
default, or all 6 for browser-wide or cross-team proposals (run sequentially
when parallelism is limited). Frame each prompt openly around one lens:

1. **Product & Platform Motivation:** Problem urgency, concrete user or
   developer value, and alignment with Chromium's platform direction.
2. **Technical Strategy & Convergence:** Reuse of existing Chromium
   infrastructure, security and privacy posture, subsystem layering, and
   multi-year maintainability.
3. **Scope & Opportunity Cost:** Engineering, review, and maintenance cost,
   `OWNERS` and cross-team boundaries, and phasing options.
4. **Simplification:** Smallest conceptual core solving the problem and parts to
   cut, merge, or defer.
5. **Premise Teardown:** Challenges to foundational assumptions and how the
   design could fail in deployment.
6. **Pragmatic Alternatives:** Extending or folding behavior into an existing
   subsystem compared with introducing a new mechanism.

Ask every reviewer to organize findings into three concise parts:

- **Stance:** `proceed`, `simplify / re-scope`, `defer / fold into existing`, or
  `do not pursue`.
- **Explicit Assumptions:** Key premises relied upon and their basis (code
  evidence or inference) for verification.
- **Strategic Analysis:** Concrete reasoning, trade-offs, and evidence
  supporting the stance.

## 5. Synthesis & Human Gate

Synthesize results across lenses without treating reviewer stances as a majority
vote:

1. **Verify Assumptions:** Check stated assumptions against the repository or
   clarify them with the human owner before weighing a critique.
2. **Cluster Tensions:** Group overlapping themes across lenses, highlight the
   sharpest unresolved trade-offs, and preserve real disagreements.
3. **Recommend and Pause:** Present a single recommendation (`proceed`,
   `simplify / re-scope`, `defer / fold into existing`, or `do not pursue`) with
   supporting reasoning, and wait for a human decision before rewriting the
   Design.
4. **Return to Technical Review:** Once strategic direction is settled, continue
   through [Phase 2: Fresh Review Gate](../SKILL.md). This optional pass runs
   before, and does not count against, the Phase 2 round cap.
