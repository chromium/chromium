// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_SENSITIVE_DATA_TAINT_H_
#define CHROME_BROWSER_ACTOR_TOOLS_SENSITIVE_DATA_TAINT_H_

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace actor {

// Actor tools that fill credentials, one-time passwords, payment details, or
// personal information into a document taint it, so that model-provided script
// (see `ExecuteJsToolHost`) can't read the filled values back. A taint lasts as
// long as its document: a cross-document navigation clears it, while
// same-document navigations and back/forward cache restores keep it.
//
// TODO(crbug.com/587052210): Before enabling `kActorExecuteJsTool` by default,
// also:
// - enforce the inverse guard (block sensitive fills on documents/reachable
//   windows where `ExecuteJs` already ran, or prevent pre-fill `ExecuteJs`
//   listeners/observers/timers from exfiltrating values filled later via the
//   DOM, storage, or navigation);
// - taint at the Password Manager / Autofill fill sinks so pre-attachment
//   fill-on-page-load and manual fills performed while attached to a paused
//   actor task also taint the document.

// Taints the current document of `rfh`. Tools call this before filling, so
// that fills which fail part way through still taint the document.
void TaintDocument(content::RenderFrameHost& rfh);

// Registers a callback invoked synchronously whenever `TaintDocument()` marks a
// document as tainted.
base::CallbackListSubscription RegisterDocumentTaintedCallback(
    base::RepeatingCallback<void(content::RenderFrameHost&)> callback);

// Taints the current documents of all frames in the page containing `rfh`,
// for fills that can reach frames other than the ones the tool targets.
void TaintAllDocumentsInPage(content::RenderFrameHost& rfh);

// Returns whether the current document of `rfh` is tainted.
bool IsDocumentTainted(const content::RenderFrameHost& rfh);

// Returns whether script running in the current document of `rfh` could reach
// a tainted document. That is any document in the same page, or a document in
// another window of the same browsing context group (e.g. an opener or a
// popup) that lives in the same process, as same-origin script can access it.
bool CanScriptReachTaintedDocument(content::RenderFrameHost& rfh);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_SENSITIVE_DATA_TAINT_H_
