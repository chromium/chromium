---
name: blink/pass-domain-objects-to-inspector-probes
description: "When dispatching inspector probes where the domain object is already available at the call site, pass it by reference instead of an identifier that forces redundant cache lookups — without eagerly constructing expensive structs when DevTools is detached."
rubric: design
severity: should_fix
---

**Rule.** When defining or dispatching inspector probe events and agent
notifications where the relevant domain object is **already available** at the
call site, pass that object by reference directly to the probe or agent handler
rather than passing an identifier or name that forces the agent to look up the
object from a context cache or model. Note that probe arguments are evaluated at
the call site even when DevTools is not attached, so do not eagerly construct
expensive data structs on hot paths solely to pass them to a probe.

**Why.** Passing identifiers when the domain object is already in hand forces
inspector agents to perform redundant cache, map, or context lookups and
introduces unnecessary layer coupling. Passing already-available objects by
reference avoids both redundant lookups and eager allocation overhead when
DevTools is detached.

## Examples

Bad:

```cpp
// Bad: Passing identifiers forces agents to perform redundant cache/context lookups.
void InspectorMediaAgent::PlayersCreated(const Vector<WebString>& player_ids) {
  auto* cache = MediaInspectorContextImpl::From(*GetTargetExecutionContext());
  for (const auto& player_id : player_ids) {
    const auto& player = cache->MediaPlayerFromId(player_id);
    // ...
  }
}

void InspectorWebMCPAgent::WebMCPToolAdded(LocalFrame* frame, const String& name) {
  if (auto* model_context = GetModelContext(frame)) {
    if (auto tool = model_context->FindTool(name)) {
      auto tools = std::make_unique<protocol::Array<protocol::WebMCP::Tool>>();
      tools->push_back(BuildProtocolTool(frame, *tool));
      GetFrontend()->toolsAdded(std::move(tools));
    }
  }
}
```

Good:

```cpp
// Good: Pass already-available domain objects by reference to eliminate lookups.
void InspectorMediaAgent::PlayerCreated(const MediaPlayer& media_player) {
  auto player_object = protocol::Media::Player::create()
                           .setPlayerId(media_player.player_id)
                           .build();
  GetFrontend()->playerCreated(std::move(player_object));
}

void InspectorWebMCPAgent::WebMCPToolAdded(Document* document, const ToolData& tool) {
  LocalFrame* frame = document->GetFrame();
  if (!enabled_.Get() || !frame) {
    return;
  }
  auto tools = std::make_unique<protocol::Array<protocol::WebMCP::Tool>>();
  tools->push_back(BuildProtocolTool(frame, tool));
  GetFrontend()->toolsAdded(std::move(tools));
}
```
