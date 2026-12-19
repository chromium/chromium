// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/media/inspector_media_event_handler.h"

#include <string>
#include <utility>

#include "base/check.h"
#include "base/json/json_writer.h"

namespace content {

namespace {

std::optional<blink::InspectorPlayerError> ErrorFromParams(
    const base::DictValue& param) {
  std::optional<int> code = param.FindInt(media::StatusConstants::kCodeKey);
  const std::string* group =
      param.FindString(media::StatusConstants::kGroupKey);
  const std::string* message =
      param.FindString(media::StatusConstants::kMsgKey);

  // message might be empty or not present, but group and code are required.
  CHECK(code.has_value() && group);

  blink::InspectorPlayerErrors caused_by;
  if (const auto* c = param.FindDict(media::StatusConstants::kCauseKey)) {
    auto parsed_cause = ErrorFromParams(*c);
    if (parsed_cause.has_value())
      caused_by.push_back(*parsed_cause);
  }

  std::vector<blink::InspectorPlayerError::SourceLocation> stack_vec;
  if (const auto* vec = param.FindList(media::StatusConstants::kStackKey)) {
    for (const auto& loc : *vec) {
      const auto& loc_dict = loc.GetDict();
      const std::string* file =
          loc_dict.FindString(media::StatusConstants::kFileKey);
      std::optional<int> line =
          loc_dict.FindInt(media::StatusConstants::kLineKey);
      if (!file || !line.has_value())
        continue;
      blink::InspectorPlayerError::SourceLocation entry = {
          blink::WebString::FromUtf8(*file), *line};
      stack_vec.push_back(std::move(entry));
    }
  }

  std::vector<blink::InspectorPlayerError::Data> data_vec;
  if (auto* data = param.FindDict(media::StatusConstants::kDataKey)) {
    for (const auto [key, value] : *data) {
      std::string json = base::WriteJson(value).value_or("");
      blink::InspectorPlayerError::Data entry = {
          blink::WebString::FromUtf8(key), blink::WebString::FromUtf8(json)};
      data_vec.push_back(std::move(entry));
    }
  }

  blink::InspectorPlayerError result = {
      blink::WebString::FromUtf8(*group),
      *code,
      blink::WebString::FromUtf8(message ? *message : ""),
      std::move(stack_vec),
      std::move(caused_by),
      std::move(data_vec)};

  return std::move(result);
}

blink::WebString ToString(const base::Value& value) {
  if (value.is_string()) {
    return blink::WebString::FromUtf8(value.GetString());
  }
  std::string output_str = base::WriteJson(value).value_or("");
  return blink::WebString::FromUtf8(output_str);
}

blink::WebString ToString(const base::DictValue& value) {
  std::string output_str = base::WriteJson(value).value_or("");
  return blink::WebString::FromUtf8(output_str);
}

// TODO(tmathmeyer) stop using a string here eventually. This means rewriting
// the MediaLogRecord mojom interface.
blink::InspectorPlayerMessage::Level LevelFromString(const std::string& level) {
  if (level == "error")
    return blink::InspectorPlayerMessage::Level::kError;
  if (level == "warning")
    return blink::InspectorPlayerMessage::Level::kWarning;
  if (level == "info")
    return blink::InspectorPlayerMessage::Level::kInfo;
  CHECK_EQ(level, "debug");
  return blink::InspectorPlayerMessage::Level::kDebug;
}

}  // namespace

InspectorMediaEventHandler::InspectorMediaEventHandler(
    blink::MediaInspectorContext* inspector_context,
    int dom_node_id) {
  CHECK(inspector_context);
  inspector_context_ = inspector_context->CreateWeakHandle();
  CHECK(inspector_context_);
  player_id_ = inspector_context->CreatePlayer();
  inspector_context->SetDomNodeIdForPlayer(player_id_, dom_node_id);
}

InspectorMediaEventHandler::~InspectorMediaEventHandler() {
  // `inspector_context_` holds a thread-affine weak handle that must be
  // destroyed on the owning thread. Once `OnWebMediaPlayerDestroyed()` releases
  // it, destruction may occur on another thread during player teardown.
  if (!video_player_destroyed_) {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  } else {
    DCHECK(!inspector_context_);
  }
}

// TODO(tmathmeyer) It would be wonderful if the definition for MediaLogRecord
// and InspectorPlayerEvent / InspectorPlayerProperty could be unified so that
// this method is no longer needed. Refactor MediaLogRecord at some point.
void InspectorMediaEventHandler::SendQueuedMediaEvents(
    std::vector<media::MediaLogRecord> events_to_send) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (video_player_destroyed_) {
    DCHECK(!inspector_context_);
    return;
  }
  // If the owning execution context's inspector supplement is gone, drop the
  // events. Keep a stack pointer across the notifications so conservative stack
  // scanning preserves the underlying Oilpan object if an allocation triggers
  // GC.
  blink::MediaInspectorContext* inspector_context =
      inspector_context_ ? inspector_context_->Get() : nullptr;
  if (!inspector_context) {
    return;
  }

  blink::InspectorPlayerProperties properties;
  blink::InspectorPlayerMessages messages;
  blink::InspectorPlayerEvents events;
  blink::InspectorPlayerErrors errors;

  for (media::MediaLogRecord event : events_to_send) {
    switch (event.type) {
      case media::MediaLogRecord::Type::kMessage: {
        for (const auto [level, text] : event.params) {
          blink::InspectorPlayerMessage msg = {
              LevelFromString(level),
              blink::WebString::FromUtf8(text.GetString())};
          messages.emplace_back(std::move(msg));
        }
        break;
      }
      case media::MediaLogRecord::Type::kMediaPropertyChange: {
        for (const auto [name, value] : event.params) {
          blink::InspectorPlayerProperty prop = {
              blink::WebString::FromUtf8(name), ToString(value)};
          properties.emplace_back(std::move(prop));
        }
        break;
      }
      case media::MediaLogRecord::Type::kMediaEventTriggered: {
        blink::InspectorPlayerEvent ev = {event.time, ToString(event.params)};
        events.emplace_back(std::move(ev));
        break;
      }
      case media::MediaLogRecord::Type::kMediaStatus: {
        std::optional<blink::InspectorPlayerError> error =
            ErrorFromParams(event.params);
        if (error.has_value())
          errors.emplace_back(std::move(*error));
      }
    }
  }

  if (!events.empty()) {
    inspector_context->NotifyPlayerEvents(player_id_, std::move(events));
  }

  if (!properties.empty()) {
    inspector_context->SetPlayerProperties(player_id_, std::move(properties));
  }

  if (!messages.empty()) {
    inspector_context->NotifyPlayerMessages(player_id_, std::move(messages));
  }

  if (!errors.empty()) {
    inspector_context->NotifyPlayerErrors(player_id_, std::move(errors));
  }
}

void InspectorMediaEventHandler::OnWebMediaPlayerDestroyed() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  video_player_destroyed_ = true;
  if (auto inspector_context_handle = std::move(inspector_context_)) {
    if (blink::MediaInspectorContext* inspector_context =
            inspector_context_handle->Get()) {
      inspector_context->DestroyPlayer(player_id_);
    }
  }
}

}  // namespace content
