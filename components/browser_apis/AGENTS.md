# Browser APIs Design Guidelines (`components/browser_apis/AGENTS.md`)

**Scope:** Client-facing Browser API contracts (resources, `.mojom` interfaces,
capabilities, and observation models) under `//components/browser_apis/`—not
internal implementation mechanics. Follow [Google AIPs](https://google.aip.dev/)
when reasonable (without pulling speculative features into a narrow v1); this
file takes precedence on intentional deviations (opaque IDs instead of AIP-122
resource names, Mojo bindings/`result<T, Error>`, and associated observer
streams).

## 1. Align Before Designing (Mandatory Gate)

Before creating a new API, defining a new resource, or adding a non-trivial
capability, **stop and align with the user before writing `.mojom` or code.**
(Skip only for trivial edits to an already-agreed resource.)

- **Assume defaults (don't interrogate):** Same-trust-level callers, strict
  profile isolation, multiwriter/multireader eventual consistency, opaque
  client-facing IDs, and one cohesive observer stream if live updates are
  needed. Echo these in one line; only ask about conflicts.
- **Round 1 — Classification & scope (max 4–5 questions):** Push back on
  out-of-scope items, then ask only the missing high-leverage questions:
  1. Resource noun, and whether an existing API here can own or extend it.
  2. Entity type (below).
  3. Scope (Profile, Window under Profile, Application, or System) and target
     platforms (note any inherently async operations).
  4. Multi-client fit: confirm the design avoids pigeonholing into one caller.
  5. Narrowest v1 capabilities (start read-only if possible; challenge custom
     verbs).
- **Round 2 — Contract summary (max 0–3 questions):** Summarize the agreed
  contract with inline assumptions for minor details (field types, cascading
  rules, cohesion), and ask only genuinely risky edge cases. Do not write
  `.mojom` until confirmed.

**Entity classification** (place each concept in one bucket):
- **Primitive resource:** Core model-owned data (e.g., `Tab`, `Bookmark`) →
  Browser API.
- **Subresource:** Lives inside a parent's lifecycle → under the parent's API,
  referencing its parent's ID.
- **Decorator:** Niche metadata for one feature → external, keyed by the
  resource's opaque ID (not on the core struct).
- **Out of scope (reject):** UI-centric actions (e.g., context menus), transient
  UI state, `Page`/`PageHandler` glue, or cross-privilege callers.

## 2. Core Rules

- **Narrow & minimal:** One resource domain per API. Expose only the operations
  needed now—no speculative methods or mirroring internal models.
- **General purpose across clients:** Keep services stateless and resources
  canonical so other consumers and surfaces are not locked out by one caller's
  UI layout or formatting.
- **Boundary:** Same-trust-level callers only; platform-agnostic (no `//chrome`
  deps, enforced by `DEPS`).
- **Eventual consistency:** Underlying models are multiwriter/multireader
  (writes happen outside the API too). Clients may briefly lag, must **never**
  observe a state that never existed, and must converge.

## 3. Resources & IDs

- **Opaque IDs:** Use system-assigned, read-only, **opaque** client-facing IDs
  (like AIP-148 `uid`; singletons omit IDs per AIP-156). Never use Mojo remotes
  or hierarchical paths (which break on moves). Wire type is flexible
  (`UnguessableToken`, `Uuid`, or an opaque wrapper; deviating from AIP-122's
  string-only rule). Clients must never parse IDs, infer order/layout, or pass
  them into non-API subsystems.
- **Internal IDs:** Only reuse an internal model/storage ID when needed—and only
  if it is **durable** (never volatile handles like `TabHandle` or reassigned
  integers), unique across storages/platforms, and stable across moves.
  Otherwise, generate a dedicated runtime-scoped opaque ID mapped by the
  service.
- **Hierarchy & ordering:** Subresources reference their parent's ID; express
  sibling order explicitly on the parent.
- **Enums:** Reuse existing `//components/*` mojom enums where appropriate
  (document partial-update hazards if `0` is meaningful, e.g., `kGrey = 0`). New
  enums must put `kUnknown`/`kUnspecified` at `0` (AIP-126).
- **Scoping payloads:** Don't clone APIs or bloat the core struct. Use AIP views
  (157), pagination (158), filtering (160), and field masks (161; no Mojo wire
  format mandated yet), or external decorators for niche metadata.

## 4. Service & Observation Interfaces

Follow `/docs/security/ipc-reviews.md` (suggested module name:
`<domain>_api.mojom`, not enforced):

- **CRUD first (AIP-131–136):** Prefer `Create`, `Get`, `List`, `Update`, and
  `Delete` over custom verbs. `Create` and `Update` return the resulting
  resource; `Update` uses Read-Modify-Write for concurrent-writer convergence;
  `Delete` documents cascading rules.
- **Bindings:** `[GenerateDirectReturnStub]` is allowed and expected here (sync
  `base::expected` in C++/JNI; Promises in TS/JS), regardless of the generic
  experimental comment in `mojom_attributes_check.py`. If *any* target platform
  requires a method to be async, expose it asynchronously (e.g.,
  `[UseCbReturn]`).
- **Errors:** Non-observer methods return `result<T, mojo_base.mojom.Error>` (or
  a service-specific error; `mojo_base.mojom.Empty` when empty)—never
  out-parameters. Validate at the boundary, return soft errors with readable
  reason strings (never crash or close the pipe on invalid, non-malformed
  requests), and document expected error codes.
- **Fencing:** Return initial state and `pending_associated_receiver<*Observer>`
  together in one `*Snapshot` struct. Every mutation emits observer events, and
  **all triggered events must arrive before the method returns**.
- **Batched updates:** Use one batched observer method over a closed primitive
  union, e.g., `On*Events(array<*Event>)` (`Created`, `Removed`, `Moved`,
  `Changed`). Moves **must** emit `Moved`, never `Removed` + `Added`. *Strongly
  recommended:* treat intermediate states within a batch as invalid (apply all
  before presenting), allow coalescing/dropping/synthesizing raw model
  callbacks, and emit/apply events sequentially in array order (`0..N-1`).
- **Composition:** Compose weakly across APIs by default; only add a coalescing
  interface (`OnUpdate(array<Res1Event>, array<Res2Event>)`) when transient
  cross-resource inconsistency is unacceptable.

## 5. Exemplars & Verification

- `tab_strip/tab_strip_api.mojom`, `bookmarks/bookmarks_api.mojom` *(older APIs
  may predate parts of these rules)*.

```sh
python3 buildtools/checkdeps/checkdeps.py components/browser_apis
```
