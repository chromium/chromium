// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Private API for extracting and inspecting Annotated Page Content (APC)
// snapshots, viewport screenshots, and live Blink DOM nodes for debugging.

enum SnapshotType {
  "apc",
  "screenshot",
  "apc_and_screenshot"
};

dictionary ApcOptions {
  // Selects the Annotated Page Content / screenshot data to return. Defaults to
  // apc. Screenshot-only requests still extract Annotated Page Content
  // internally to support sensitive-field redaction.
  SnapshotType type;

  // Requests content-only Annotated Page Content, omitting interaction details,
  // geometry, and stacking order. Defaults to false.
  boolean excludeActionableDetails;

  // Excludes Annotated Page Content from frames outside the top-level page's
  // site. Defaults to false.
  boolean excludeCrossSiteFrames;

  // Excludes nodes and subtrees identified as advertising.
  // Defaults to false.
  boolean excludeAdRelated;

  // Maximum number of named HTML meta elements to include. Must be nonnegative.
  // Zero or omission excludes meta elements.
  long maxMetaElements;
};

// A snapshot is the result of one capture request. It contains structured
// Annotated Page Content (APC), a screenshot (an image of the visible
// viewport), or both.
dictionary ApcSnapshot {
  // Base64-encoded optimization_guide.proto.AnnotatedPageContent bytes.
  // Present for apc and apc_and_screenshot snapshots.
  DOMString apcBase64;

  // Base64-encoded PNG bytes of the visible viewport.
  // Present for screenshot and apc_and_screenshot snapshots.
  DOMString screenshotBase64;
};

// Private API for Annotated Page Content (APC) debugging in Chrome.
interface ApcPrivate {
  // Synchronously resolves a Blink DOMNodeId (or array of IDs) in the calling
  // frame's document. Unknown, invalid, detached, or other-document nodes
  // return null. Arrays preserve input order and return null for each invalid
  // entry. IDs are renderer-local; pair each ID with its source frame and
  // invoke this API in that frame's isolated world, as IDs from another
  // renderer can collide with IDs in the calling renderer.
  // Only available to the APC Debugging Extension in content scripts; on
  // Stable, restricted to Chrome Web Store installs.
  [nocompile] static any getNodeForDomNodeId(any domNodeIdOrIds);

  // Synchronously returns a Blink DOMNodeId (or array of IDs) for live DOM
  // Nodes in the calling frame's document. Non-Nodes and detached nodes return
  // null. Only available to the APC Debugging Extension in content scripts; on
  // Stable, restricted to Chrome Web Store installs.
  [nocompile] static any getDomNodeId(any nodeOrNodes);

  // Captures Annotated Page Content (APC), a viewport screenshot, or both for
  // debugging. On Stable, requires a Chrome Web Store install of the
  // allowlisted APC Debugging Extension. Rejects requests if any frame in the
  // page is blocked by enterprise runtime host policy, honoring allowed-host
  // exceptions. Screenshot restrictions also apply.
  // |PromiseValue|: snapshot
  static Promise<ApcSnapshot> getApcSnapshot(long tabId, ApcOptions options);
};

partial interface Browser {
  static attribute ApcPrivate apcPrivate;
};
