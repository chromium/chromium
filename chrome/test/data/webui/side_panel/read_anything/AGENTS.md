# Reading Mode WebUI Tests

## Common pitfalls

- **Flaky timing**: Fixed delays (`setTimeout`) are a common source of flakes
  here; the existing tests await events, `microtasksFinished()`, or
  `updateComplete`, and use `MockTimer` for timer-driven code.
- **Metrics**: New user interactions are expected to have histogram assertions
  (see `TestMetricsBrowserProxy`).
- **Round-trip toggle tests**: Toggles that mutate the DOM in place (links,
  images) should be tested across a full toggle cycle (e.g. ON -> OFF -> ON),
  not just a single flip.
