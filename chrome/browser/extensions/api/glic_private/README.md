# `glicPrivate` Extension API

This directory implements the browser-side `chrome.glicPrivate` extension API
for the Glic component extension (`chrome/browser/resources/glic/extension/`).
It bridges Gemini Web tabs to browser-owned Glic conversations, tab pinning, tab
picker UIs, favicon streaming, and encrypted page-context uploads. Conversation
and tab-sharing methods/events live directly on `chrome.glicPrivate` behind the
`ApiGlicPrivateTabSharing` feature flag (inheriting `permission:glicPrivate`
with `component_extensions_auto_granted: false`), while external Gemini Web
messages and ports remain grouped under the `"glicPrivate.tabSharing"` prefix.

## 1. Architecture and Trust Boundaries

```text
Gemini Web tab (primary main frame, exact 5-origin allowlist for conversation/tabSharing;
                legacy glicPrivate.* accepts an 8-pattern manifest.json externally_connectable
                allowlist — gemini, search, shopping, wallet, www.google.com, plus *.borg,
                *.corp, and *.prod.google.com — with background.ts ALLOWED_URL_PATTERN
                additionally checking https://*.google.com/*)
  │
  ├── external messages / runtime.Port ("glicPrivate.tabSharing")
  │     └── Component Extension Service Worker
  │           (background.ts, glic_context_uploader.ts)
  │             └── chrome.glicPrivate.*
  │
  └── <iframe src="chrome-extension://<glic-id>/tab_picker.html">  (kIframe only)
        └── OOPIF (tab_picker_app.ts, <dialog unbounded>)
              └── 5 allowlisted chrome.glicPrivate.* subframe calls
                    │
                    ▼
  Browser process (chrome/browser/extensions/api/glic_private/)
    ├── glic_private_function_base.h              (shared ExtensionFunction bases)
    ├── glic_private_api.{h,cc}                   (PreRunValidation + core APIs)
    ├── glic_private_tab_sharing_api.{h,cc}       (tab-sharing functions)
    ├── glic_private_tab_sharing_event_router.*   (events + observer lifecycle)
    └── glic_private_util.{h,cc}                  (origin/frame/account checks)
                    │
                    ▼
  Glic service layer (chrome/browser/glic/)
    ├── GlicWebDocumentSession / GlicWebHost      (document-scoped attachment)
    ├── GlicInstance / GlicSharingManager         (pinning + context extraction)
    ├── GlicPinCandidateProvider                  (ranked candidates + observer)
    └── GlicTabFaviconObserver                    (live favicon PNG updates)
```

### Default-Deny Frame Enforcement

`GlicPrivateFunction::PreRunValidation()` centralizes execution-context
enforcement via `virtual bool AllowsTabPickerSubframe() const` (default `false`):

- All `glicPrivate.*` functions fail closed to **service-worker-only**
  (`render_frame_host() == nullptr`) for the Glic component extension unless
  explicitly opted in.
- Only 5 functions override `AllowsTabPickerSubframe()` to `true`:
  `getEmbedderDocumentId`, `getPinCandidates`, `pinTabs`, `getPinnedTabs`, and
  `unpinTabs`.
- Execution context split across picker modes (strict single-mode enforcement):
  - `openPinnedTabPicker` is **service-worker-only** and allowed strictly in
    `kModal` (rejected with `local-tab-picker-modal-disabled` in `kIframe` and
    `kWeb`).
  - `getEmbedderDocumentId` is always **subframe-only** (`tab_picker.html` in
    `kIframe`; rejected with `local-tab-picker-iframe-disabled` in
    `kModal`/`kWeb`).
  - `getPinCandidates` and `pinTabs` are **subframe-only** in `kIframe`
    (rejecting the service worker with `local-invalid-tab-picker-subframe`),
    disabled in `kModal`, and **service-worker-only** in `kWeb` (rejecting
    frames with `local-service-worker-required`).
  - `getPinnedTabs` and `unpinTabs` accept both the service worker and a valid
    `tab_picker.html` subframe (in `kIframe`).
- Every subframe call must pass `IsValidGlicTabPickerSubframe()` (active, live
  `tab_picker.html` belonging to the component extension whose direct parent is
  the outermost primary main frame on an allowlisted Gemini Web origin) and
  require `kUnboundedElement` + `kIframe`.

## 2. Caller, Account, and Profile Gates

Every conversation-binding and tab-sharing entrypoint validates the host tab
through `ValidateGeminiWebRenderFrameHost()`:

- **Origin & upload-host allowlists (IFTTT-locked)**: Exact 5-origin set in
  `glic::IsGeminiOrigin()` (`chrome/browser/glic/host/guest_util.cc`), mirrored
  via hub-and-spoke `LINT.IfChange(GeminiWebOrigins)` / `LINT.ThenChange(...)`
  checks centered on `chrome/browser/resources/glic/extension/gemini_origins.ts`
  (with `guest_util.cc`, `manifest.json`, and `tab_picker.html` each pointing
  back to `gemini_origins.ts`). Context-upload hosts in
  `IsValidContextUploadUrl()` (`glic_private_api.cc`) are similarly mirrored
  with `manifest.json` `host_permissions` via
  `LINT.IfChange(GlicContextUploadHosts)`.
- **Document & frame state**: `documentId` must resolve to an active, live
  outermost primary main frame (`IsInPrimaryMainFrame() && IsActive() &&
  IsRenderFrameLive() && GetParentOrOuterDocument() == nullptr`) backed by a
  `tabs::TabInterface` in the same profile. Subframes, prerendered pages, and
  BackForwardCache documents are rejected (`local-invalid-document-id`).
- **Profile & Glic readiness**: Non-OTR, non-shutting-down profile with
  `GlicFeature::kGooglePageInvocation`, `GlicEnabling::IsEnabledAndConsentForProfile()`,
  and `GlicEnabling::IsReadyForProfile()`. Tab-sharing currently reuses general
  profile Glic consent (`IsEnabledAndConsentForProfile()`); dedicated
  tab-sharing consent is tracked as a follow-up in b/594410449. (By contrast,
  `ChromeContentBrowserClient::IsUnboundedElementAllowed()` gates only on
  static/structural invariants matching `ChromeContentRendererClient` so
  mid-session consent/readiness changes return graceful API errors rather than
  triggering `ReportBadMessage()` in the extension renderer.)
- **Primary-account match**: The profile must have a signed-in primary account
  and `contextual_tasks::IsUrlForPrimaryAccount()` must match the document's
  committed URL (rejecting `/u/1/` secondary-account tabs with
  `local-account-mismatch`).
- **Visibility & user activation**:
  - `openPinnedTabPicker`: requires `kModal` mode, active, non-hidden host tab,
    and `RenderFrameHost::HasTransientUserActivation()`.
  - `pinTabs`: requires active, non-hidden host tab plus browser-verified
    transient user activation — `user_gesture() &&
    render_frame_host()->HasTransientUserActivation()` from `tab_picker.html`
    in `kIframe`, or single-use
    `host_tab->GetContents()->GetPrimaryMainFrame()->ConsumeTransientUserActivation()`
    in `kWeb`.
  - `kWeb` `getPinCandidates` and `onPinCandidatesChanged` pushes: require an
    active, non-hidden Gemini host tab; `getPinCandidates` also requires
    `HasTransientUserActivation()` when starting/re-arming a picker session or
    changing the search query, plus a per-session pull rate limit.

## 3. Tab Picker Modes

Controlled by `extensions_features::kApiGlicPrivateTabSharing` and its
`tab_picker_mode` `FeatureParam` (`chrome://flags/#glic-private-tab-sharing`),
exposed through `glicPrivate.getState()` as `ProfileState.tabPickerMode`
(defaults to `"modal"`):

| Mode | FeatureParam | UI Surface | Notes |
| :--- | :--- | :--- | :--- |
| `kModal` | `"modal"` (default) | Native `GlicTabPickerModal` | Triggered via `openPinnedTabPicker` with user activation. |
| `kIframe` | `"iframe"` | Unbounded component-extension `tab_picker.html` OOPIF | Logs a warning and sets `tabSharingAllowed = false` if `blink::features::kUnboundedElement` is disabled; rejects `openPinnedTabPicker`. |
| `kWeb` | `"web"` | Gemini Web native picker via SW proxy | Disables `UnboundedElement`, subframe APIs, and `openPinnedTabPicker`; delegates candidate ranking directly to `GlicPinCandidateProvider::GetPinCandidates()`. |

### Platform Support

The flag and APIs target Desktop and Desktop Android (`kOsDesktop | kOsAndroid`)
using `BrowserWindowInterface` / `TabListInterface` iteration. On Android,
`UnboundedElement` works on real Android U+ devices; Android browsertests
currently skip `kIframe` suites (`#if BUILDFLAG(IS_ANDROID)`) due to
emulator failures tracked in crbug.com/544212552.

### `tab_picker.html` Clickjacking and Styling Defenses (`kIframe`)

- **IOv2 visibility & PEPC settling**: `GlicTabPickerAppElement` observes both
  `#shareTabsTrigger` and `#tabMenu`'s dialog with IntersectionObserver v2
  (`threshold: [0, 1.0], trackVisibility: true, delay: 100`), enforces a 500 ms
  visibility/stability settling window (reset on internal layout shift or
  occlusion; host-page `<iframe>` translation is tracked in b/594407113 because
  `hasRectMoved_()` compares rects in iframe-local coordinates), closes
  `#tabMenu` on trigger occlusion, and gates trigger/row actions on
  `event.isTrusted`.
- **Constrained PEPC styling**: Initial style tokens may arrive via URL query
  parameters (`cs`, `bg`, `fg`, `tr`, `th`, `mr`, `fs`, `fw`, `ff`) and live
  updates arrive via `postMessage` strictly from `window.top` on an allowlisted
  Gemini Web origin; both paths pass through the same
  `applyValidatedStyleTokens_()` validator. Colors must be opaque and satisfy
  >= 4.5:1 WCAG contrast (invalid colors reset to defaults); border radii,
  trigger height (`32-48px`), font size (`12-17px`), font weight (`400-600`),
  and font families are clamped/allowlisted. Each `postMessage` replaces the
  non-`colorScheme` token snapshot wholesale (so embedders sending updates must
  include all active tokens such as `triggerHeightPx` rather than relying on
  initial query values), and embedders must size the `<iframe>` height to at
  least `triggerHeightPx` (otherwise `#shareTabsTrigger` overflows the iframe
  viewport with `intersectionRatio < 0.99` and IOv2 occlusion protection
  intentionally fails closed).

### `kWeb` Native Picker Guardrails

- **Ranking delegation**: Delegates MRU candidate enumeration and ranked search
  (scoring URL-fallback tab titles, hostnames, and tab-group titles, and
  omitting non-matching tabs for non-empty queries via
  `exclude_non_matches = true`) directly to
  `GlicWebDocumentSession::GetPinCandidates()` ->
  `GlicPinCandidateProvider::GetPinCandidates()`, then post-filters with
  `IsTabEligibleForGlicContextSharing()`.
- **Hard browser-side caps & rate limiting**: Unified hard cap of `5`
  candidates for both empty and search queries (compared to `50` in `kIframe`),
  raw UTF-8 byte capping before UTF-16 conversion with surrogate-safe
  truncation at `256` UTF-16 code units, transient user activation required
  when starting/re-arming a picker session or changing the search query
  (`local-missing-user-gesture`), and a per-session token-bucket pull rate
  limit (`local-rate-limited`) persisted across `switchConversation` (reset
  only on session detach/BFCache/shutdown).
- **URL/domain stripping & domain-presence caveat**: C++ clears
  `PinCandidateTab.domain` to `""` and `background.ts` omits `domain` when
  forwarding to Gemini Web (`PinCandidateTab` has no `url` field); untitled
  tabs return an empty `title` string rather than falling back to the host/URL.
  Because query ranking and filtering delegate to `GlicPinCandidateProvider`
  with `exclude_non_matches = true`, however, domain matching acts as a direct
  presence filter rather than just a ranking-order signal (empty vs. non-empty
  results reveal whether an eligible tab matches the queried host, even for
  untitled tabs, bounded by the user-activation and rate-limit gates). This
  behavior must be evaluated during Security/Privacy sign-off before launch (a
  title-only provider option can be added if needed). (By contrast, in
  `kIframe` mode, `PinCandidateTab.domain` is populated and untitled tabs fall
  back to the domain or filename, remaining confined inside the extension
  OOPIF.)
- **Surfaced-candidate allowlist & partial `pinTabs` contract**:
  `GlicPrivateTabSharingEventRouter` records recently surfaced
  `{tabs::TabHandle, content::WeakDocumentPtr}` entries per session (bounded to
  `20`, inserted in reverse ranked order so top-ranked candidates evict last
  from the LRU deque). `kWeb` `pinTabs` consumes transient user activation
  (single-use per click) and rejects any tab not present with a matching live
  primary document, preventing `TabHandle` enumeration and cross-document
  navigation TOCTOU. For callers, `pinTabs` follows a partial-success,
  non-error contract: invalid, unsurfaced, ineligible, host, or over-cap IDs
  cause the call to resolve to `false` (rather than rejecting) while still
  pinning any valid eligible entries in the same batch.
- **Inactivity expiry**: A `60s` per-session timer resets when activating or
  changing the search query (never on identical passive refreshes) and tears
  down live candidate observers (`web_picker_active`,
  `pin_candidates_subscription`) on expiry while keeping
  `surfaced_web_candidate_handles` alive until conversation switch, session
  detach, or BFCache (so pausing >60s and clicking a visible row still pins).

## 4. Eligibility and Privacy Contract

- **Single source of truth**: `PageContextEligibility` /
  `PageContextEligibilityHelper` plus the `disable_context_sharing_list`
  `FeatureParam` (`kGlicTabSharingDisableContextSharingListParam`) evaluated in
  `chrome/browser/glic/host/context/glic_sharing_utils.{h,cc}`. URL checks
  unwrap `filesystem:` / `blob:` origins, resolve opaque-origin precursors when
  needed, and strip trailing host dots.
- **Surfacing vs. extraction split**:
  - Surfacing (`IsTabEligibleForGlicContextSharing()`, used by pickers,
    `getPinnedTabs`, `onPinnedTabsChanged`, `getTabFaviconById`, and
    `onTabFaviconChanged`) excludes `kNotEligible` tabs and blocked URLs while
    keeping transiently `kUnknown` tabs (such as discarded or mid-navigation
    tabs) visible.
  - Extraction (`getContextFromTab`) strictly requires `kEligible` and a
    non-discarded `WebContents` both before and after async extraction
    (returning `tab-eligibility-unknown` otherwise). If the
    `PageContextEligibility::GetAsync` callback is dropped, extraction fails
    closed (`tab-not-eligible`); if the library is unavailable (`nullptr`),
    extraction still enforces `disable_context_sharing_list` and fails closed
    on null APC metadata for `http:`/`https:`/`data:`/`blob:` documents while
    failing open on the optional library check.
- **Post-extraction TOCTOU checks**: Before returning APC,
  `GlicPrivateGetContextFromTabFunction::MaybeCompleteRequest()`
  re-validates `documentId`, primary `CoreAccountId`, `InstanceId`, pinned
  state, `WeakDocumentPtr`, same-origin/URL stability, live + APC frame URLs
  via `CheckPageEligibility()`, and
  `IsExtractedPageContextEligibleForGlicSharing()` (always requesting at least
  `kMinGlicSharingEligibilityMetaTags` = 256 meta tags per frame).
- **Opaque per-document tab IDs**: Every `tabId` surfaced via
  `getPinnedTabs`, `getPinCandidates`, `getContextFromTab`,
  `onPinnedTabsChanged`, and `onTabFaviconChanged` is a per-document random
  128-bit `base::UnguessableToken` hex string mapped bidirectionally to
  `tabs::TabHandle` in `GlicPrivateTabSharingEventRouter` (`OpaqueTabIdMap`),
  never the raw process-wide monotonic `TabHandle` integer. Because the map is
  keyed by `TabHandle` (not the pinned tab's `DocumentId`), opaque IDs remain
  stable across pinned-tab navigations and hibernation/discard, while rotating
  on conversation switch, session detach, or BFCache and staying isolated across
  Gemini tabs. Raw decimal `TabHandle` strings are rejected with
  `"Invalid tabId."` (or `false` in batch `pinTabs`/`unpinTabs`); unknown or
  cross-document tokens fail closed with `"tab-not-pinned"` / `false`. The map
  is bounded via LRU pruning (`512` entries per session) that drops closed tabs
  first and always preserves pinned and live `kWeb` surfaced handles.
- **Minimal metadata & favicon streaming**: `BuildTabSharingTabData()` emits
  only the opaque `tabId` and optional `title` (no URL, domain, or favicon URL).
  Live favicons come from `GlicTabFaviconObserver` via
  `GlicWebDocumentSession::SubscribeToTabFavicon()` and are encoded as PNG
  bytes (`onTabFaviconChanged` / `getTabFaviconById`) rather than using
  deprecated `TabData` favicon fields.

## 5. Service Worker Uploader and Observer Lifecycle

### Service Worker Uploader (`glic_context_uploader.ts`)

- Fetches serialized `AnnotatedPageContent` via `getContextFromTab`, encrypts
  it client-side with Tink AES-GCM (`AesGcmKey`), and always uploads the
  encrypted bytes via a Scotty raw upload (`X-Goog-Upload-Protocol: raw`). By
  default (`skip_process_file=false`), it then calls `ProcessFile` with the
  Scotty `blobId` and returns both `blobId` and `referenceId`. When
  `skip_process_file=true` on `kApiGlicPrivateTabSharing`,
  `getContextUploadConfig()` omits `uploadGrpcUrl` and the uploader returns
  `blobId` directly without calling `ProcessFile`. The serialized Tink keyset is
  sent in the attachment metadata (and cached in `chrome.storage.session`), so
  this encryption protects the blob in transit and in Scotty storage rather than
  hiding plaintext from the Gemini backend.
- Obtains OAuth2 credentials and browser-validated upload endpoints
  (`IsValidContextUploadUrl()`) via `chrome.glicPrivate.getContextUploadConfig()`,
  with a single token-refresh retry on HTTP 401 or OnePlatform ESF
  `UNAUTHENTICATED` (16) (`google.rpc.Status` / `StreamBody.status`).
- Caches uploaded descriptors in `chrome.storage.session` keyed per
  `(documentId, tabId)` and validated by APC content SHA-256 with a 5-minute
  TTL (with in-flight deduplication per `(documentId, tabId, sha256Hex)`).
- Enforces a `10s` per-fetch abort timeout and a `15s` overall
  `createBrowserContext` deadline.
- Prevents stale writes after unpin/switch/disconnect using per-tab
  `AbortController` cancellation + monotonic `tabGenerations`, per-document
  monotonic `documentEpochs`, and serialized `documentStorageChains`.

### Session and Observer Lifecycle

- `GlicWebDocumentSession` (via `GlicWebHost`) binds a Gemini Web document to a
  `GlicInstance` without instantiating or awakening `GlicInstanceImpl::host_`.
- Navigating a bound Gemini tab into BackForwardCache detaches the session
  (retaining `last_conversation_id_` for committed conversations, or
  `bfcache_instance_id_` for an uncommitted blank instance for Back-navigation
  reassociation) and clears all picker state, surfaced handles,
  `opaque_tab_ids`, and subscriptions in `GlicPrivateTabSharingEventRouter`.
- **Picker-open-only candidate observation**: Rather than maintaining a
  duplicate profile-wide `GlicTabObserver` or timer,
  `GlicPrivateTabSharingEventRouter` subscribes per active-picker session to
  `GlicWebDocumentSession::AddPinCandidatesChangedCallback()`, sharing
  `GlicPinCandidateProviderImpl`'s `GlicTabObserver` and exponential-backoff
  `UpdateThrottler` (`50ms -> 250ms`), alongside lightweight per-tab
  `PageContextEligibilityHelper` trackers coalesced via `PostTask`:
  - `tab_picker.html` adds `onPinCandidatesChanged` only while `#tabMenu` is
    open and removes it immediately on close/error/disconnect;
    `getEmbedderDocumentId` never activates candidate observation.
  - `background.ts` registers `onPinCandidatesChanged` in `kWeb` mode only once
    `getPinCandidates` is invoked for a connected port and unregisters it on
    disconnect, conversation switch, state reset, or mode invalidation.
  - `OnListenerRemoved()` and `kWeb` inactivity expiry synchronously release
    `pin_candidates_subscription` (allowing `GlicPinCandidateProviderImpl` to
    tear down its `GlicTabObserver` when no observers remain) without clearing
    any `surfaced_web_candidate_handles` (including the expiring session's own).
    Because `OnListenerRemoved()` fires only once the last
    `onPinCandidatesChanged` listener is removed across the service worker, an
    individual tab disconnecting while another Gemini tab is still picking
    relies on session detach or the `60s` inactivity expiry timer; session
    detach/eviction, BFCache, and conversation switch (including in-place
    blank-instance reuse) additionally clear `opaque_tab_ids` (all modes) and
    `surfaced_web_candidate_handles` (`kWeb`).
