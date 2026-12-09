---
name: blink/isolate-subcomponent-inspector-agent-state
description: "Do not register InspectorAgentState::Field instances into a parent agent's InspectorAgentState from a sub-component with an independent lifecycle; give it its own InspectorAgentState with a distinct domain prefix and clear it in disable()."
rubric: safety
severity: blocking
---

**Rule.** Do not register `InspectorAgentState::Field` instances (such as
`Boolean`, `StringMap`, or `MapField`) into a parent agent's
`InspectorAgentState` when the sub-component has an independent or
garbage-collected lifecycle. Instead:

1. Give the sub-component its own `InspectorAgentState` member constructed with
   a **distinct domain/prefix name** (so `InspectorAgentState::RegisterField`
   keys `<domain_name_>.<index>/` do not collide with the parent agent's fields
   in `InspectorSessionState`).
2. Initialize it from the session state via `InitFrom(session_state)`.
3. Explicitly clear the sub-component's state in the parent agent's `disable()`
   override alongside `agent_state_.ClearAllFields()` (since
   `InspectorBaseAgent::disable()` does not clear `agent_state_`; each subclass
   is responsible for clearing its own state).

**Why.** `InspectorAgentState` stores fields as raw `Field*` pointers internally
and does not unregister them upon field destruction. If a garbage-collected
sub-component is destroyed or replaced while the parent agent stays alive, the
parent's `InspectorAgentState` retains dangling pointers, risking use-after-free
crashes during session state operations. Giving the sub-component its own
distinctly prefixed `InspectorAgentState` avoids both dangling pointers and key
collisions, while clearing it in `disable()` preserves session cleanup
semantics.

## Examples

Bad:

```cpp
// BAD: Sub-component registers fields directly into the parent's agent_state_.
class MySubComponent : public GarbageCollected<MySubComponent> {
 public:
  explicit MySubComponent(InspectorAgentState* parent_state)
      : enabled_(parent_state, /*default_value=*/false) {}

 private:
  InspectorAgentState::Boolean enabled_;
};
```

Good:

```cpp
// GOOD: Sub-component owns its own InspectorAgentState with a distinct prefix,
// and the parent clears it on disable().
class MySubComponent : public GarbageCollected<MySubComponent> {
 public:
  MySubComponent()
      : sub_state_("MyDomain.subcomponent"),
        enabled_(&sub_state_, /*default_value=*/false) {}

  void InitState(InspectorSessionState* session_state) {
    sub_state_.InitFrom(session_state);
  }
  void ClearState() { sub_state_.ClearAllFields(); }

 private:
  InspectorAgentState sub_state_;
  InspectorAgentState::Boolean enabled_;
};

// In parent agent's disable() override:
protocol::Response MyAgent::disable() {
  agent_state_.ClearAllFields();
  sub_component_->ClearState();
  return protocol::Response::Success();
}
```
