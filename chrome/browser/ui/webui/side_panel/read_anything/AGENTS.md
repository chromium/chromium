# Reading Mode WebUI Page Handler

Browser-side page handler for Desktop Reading Mode.

## Common pitfalls

- **Stale callbacks on navigation**: Distillation callbacks can still be
  outstanding when the user navigates or switches tabs;
  `ResetReadabilityState()` cancels them so they aren't delivered to the new
  page.
- **Phrase highlighting and Google Docs aren't under active development**: Both
  still have code and tests throughout Reading Mode (phrase highlighting is
  behind a `chrome://flags` flag; Docs has no flag and is largely broken and
  untested), so nothing in the code signals that they aren't a current focus.
  Unless the task is about them, there's no need to investigate, extend, or
  add workarounds for parity; keeping existing tests passing (and avoiding
  crashes) is enough.

## Testing

- WebUI tests use mocked proxies, so they don't exercise this handler; handler
  changes need their own unit or browser tests.
