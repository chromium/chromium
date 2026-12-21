// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/local_cdp_client.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/time/time.h"
#include "remoting/test/local_cdp_websocket.h"

namespace remoting::test {

namespace {

bool MatchesEvent(const base::DictValue& event,
                  std::string_view method,
                  std::string_view session_id) {
  const std::optional<std::string_view> ev_method = event.FindStr("method");
  if (!ev_method.has_value() || *ev_method != method) {
    return false;
  }
  if (session_id.empty()) {
    return true;
  }
  const std::optional<std::string_view> ev_session = event.FindStr("sessionId");
  return ev_session.has_value() && *ev_session == session_id;
}

std::optional<base::DictValue> ExtractResponseResult(std::string_view method,
                                                     base::DictValue response) {
  if (const base::Value* err = response.Find("error")) {
    LOG(ERROR) << "CDP error for " << method << ": " << err->DebugString();
    return std::nullopt;
  }
  if (base::DictValue* result = response.FindDict("result")) {
    return std::move(*result);
  }
  return base::DictValue();
}

}  // namespace

LocalCdpClient::LocalCdpClient()
    : LocalCdpClient(std::make_unique<LocalCdpWebSocket>()) {}

LocalCdpClient::LocalCdpClient(std::unique_ptr<LocalCdpWebSocket> websocket)
    : ws_(std::move(websocket)) {
  CHECK(ws_);
}

LocalCdpClient::~LocalCdpClient() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_call_) << "LocalCdpClient destroyed during pending CDP call.";
}

bool LocalCdpClient::Connect(uint16_t port,
                             std::string_view ws_path,
                             base::TimeDelta timeout) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (in_call_) {
    LOG(ERROR) << "Rejecting re-entrant Connect() during pending CDP call.";
    return false;
  }
  base::AutoReset<bool> guard(&in_call_, true);
  events_.clear();
  logged_event_overflow_ = false;
  next_id_ = 1;
  if (ws_->IsConnected()) {
    ws_->Close();
  }
  return ws_->Connect(port, ws_path, timeout);
}

void LocalCdpClient::Close() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (in_call_) {
    LOG(ERROR) << "Rejecting re-entrant Close() during pending CDP call.";
    return;
  }
  events_.clear();
  logged_event_overflow_ = false;
  ws_->Close();
}

std::optional<base::DictValue> LocalCdpClient::Call(std::string_view method,
                                                    base::DictValue params,
                                                    std::string_view session_id,
                                                    base::TimeDelta timeout) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (in_call_) {
    LOG(ERROR) << "Rejecting re-entrant CDP Call(" << method
               << ") while another CDP operation is in flight.";
    return std::nullopt;
  }
  base::AutoReset<bool> guard(&in_call_, true);

  const int id = next_id_++;
  base::DictValue req;
  req.Set("id", id);
  req.Set("method", method);
  req.Set("params", std::move(params));
  if (!session_id.empty()) {
    req.Set("sessionId", session_id);
  }

  const base::TimeTicks deadline = base::TimeTicks::Now() + timeout;
  std::string payload;
  if (!base::JSONWriter::Write(req, &payload) ||
      !ws_->SendText(payload, deadline)) {
    return std::nullopt;
  }

  while (base::TimeTicks::Now() < deadline) {
    std::string raw_msg;
    if (!ws_->RecvText(deadline, raw_msg)) {
      LOG(ERROR) << "Failed receiving CDP response to " << method;
      return std::nullopt;
    }
    std::optional<base::Value> parsed =
        base::JSONReader::Read(raw_msg, base::JSON_PARSE_RFC);
    if (!parsed.has_value() || !parsed->is_dict()) {
      continue;
    }
    base::DictValue& dict = parsed->GetDict();
    if (std::optional<int> resp_id = dict.FindInt("id")) {
      if (*resp_id == id) {
        return ExtractResponseResult(method, std::move(dict));
      }
      LOG(WARNING) << "Dropping stale CDP response for id=" << *resp_id
                   << " while waiting for " << method << " (id=" << id << ").";
    } else {
      BufferEvent(std::move(dict));
    }
  }
  LOG(ERROR) << "Timed out waiting for CDP response to " << method;
  return std::nullopt;
}

bool LocalCdpClient::WaitForEvent(std::string_view method,
                                  std::string_view session_id,
                                  base::TimeDelta timeout) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (in_call_) {
    LOG(ERROR) << "Rejecting re-entrant WaitForEvent(" << method
               << ") while another CDP operation is in flight.";
    return false;
  }
  base::AutoReset<bool> guard(&in_call_, true);

  for (auto it = events_.begin(); it != events_.end(); ++it) {
    if (MatchesEvent(*it, method, session_id)) {
      events_.erase(it);
      return true;
    }
  }

  const base::TimeTicks deadline = base::TimeTicks::Now() + timeout;
  while (base::TimeTicks::Now() < deadline) {
    std::string raw_msg;
    if (!ws_->RecvText(deadline, raw_msg)) {
      LOG(ERROR) << "Failed receiving CDP event " << method;
      return false;
    }
    std::optional<base::Value> parsed =
        base::JSONReader::Read(raw_msg, base::JSON_PARSE_RFC);
    if (!parsed.has_value() || !parsed->is_dict()) {
      continue;
    }
    base::DictValue& dict = parsed->GetDict();
    if (std::optional<int> resp_id = dict.FindInt("id")) {
      LOG(WARNING) << "Dropping stale CDP response for id=" << *resp_id
                   << " while waiting for event " << method << ".";
    } else if (MatchesEvent(dict, method, session_id)) {
      return true;
    } else {
      BufferEvent(std::move(dict));
    }
  }
  LOG(ERROR) << "Timed out waiting for CDP event " << method;
  return false;
}

void LocalCdpClient::ClearEvents() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  events_.clear();
  logged_event_overflow_ = false;
}

void LocalCdpClient::BufferEvent(base::DictValue event) {
  if (!event.FindStr("method").has_value()) {
    LOG(WARNING) << "Dropping non-event CDP message without string 'method'.";
    return;
  }
  if (events_.size() >= kMaxBufferedEvents) {
    events_.pop_front();
    if (!logged_event_overflow_) {
      LOG(WARNING) << "CDP event buffer exceeded " << kMaxBufferedEvents
                   << " entries; dropping oldest buffered events.";
      logged_event_overflow_ = true;
    }
  }
  events_.push_back(std::move(event));
}

}  // namespace remoting::test
