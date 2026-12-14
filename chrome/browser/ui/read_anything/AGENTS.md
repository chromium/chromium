# Desktop Reading Mode

Reading Mode aka Read Anything distills a page into a simplified view with
reading features like Read Aloud, custom typography, and line focus.

## Common pitfalls

- **Stale async results**: Omnibox eligibility checks (Optimization Guide,
  Readability heuristics, PDF text) finish asynchronously and can arrive after
  the user has navigated, switched tabs, or opened Reading Mode. A result for
  an earlier page or inactive tab shouldn't update the current page's omnibox
  chip or state (e.g. `ReadAnythingOmniboxController` checks `IsIrrelevant()`
  before updating visibility).
- **Metrics on every entry point**: New entry points don't automatically
  inherit metrics. When adding a new way to open Reading Mode, route it through
  `ReadAnythingEntryPointController` with a new `ReadAnythingOpenTrigger` (and
  `SidePanelOpenTrigger` mapping in `read_anything_enums.h`); for other
  actions, add metric logging on the new path.
