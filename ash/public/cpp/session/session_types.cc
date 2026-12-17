// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/public/cpp/session/session_types.h"

#include <string>

#include "ash/public/cpp/session/user_info.h"

namespace ash {

bool operator==(const SessionInfo& a, const SessionInfo& b) = default;

UserSession::UserSession() = default;
UserSession::UserSession(const UserSession& other) = default;
UserSession::~UserSession() = default;

bool operator==(const UserSession& a, const UserSession& b) = default;

}  // namespace ash
