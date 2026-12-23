// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_ANDROID_ACTOR_LOGIN_GLIC_ACTOR_LOGIN_BRIDGE_H_
#define CHROME_BROWSER_GLIC_ANDROID_ACTOR_LOGIN_GLIC_ACTOR_LOGIN_BRIDGE_H_

#include <memory>
#include <string>

#include "base/callback_jni/Callback_shared_jni.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/android/jni_headers/GlicActorLoginBridge_shared_jni.h"
#include "components/password_manager/core/browser/ui/actor_login_permission.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;

namespace actor_login {
class ActorLoginPermissionsManager;
}

namespace glic {

class GlicActorLoginBridge {
 public:
  // `profile` must be non-null and must outlive this `GlicActorLoginBridge`.
  explicit GlicActorLoginBridge(Profile* profile);
  ~GlicActorLoginBridge();

  GlicActorLoginBridge(const GlicActorLoginBridge&) = delete;
  GlicActorLoginBridge& operator=(const GlicActorLoginBridge&) = delete;

  void GetAllPermissions(
      jni_zero::JavaRef<JCallback<JList<JActorLoginPermission>>> jcallback);

  void RevokePermission(const std::string& signon_realm,
                        const std::string& username,
                        jni_zero::JavaRef<JCallback<JBoolean>> jcallback);

 private:
  void OnGetAllPermissionsComplete(
      jni_zero::ScopedJavaGlobalRef<JCallback<JList<JActorLoginPermission>>>
          jcallback,
      base::flat_set<password_manager::ActorLoginPermission> permissions);

  void OnRevokePermissionComplete(
      jni_zero::ScopedJavaGlobalRef<JCallback<JBoolean>> jcallback,
      bool success);

  raw_ptr<Profile> profile_ = nullptr;
  std::unique_ptr<actor_login::ActorLoginPermissionsManager> manager_;
  base::WeakPtrFactory<GlicActorLoginBridge> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_ANDROID_ACTOR_LOGIN_GLIC_ACTOR_LOGIN_BRIDGE_H_
