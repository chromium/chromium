// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_GCM_DRIVER_GCM_REGISTRATION_MANAGER_H_
#define COMPONENTS_GCM_DRIVER_GCM_REGISTRATION_MANAGER_H_

#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "components/gcm_driver/gcm_client.h"
#include "components/gcm_driver/registration_info.h"

namespace gcm {

// Manages GCM app registrations and Instance ID data on the IO thread.
class GCMRegistrationManager : public GCMClient::Observer {
 public:
  using RegisterCallback =
      base::OnceCallback<void(const std::string& registration_id,
                              GCMClient::Result result)>;
  using UnregisterCallback = base::OnceCallback<void(GCMClient::Result result)>;
  using GetTokenCallback = base::OnceCallback<void(const std::string& token,
                                                   GCMClient::Result result)>;
  using DeleteTokenCallback =
      base::OnceCallback<void(GCMClient::Result result)>;

  ~GCMRegistrationManager() override = default;

  // Registers with the server to access the provided service (deprecated; used
  // for legacy GCM registrations only; Instance ID callers should use
  // `GetToken()` instead). Invokes `callback` synchronously (on a cache hit) or
  // asynchronously upon completion.
  // `registration_info`: registration info containing app ID and sender IDs.
  virtual void Register(scoped_refptr<GCMRegistrationInfo> registration_info,
                        RegisterCallback callback) = 0;

  // Unregisters from the server to stop accessing the provided service
  // (deprecated; used for legacy GCM registrations only; Instance ID callers
  // should use `DeleteToken()` instead). Invokes `callback` synchronously (if
  // not found) or asynchronously upon completion.
  // `registration_info`: registration info containing app ID (sender IDs can be
  // ignored).
  virtual void Unregister(scoped_refptr<GCMRegistrationInfo> registration_info,
                          UnregisterCallback callback) = 0;

  // Obtains an Instance ID token for `token_info`, invoking `callback`
  // synchronously (on a cache hit) or asynchronously.
  virtual void GetToken(scoped_refptr<InstanceIDTokenInfo> token_info,
                        GetTokenCallback callback) = 0;

  // Deletes the Instance ID token(s) matching `token_info` (or all tokens for
  // `token_info->app_id` if `authorized_entity` and `scope` are `"*"`),
  // invoking `callback` upon completion.
  virtual void DeleteToken(scoped_refptr<InstanceIDTokenInfo> token_info,
                           DeleteTokenCallback callback) = 0;

  // Validates that cached registration info matches `registration_info` and
  // `registration_id`.
  virtual bool ValidateRegistration(
      scoped_refptr<RegistrationInfo> registration_info,
      const std::string& registration_id) = 0;

  // Returns the list of currently registered app IDs.
  virtual std::vector<std::string> GetRegisteredAppIds() const = 0;

  // Adds the Instance ID data for a particular app to the cache and persistent
  // store.
  virtual void AddInstanceIDData(const std::string& app_id,
                                 const std::string& instance_id,
                                 const std::string& extra_data) = 0;

  // Removes the Instance ID data for a particular app from the cache and
  // persistent store.
  virtual void RemoveInstanceIDData(const std::string& app_id) = 0;

  // Retrieves the Instance ID data (`{instance_id, extra_data}`) for `app_id`
  // from the cache, or a pair of empty strings if not found.
  virtual std::pair<std::string, std::string> GetInstanceIDData(
      const std::string& app_id) const = 0;
};

}  // namespace gcm

#endif  // COMPONENTS_GCM_DRIVER_GCM_REGISTRATION_MANAGER_H_
