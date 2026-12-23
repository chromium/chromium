// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_AI_BUILT_IN_AI_OVERRIDE_CONTROLLER_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_AI_BUILT_IN_AI_OVERRIDE_CONTROLLER_H_

#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"

namespace blink {

class ExecutionContext;
class LocalFrame;
class WorkerGlobalScope;

// Holds per-target (local-root LocalFrame or WorkerGlobalScope) state
// controlled by `InspectorBuiltInAIAgent`.
class MODULES_EXPORT BuiltInAIOverrideController final
    : public GarbageCollected<BuiltInAIOverrideController> {
 public:
  // Represents one enabled DevTools session registered with this controller.
  // Callers must call `Close()` to unregister the session before it is
  // destroyed.
  class MODULES_EXPORT Session final : public GarbageCollected<Session> {
   public:
    explicit Session(BuiltInAIOverrideController& controller);
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    ~Session();

    void Trace(Visitor* visitor) const;

    // Unregisters this session from its controller. Idempotent.
    void Close();

   private:
    Member<BuiltInAIOverrideController> controller_;
  };

  // Returns the controller for `frame`'s local root, creating one if needed.
  static BuiltInAIOverrideController& From(LocalFrame& frame);
  static BuiltInAIOverrideController& From(WorkerGlobalScope& worker);
  // Returns the controller for `context`'s target if one exists, or `nullptr`
  // if `context` is null or has no attached controller.
  static BuiltInAIOverrideController* FromIfExists(ExecutionContext* context);

  BuiltInAIOverrideController();
  BuiltInAIOverrideController(const BuiltInAIOverrideController&) = delete;
  BuiltInAIOverrideController& operator=(const BuiltInAIOverrideController&) =
      delete;
  ~BuiltInAIOverrideController();

  void Trace(Visitor* visitor) const;

  // Registers an enabled DevTools session and returns its handle.
  Session* EnableSession();
  bool IsEnabled() const;

 private:
  friend class Session;

  void CloseSession(Session* session);

  HeapHashSet<Member<Session>> active_sessions_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_AI_BUILT_IN_AI_OVERRIDE_CONTROLLER_H_
