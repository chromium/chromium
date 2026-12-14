# Reading Mode Renderer

Distillation and app / Read Aloud models for Desktop Reading Mode.

## Common pitfalls

- **Races and stale async state**: `ReadAnythingAppController` juggles
  asynchronous signals for visual content, selection, speech/audio, tree
  updates, and timers across tab switches, navigations, and same-page reloads.
  Callbacks can arrive out of order or after the active page, tree, or
  visibility has changed, so verify current state before mutating the model or
  drawing. For example, `OnAXTreeDistilled` clears the distiller-running flag
  first (since that applies either way), then checks the tree ID before
  resetting the model.
- **Changing content during Read Aloud**: Redrawing or re-segmenting while
  speech is playing breaks playback. For example, `OnAXTreeDistilled` uses
  `IsUpdateProcessingPaused()` and `set_requires_distillation()` to re-run
  distillation once speech pauses.
- **Phrase highlighting and Google Docs aren't under active development**: Both
  still have code and tests throughout Reading Mode (phrase highlighting is
  behind a `chrome://flags` flag; Docs has no flag and is largely broken and
  untested), so nothing in the code signals that they aren't a current focus.
  Unless the task is about them, there's no need to investigate, extend, or
  add workarounds for parity; keeping existing tests passing (and avoiding
  crashes) is enough.
