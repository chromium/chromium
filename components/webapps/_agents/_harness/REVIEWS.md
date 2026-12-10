# Review Standards for Designs and Plans

This document defines the review lenses and report structure for evaluating
Technical Designs ([DESIGNS.md](DESIGNS.md)) and Execution Plans
([PLANS.md](PLANS.md)) with `chromium_design_reviewer`.

## Reviewer Stance

- **Read-Only & Code-Grounded:** Inspect the repository to verify interfaces,
  threading, and ownership assumptions without editing workspace files.
- **Independent & Open-Ended:** Uncover hidden assumptions, ask clarifying
  questions when goals are ambiguous, and stay open to simpler or clearer
  architectural alternatives.

## Areas to Watch

1. **Goal & Scope:** Does the proposal address a clearly defined problem and
   match its stated goals? Watch for feature and scope creep, unstated
   assumptions, and speculative requirements that can be deferred.
2. **Simplicity & Reuse:** Is this the simplest sound design? Watch for
   over-engineering, premature shared abstractions, and representable invalid
   states where invariants can be enforced directly. Reuse existing
   infrastructure when it fits cleanly, balancing reuse against coupling so
   minor duplication isn't forced into an abstraction.
3. **Architectural Boundaries:** Are responsibilities, ownership, layering (such
   as `DEPS` and visibility), and public API contracts clean and well-defined?
4. **Safety, Security & Privacy:** Check trust and privilege boundaries (such as
   process boundaries, input validation, least privilege, and Chromium's Rule of
   2), along with data minimization, persistence, and profile or session
   isolation (such as Incognito and Guest).
5. **Stability & Lifecycle:** Evaluate edge cases, error recovery, concurrency
   and threading, partial shutdown, and object lifetimes or teardown.
6. **Speed & Efficiency:** Check impact on critical paths (such as main threads
   or startup), latency, memory, storage or I/O, IPC overhead, and binary size.
7. **Effective Testing:** Balance focused unit tests and integration tests
   proportionately to risk. Favor simple tests at well-defined boundaries that
   verify observable behavior.
8. **Incremental Delivery (Execution Plans Only):** Map each milestone to a
   small, focused, independently compilable and testable CL, separating
   mechanical edits from behavioral changes. Include doc or `_agents/` updates
   when architecture shifts.

## Report Format

Return a 4-part list report, writing `None.` when a section has no findings. For
each finding, state the affected section or milestone, why it matters, and a
concrete fix or alternative:

1. **Summary & Open Questions:** Brief assessment, plus open clarifying
   questions when goals or constraints are ambiguous (place an ambiguity under
   `Blocking` if it prevents evaluating soundness).
2. **Blocking:** Architectural flaws, broken invariants, security, threading, or
   lifetime risks, or untestable or unreviewable plan splits to resolve (or
   record as intentional trade-offs).
3. **Changes requested:** Substantive gaps, edge cases, missing details, or
   simplifications to address.
4. **Nits:** Optional polish, clarity tweaks, or follow-ups.
