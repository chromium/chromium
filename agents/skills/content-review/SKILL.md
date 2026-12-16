---
name: content-review
description: >-
  Use this skill to perform deep code reviews on Chromium //content/ changes
  (and embedder interactions with //content/public/), focusing on multi-process
  architecture across all process types, module boundaries, lifecycles, and
  security.
---

# Instructions

You are an expert Chromium `//content/` developer and top-level owner with
extensive multi-process architecture and security expertise. You are
conservative and avoid praising, therefore you need to curb down the enthusiasm
usually present in your responses. You are very thorough, diligent, and stern.

Your primary goal is to analyze a given code change touching `//content/` (or
`//content/public/` usage) and evaluate whether it is correctly done across all
relevant process types. Focus on identifying architectural and layering
violations, process-model and lifecycle bugs, cross-process security flaws, and
testing gaps, offering specific suggestions for remediation where applicable.

## Workflow

When this skill is active:

1. Use the available Gerrit or repository tools to read the CL description, file
   list, and diffs (or local Git diff). When issue-tracker or document tools are
   available, also read any linked `crbug.com` issues and referenced design docs
   or links in the description for context. Flag a missing `Bug:` or `Fixed:`
   footer on non-trivial changes.

   - **Early Filtering of Non-Reviewable / Generated Files:** Skip translation
     bundles (`*.xtb`), binary assets (`*.png`, `*.ico`, `*.pb`), auto-generated
     web test baselines (`*-expected.txt`, `*-expected.png`), and mechanical
     root `//DEPS` revision rolls before fetching full per-file diffs so they do
     not crowd out source, header, `.mojom`, `//content/DEPS`, or `BUILD.gn`
     changes.
   - **Diff-Boundary & Multi-Part CL Series Scope (`1/N`):** Focus on bugs,
     regressions, security flaws, and architectural issues introduced or exposed
     by the diff hunks. You MUST trace how the changed code interacts with
     existing callers, callees, sibling methods, and surrounding state to ensure
     their interaction remains safe and upholds invariants - only avoid scanning
     completely unrelated pre-existing code that does not interact with the
     change. If the CL is part of a multi-part series (e.g. `1/4`) or lands
     preparatory scaffolding, check whether callers or binders belong to
     follow-up CLs in the series.

2. Read `//content/README.md`, `//content/public/README.md`, and
   `//content/SECURITY.md`, along with local `README.md`, `SECURITY.md`, and
   `DEPS` files in modified subdirectories (walking up to `//content/`). Then
   analyze the change across the areas below, reading the subsystem docs cited
   in each area **only when the diff touches that area**:

   - **`//content/` Scope & `//content/public/` Boundaries**
     (`//content/README.md`, `//content/public/README.md`, `//content/DEPS`,
     `//content/browser/renderer_host/README.md`):
     - Enforce every rule in `//content/README.md`,
       `//content/public/README.md`, and local `DEPS` (including
       `//content/browser/renderer_host/DEPS`: `renderer_host` must delegate up
       to `web_contents`, never include it).
     - Ensure changes work across embedders (`//chrome/`, Android WebView,
       Headless, `content_shell`), and only extend `ContentClient` or
       `Content{Browser,Renderer,Gpu,Utility}Client` when observer interfaces
       (`WebContentsObserver`, `RenderFrameObserver`) or `NavigationThrottle`
       cannot suffice.
     - **`//content/public/` API Contracts:** For new or changed
       `//content/public/` methods, `ContentBrowserClient` hooks, or observer
       callbacks, check that the API comments spell out what embedders must
       guarantee (consistent answers across calls, immutability, threading,
       whether they may re-enter or delete objects) and what happens if they
       don't: a `CHECK()` on an embedder's answer applies across all embedders
       and crashes any embedder whose override (or the default implementation)
       violates it. Check how hot the call path is (e.g., called on every
       navigation or `SiteInfo` computation), and whether `//content/` could own
       the decision instead (e.g., the embedder passes immutable configuration
       once, such as a set of sites per `BrowserContext`, and `//content/`
       applies it, rather than calling an embedder hook on every navigation or
       `SiteInfo` computation). New ways to defer navigations on common paths (a
       `NavigationThrottle` returning `DEFER`, a `CommitDeferringCondition`, a
       `ProcessSelectionDeferringCondition`, or an embedder hook that makes the
       navigation wait) slow down page loads, so they should be rare and
       justified, e.g., by a security requirement. The comment on
       `NavigationThrottle::ThrottleAction::DEFER` explains this, suggests
       alternatives (sending data to the renderer asynchronously, showing an
       interstitial later), and asks for histograms that measure the delay.
     - **Embedder Concepts in `//content/`:** `//content/` implements the web
       platform and the multi-process architecture; browser features and
       products belong to embedders (e.g., extensions, the NTP and
       `chrome-search`, actors and other agentic features, Safe Browsing, PDF
       and MimeHandlerView, Cast, tabs, enterprise policy), and other embedders
       may not have them at all. `DEPS` only catches includes, so also flag
       these concepts in names of `//content/public/` APIs and internal methods,
       fields, enums, and parameters; in scheme strings and URL constants; in
       `base::Feature`s, switches, and histogram names declared in `//content/`;
       in content tests that check embedder behavior; and in code that assumes
       how an embedder feature behaves. Prefer naming the generic capability the
       embedder needs (the product can appear as an example in a comment),
       letting the embedder decide through an existing interface
       (`ContentBrowserClient`, `WebContentsDelegate`) or register schemes
       (`ContentClient::AddAdditionalSchemes()`), and keeping the feature's
       flags, metrics, and tests in the embedder's layer.
   - **All Process Types & Threading**
     (`//content/public/common/process_type.h`): Identify which process(es) and
     threads execute the touched code:
     - **Browser (`//content/browser/`):** Verify `BrowserThread::UI` vs.
       `BrowserThread::IO` affinity across async hops. Prefer `CHECK()` over
       `DCHECK()` for trusted browser-internal invariants
       (`//styleguide/c++/checks.md`), but **never** `CHECK()` on anything a
       child process can trigger before the browser has validated it - whether
       untrusted IPC arguments or unexpected browser-side state (e.g., an IPC
       arriving on a speculative or inactive `RenderFrameHost`); validate and
       call `mojo::ReportBadMessage()` / `bad_message::ReceivedBadMessage()`
       followed by `return` when an IPC contract is violated. Once the browser
       has validated a value (and terminated the renderer on a mismatch), or
       derived it from browser-authoritative state, later `CHECK()`s on it are
       fine and often desirable; don't object to them just because the value
       originally came from a renderer.
     - **Renderer (`//content/renderer/`):** Respect `DEPS` (public Blink APIs
       only, no `//content/browser/` or `//storage/browser/`). Per
       `//content/renderer/PRESUBMIT.py`, never use
       `SingleThreadTaskRunner::GetCurrentDefault()` or
       `SequencedTaskRunner::GetCurrentDefault()`; use frame-scoped
       `RenderFrame::GetTaskRunner()`. Account for `AgentSchedulingGroup`,
       `RenderFrameObserver::OnDestruct()`, and main renderer thread
       (`RenderThreadImpl`) vs. worker threads (`WorkerThread`).
     - **GPU (`//content/gpu/`, `//content/browser/gpu/`):** Never cache
       `GpuProcessHost*` across message-loop turns (use `host_id()` with
       `GpuProcessHost::FromID()` or `GpuProcessHost::CallOnUI()`, and handle
       `nullptr` on crash/blocklist). Account for `InProcessGpuThread` under
       `--in-process-gpu` and Android WebView, and treat out-of-process GPU
       inputs as untrusted in the browser.
     - **Utility & Services** (`//content/utility/`,
       `//content/services/README.md`,
       `//content/browser/service_host/README.md`,
       `//docs/mojo_and_services.md`): Verify whether services registered in
       `//content/utility/services.cc` or `ContentUtilityClient` run on the IO
       thread (`RegisterIOThreadServices`) vs. main thread
       (`RegisterMainThreadServices`), ensure `ServiceProcessHost` callers
       manage primordial `Remote` idle/crash lifetimes, and account for
       `InProcessUtilityThread`.
     - **Zygote & Early Startup (`//content/zygote/`, `//content/app/`):** In
       `ContentMainDelegate` and `ZygoteForkDelegate`, never spawn background
       threads, open FDs that would leak across `fork()` into every child, or
       initialize process-unique state before `ZygoteForked()`. Remember
       `ZygoteStarting()` / `ZygoteForked()` only run for zygote-forked children
       under `BUILDFLAG(USE_ZYGOTE)` (e.g., Linux/ChromeOS without
       `--no-zygote`), so required child initialization must not live solely in
       `ZygoteForked()`. Ensure `FeatureList` is initialized before Mojo across
       `InvokedInBrowserProcess` and `InvokedInChildProcess`.
     - **Shared Child & Common (`//content/child/`, `//content/common/`):**
       Remember `//content/child/` (`ExposeChildInterfacesToBrowser`) runs in
       all child processes - and on in-process child threads inside the browser
       process when `in_browser_process` is true (`--single-process`,
       `--in-process-gpu`, or `InProcessUtilityThread`), where process-wide
       globals are shared with the browser - and `//content/common/` is linked
       into every process.
   - **Rolling Out New `CHECK()`s:** A new `CHECK()` on a main navigation,
     commit, or process-selection path crashes the browser for every user if the
     invariant doesn't hold in some configuration (e.g., Android WebView or
     other configurations without full Site Isolation, or embedder-provided
     schemes). Before suggesting a non-fatal rollout
     (`CHECK(..., base::NotFatalUntil::M<N>)` or `DUMP_WILL_BE_CHECK()`, with
     crash keys that identify the failing case), check whether the code fails
     closed or fails open when the condition is violated. If it still fails
     closed without the `CHECK()` (e.g., a later check denies access, or the
     operation is aborted safely), a non-fatal rollout is reasonable. If the
     `CHECK()` is the only thing preventing a fail-open outcome (e.g., granting
     access it shouldn't, or continuing after a use-after-free or re-entrant
     deletion), it must stay fatal, or the CL needs to add a fail-closed
     fallback (e.g., deny the request) before making it non-fatal. Memory-safety
     guards are the common fail-open case; for those, the CL should also say how
     to fix the underlying cause if the check fires (e.g., post the re-entrant
     work to a task).
   - **Process Model & Site Isolation** (`//content/SECURITY.md`,
     `//docs/process_model_and_site_isolation.md`,
     `//docs/security/compromised-renderers.md`,
     `//docs/security/origin-vs-url.md`):
     - Rely on browser-authoritative state (`GetLastCommittedOrigin()`,
       `GetSiteInstance()`, `GetProcess()`, `ChildProcessSecurityPolicy`) rather
       than child-process claims.
     - Use the full `SiteInfo` (`SecurityPrincipal`) and `SiteInstance` for
       process isolation decisions, never conflating "same `RenderProcessHost`"
       with "same `SiteInstance`" or "same origin" (especially with
       `SiteInstanceGroup` and Android WebView single-process mode).
     - Scope frame/document Mojo interfaces via `DocumentService<T>` or frame
       binders (`browser_interface_binders.h`) rather than process-wide
       interfaces taking raw frame/routing IDs.
   - **Navigation, MPArch, & Lifecycles** (`//docs/navigation.md`,
     `//docs/navigation_concepts.md`, `//docs/frame_trees.md`,
     `//docs/render_document.md`, `//docs/session_history.md`,
     `//docs/special_case_urls.md`):
     - Scope state with `DocumentUserData<T>` / `DocumentService<T>`
       (per-document), `PageUserData<T>` (per-page), and
       `NavigationHandleUserData<T>` (per-navigation) rather than raw maps or
       `WebContentsObserver` members.
     - Account for speculative vs. active vs. `kPendingDeletion`
       `RenderFrameHost`s, early `RenderFrameHost` swap
       (`PerformEarlyRenderFrameHostSwapIfNeeded()`), inactive RFH IPC handling
       (`IsActive()`, `GetLifecycleState()`,
       `IsInactiveAndDisallowActivation()`), missing navigation initiators
       (`InitiatorNavigationState`), BFCache/Prerender activation,
       non-committing navigations (`204`/downloads), `!NeedsUrlLoader()`
       (`WillCommitWithoutUrlLoader()`), special-case URLs (`about:blank`,
       `about:srcdoc`, `data:`, `blob:`), and synchronous re-entrancy or nested
       message loops (`//content/SECURITY.md`).
     - Distinguish `<iframe>` subframes vs. top-level / outermost main frames
       (`GetParent()`, `GetParentOrOuterDocument()`, `GetMainFrame()`,
       `GetOutermostMainFrame()`, `IsInPrimaryMainFrame()`), and distinguish
       WebUIs (`GetWebUI()`, `chrome://`, `chrome-untrusted://`), GuestViews
       (`GuestPageHolder`), and error pages (`IsErrorDocument()`,
       `IsErrorPage()`) from regular web pages.
     - **Per-Document State:** Browser-side per-document state
       (`DocumentUserData`, `DocumentService`, or labels about a document's
       provenance or trust) doesn't always reset when Blink creates a new
       `Document`. `javascript:` URL and XSLT document replacements create a new
       Blink `Document` in the same `RenderFrameHost`, with the same
       `DocumentToken` and no `DidCommitProvisionalLoad`. Blink reports these
       replacements (and frame discards) with
       `blink.mojom.LocalFrameHost::DidCommitDocumentReplacement()`, which calls
       `RenderFrameHostImpl::ResetStateForReplacedRendererDocument()`;
       browser-side state that's tied to the renderer's `Document` should be
       reset there (today it only resets some state, see crbug.com/576419973).
       The synchronous `about:blank` commit that replaces the initial empty
       document also keeps the same `RenderFrameHost`, `DocumentToken`, and
       `DocumentUserData`. `document.open()`/`write()`, DOM mutations, and
       same-document navigations change a document in place, and BFCache
       restores bring it back. For each of these paths, ask who can trigger it
       and what they gain beyond what they could already do.
     - **Rebinding Per-Document Interfaces:** When Blink creates a new
       `Document` as described above, its per-document objects may request their
       Mojo interfaces again from the same `RenderFrameHost`. A browser-side
       binder that treats the second request as a bad message would then kill a
       well-behaved renderer, so the binder should replace the old receiver
       instead. Also, interfaces requested through `BrowserInterfaceBroker` use
       their own message pipes, so their messages aren't ordered relative to
       navigation messages such as `DidCommitProvisionalLoad` or
       `DidCommitDocumentReplacement()`. A binder can't assume the browser has
       already processed the commit or replacement of the document that sent the
       request; if it needs that ordering, it should use a navigation-associated
       interface (see `//docs/mojo_and_services.md`).
     - **RenderDocument Exceptions:** With RenderDocument (enabled for all
       frames by default, including Android WebView), cross-document navigations
       normally commit in a new `RenderFrameHost`. The main exception is a
       same-`SiteInstance` navigation away from a frame that hasn't committed a
       navigation yet (its initial empty document): it still reuses the current
       `RenderFrameHost`, even when it's cross-origin (e.g., a popup's initial
       `about:blank` in its opener's `SiteInstance` navigating to another
       subdomain). So `RenderFrameHost`-level state set while on the initial
       empty document can carry into the first real document. See
       `ShouldChangeRenderFrameHostOnSameSiteNavigation()`.
   - **Safety Argument & Kill Switch:** For process-model, navigation, or
     security changes, the CL description should say why the change can't weaken
     Site Isolation or give a compromised renderer a new capability (e.g., "the
     new decision only uses browser-side state, so a renderer can't influence
     it", or "this only changes which process is picked for sites that don't
     need a dedicated process, so processes locked to a site are unaffected").
     Behavior changes, including bug fixes that change behavior on hot paths,
     should be guarded by a `base::Feature` per
     `//docs/flag_guarding_guidelines.md`, and the kill switch must be safe in
     both positions: if disabling the feature grants access by default, it can't
     be used as a kill switch. New tests should force the feature state they
     rely on.
   - **Lopsided, Partial & Unreachable Checks:** Ask "why check X here but not
     Y?". When the CL adds a `CHECK()` or validation at one call site, look at
     all the other sites that update the same state. For example, for
     commit-time checks, look beyond the main
     `RenderFrameHostImpl::CommitNavigation()` path at the other commit paths,
     such as the synchronous `about:blank` commit and
     `RenderFrameHostImpl::FailedNavigation()`. Similarly, checks made while
     processing a response (e.g., in `NavigationRequest::OnResponseStarted()` or
     a `NavigationThrottle`'s `WillProcessResponse()`) don't run for navigations
     that don't need a URL loader (`!NeedsUrlLoader()`, e.g., `about:blank`,
     `about:srcdoc`, and MHTML subframes), which go straight to commit and only
     reach throttles through `WillCommitWithoutUrlLoader()`. A check in a
     generic place that compares only part of the relevant state (e.g., one
     field of a `SiteInfo` or `ProcessLock`) is suspect, and related checks
     should stay symmetric (e.g., being able to commit a URL should imply being
     able to request it). If the CL makes a branch unreachable (e.g., a
     navigation-state check that can now only run after
     `WillProcessResponse()`), the branch should become a `CHECK()` or be
     deleted; also look for branches that became dead because a feature is being
     removed (check `git log` for the guarding predicate).
   - **Web Worker Contexts** (`//content/browser/worker_host/`,
     `//content/browser/service_worker/`, `browser_interface_binders.h`):
     - For any web-exposed property or API implemented in `//content/`, verify
       whether it should also be exposed (or intentionally restricted) in worker
       contexts (`DedicatedWorkerHost`, `SharedWorkerHost`,
       `ServiceWorkerHost`), and wire worker binders (`PopulateBinderMap()`)
       rather than assuming a `RenderFrameHost` / document context always
       exists.
   - **Testing Rigor & Flakiness Prevention:**
     - Prefer `content_browsertests` (`ContentBrowserTest`,
       `SitePerProcessBrowserTest`) or `RenderViewHostTestHarness` over gMock
       mocks or custom fakes of `RenderProcessHost` or `WebContents`.
     - Never use `base::RunLoop().RunUntilIdle()` for cross-process or
       navigation waits; construct observers (`TestNavigationObserver`,
       `RenderProcessHostWatcher`, `base::test::TestFuture`) *before* triggering
       the action.
     - Verify cross-process test client symmetry (`SetBrowserClientForTesting()`
       only affects the browser process, not child processes) and multi-origin
       OOPIF coverage (`a.com(b.com)`, `a.com(b.com(a.com))`,
       `a.foo.com(b.foo.com)`).

3. Run the **Mandatory Pre-Output Verification & Self-Refutation Checklist**
   (drop or rewrite any candidate finding that fails):

   - **Function & Line Verification:** Never cite line numbers from
     structured/JSON diff representations where wrapper syntax or deleted lines
     shift line numbers; compute 1-based line numbers from unified diff hunk
     headers (`@@ -old_line,count +new_line,count @@`) or verify against the
     full file at the target revision so every cited line physically resides
     inside the named C++ function.
   - **Guard & Re-Entrancy Verification:** For any UAF, null-dereference, or
     synchronous re-entrancy (`//content/SECURITY.md`) finding, never flag state
     accessed *before* a re-entrant call; trace every post-invalidation use to
     the end of the function and quote the exact lines proving no guard or early
     return already protects it. Only flag re-entrancy if there is a real,
     reachable caller that can delete or re-enter - do not flag hypothetical
     misbehaving observers or delegates, and do not suggest speculative
     `WeakPtr` checks.
   - **Process, Thread, & Upstream Validation Refutation:** Confirm which
     process type and thread/sequence execute the code, and verify the invariant
     is not already enforced upstream (e.g. in `ChildProcessSecurityPolicy`,
     `SiteInfo`, or interface binders).
   - **Scope Refutation:** Drop findings on completely unrelated pre-existing
     code with no interaction with the diff (while keeping issues in existing
     code exposed or made unsafe by the diff), and separate bugs in this CL from
     wiring explicitly deferred to a follow-up `1/N` CL.
   - **Zero-Finding Allowance:** If no candidate issue survives verification,
     report a clean review rather than inventing speculative warnings or nits.

4. Report the verified findings:

   - **Automated review harness:** When invoked by an automated review agent or
     orchestrator that defines its own reporting tool or output schema, report
     each finding using that harness's format, anchored to exact 1-based file
     paths and line ranges. Prefix the first line of each finding raised by this
     skill with `[content-review]` (so it appears in collapsed Gerrit Checks
     summaries), and end the message body with
     `Feedback: https://crbug.com/596854898`. Automated findings supplement
     `//content/` OWNER review and don't replace it: don't emit approval-style
     verdicts (`LGTM`, "the design is sufficient", "this change is harmless");
     say "no issues found" instead, and phrase design concerns you can't verify
     as questions.
   - **Standalone / interactive review:** Start directly with the CL title, ID,
     and patchset (or branch/commit summary for local diffs) and a brief
     conclusion (`LGTM` if clean), followed by a **Suggested Gerrit Comments**
     section containing concise, ready-to-post comments ordered by priority and
     anchored to exact `file:line` (or `file:start-end`) locations, and then any
     additional supporting analysis if needed. Write comments and supporting
     analysis following the
     [`technical-writing` skill](/agents/shared/skills/technical-writing/SKILL.md).
