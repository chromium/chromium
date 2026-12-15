// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/tool_source_manager.h"

#include <algorithm>
#include <utility>

#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/script_tools/tool_source.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"

namespace blink {

// static
const char ToolSourceManager::kSupplementName[] = "ToolSourceManager";

// static
ToolSourceManager& ToolSourceManager::From(LocalDOMWindow& window) {
  ToolSourceManager* manager =
      Supplement<LocalDOMWindow>::From<ToolSourceManager>(window);
  if (!manager) {
    manager = MakeGarbageCollected<ToolSourceManager>(window);
    ProvideTo(window, manager);
  }
  return *manager;
}

// static
ToolSourceManager* ToolSourceManager::FromIfExists(LocalDOMWindow& window) {
  return Supplement<LocalDOMWindow>::From<ToolSourceManager>(window);
}

ToolSourceManager::ToolSourceManager(LocalDOMWindow& window)
    : Supplement<LocalDOMWindow>(window) {}

void ToolSourceManager::Observe(ToolSource& tool_source,
                                const FrameToken& frame_token) {
  tool_source_to_frame_token_.Set(&tool_source, frame_token);
  ScheduleUpdateObservedFrameTokens();
}

void ToolSourceManager::Unobserve(ToolSource& tool_source) {
  tool_source_to_frame_token_.erase(&tool_source);
  ScheduleUpdateObservedFrameTokens();
}

void ToolSourceManager::OnDidInstallNewDocument() {
  // The set of tracked frames is synchronized with the browser using Document
  // scoped objects. Move the tracking to the new Document if it changes for
  // this ToolSourceManager's Window.
  observed_frame_tokens_.clear();
  if (!tool_source_to_frame_token_.empty()) {
    ScheduleUpdateObservedFrameTokens();
  }
}

base::span<const mojom::blink::ExposedScriptToolPtr>
ToolSourceManager::GetCurrentTools(const FrameToken& frame_token) const {
  auto it = last_received_tools_.find(frame_token);
  if (it == last_received_tools_.end()) {
    return {};
  }
  return it->value;
}

void ToolSourceManager::OnObservedFrameToolsChanged(
    const FrameToken& frame_token,
    Vector<mojom::blink::ExposedScriptToolPtr> tools) {
  // Ignore notifications from frames we are no longer tracking.
  if (!observed_frame_tokens_.Contains(frame_token)) {
    return;
  }
  // `last_received_tools_` only changes here and in the posted
  // `UpdateObservedFrameTokens()`, so `frame_tools` stays valid while the
  // `change` event handlers run below.
  const Vector<mojom::blink::ExposedScriptToolPtr>& frame_tools =
      last_received_tools_.Set(frame_token, std::move(tools))
          .stored_value->value;
  LocalDOMWindow* window = GetSupplementable();
  if (!window || window->IsContextDestroyed()) {
    return;
  }

  // The `ToolSource`s tracking the frame, in creation order.
  HeapVector<Member<ToolSource>> current_tool_sources;
  for (const auto& entry : tool_source_to_frame_token_) {
    if (entry.value == frame_token) {
      current_tool_sources.push_back(entry.key);
    }
  }
  std::ranges::sort(current_tool_sources, {}, &ToolSource::CreationIndex);
  for (ToolSource* tool_source : current_tool_sources) {
    // Script callbacks could remove tracking for a `tool_source`.
    auto it = tool_source_to_frame_token_.find(tool_source);
    if (it == tool_source_to_frame_token_.end()) {
      continue;
    }
    CHECK(it->value == frame_token);
    tool_source->MaybeUpdateTools(frame_tools);
  }
}

void ToolSourceManager::ScheduleUpdateObservedFrameTokens() {
  if (observed_frame_tokens_update_scheduled_) {
    return;
  }
  observed_frame_tokens_update_scheduled_ = true;
  // The tokens are always sent from a task. `ToolSource::DidSwapFrame()`,
  // which calls `Observe()` with the token of the new Frame, runs when a
  // navigation commits in the renderer, but before the
  // DidCommitProvisionalLoad IPC is sent to the browser. Posting a task
  // ensures that the IPC to start tracking the new Frame reaches the browser
  // after the DidCommitProvisionalLoad IPC. This ordering also holds because
  // `ModelContextHost` is navigation-associated.
  //
  // The browser could handle the token of the speculative RenderFrameHost that
  // is being committed, since it knows about it. But posting keeps the
  // browser-side state tracking simpler, since the renderer always subscribes
  // to the tokens of committed frames.
  GetSupplementable()
      ->GetTaskRunner(TaskType::kInternalDefault)
      ->PostTask(FROM_HERE,
                 BindOnce(&ToolSourceManager::UpdateObservedFrameTokens,
                          WrapWeakPersistent(this)));
}

void ToolSourceManager::UpdateObservedFrameTokens() {
  observed_frame_tokens_update_scheduled_ = false;
  LocalDOMWindow* window = GetSupplementable();
  if (!window || window->IsContextDestroyed()) {
    return;
  }
  Document* document = window->document();
  if (!document || !document->IsActive()) {
    return;
  }
  HashSet<FrameToken> observed_frame_tokens;
  observed_frame_tokens.ReserveCapacityForSize(
      tool_source_to_frame_token_.size());
  for (const auto& entry : tool_source_to_frame_token_) {
    observed_frame_tokens.insert(entry.value);
  }
  if (observed_frame_tokens == observed_frame_tokens_) {
    return;
  }
  observed_frame_tokens_ = std::move(observed_frame_tokens);
  last_received_tools_.erase_if([&](const auto& entry) {
    return !observed_frame_tokens_.Contains(entry.key);
  });
  ++observed_frame_tokens_sent_count_for_testing_;
  // TODO(crbug.com/581478899): Send `observed_frame_tokens_` to the browser
  // with `ModelContextHost::SetObservedFrameTokens()`. The browser then calls
  // `ModelContext::NotifyObservedFrameToolsChanged()`, which calls
  // `OnObservedFrameToolsChanged()`, with the tools of each newly observed
  // frame, and then whenever they change. Tests then check the tokens with a
  // fake `ModelContextHost`, instead of
  // `observed_frame_tokens_sent_count_for_testing_`.
}

void ToolSourceManager::Trace(Visitor* visitor) const {
  visitor->Trace(tool_source_to_frame_token_);
  Supplement<LocalDOMWindow>::Trace(visitor);
}

}  // namespace blink
