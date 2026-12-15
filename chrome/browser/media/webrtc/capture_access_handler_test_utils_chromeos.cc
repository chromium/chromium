// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/webrtc/capture_access_handler_test_utils_chromeos.h"

#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "components/account_id/account_id.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_type.h"
#include "content/public/browser/desktop_media_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace capture_test_utils {

AccountId PrimaryTestAccountId() {
  return AccountId::FromUserEmailGaiaId("primary@example.com",
                                        GaiaId("primary-gaia-id"));
}

AccountId SecondaryTestAccountId() {
  return AccountId::FromUserEmailGaiaId("secondary@example.com",
                                        GaiaId("secondary-gaia-id"));
}

void EnsureSecondaryUserSession() {
  const AccountId secondary_account_id = SecondaryTestAccountId();
  auto* session_manager = session_manager::SessionManager::Get();
  if (session_manager->HasSessionForAccountId(secondary_account_id)) {
    return;
  }
  user_manager::UserManager::Get()->EnsureUser(secondary_account_id,
                                               user_manager::UserType::kRegular,
                                               /*is_ephemeral=*/false);
  session_manager->CreateSession(
      secondary_account_id,
      user_manager::TestHelper::GetFakeUsernameHash(secondary_account_id),
      /*new_user=*/false, /*has_active_session=*/true);
}

void SwitchToSecondaryUser() {
  EnsureSecondaryUserSession();
  session_manager::SessionManager::Get()->SwitchActiveSession(
      SecondaryTestAccountId());
}

ScopedDlpCheckExpectation::ScopedDlpCheckExpectation(
    base::OnceClosure on_check) {
  if (on_check) {
    EXPECT_CALL(mock_, CheckScreenShareRestriction)
        .WillOnce([on_check = std::move(on_check)](
                      const content::DesktopMediaID& /*media_id*/,
                      const std::u16string& /*application_title*/,
                      base::OnceCallback<void(bool)> callback) mutable {
          std::move(on_check).Run();
          std::move(callback).Run(/*should_proceed=*/true);
        });
    return;
  }
  // Let an unexpected check proceed so that the test fails on the expectation
  // below rather than waiting for a callback.
  ON_CALL(mock_, CheckScreenShareRestriction)
      .WillByDefault([](const content::DesktopMediaID& /*media_id*/,
                        const std::u16string& /*application_title*/,
                        base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(/*should_proceed=*/true);
      });
  EXPECT_CALL(mock_, CheckScreenShareRestriction).Times(0);
}

ScopedDlpCheckExpectation::~ScopedDlpCheckExpectation() = default;

}  // namespace capture_test_utils
