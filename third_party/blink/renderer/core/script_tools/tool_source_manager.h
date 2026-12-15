// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SOURCE_MANAGER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SOURCE_MANAGER_H_

#include "base/containers/span.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom-blink.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/mojo/multi_token_hash_traits.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/wtf/base_hash_traits.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class LocalDOMWindow;
class ToolSource;

// Multiplexes the `ToolSource`s of a `LocalDOMWindow`. Each `ToolSource` tells
// the manager the `FrameToken` of the current `Frame` of its source browsing
// context. The manager keeps the set of frame tokens that at least one
// `ToolSource` observes synchronized with the browser, and fans out the tools
// that the browser sends for each of them to the `ToolSource`s.
//
// The browser sends this document the tools, from each observed frame's active
// document, that are exposed to this document's origin. Whenever the tools of
// an observed frame change, the manager passes them to the `ToolSource`s
// tracking it, which apply their `fromOrigins` filter and update `tools` if
// they changed.
class CORE_EXPORT ToolSourceManager final
    : public GarbageCollected<ToolSourceManager>,
      public Supplement<LocalDOMWindow> {
 public:
  static const char kSupplementName[];

  // Returns the `ToolSourceManager` of `window`, creating it if needed.
  static ToolSourceManager& From(LocalDOMWindow& window);
  // Returns the `ToolSourceManager` of `window`, or null if it hasn't been
  // created.
  static ToolSourceManager* FromIfExists(LocalDOMWindow& window);

  explicit ToolSourceManager(LocalDOMWindow& window);

  // Starts observing the tools of the frame with `frame_token` for
  // `tool_source`, instead of the frame it observed before, if any.
  // `frame_token` must not be discarded.
  void Observe(ToolSource& tool_source, const FrameToken& frame_token);
  // Stops observing tools for `tool_source`.
  void Unobserve(ToolSource& tool_source);

  // Called when a reused `LocalDOMWindow` installs a new `Document`.
  void OnDidInstallNewDocument();

  // The tools last received for the frame with `frame_token`, or none if they
  // weren't received yet.
  base::span<const mojom::blink::ExposedScriptToolPtr> GetCurrentTools(
      const FrameToken& frame_token) const;

  // `tools` has all the tools of the current document of the frame with
  // `frame_token` that this document's origin has access to.
  void OnObservedFrameToolsChanged(
      const FrameToken& frame_token,
      Vector<mojom::blink::ExposedScriptToolPtr> tools);

  void Trace(Visitor* visitor) const override;

 private:
  friend class ToolSourceManagerTest;

  // Posts a task to run `UpdateObservedFrameTokens()`, if there isn't one
  // already.
  void ScheduleUpdateObservedFrameTokens();
  // Sends the frame tokens that the `ToolSource`s observe to the browser if
  // they changed, and drops the tools of frames that are no longer observed.
  void UpdateObservedFrameTokens();

  // Each observing `ToolSource`, mapped to the token of the frame it observes.
  // Weak, so that a `ToolSource` that isn't kept alive by script, or by its
  // pending activity, can be collected.
  // TODO(crbug.com/581478899): Stop tracking a frame sooner once its last
  // `ToolSource` is garbage-collected, instead of waiting for the next update
  // to the tracked frames.
  HeapHashMap<WeakMember<ToolSource>, FrameToken> tool_source_to_frame_token_;
  // The set of frame tokens observed by all `ToolSource`s in this document.
  // The browser will send tool updates from these frames via
  // `OnObservedFrameToolsChanged`.
  HashSet<FrameToken> observed_frame_tokens_;
  // The tools last received for each observed frame.
  HashMap<FrameToken, Vector<mojom::blink::ExposedScriptToolPtr>>
      last_received_tools_;
  bool observed_frame_tokens_update_scheduled_ = false;
  // The number of times `observed_frame_tokens_` was sent to the browser.
  // TODO(crbug.com/581478899): Replace with a fake `ModelContextHost` in tests
  // once the tokens are sent.
  int observed_frame_tokens_sent_count_for_testing_ = 0;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SOURCE_MANAGER_H_
