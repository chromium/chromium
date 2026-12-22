// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_EXECUTION_CONTEXT_DATA_H_
#define CONTENT_PUBLIC_BROWSER_EXECUTION_CONTEXT_DATA_H_

#include "base/supports_user_data.h"
#include "content/common/content_export.h"

namespace content {

// User data storage scoped to exactly one web-exposed execution context: a
// document, a dedicated worker, a shared worker, or a service worker. Data
// attached here is never shared with another execution context and is destroyed
// along with the //content object that hosts that execution context.
//
// For documents, this has the same lifetime as `DocumentUserData`: it is scoped
// to the document rather than the `RenderFrameHost`, which may be reused across
// cross-document navigations, and it stays alive while the document is in the
// back/forward cache. Prefer this over a raw `base::SupportsUserData` when an
// embedder needs to tie per-context state (e.g. Mojo receivers) to the
// execution context.
//
// Instances are only created by //content (tests may subclass).
class CONTENT_EXPORT ExecutionContextData : public base::SupportsUserData {
 public:
  ExecutionContextData(const ExecutionContextData&) = delete;
  ExecutionContextData& operator=(const ExecutionContextData&) = delete;

 protected:
  ExecutionContextData();
  ~ExecutionContextData() override;
};

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_EXECUTION_CONTEXT_DATA_H_
