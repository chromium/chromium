# Reading Mode WebUI Frontend

TypeScript/Lit frontend for Desktop Reading Mode.

## Common pitfalls

- **DOM traversal latency**: Reading Mode may be used on pages with a large
  number of DOM nodes, so adding `TreeWalker`s or other DOM traversals has a
  high latency cost. `querySelector*` and the helpers in `shared/`
  (`dom_queries.ts`, `tree_traversal.ts`) also walk the DOM on every call, and
  the cost multiplies inside loops or hot paths (speech highlighting, scroll,
  per-node processing). When a new traversal is genuinely needed, note briefly
  in a comment why cached nodes (e.g. in `NodeStore`) or an existing pass can't
  be reused.
- **Changing content during Read Aloud**: Restructuring content (links, images)
  mid-speech breaks the mapping between speech and the DOM. For example,
  `menus/media_menu.ts` disables those toggles while `isSpeechActive` is true.
- **DOM contents are not visibility**: Text in the DOM doesn't mean the user
  sees it (e.g. captions hidden when images are off), which matters for things
  like the empty state.
- **In-place DOM toggles must be reversible**: The links and images settings
  mutate the DOM in place rather than redrawing, so any state lost or altered
  on a toggle stays broken until a redraw (links losing or gaining an `href`,
  dropped attributes or highlights, or Read Aloud reading hidden text or
  skipping visible text). Preserve original state across full cycles
  (ON -> OFF -> ON and OFF -> ON -> OFF).
- **Metrics on every entry point**: If a user action can be triggered from
  more than one place, a new path won't be counted unless it routes through an
  instrumented handler or logs its own metrics.
- **Phrase highlighting and Google Docs aren't under active development**: Both
  still have code and tests throughout Reading Mode (phrase highlighting is
  behind a `chrome://flags` flag; Docs has no flag and is largely broken and
  untested), so nothing in the code signals that they aren't a current focus.
  Unless the task is about them, there's no need to investigate, extend, or
  add workarounds for parity; keeping existing tests passing (and avoiding
  crashes) is enough.
