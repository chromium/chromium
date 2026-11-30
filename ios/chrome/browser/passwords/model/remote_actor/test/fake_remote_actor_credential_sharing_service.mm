// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/test/fake_remote_actor_credential_sharing_service.h"

#import <utility>

#import "base/check.h"
#import "base/functional/callback.h"

FakeRemoteActorCredentialSharingService::
    FakeRemoteActorCredentialSharingService() = default;

FakeRemoteActorCredentialSharingService::
    ~FakeRemoteActorCredentialSharingService() = default;

void FakeRemoteActorCredentialSharingService::SharePassword(
    const ShareParameters& params,
    SharePasswordCallback callback) {
  last_params_ = params;
  share_callback_ = std::move(callback);
  if (!share_future_.IsReady()) {
    share_future_.SetValue();
  }
}

bool FakeRemoteActorCredentialSharingService::WaitForSharePassword() {
  return share_future_.Wait();
}

bool FakeRemoteActorCredentialSharingService::HasPendingShare() const {
  return !share_callback_.is_null();
}

void FakeRemoteActorCredentialSharingService::CompleteShare(bool success) {
  CHECK(share_callback_);
  std::move(share_callback_).Run(success);
}
