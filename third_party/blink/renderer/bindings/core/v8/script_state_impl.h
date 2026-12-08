// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_BINDINGS_CORE_V8_SCRIPT_STATE_IMPL_H_
#define THIRD_PARTY_BLINK_RENDERER_BINDINGS_CORE_V8_SCRIPT_STATE_IMPL_H_

#include "third_party/blink/renderer/platform/bindings/script_state.h"

namespace blink {

namespace scheduler {
class EventLoop;
}  // namespace scheduler

class DOMWrapperWorld;
class Event;
class ExecutionContext;

// This is a helper class to resolve a layering violation. ScripState should
// hold a Member<ExecutionContext>, but ExecutionContext lives in core/, and
// ScriptState lives in platform/, which isn't allowed. Consumers can just use
// helpers like ToExecutionContext(ScriptState*) and the bindings will take care
// of the requisite casts.
class ScriptStateImpl final : public ScriptState {
 public:
  ScriptStateImpl(v8::Local<v8::Context>, DOMWrapperWorld*, ExecutionContext&);
  ScriptStateImpl(const ScriptStateImpl&) = delete;
  ScriptStateImpl& operator=(const ScriptStateImpl&) = delete;
  ~ScriptStateImpl() override = default;
  void Trace(Visitor*) const override;

  ExecutionContext* GetExecutionContext() const {
    return execution_context_.Get();
  }

  // https://dom.spec.whatwg.org/#window-current-event
  // Tracked per ScriptStateImpl (1:1 with v8::Context / Window realm) so each
  // DOMWrapperWorld has its own current event without map lookups. Only
  // populated for Window realms; nullptr represents "undefined".
  Event* CurrentEvent() const { return current_event_.Get(); }
  void SetCurrentEvent(Event* event) { current_event_ = event; }

 private:
  scheduler::EventLoop& GetEventLoop() const override;

  WeakMember<ExecutionContext> execution_context_;
  Member<Event> current_event_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_BINDINGS_CORE_V8_SCRIPT_STATE_IMPL_H_
