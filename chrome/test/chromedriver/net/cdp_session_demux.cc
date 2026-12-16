// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/net/cdp_session_demux.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/synchronization/lock.h"
#include "base/values.h"
#include "chrome/test/chromedriver/net/command_id.h"
#include "chrome/test/chromedriver/net/sync_websocket.h"

namespace internal {

RecipientInfo DetermineRecipient(const std::string& message) {
  RecipientInfo info;
  std::optional<base::Value> message_value =
      base::JSONReader::Read(message, base::JSON_REPLACE_INVALID_CHARACTERS);
  base::DictValue* message_dict =
      message_value ? message_value->GetIfDict() : nullptr;
  if (!message_dict) {
    return info;
  }
  if (std::optional<std::string_view> session_id =
          message_dict->FindStr("sessionId")) {
    info.cdp_session_id = std::string(*session_id);
  }
  base::Value* id = message_dict->Find("id");
  info.send_to_chromedriver =
      id == nullptr ||
      (id->is_int() && CommandId::IsChromeDriverCommandId(id->GetInt()));
  return info;
}

}  // namespace internal

CdpSessionDemux::CdpSessionDemux() = default;

CdpSessionDemux::~CdpSessionDemux() = default;

void CdpSessionDemux::RegisterHandler(std::string cdp_session_id,
                                      SyncWebSocket::MessageCallback callback) {
  CHECK(!cdp_session_id.empty());
  CHECK(callback);
  {
    base::AutoLock lock(lock_);
    // After the swap, `callback` holds the replaced callback, or a null
    // callback if the session had no handler.
    std::swap(handlers_[std::move(cdp_session_id)], callback);
  }
  // The replaced callback is destroyed here, after the lock is released.
}

void CdpSessionDemux::UnregisterHandler(const std::string& cdp_session_id) {
  SyncWebSocket::MessageCallback callback;
  {
    base::AutoLock lock(lock_);
    auto it = handlers_.find(cdp_session_id);
    if (it == handlers_.end()) {
      return;
    }
    // Destroy the callback after the lock is released.
    callback = std::move(it->second);
    handlers_.erase(it);
  }
}

void CdpSessionDemux::ClearHandlers() {
  std::map<std::string, SyncWebSocket::MessageCallback> handlers;
  {
    base::AutoLock lock(lock_);
    handlers.swap(handlers_);
  }
  // The callbacks are destroyed here, after the lock is released.
}

CdpSessionDemux::Recipient CdpSessionDemux::Route(std::string& message) {
  const internal::RecipientInfo info = internal::DetermineRecipient(message);
  if (!info.cdp_session_id.empty()) {
    SyncWebSocket::MessageCallback handler;
    {
      base::AutoLock lock(lock_);
      auto it = handlers_.find(info.cdp_session_id);
      if (it != handlers_.end()) {
        // This copy keeps the bound state valid during the call below, also
        // if the handler removes its own registration.
        handler = it->second;
      }
    }
    if (handler) {
      // Run the handler without the lock. The handler can call the demux.
      handler.Run(std::move(message));
      return Recipient::kCdpSessionHandler;
    }
  }
  return info.send_to_chromedriver ? Recipient::kChromeDriver
                                   : Recipient::kNone;
}

ReceiveAbortHandle::ReceiveAbortHandle(base::RepeatingClosure abort)
    : abort_(std::move(abort)) {}

ReceiveAbortHandle::~ReceiveAbortHandle() = default;

void ReceiveAbortHandle::Abort() {
  base::AutoLock lock(lock_);
  if (abort_) {
    abort_.Run();
  }
}

void ReceiveAbortHandle::Detach() {
  base::RepeatingClosure abort;
  {
    base::AutoLock lock(lock_);
    abort = std::exchange(abort_, base::RepeatingClosure());
  }
}

base::RepeatingClosure ReceiveAbortHandle::GetCallback() {
  return base::BindRepeating(&ReceiveAbortHandle::Abort,
                             scoped_refptr<ReceiveAbortHandle>(this));
}
