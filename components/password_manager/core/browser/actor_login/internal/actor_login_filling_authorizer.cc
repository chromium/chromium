// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/internal/actor_login_filling_authorizer.h"

#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/notimplemented.h"

namespace actor_login {

ActorLoginFillingAuthorizer::ActorLoginFillingAuthorizer(
    const url::Origin& main_frame_origin,
    base::WeakPtr<password_manager::PasswordManagerDriver> target_frame,
    const Credential& credential,
    password_manager::PasswordManagerClient* client,
    IsTaskInFocus is_task_in_focus,
    PasswordOrErrorReply callback)
    : main_frame_origin_(main_frame_origin),
      target_frame_(std::move(target_frame)),
      credential_(credential),
      client_(CHECK_DEREF(client)),
      is_task_in_focus_(std::move(is_task_in_focus)),
      callback_(std::move(callback)),
      reauthenticator_(client) {
  CHECK(callback_);
}

ActorLoginFillingAuthorizer::~ActorLoginFillingAuthorizer() = default;

void ActorLoginFillingAuthorizer::Authorize() {
  NOTIMPLEMENTED();
}

void ActorLoginFillingAuthorizer::OnFetchCompleted() {
  NOTIMPLEMENTED();
}

}  // namespace actor_login
