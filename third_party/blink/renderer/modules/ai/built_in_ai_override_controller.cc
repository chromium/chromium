// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/built_in_ai_override_controller.h"

#include "base/check.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

namespace {

template <typename Host>
class BuiltInAIOverrideSupplement final
    : public GarbageCollected<BuiltInAIOverrideSupplement<Host>>,
      public Supplement<Host> {
 public:
  static const char kSupplementName[];

  explicit BuiltInAIOverrideSupplement(Host& host)
      : Supplement<Host>(host),
        controller_(MakeGarbageCollected<BuiltInAIOverrideController>()) {}

  static BuiltInAIOverrideSupplement& From(Host& host) {
    auto* s =
        Supplement<Host>::template From<BuiltInAIOverrideSupplement>(host);
    if (!s) {
      s = MakeGarbageCollected<BuiltInAIOverrideSupplement>(host);
      Supplement<Host>::ProvideTo(host, s);
    }
    return *s;
  }
  static BuiltInAIOverrideSupplement* FromIfExists(Host& host) {
    return Supplement<Host>::template From<BuiltInAIOverrideSupplement>(host);
  }
  BuiltInAIOverrideController& Controller() { return *controller_; }

  // Supplement<Host>:
  void Trace(Visitor* visitor) const override {
    visitor->Trace(controller_);
    Supplement<Host>::Trace(visitor);
  }

 private:
  Member<BuiltInAIOverrideController> controller_;
};

template <>
const char BuiltInAIOverrideSupplement<LocalFrame>::kSupplementName[] =
    "LocalFrameBuiltInAIOverrideSupplement";

template <>
const char BuiltInAIOverrideSupplement<WorkerGlobalScope>::kSupplementName[] =
    "WorkerBuiltInAIOverrideSupplement";

}  // namespace

BuiltInAIOverrideController::Session::Session(
    BuiltInAIOverrideController& controller)
    : controller_(&controller) {}

BuiltInAIOverrideController::Session::~Session() {
  DCHECK(!controller_);
}

void BuiltInAIOverrideController::Session::Trace(Visitor* visitor) const {
  visitor->Trace(controller_);
}

void BuiltInAIOverrideController::Session::Close() {
  if (BuiltInAIOverrideController* controller = controller_.Get()) {
    controller_ = nullptr;
    controller->CloseSession(this);
  }
}

// static
BuiltInAIOverrideController& BuiltInAIOverrideController::From(
    LocalFrame& frame) {
  return BuiltInAIOverrideSupplement<LocalFrame>::From(frame.LocalFrameRoot())
      .Controller();
}

// static
BuiltInAIOverrideController& BuiltInAIOverrideController::From(
    WorkerGlobalScope& worker) {
  return BuiltInAIOverrideSupplement<WorkerGlobalScope>::From(worker)
      .Controller();
}

// static
BuiltInAIOverrideController* BuiltInAIOverrideController::FromIfExists(
    ExecutionContext* context) {
  if (!context) {
    return nullptr;
  }
  if (auto* window = DynamicTo<LocalDOMWindow>(context)) {
    LocalFrame* frame = window->GetFrame();
    auto* supplement =
        frame ? BuiltInAIOverrideSupplement<LocalFrame>::FromIfExists(
                    frame->LocalFrameRoot())
              : nullptr;
    return supplement ? &supplement->Controller() : nullptr;
  }
  if (auto* worker = DynamicTo<WorkerGlobalScope>(context)) {
    auto* supplement =
        BuiltInAIOverrideSupplement<WorkerGlobalScope>::FromIfExists(*worker);
    return supplement ? &supplement->Controller() : nullptr;
  }
  return nullptr;
}

BuiltInAIOverrideController::BuiltInAIOverrideController() = default;
BuiltInAIOverrideController::~BuiltInAIOverrideController() = default;

void BuiltInAIOverrideController::Trace(Visitor* visitor) const {
  visitor->Trace(active_sessions_);
}

BuiltInAIOverrideController::Session*
BuiltInAIOverrideController::EnableSession() {
  auto* session = MakeGarbageCollected<Session>(*this);
  active_sessions_.insert(session);
  return session;
}

bool BuiltInAIOverrideController::IsEnabled() const {
  return !active_sessions_.empty();
}

void BuiltInAIOverrideController::CloseSession(Session* session) {
  active_sessions_.erase(session);
}

}  // namespace blink
