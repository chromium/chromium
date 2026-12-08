// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_CHANGE_PASSWORD_CHANGE_SERVICE_INTERFACE_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_CHANGE_PASSWORD_CHANGE_SERVICE_INTERFACE_H_

#include <cstdint>
#include <vector>

#include "components/autofill/core/common/language_code.h"
#include "url/gurl.h"

namespace password_manager {

class PasswordChangeCredentialsProvider;
struct LeakedPasswordDetails;
enum class LogInWithChangedPasswordOutcome;

// Abstract interface for high level interaction related to password change.
class PasswordChangeServiceInterface {
 public:
  // Checks whether current user is eligible to use password change.
  virtual bool IsPasswordChangeAvailable() const = 0;

  // Checks whether password change is supported for `details`.
  virtual bool IsPasswordChangeSupported(
      const LeakedPasswordDetails& details,
      bool is_non_password_login_detected) const = 0;

  // Records the outcome of the first login attempt
  // using a previously saved APC-password and immediately
  // uploads it to the server.
  virtual void RecordLoginAttemptQuality(
      LogInWithChangedPasswordOutcome outcome,
      const GURL& page_url) const = 0;

  // Add overridden change password URL.
  virtual void AddChangePasswordUrlOverride(const GURL& url) = 0;

  // Returns the credentials provider of the active password change flow
  // executing on the actor surface identified by `actor_surface_id` (the raw
  // value of its `actor::ActorSurfaceHandle`), or nullptr if there is no
  // eligible executor flow (e.g., when the surface is not the executor). The
  // surface may be a tab or a headless page.
  virtual PasswordChangeCredentialsProvider*
  GetCredentialsProviderForActorSurface(int32_t actor_surface_id) = 0;
};

// Return overridden change password URL passed to chrome switch.
std::vector<GURL> GetChangePasswordUrlOverrides();

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_CHANGE_PASSWORD_CHANGE_SERVICE_INTERFACE_H_
