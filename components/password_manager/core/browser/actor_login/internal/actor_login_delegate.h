// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_DELEGATE_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_DELEGATE_H_

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/password_manager/core/browser/actor_login/actor_login_quality_logger_interface.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"

namespace password_manager {
class PasswordManagerDriver;
}  // namespace password_manager

namespace actor_login {

// Interface for the `ActorLoginDelegate`.
// This interface defines the core business logic delegated by
// `ActorLoginService`. It exists to facilitate mocking in tests.
class ActorLoginDelegate {
 public:
  virtual ~ActorLoginDelegate() = default;

  // Asynchronously retrieves credentials.
  virtual void GetCredentials(
      bool has_sign_in_with_google_button,
      scoped_refptr<ActorLoginQualityLoggerInterface> mqls_logger,
      CredentialsOrErrorReply callback) = 0;

  // Attempts to log in using the provided `credential`.
  // If `should_store_permission` is true, will persist the permission to use
  // `credential` in user's profile.
  virtual void AttemptLogin(
      const Credential& credential,
      bool should_store_permission,
      scoped_refptr<ActorLoginQualityLoggerInterface> mqls_logger,
      base::TimeTicks attempt_login_tool_start_time,
      FrameFillingStartedCallback frame_filling_started_cb,
      LoginStatusResultOrErrorReply done_callback,
      base::WeakPtr<ActionSequenceDelegate> action_sequence_delegate) = 0;

  // See `ActorLoginService::AuthorizeFilling()`.
  virtual void AuthorizeFilling(
      const Credential& credential,
      base::WeakPtr<password_manager::PasswordManagerDriver> target_frame,
      PasswordOrErrorReply callback) = 0;
};

}  // namespace actor_login

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_DELEGATE_H_
