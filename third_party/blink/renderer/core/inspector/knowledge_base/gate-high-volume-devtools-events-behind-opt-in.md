---
name: blink/gate-high-volume-devtools-events-behind-opt-in
description: "In Chrome DevTools Protocol (CDP) domains, gate high-frequency or payload-heavy streaming events (such as socket chunk transmission, streaming frames, or large trace payloads) behind an explicit opt-in parameter on the domain's enable command or a dedicated opt-in command (e.g. Network.streamResourceContent) rather than emitting them unconditionally when the domain is active."
rubric: design
severity: should_fix
---

**Rule.** In Chrome DevTools Protocol (CDP) domains, gate high-frequency or
payload-heavy streaming events (such as socket chunk transmission, streaming
frames, or large trace payloads) behind an explicit opt-in parameter on the
domain's `enable` command or a dedicated opt-in command (such as
`Network.streamResourceContent`) rather than emitting them unconditionally when
the domain is active. Store the opt-in state in `InspectorAgentState::Boolean`
(or backend session/per-resource state) and check it before dispatching
streaming events to the frontend.

**Why.** CDP domains like Network are frequently enabled by third-party
automation tools, testing harnesses, and extensions solely for basic lifecycle
monitoring. Unconditionally emitting high-frequency chunk events or large
payloads imposes substantial serialization, IPC, and memory overhead on clients
that do not consume streaming traffic.

## Examples

Bad:

```cpp
void InspectorNetworkAgent::DirectTCPSocketChunkReceived(
    uint64_t identifier,
    base::span<const uint8_t> data) {
  // Emitting high-frequency streaming events unconditionally whenever Network is enabled.
  GetFrontend()->directTCPSocketChunkReceived(
      IdentifiersFactory::SubresourceRequestId(identifier),
      protocol::Binary::fromSpan(data),
      base::TimeTicks::Now().since_origin().InSecondsF());
}
```

Good:

```cpp
void InspectorNetworkAgent::DirectTCPSocketChunkReceived(
    uint64_t identifier,
    base::span<const uint8_t> data) {
  // Gate streaming chunk events behind explicit opt-in parameter on Network.enable.
  if (!report_direct_socket_traffic_.Get()) {
    return;
  }
  GetFrontend()->directTCPSocketChunkReceived(
      IdentifiersFactory::SubresourceRequestId(identifier),
      protocol::Binary::fromSpan(data),
      base::TimeTicks::Now().since_origin().InSecondsF());
}
```
