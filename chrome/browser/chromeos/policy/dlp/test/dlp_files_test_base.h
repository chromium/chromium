// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CHROMEOS_POLICY_DLP_TEST_DLP_FILES_TEST_BASE_H_
#define CHROME_BROWSER_CHROMEOS_POLICY_DLP_TEST_DLP_FILES_TEST_BASE_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/chromeos/policy/dlp/test/mock_dlp_rules_manager.h"
#include "components/account_id/account_id_literal.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash::test {
class UserSessionTestEnvironment;
}  // namespace ash::test

namespace content {
class BrowserContext;
}  // namespace content

namespace policy {

// Base class for DLP files testing. Sets `profile_` and sets `rules_manager_`
// as DlpRulesManager instance for `profile_`.
class DlpFilesTestBase : public testing::Test {
 public:
  DlpFilesTestBase(const DlpFilesTestBase&) = delete;
  DlpFilesTestBase& operator=(const DlpFilesTestBase&) = delete;

 protected:
  // The account ID of the user logged in during SetUp().
  static constexpr AccountId::Literal kAccountId =
      AccountId::Literal::FromUserEmailGaiaId("test@example.com",
                                              GaiaId::Literal("12345"));

  DlpFilesTestBase();
  DlpFilesTestBase(
      std::unique_ptr<content::BrowserTaskEnvironment> task_environment);
  ~DlpFilesTestBase() override;

  void SetUp() override;
  void TearDown() override;

  std::unique_ptr<KeyedService> SetDlpRulesManager(
      content::BrowserContext* context);

  Profile* profile() { return profile_; }
  MockDlpRulesManager* rules_manager() { return rules_manager_; }

 private:
  std::unique_ptr<content::BrowserTaskEnvironment> task_environment_;
  std::unique_ptr<ash::test::UserSessionTestEnvironment>
      user_session_test_environment_;
  raw_ptr<Profile> profile_ = nullptr;
  raw_ptr<MockDlpRulesManager, DanglingUntriaged> rules_manager_ = nullptr;
};

}  // namespace policy

#endif  // CHROME_BROWSER_CHROMEOS_POLICY_DLP_TEST_DLP_FILES_TEST_BASE_H_
