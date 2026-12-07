// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/device_reauth/android/reauthenticator_bridge.h"

#include <memory>
#include <utility>

#include "base/test/gmock_move_support.h"
#include "base/types/pass_key.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using device_reauth::DeviceAuthenticator;
using device_reauth::MockDeviceAuthenticator;

}  // namespace

class ReauthenticatorBridgeTest : public testing::Test {
 protected:
  static std::unique_ptr<ReauthenticatorBridge> CreateBridge(
      std::unique_ptr<DeviceAuthenticator> authenticator) {
    return std::make_unique<ReauthenticatorBridge>(
        base::PassKey<ReauthenticatorBridgeTest>(), std::move(authenticator));
  }
};

// Verifies that destroying the bridge while reauthentication is in progress
// cancels authentication and ignores the authentication callback when
// `Cancel()` invokes it synchronously.
TEST_F(ReauthenticatorBridgeTest,
       DoesNotInvokeAuthCallbackWhenCanceledDuringDestruction) {
  std::unique_ptr<MockDeviceAuthenticator> authenticator =
      std::make_unique<MockDeviceAuthenticator>();
  MockDeviceAuthenticator* authenticator_ptr = authenticator.get();
  std::unique_ptr<ReauthenticatorBridge> bridge =
      CreateBridge(std::move(authenticator));

  DeviceAuthenticator::AuthenticateCallback auth_callback;
  EXPECT_CALL(*authenticator_ptr, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));

  bridge->Reauthenticate(/*env=*/nullptr);
  ASSERT_TRUE(auth_callback);

  testing::Mock::VerifyAndClearExpectations(authenticator_ptr);
  EXPECT_CALL(*authenticator_ptr, Cancel()).WillOnce([&auth_callback]() {
    EXPECT_TRUE(auth_callback.IsCancelled());
    std::move(auth_callback).Run(/*success=*/false);
  });

  bridge.reset();
}
