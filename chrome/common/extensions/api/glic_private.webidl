// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

enum ProfileReadyState {
  // Unknown failure, not ready.
  "error",
  // Would be ready if the user updated their profile sign in state.
  "sign-in-required",
  // Ready to use Gemini
  "ready",
  // Not eligible to use Gemini in Chrome due to admin controls.
  "disabled-by-admin",
  // Not eligible to use Gemini in Chrome based on account capability
  // values.
  "ineligible",
  // Not eligible due to country location mismatch.
  "location-mismatch",
  // Not eligible due to account capabilities.
  "ineligible-account"
};

enum TabPickerMode {
  "modal",
  "iframe",
  "web"
};

dictionary ProfileState {
  // Computed high-level states

  required boolean isEnabled;
  required boolean isEnabledAndConsented;
  required ProfileReadyState readyState;

  // Per-feature capabilities

  required boolean liveAllowed;
  required boolean shareImageAllowed;
  required boolean actuationAllowed;
  required boolean userEnableActuationOnWeb;
  required boolean invocationSourceEnabled;
  required boolean tabSharingAllowed;
  // Active tab picker presentation mode. Optional in the schema for backwards
  // compatibility with older Chrome versions; always populated (defaulting to
  // "modal", including when `tabSharingAllowed` is false) on builds that
  // support this field.
  TabPickerMode tabPickerMode;
};

enum InvocationSource {
  "unknown",
  "universal-cart",
  "promotion-page",
  "web-continuity"
};

dictionary GetStateParams {
  InvocationSource invocationSource;
};

dictionary InvokeDetails {
  // The prompt ID to lookup from Chrome, required unless called from the
  // promotion page or web continuity.
  DOMString promptId;

  // The source of the invocation.
  required InvocationSource invocationSource;

  // Document ID of the page that originated the invocation.
  // This is provided by the caller (the extension background page) to specify
  // the context of the user's action, since the API itself is called from the
  // background context.
  required DOMString documentId;

  // Whether should invoke the task in a new tab. Default to false.
  boolean inNewTab;

  // The conversation ID to focus in Glic, optional.
  DOMString conversationId;

  // The turn ID to focus within the conversation in Glic, optional.
  DOMString turnId;

  // The destination HTTPS URL (at most 1024 characters after URL
  // canonicalization) to navigate to when invoking Glic, optional. Valid only
  // for "web-continuity" invocations without `promptId`; otherwise fails with
  // "local-invalid-target-url".
  DOMString targetUrl;
};

// Target conversation metadata passed to `switchConversation` when binding a
// Gemini Web document to an existing conversation. Omit `conversationId` to
// switch to a fresh zero-state conversation.
dictionary SwitchConversationInfo {
  // Server conversation ID to switch to, or omitted for a new conversation.
  DOMString conversationId;
  // Optional display title for the conversation.
  DOMString conversationTitle;
  // Optional turn ID within the conversation.
  DOMString turnId;
};

// Newly minted server conversation metadata registered on the bound Gemini Web
// document's Glic instance via `registerConversation`.
dictionary RegisterConversationInfo {
  // Newly minted server conversation ID to associate with the instance.
  required DOMString conversationId;
  // Optional display title for the conversation.
  DOMString conversationTitle;
  // Optional turn ID within the conversation.
  DOMString turnId;
};

// Endpoint URLs and OAuth2 bearer token returned by `getContextUploadConfig`
// for uploading encrypted browser context from the extension service worker.
dictionary ContextUploadConfig {
  // ProcessFile endpoint URL for registering uploaded Scotty blobs. Omitted
  // when `skip_process_file` is enabled and uploads go to Scotty only.
  DOMString uploadGrpcUrl;
  // Scotty blob upload endpoint URL for uploading page context payloads.
  required DOMString uploadScottyUrl;
  // Short-lived OAuth2 access token for authenticating context uploads.
  required DOMString authToken;
};

// Trigger source recorded in metrics when unpinning shared tabs.
enum UnpinTrigger {
  // Default fallback when the caller does not specify a trigger.
  "web-client-unknown",
  // User toggled a tab off from a pin-candidates list or picker.
  "candidates-toggle",
  // User dismissed a shared-tab chip in Gemini Web.
  "chip",
  // Unpinned automatically as part of an actuation flow.
  "actuation"
};

// Display metadata for a pinned tab shared with a Gemini Web document. URLs
// are intentionally omitted so the extension only surfaces the tab title and
// opaque handle.
dictionary TabData {
  // Opaque per-document random token identifying the tab within this session.
  required DOMString tabId;
  // Current tab title, omitted when unavailable or empty.
  DOMString title;
};

// Optional parameters for unpinning shared tabs.
dictionary UnpinTabsOptions {
  // Trigger source for metrics attribution. Defaults to "web-client-unknown".
  UnpinTrigger unpinTrigger;
};

// Options controlling which page context artifacts are extracted for a pinned
// tab.
dictionary TabContextOptions {
  // Whether to extract serialized `AnnotatedPageContent` protobuf bytes.
  // Defaults to true.
  boolean annotatedPageContent;
  // Maximum number of HTML `<meta>` tags to capture (clamped to >= 0).
  // Defaults to 0.
  long maxMetaTags;
};

// Extracted annotated page content payload for a pinned tab.
dictionary AnnotatedPageData {
  // Serialized `optimization_guide::proto::AnnotatedPageContent` protobuf
  // bytes, omitted if extraction produced no content.
  ArrayBuffer annotatedPageContent;
};

// Result returned by `getContextFromTab`.
dictionary TabContextResult {
  // Current display metadata for the extracted tab.
  required TabData tabData;
  // Extracted annotated page data when requested and available.
  AnnotatedPageData annotatedPageData;
};

// Options controlling candidate tab listing for the tab picker.
dictionary GetPinCandidatesOptions {
  // Maximum number of candidate tabs to return across windows.
  long maxCandidates;
  // Optional case-insensitive search query filtering candidates by title/URL.
  DOMString query;
};

// Display metadata for a candidate tab eligible for pinning in the tab picker.
dictionary PinCandidateTab {
  // Opaque per-document random token identifying the tab within this session.
  required DOMString tabId;
  // Current tab title.
  required DOMString title;
  // Formatted display domain for the tab's URL.
  required DOMString domain;
  // PNG `data:image/png;base64,...` favicon URL, omitted if unavailable.
  DOMString faviconDataUrl;
  // Whether the tab is currently pinned to the session.
  required boolean isPinned;
};

// A browser window group of candidate tabs shown in the tab picker.
dictionary PinCandidateWindow {
  // Opaque string identifying the browser window.
  required DOMString windowId;
  // Localized display label for the window group.
  required DOMString windowLabel;
  // Whether this window hosts the calling Gemini Web tab.
  required boolean isCurrentWindow;
  // Ordered candidate tabs in this window.
  required sequence<PinCandidateTab> tabs;
};

// Snapshot of pin candidates and selection limits returned by
// `getPinCandidates`.
dictionary PinCandidatesSnapshot {
  // Windows containing candidate tabs, ordered with the current window first.
  required sequence<PinCandidateWindow> windows;
  // Maximum number of tabs that may be pinned concurrently in this session.
  required long maxSelectableTabs;
};

// Listener invoked when the set of pinned tabs or any pinned tab's title
// changes for a validated Gemini Web document.
// |documentId|: `ExtensionApiFrameIdMap::DocumentId` string of the bound
// Gemini Web primary main frame.
// |tabs|: Full current list of pinned tabs for the document's session.
callback OnPinnedTabsChangedListener =
    undefined (DOMString documentId, sequence<TabData> tabs);

// Event fired when pinned tabs or their metadata change for a bound Gemini Web
// document.
interface OnPinnedTabsChangedEvent : ExtensionEvent {
  static undefined addListener(OnPinnedTabsChangedListener listener);
  static undefined removeListener(OnPinnedTabsChangedListener listener);
  static boolean hasListener(OnPinnedTabsChangedListener listener);
};

// Listener invoked when a pinned tab's favicon updates for a validated Gemini
// Web document.
// |documentId|: `ExtensionApiFrameIdMap::DocumentId` string of the bound
// Gemini Web primary main frame.
// |tabId|: Opaque per-document random token of the pinned tab.
// |favicon|: PNG-encoded favicon bytes, or omitted when unavailable or
// cleared.
callback OnTabFaviconChangedListener = undefined (
    DOMString documentId,
    DOMString tabId,
    optional ArrayBuffer favicon);

// Event fired when a pinned tab's favicon changes for a bound Gemini Web
// document.
interface OnTabFaviconChangedEvent : ExtensionEvent {
  static undefined addListener(OnTabFaviconChangedListener listener);
  static undefined removeListener(OnTabFaviconChangedListener listener);
  static boolean hasListener(OnTabFaviconChangedListener listener);
};

// Listener invoked when the set of pin candidates or their metadata may have
// changed for a validated Gemini Web document.
// |documentId|: `ExtensionApiFrameIdMap::DocumentId` string of the bound
// Gemini Web primary main frame.
callback OnPinCandidatesChangedListener = undefined (DOMString documentId);

// Event fired when pin candidates change for a bound Gemini Web document.
interface OnPinCandidatesChangedEvent : ExtensionEvent {
  static undefined addListener(OnPinCandidatesChangedListener listener);
  static undefined removeListener(OnPinCandidatesChangedListener listener);
  static boolean hasListener(OnPinCandidatesChangedListener listener);
};

// Programmatic error codes returned in rejection messages by `glicPrivate`
// methods so callers can branch or log telemetry reliably. Unexpected internal
// failures may still reject with free-form diagnostic strings.
enum ErrorCode {
  "local-invalid-invocation-source",
  "local-missing-prompt-id",
  "server-missing-prompt",
  "http-error",
  "parse-error",
  "local-no-active-tab",
  "local-glic-not-enabled",
  "local-glic-not-ready",
  "local-glic-actuation-not-allowed",
  "local-glic-not-enabled-and-consented",
  "local-account-mismatch",
  "local-invalid-document-id",
  "local-conversation-not-found",
  "local-no-bound-tabs",
  "local-tab-not-in-window",
  "local-glic-access-from-page-disabled",
  "local-missing-user-gesture",
  "local-invalid-target-url",
  "tab-not-pinned",
  "tab-not-eligible",
  "tab-eligibility-unknown",
  "local-tab-picker-modal-disabled",
  "local-tab-picker-iframe-disabled",
  "local-invalid-tab-picker-subframe",
  "local-invalid-tab-picker-caller",
  "local-service-worker-required",
  "local-rate-limited"
};

// Private API for Gemini (Glic) synchronization.
[implemented_in="chrome/browser/extensions/api/glic_private/glic_private_api.h"]
interface GlicPrivate {
  // Retrieves the current Glic state for the profile.
  // |Returns|: Promise that resolves to the current Glic state.
  // |PromiseValue|: state: The current Glic state.
  static Promise<ProfileState> getState(DOMString documentId,
      optional GetStateParams params);

  // Invokes glic with details.
  // |Returns|: Promise that resolves when invocation is successful.
  static Promise<undefined> invoke(InvokeDetails details);

  // Checks whether a particular conversation ID is present.
  // |Returns|: Promise that resolves to true if the conversation is present.
  // |PromiseValue|: isPresent: True if conversation is present, false otherwise.
  static Promise<boolean> hasConversation(DOMString conversationId);

  // Checks whether an active local actuation task with a live tab is present
  // for `conversationId` in this profile.
  // |Returns|: Promise that resolves to true if an active local actuation tab
  // is present for the conversation.
  // |PromiseValue|: isPresent: True if present, false otherwise.
  static Promise<boolean> hasActiveActuationTab(DOMString conversationId);

  // Activates the active actuation tab for a conversation, or falls back to a
  // tab with that conversation open in the side panel.
  // |Returns|: Promise that resolves when the activation operation is
  // successful.
  static Promise<undefined> activateTabWithConversation(
      DOMString conversationId);

  // Switches the bound Gemini Web document to an existing conversation or a
  // fresh zero-state conversation when |info.conversationId| is omitted.
  // Rotates per-document opaque `tabSharing` tab IDs and clears web-picker
  // surfaced state for `documentId`.
  // |Returns|: Promise that resolves when the switch completes.
  static Promise<undefined> switchConversation(
      DOMString documentId,
      optional SwitchConversationInfo info);

  // Registers a newly minted server conversation ID on the bound Gemini Web
  // document's instance.
  // |Returns|: Promise that resolves when registration completes.
  static Promise<undefined> registerConversation(
      DOMString documentId,
      RegisterConversationInfo info);

  // Retrieves the Model Quality Logging Service (MQLS) client ID for Glic.
  // |Returns|: Promise that resolves to the MQLS client ID.
  // |PromiseValue|: clientId
  static Promise<DOMString> getModelQualityClientId(DOMString documentId);

  // Retrieves endpoint URLs and an OAuth2 token for uploading encrypted
  // browser context from the extension service worker. If |invalidatedToken| is
  // provided, that exact stale token is evicted from the cache before fetching.
  // |Returns|: Promise that resolves to the upload configuration.
  // |PromiseValue|: config
  static Promise<ContextUploadConfig> getContextUploadConfig(
      DOMString documentId,
      optional DOMString invalidatedToken);

  // --- Tab sharing and context extraction ---
  // The methods and events below are gated behind `ApiGlicPrivateTabSharing`
  // and require a validated Gemini Web primary main-frame `documentId`
  // (`ExtensionApiFrameIdMap::DocumentId` string) belonging to the calling
  // non-OTR profile with Glic enabled, consented, and matched to the primary
  // signed-in account.

  // Opens the browser-native pinned-tab picker modal anchored to the active
  // Gemini Web tab identified by `documentId`, or activates the existing modal
  // if one is already open. Requires transient user activation on the document
  // and an active, visible host tab.
  // |Returns|: Promise that resolves once the picker modal is shown or
  // activated.
  static Promise<undefined> openPinnedTabPicker(DOMString documentId);

  // Returns the `ExtensionApiFrameIdMap::DocumentId` string of the validated
  // Gemini Web primary main frame embedding the calling extension iframe.
  // Only callable from the `tab_picker.html` subframe in `kIframe` mode.
  // |Returns|: Promise that resolves to the embedder's document ID.
  // |PromiseValue|: documentId: Embedder Gemini Web primary main-frame ID.
  static Promise<DOMString> getEmbedderDocumentId();

  // Lists candidate tabs eligible for pinning in `documentId`'s session,
  // grouped by browser window. Callable from the `tab_picker.html` subframe
  // in `kIframe` mode (validated against the embedder's `documentId`) or from
  // the component extension service worker in `kWeb` mode.
  // |Returns|: Promise that resolves to the pin-candidates snapshot.
  // |PromiseValue|: snapshot: Grouped candidate tabs and selection cap.
  static Promise<PinCandidatesSnapshot> getPinCandidates(
      DOMString documentId,
      optional GetPinCandidatesOptions options);

  // Pins each valid, eligible tab in `tabIds` up to the session's pin cap,
  // skipping invalid, ineligible, excluded, or over-cap entries. Valid entries
  // in the same batch are still pinned even if others are skipped. Callable
  // from the `tab_picker.html` subframe in `kIframe` mode (validated against
  // the embedder's `documentId`) or from the component extension service
  // worker in `kWeb` mode.
  // |Returns|: Promise that resolves to whether every requested tab was pinned.
  // |PromiseValue|: pinnedAll: True when every requested tab ID was valid and
  // pinned (or already pinned), false if any entry was skipped.
  static Promise<boolean> pinTabs(DOMString documentId,
                                  sequence<DOMString> tabIds);

  // Retrieves the tabs currently pinned to `documentId`'s session, or an empty
  // list if the document has not yet attached to a session.
  // |Returns|: Promise that resolves to the current pinned tabs.
  // |PromiseValue|: tabs: Current pinned tabs for the document's session.
  static Promise<sequence<TabData>> getPinnedTabs(DOMString documentId);

  // Retrieves PNG-encoded favicon bytes for `tabId` if it is currently pinned
  // to `documentId`'s session. Rejects with "Invalid tabId." for malformed
  // non-token strings, or "tab-not-pinned" when `tabId` is unmapped or not
  // pinned to the session.
  // |Returns|: Promise that resolves to PNG bytes, or null if the tab has no
  // favicon.
  // |PromiseValue|: favicon: PNG-encoded favicon bytes, or null.
  static Promise<ArrayBuffer?> getTabFaviconById(DOMString documentId,
                                                 DOMString tabId);

  // Unpins each valid `tabId` in `tabIds` from `documentId`'s session. Valid
  // entries in the batch are unpinned even when other entries are invalid or
  // not pinned.
  // |Returns|: Promise that resolves to whether every entry was unpinned.
  // |PromiseValue|: unpinnedAll: True if every requested tab ID was valid and
  // unpinned, false if any entry was invalid or not pinned.
  static Promise<boolean> unpinTabs(DOMString documentId,
                                    sequence<DOMString> tabIds,
                                    optional UnpinTabsOptions options);

  // Unpins all tabs currently pinned to `documentId`'s session.
  // |Returns|: Promise that resolves once all pinned tabs are unpinned.
  static Promise<undefined> unpinAllTabs(DOMString documentId,
                                         optional UnpinTabsOptions options);

  // Extracts page context (such as serialized `AnnotatedPageContent`) from
  // `tabId`, which must remain pinned to `documentId`'s attached session and
  // eligible for sharing across the asynchronous extraction. Rejects with
  // "Invalid tabId." for malformed non-token strings, or "tab-not-pinned",
  // "tab-not-eligible", or "local-no-active-tab" if the tab, token, or session
  // state changes before extraction completes.
  // |Returns|: Promise that resolves to the extracted tab context.
  // |PromiseValue|: result: Extracted tab metadata and page content.
  static Promise<TabContextResult> getContextFromTab(
      DOMString documentId,
      DOMString tabId,
      optional TabContextOptions options);

  // Fired when the pinned tabs or their titles change for a bound Gemini Web
  // document.
  static attribute OnPinnedTabsChangedEvent onPinnedTabsChanged;

  // Fired when a pinned tab's favicon updates for a bound Gemini Web document.
  static attribute OnTabFaviconChangedEvent onTabFaviconChanged;

  // Fired when pin candidates change for a bound Gemini Web document.
  static attribute OnPinCandidatesChangedEvent onPinCandidatesChanged;
};

partial interface Browser {
  static attribute GlicPrivate glicPrivate;
};
