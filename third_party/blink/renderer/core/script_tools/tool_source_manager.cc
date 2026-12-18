// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/tool_source_manager.h"

#include <algorithm>
#include <utility>

#include "mojo/public/cpp/bindings/clone_traits.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/script_tools/model_context.h"
#include "third_party/blink/renderer/core/script_tools/model_context_supplement.h"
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
  // The tools received for the previous document can be stale until the new
  // document's observed frames are answered, so don't start new ToolSources
  // from them. Existing ToolSources keep their `tools` until then.
  last_received_tools_.clear();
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
  // Keep a copy in `last_received_tools_` and pass the local `tools` to the
  // `ToolSource`s: their `change` handlers run script below, which could
  // reenter this method (e.g. from a nested run loop) and rehash the map,
  // invalidating a reference into it.
  // TODO(crbug.com/581478899): The browser sends all the tools of the frame
  // on each change, and each `ToolSource` creates `Tool`s for all of them, so
  // N registrations cost O(N^2). Consider sending only the changes.
  last_received_tools_.Set(frame_token, mojo::Clone(tools));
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
    // Script callbacks could stop the tracking of a `tool_source`, or swap its
    // frame.
    auto it = tool_source_to_frame_token_.find(tool_source);
    if (it == tool_source_to_frame_token_.end() || it->value != frame_token) {
      continue;
    }
    tool_source->MaybeUpdateTools(tools);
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
  // `ModelContextTest.ObservedFrameTokensRoundTrip` checks the tokens that
  // reach `ModelContextHost`; `observed_frame_tokens_sent_count_for_testing_`
  // only counts the updates.
  Vector<FrameToken> frame_tokens;
  for (const FrameToken& frame_token : observed_frame_tokens_) {
    frame_tokens.push_back(frame_token);
  }
  ModelContextSupplement::modelContext(*document)->SetObservedFrameTokens(
      std::move(frame_tokens));
}

void ToolSourceManager::Trace(Visitor* visitor) const {
  visitor->Trace(tool_source_to_frame_token_);
  Supplement<LocalDOMWindow>::Trace(visitor);
}

}  // namespace blink
