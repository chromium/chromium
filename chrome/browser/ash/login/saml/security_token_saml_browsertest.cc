// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "build/buildflag.h"
#include "chrome/browser/ash/login/saml/security_token_saml_test.h"
#include "chrome/browser/ash/login/saml/test_client_cert_saml_idp_mixin.h"
#include "chrome/browser/ash/login/test/js_checker.h"
#include "chrome/browser/ash/login/test/session_manager_state_waiter.h"
#include "chrome/browser/ash/login/users/test_users.h"
#include "chrome/browser/browser_process.h"
#include "chromeos/ash/components/login/auth/challenge_response/known_user_pref_utils.h"
#include "chromeos/ash/components/login/auth/public/challenge_response_key.h"
#include "components/account_id/account_id.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/known_user.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {
namespace {

std::string GetActiveUserEmail() {
  const session_manager::Session* active_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  if (!active_session) {
    return std::string();
  }
  return active_session->account_id().GetUserEmail();
}

}  // namespace

// Tests the successful login scenario with the correct PIN.
#if !defined(NDEBUG)
// Flaky timeout in debug build crbug.com/321826024.
#define MAYBE_Basic DISABLED_Basic
#else
#define MAYBE_Basic Basic
#endif
IN_PROC_BROWSER_TEST_F(SecurityTokenSamlTest, MAYBE_Basic) {
  StartSignIn();
  WaitForPinDialog();
  test::OobeJS().ExpectVisiblePath({"gaia-signin", "pinDialog"});

  InputPinByClickingKeypad(GetCorrectPin());
  ClickPinDialogSubmit();
  test::WaitForPrimaryUserSessionStart();
  EXPECT_EQ(saml_test_users::kFirstUserCorpExampleComEmail,
            GetActiveUserEmail());
  EXPECT_EQ(1, pin_dialog_shown_count());
}

// Tests that the login doesn't hit the timeout for Chrome waiting on Gaia to
// signal the login completion.
#if !defined(NDEBUG)
// Flaky timeout in debug build crbug.com/321826024.
#define MAYBE_NoGaiaTimeout DISABLED_NoGaiaTimeout
#else
#define MAYBE_NoGaiaTimeout NoGaiaTimeout
#endif
IN_PROC_BROWSER_TEST_F(SecurityTokenSamlTest, MAYBE_NoGaiaTimeout) {
  // Arrange:
  base::HistogramTester histogram_tester;

  // Act:
  StartSignIn();
  WaitForPinDialog();
  InputPinByClickingKeypad(GetCorrectPin());
  ClickPinDialogSubmit();
  test::WaitForPrimaryUserSessionStart();

  // Assert:
  histogram_tester.ExpectBucketCount("ChromeOS.Gaia.Message.Saml.UserInfo", 0,
                                     0);
  histogram_tester.ExpectBucketCount("ChromeOS.Gaia.Message.Saml.UserInfo", 1,
                                     1);

  histogram_tester.ExpectBucketCount("ChromeOS.Gaia.Message.Saml.CloseView", 0,
                                     0);
  histogram_tester.ExpectBucketCount("ChromeOS.Gaia.Message.Saml.CloseView", 1,
                                     1);
}

// Verifies that when the IdP authenticates the user with a client certificate
// during the main-frame TLS handshake and also delivers a password via the
// Credentials Passing API, the smart-card factor is still used.
#if !defined(NDEBUG)
// Flaky timeout in debug build crbug.com/321826024.
#define MAYBE_SmartCardWithDeliveredPassword \
  DISABLED_SmartCardWithDeliveredPassword
#else
#define MAYBE_SmartCardWithDeliveredPassword SmartCardWithDeliveredPassword
#endif  // !defined(NDEBUG)
IN_PROC_BROWSER_TEST_F(SecurityTokenSamlTest,
                       MAYBE_SmartCardWithDeliveredPassword) {
  base::HistogramTester histogram_tester;
  saml_idp_mixin().set_deliver_password("idp_password");

  StartSignIn();
  WaitForPinDialog();
  InputPinByClickingKeypad(GetCorrectPin());
  ClickPinDialogSubmit();
  test::WaitForPrimaryUserSessionStart();

  const session_manager::Session* active_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  ASSERT_TRUE(active_session);
  EXPECT_EQ(saml_test_users::kFirstUserCorpExampleComEmail,
            active_session->account_id().GetUserEmail());

  // Confirm the Credentials Passing API delivered the password without errors
  // and that the smart-card factor still took precedence.
  histogram_tester.ExpectUniqueSample("ChromeOS.SAML.APILogin", 1, 1);
  histogram_tester.ExpectTotalCount("ChromeOS.SAML.APIError", 0);

  user_manager::KnownUser known_user(g_browser_process->local_state());
  EXPECT_TRUE(
      known_user.GetIsUsingSAMLPrincipalsAPI(active_session->account_id()));

  std::vector<DeserializedChallengeResponseKey> stored_keys;
  ASSERT_TRUE(DeserializeChallengeResponseKeyFromKnownUser(
      known_user.GetChallengeResponseKeys(active_session->account_id()),
      &stored_keys));
  ASSERT_EQ(1u, stored_keys.size());
  EXPECT_EQ(GetCertificateSpki(), stored_keys[0].public_key_spki_der);
  EXPECT_EQ(GetCertificateProviderExtensionId(), stored_keys[0].extension_id);
}

}  // namespace ash
