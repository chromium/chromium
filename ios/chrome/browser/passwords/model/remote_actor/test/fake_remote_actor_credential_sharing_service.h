// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_TEST_FAKE_REMOTE_ACTOR_CREDENTIAL_SHARING_SERVICE_H_
#define IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_TEST_FAKE_REMOTE_ACTOR_CREDENTIAL_SHARING_SERVICE_H_

#import <optional>

#import "base/test/test_future.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"

// Fake `RemoteActorCredentialSharingService` that records the last share
// request and holds its completion callback until the test completes it.
class FakeRemoteActorCredentialSharingService final
    : public password_manager::RemoteActorCredentialSharingService {
 public:
  FakeRemoteActorCredentialSharingService();
  FakeRemoteActorCredentialSharingService(
      const FakeRemoteActorCredentialSharingService&) = delete;
  FakeRemoteActorCredentialSharingService& operator=(
      const FakeRemoteActorCredentialSharingService&) = delete;
  ~FakeRemoteActorCredentialSharingService() override;

  // password_manager::RemoteActorCredentialSharingService:
  void SharePassword(const ShareParameters& params,
                     SharePasswordCallback callback) override;

  // Waits until `SharePassword()` is called. Returns false on timeout.
  [[nodiscard]] bool WaitForSharePassword();

  // Returns whether a share is waiting for `CompleteShare()`.
  bool HasPendingShare() const;

  // Completes the pending share with `success`.
  void CompleteShare(bool success);

  // Returns the parameters of the last share, if any.
  const std::optional<ShareParameters>& last_params() const {
    return last_params_;
  }

 private:
  std::optional<ShareParameters> last_params_;
  SharePasswordCallback share_callback_;
  base::test::TestFuture<void> share_future_;
};

#endif  // IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_TEST_FAKE_REMOTE_ACTOR_CREDENTIAL_SHARING_SERVICE_H_
