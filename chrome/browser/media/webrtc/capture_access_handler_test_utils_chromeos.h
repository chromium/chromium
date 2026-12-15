// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_MEDIA_WEBRTC_CAPTURE_ACCESS_HANDLER_TEST_UTILS_CHROMEOS_H_
#define CHROME_BROWSER_MEDIA_WEBRTC_CAPTURE_ACCESS_HANDLER_TEST_UTILS_CHROMEOS_H_

#include "base/functional/callback.h"
#include "chrome/browser/ash/policy/dlp/test/mock_dlp_content_manager.h"

class AccountId;

// ChromeOS-only helpers shared by the capture access handler unit tests.
namespace capture_test_utils {

AccountId PrimaryTestAccountId();
AccountId SecondaryTestAccountId();

// Creates a session for the secondary test user, if there is none, while
// keeping the current user active.
void EnsureSecondaryUserSession();

// Calls `EnsureSecondaryUserSession()` and makes the secondary test user the
// active user.
void SwitchToSecondaryUser();

// Installs a `MockDlpContentManager` that expects either zero DLP checks (when
// `on_check` is null) or one check that runs `on_check` then proceeds.
class ScopedDlpCheckExpectation {
 public:
  explicit ScopedDlpCheckExpectation(base::OnceClosure on_check = {});
  ScopedDlpCheckExpectation(const ScopedDlpCheckExpectation&) = delete;
  ScopedDlpCheckExpectation& operator=(const ScopedDlpCheckExpectation&) =
      delete;
  ~ScopedDlpCheckExpectation();

 private:
  policy::MockDlpContentManager mock_;
  policy::ScopedDlpContentObserverForTesting scoped_{&mock_};
};

}  // namespace capture_test_utils

#endif  // CHROME_BROWSER_MEDIA_WEBRTC_CAPTURE_ACCESS_HANDLER_TEST_UTILS_CHROMEOS_H_
