// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/inspector_media_context_impl.h"

#include <memory>
#include <unordered_set>
#include <utility>

#include "base/threading/thread_checker.h"
#include "base/unguessable_token.h"
#include "third_party/blink/public/common/dom/dom_node_id.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"

namespace blink {

namespace {

class MediaInspectorContextWeakHandle final
    : public MediaInspectorContext::WeakHandle {
 public:
  explicit MediaInspectorContextWeakHandle(MediaInspectorContextImpl* context)
      : context_(context) {}

  ~MediaInspectorContextWeakHandle() override {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  }

  MediaInspectorContext* Get() const override {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    return context_.Get();
  }

 private:
  WeakPersistent<MediaInspectorContextImpl> context_;
  THREAD_CHECKER(thread_checker_);
};

}  // namespace

const char MediaInspectorContextImpl::kSupplementName[] =
    "MediaInspectorContextImpl";


// static
MediaInspectorContextImpl* MediaInspectorContextImpl::From(
    ExecutionContext& execution_context) {
  auto* context = Supplement<ExecutionContext>::From<MediaInspectorContextImpl>(
      execution_context);
  if (!context) {
    context =
        MakeGarbageCollected<MediaInspectorContextImpl>(execution_context);
    Supplement<ExecutionContext>::ProvideTo(execution_context, context);
  }
  return context;
}

MediaInspectorContextImpl::MediaInspectorContextImpl(ExecutionContext& context)
    : Supplement<ExecutionContext>(context) {
  DCHECK(context.IsWindow() || context.IsWorkerGlobalScope());
}

// Garbage collection method.
void MediaInspectorContextImpl::Trace(Visitor* visitor) const {
  Supplement<ExecutionContext>::Trace(visitor);
  visitor->Trace(players_);
}

std::unique_ptr<MediaInspectorContext::WeakHandle>
MediaInspectorContextImpl::CreateWeakHandle() {
  return std::make_unique<MediaInspectorContextWeakHandle>(this);
}

Vector<WebString> MediaInspectorContextImpl::AllPlayerIdsAndMarkSent() {
  Vector<WebString> existing_players(players_.Keys());
  unsent_players_.clear();
  return existing_players;
}

const MediaPlayer& MediaInspectorContextImpl::MediaPlayerFromId(
    const WebString& player_id) {
  const auto& player = players_.find(player_id);
  CHECK_NE(player, players_.end());
  return *player->value;
}

WebString MediaInspectorContextImpl::CreatePlayer() {
  String next_player_id =
      String::FromUtf8(base::UnguessableToken::Create().ToString());
  MediaPlayer* player = MakeGarbageCollected<MediaPlayer>();
  player->player_id = next_player_id;
  players_.insert(next_player_id, player);
  probe::PlayerCreated(GetSupplementable(), *player);
  if (!GetSupplementable()->GetProbeSink() ||
      !GetSupplementable()->GetProbeSink()->HasInspectorMediaAgents()) {
    unsent_players_.push_back(next_player_id);
  }
  return next_player_id;
}

void MediaInspectorContextImpl::RemovePlayer(const WebString& player_id) {
  const auto& player = players_.Take(player_id);
  if (player) {
    total_event_count_ -=
        player->errors.size() + player->events.size() + player->messages.size();
    DCHECK_GE(total_event_count_, 0);
  }
}

void MediaInspectorContextImpl::TrimPlayer(const WebString& player_id) {
  MediaPlayer* player = players_.Take(player_id);
  wtf_size_t overage = total_event_count_ - kMaxCachedPlayerEvents;

  wtf_size_t excess = std::min<wtf_size_t>(overage, player->events.size());
  player->events.EraseAt(0, excess);
  total_event_count_ -= excess;
  overage -= excess;

  excess = std::min(overage, player->messages.size());
  player->messages.EraseAt(0, excess);
  total_event_count_ -= excess;
  overage -= excess;

  excess = std::min(overage, player->errors.size());
  player->errors.EraseAt(0, excess);
  total_event_count_ -= excess;
  overage -= excess;

  players_.insert(player_id, player);
}

void MediaInspectorContextImpl::CullPlayers(const WebString& prefer_keep) {
  // Erase all the dead players, but only erase the required number of others.
  while (!dead_players_.empty()) {
    auto playerId = dead_players_.back();
    // remove it first, since |RemovePlayer| can cause a GC event which can
    // potentially caues more players to get added to |dead_players_|.
    dead_players_.pop_back();
    RemovePlayer(playerId);
  }

  while (!expendable_players_.empty()) {
    if (total_event_count_ <= kMaxCachedPlayerEvents)
      return;
    RemovePlayer(expendable_players_.back());
    expendable_players_.pop_back();
  }

  while (!unsent_players_.empty()) {
    if (total_event_count_ <= kMaxCachedPlayerEvents)
      return;
    RemovePlayer(unsent_players_.back());
    unsent_players_.pop_back();
  }

  // TODO(tmathmeyer) keep last event time stamps for players to remove the
  // most stale one.
  while (players_.size() > 1) {
    if (total_event_count_ <= kMaxCachedPlayerEvents)
      return;
    auto iterator = players_.begin();
    // Make sure not to delete the item that is preferred to keep.
    if (String(prefer_keep) == iterator->key) {
      ++iterator;
    }
    RemovePlayer(iterator->key);
  }

  // When there is only one player, selectively remove the oldest events.
  if (players_.size() == 1 && total_event_count_ > kMaxCachedPlayerEvents)
    TrimPlayer(players_.begin()->key);
}

void MediaInspectorContextImpl::SetDomNodeIdForPlayer(
    const WebString& player_id,
    int dom_node_id) {
  const auto& player_iter = players_.find(player_id);
  if (player_iter != players_.end()) {
    player_iter->value->dom_node_id = DOMNodeIdType(dom_node_id);
  }
}

void MediaInspectorContextImpl::DestroyPlayer(const WebString& player_id) {
  if (unsent_players_.Contains(String(player_id))) {
    // unsent players become dead when destroyed.
    unsent_players_.EraseAt(unsent_players_.Find(String(player_id)));
    dead_players_.push_back(player_id);
  } else {
    expendable_players_.push_back(player_id);
  }
}

// Convert public version of event to protocol version, and send it.
void MediaInspectorContextImpl::NotifyPlayerErrors(
    WebString player_id,
    const InspectorPlayerErrors& errors) {
  const auto& player = players_.find(player_id);
  if (player != players_.end()) {
    player->value->errors.append_range(errors);
    total_event_count_ += errors.size();
    if (total_event_count_ > kMaxCachedPlayerEvents)
      CullPlayers(player_id);
  }

  Vector<InspectorPlayerError> vector(errors);
  probe::PlayerErrorsRaised(GetSupplementable(), player_id, vector);
}

void MediaInspectorContextImpl::NotifyPlayerEvents(
    WebString player_id,
    const InspectorPlayerEvents& events) {
  const auto& player = players_.find(player_id);
  if (player != players_.end()) {
    player->value->events.append_range(events);
    total_event_count_ += events.size();
    if (total_event_count_ > kMaxCachedPlayerEvents)
      CullPlayers(player_id);
  }

  Vector<InspectorPlayerEvent> vector(events);
  probe::PlayerEventsAdded(GetSupplementable(), player_id, vector);
}

void MediaInspectorContextImpl::SetPlayerProperties(
    WebString player_id,
    const InspectorPlayerProperties& props) {
  const auto& player = players_.find(player_id);
  Vector<InspectorPlayerProperty> properties;
  if (player != players_.end()) {
    for (const auto& property : props)
      player->value->properties.Set(property.name, property);
    properties.assign(player->value->properties.Values());
  }
  probe::PlayerPropertiesChanged(GetSupplementable(), player_id, properties);
}

void MediaInspectorContextImpl::NotifyPlayerMessages(
    WebString player_id,
    const InspectorPlayerMessages& messages) {
  const auto& player = players_.find(player_id);
  if (player != players_.end()) {
    player->value->messages.append_range(messages);
    total_event_count_ += messages.size();
    if (total_event_count_ > kMaxCachedPlayerEvents)
      CullPlayers(player_id);
  }

  Vector<InspectorPlayerMessage> vector(messages);
  probe::PlayerMessagesLogged(GetSupplementable(), player_id, vector);
}

HeapHashMap<String, Member<MediaPlayer>>*
MediaInspectorContextImpl::GetPlayersForTesting() {
  return &players_;
}

}  // namespace blink
