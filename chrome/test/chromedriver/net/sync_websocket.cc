// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/net/sync_websocket.h"

#include <string>

#include "base/functional/callback_helpers.h"

void SyncWebSocket::PostMessage(std::string message) {}

SyncWebSocket::PostMessageCallback SyncWebSocket::GetPostMessageCallback() {
  return base::DoNothing();
}

base::RepeatingClosure SyncWebSocket::GetAbortCallback() {
  return base::DoNothing();
}

void SyncWebSocket::RegisterCdpSessionHandler(std::string cdp_session_id,
                                              MessageCallback callback) {}

void SyncWebSocket::UnregisterCdpSessionHandler(
    const std::string& cdp_session_id) {}
