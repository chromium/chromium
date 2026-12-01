// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_DEVICE_BOUND_SESSIONS_SESSION_STORE_H_
#define NET_DEVICE_BOUND_SESSIONS_SESSION_STORE_H_

#include <map>
#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "components/unexportable_keys/background_task_priority.h"
#include "components/unexportable_keys/unexportable_key_service.h"
#include "net/device_bound_sessions/session.h"
#include "net/device_bound_sessions/session_key.h"

namespace base {
class FilePath;
}  // namespace base

namespace net {
class SchemefulSite;
}

namespace net::device_bound_sessions {

// Interface SessionStore abstracts out the interaction with a
// persistent store for device bound session state.
class NET_EXPORT SessionStore {
 public:
  static std::unique_ptr<SessionStore> Create(
      const base::FilePath& db_storage_path,
      unexportable_keys::UnexportableKeyService* unexportable_key_service);

  virtual ~SessionStore() = default;

  SessionStore(const SessionStore&) = delete;
  SessionStore& operator=(const SessionStore&) = delete;

  using SessionsMap = std::map<SessionKey, std::unique_ptr<Session>>;
  using LoadSessionsCallback = base::OnceCallback<void(SessionsMap)>;
  virtual void LoadSessions(LoadSessionsCallback callback) = 0;

  enum class SaveSessionMode {
    kNewSession,
    kRefresh,
  };

  virtual void SaveSession(const SchemefulSite& site,
                           const Session& session,
                           SaveSessionMode mode) = 0;

  virtual void DeleteSession(const SessionKey& key) = 0;

  // Returns session objects created from currently cached store data.
  virtual SessionsMap GetAllSessions() const = 0;

  // Asynchronously retrieves the unwrapped session binding key
  // from its persistent form saved in the store. `priority` is the task
  // priority used for the unwrap in the unexportable key service.
  using RestoreSessionBindingKeyCallback =
      base::OnceCallback<void(unexportable_keys::ServiceErrorOr<
                              unexportable_keys::UnexportableSigningKeyId>)>;
  virtual void RestoreSessionBindingKey(
      const SessionKey& session_key,
      unexportable_keys::BackgroundTaskPriority priority,
      RestoreSessionBindingKeyCallback callback) = 0;

  // Retrieves the unwrapped session attestation key from its persistent form
  // saved in the store. `priority` is the task priority used for the unwrap
  // in the unexportable key service. `callback` may run synchronously, e.g. if
  // the session or its wrapped key isn't in the store, or the key is already
  // unwrapped; it always runs, with an error on failure.
  using RestoreSessionAttestationKeyCallback = base::OnceCallback<void(
      unexportable_keys::ServiceErrorOr<
          unexportable_keys::UnexportableAttestationKeyId>)>;
  virtual void RestoreSessionAttestationKey(
      const SessionKey& session_key,
      unexportable_keys::BackgroundTaskPriority priority,
      RestoreSessionAttestationKeyCallback callback) = 0;

 protected:
  SessionStore() = default;
};

}  // namespace net::device_bound_sessions

#endif  // NET_DEVICE_BOUND_SESSIONS_SESSION_STORE_H_
