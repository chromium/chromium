// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/chrome_otp_phish_guard_delegate.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/autofill/otp_filling_safe_browsing_checker_client.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_debug_features.h"
#include "components/safe_browsing/core/browser/db/test_database_manager.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "components/tabs/public/tab_interface.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace autofill {

namespace {

using ::testing::_;
using ::testing::DoAll;
using ::testing::Return;
using ::testing::SaveArg;

class MockSafeBrowsingDatabaseManager
    : public safe_browsing::TestSafeBrowsingDatabaseManager {
 public:
  MockSafeBrowsingDatabaseManager()
      : safe_browsing::TestSafeBrowsingDatabaseManager(
            base::SequencedTaskRunner::GetCurrentDefault()) {}

  MockSafeBrowsingDatabaseManager(const MockSafeBrowsingDatabaseManager&) =
      delete;
  MockSafeBrowsingDatabaseManager& operator=(
      const MockSafeBrowsingDatabaseManager&) = delete;

  MOCK_METHOD(void,
              CancelCheck,
              (safe_browsing::SafeBrowsingDatabaseManager::Client*),
              (override));

  MOCK_METHOD(bool,
              CheckBrowseUrl,
              (const GURL&,
               const safe_browsing::SBThreatTypeSet&,
               safe_browsing::SafeBrowsingDatabaseManager::Client*,
               safe_browsing::CheckBrowseUrlType),
              (override));

  MOCK_METHOD(bool, IsDatabaseReady, (), (const, override));

 protected:
  ~MockSafeBrowsingDatabaseManager() override = default;
};

}  // namespace

class ChromeOtpPhishGuardDelegateTest : public ChromeRenderViewHostTestHarness {
 public:
  ChromeOtpPhishGuardDelegateTest()
      : ChromeRenderViewHostTestHarness(
            content::BrowserTaskEnvironment::TimeSource::MOCK_TIME),
        main_frame_url_("https://main-frame.example.com"),
        frame_to_fill_url_("https://iframe.example.com") {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(main_frame_url_);

#if !BUILDFLAG(IS_ANDROID)
    actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<actor::ActorKeyedServiceFake>(
              Profile::FromBrowserContext(context));
        }));
#endif

    browser_process_ = TestingBrowserProcess::GetGlobal();

    database_manager_ = base::MakeRefCounted<MockSafeBrowsingDatabaseManager>();
    safe_browsing_factory_ =
        std::make_unique<safe_browsing::TestSafeBrowsingServiceFactory>();
    safe_browsing_factory_->SetTestDatabaseManager(database_manager_.get());

    browser_process_->SetSafeBrowsingService(
        safe_browsing_factory_->CreateSafeBrowsingService());
    browser_process_->safe_browsing_service()->Initialize();

    // Enable SafeBrowsing by default.
    safe_browsing::SetSafeBrowsingState(
        profile()->GetPrefs(),
        safe_browsing::SafeBrowsingState::STANDARD_PROTECTION);
  }

  void TearDown() override {
    browser_process_->safe_browsing_service()->ShutDown();
    browser_process_->SetSafeBrowsingService(nullptr);
    database_manager_ = nullptr;

    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  LocalFrameToken CreateSubframe(const GURL& url) {
    content::RenderFrameHost* subframe =
        content::RenderFrameHostTester::For(main_rfh())
            ->AppendChild("subframe");
    subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
        url, subframe);
    return LocalFrameToken(subframe->GetFrameToken().value());
  }

  LocalFrameToken main_frame_token() {
    return LocalFrameToken(main_rfh()->GetFrameToken().value());
  }

  autofill::test::AutofillUnitTestEnvironment autofill_test_environment_;
  raw_ptr<TestingBrowserProcess> browser_process_ = nullptr;
  scoped_refptr<MockSafeBrowsingDatabaseManager> database_manager_;
  std::unique_ptr<safe_browsing::TestSafeBrowsingServiceFactory>
      safe_browsing_factory_;

  GURL main_frame_url_;
  GURL frame_to_fill_url_;
};

// Test that when SafeBrowsing is disabled, PhishGuard check reports
// `kNotPhishing` instantly.
TEST_F(ChromeOtpPhishGuardDelegateTest, SafeBrowsingDisabled) {
  safe_browsing::SetSafeBrowsingState(
      profile()->GetPrefs(),
      safe_browsing::SafeBrowsingState::NO_SAFE_BROWSING);

  // We should not make database check calls if SafeBrowsing is disabled.
  EXPECT_CALL(*database_manager_, CheckBrowseUrl).Times(0);

  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(main_frame_token(), future.GetCallback());
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kNotPhishing);
}

// `ActorKeyedService` and actor mode tab capabilities are only supported on
// Desktop.
#if !BUILDFLAG(IS_ANDROID)
// Test that when SafeBrowsing is disabled and an actor task is ongoing,
// PhishGuard check reports `kPhishing` to fail closed.
TEST_F(ChromeOtpPhishGuardDelegateTest, SafeBrowsingDisabled_ActorTaskOngoing) {
  actor::TestTabState tab_state(web_contents());
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &tab_state.tab);

  auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
      actor::ActorKeyedService::Get(profile()));
  actor::TaskId task_id = actor_service->CreateTaskForTesting();

  auto* task = actor_service->GetTask(task_id);
  task->SetState(actor::ActorTask::State::kActing);
  task->AddActorSurface(
      actor::ActorSurfaceHandle::From(tab_state.tab.GetHandle()),
      /*stop_task_on_detach=*/false, base::DoNothing());

  ChromeAutofillClient::CreateForWebContents(web_contents());
  ChromePasswordManagerClient::CreateForWebContents(web_contents());

  safe_browsing::SetSafeBrowsingState(
      profile()->GetPrefs(),
      safe_browsing::SafeBrowsingState::NO_SAFE_BROWSING);

  // We should not make database check calls if SafeBrowsing is disabled.
  EXPECT_CALL(*database_manager_, CheckBrowseUrl).Times(0);

  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(main_frame_token(), future.GetCallback());
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kPhishing);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Test that when both URLs are safe, the check reports `kNotPhishing`.
TEST_F(ChromeOtpPhishGuardDelegateTest, BothUrlsSafe) {
  LocalFrameToken iframe_token = CreateSubframe(frame_to_fill_url_);
  EXPECT_CALL(*database_manager_, CheckBrowseUrl(main_frame_url_, _, _, _))
      .WillOnce(Return(true));
  EXPECT_CALL(*database_manager_, CheckBrowseUrl(frame_to_fill_url_, _, _, _))
      .WillOnce(Return(true));

  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(iframe_token, future.GetCallback());
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kNotPhishing);
}

// Test that when the iframe URL is unsafe, the check stops and reports
// `kPhishing`.
TEST_F(ChromeOtpPhishGuardDelegateTest, IframeUnsafe) {
  LocalFrameToken iframe_token = CreateSubframe(frame_to_fill_url_);
  // First URL (main frame) is safe.
  EXPECT_CALL(*database_manager_, CheckBrowseUrl(main_frame_url_, _, _, _))
      .WillOnce(Return(true));

  // Second URL (iframe to fill) is unsafe asynchronously.
  base::test::TestFuture<safe_browsing::SafeBrowsingDatabaseManager::Client*>
      sb_client_future;
  EXPECT_CALL(*database_manager_, CheckBrowseUrl(frame_to_fill_url_, _, _, _))
      .WillOnce([&](const GURL&, const safe_browsing::SBThreatTypeSet&,
                    safe_browsing::SafeBrowsingDatabaseManager::Client* client,
                    safe_browsing::CheckBrowseUrlType) {
        sb_client_future.SetValue(client);
        return false;
      });

  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(iframe_token, future.GetCallback());

  safe_browsing::SafeBrowsingDatabaseManager::Client* sb_client =
      sb_client_future.Get();
  ASSERT_TRUE(sb_client);
  // Report phishing for target iframe URL.
  sb_client->OnCheckBrowseUrlResult(
      frame_to_fill_url_,
      safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kPhishing);
}

// Test that when the main frame URL is unsafe, the check stops and reports
// `kPhishing` without checking the iframe.
TEST_F(ChromeOtpPhishGuardDelegateTest, MainFrameUnsafe) {
  LocalFrameToken iframe_token = CreateSubframe(frame_to_fill_url_);
  // First URL (main frame) is unsafe asynchronously.
  base::test::TestFuture<safe_browsing::SafeBrowsingDatabaseManager::Client*>
      sb_client_future;
  EXPECT_CALL(*database_manager_, CheckBrowseUrl(main_frame_url_, _, _, _))
      .WillOnce([&](const GURL&, const safe_browsing::SBThreatTypeSet&,
                    safe_browsing::SafeBrowsingDatabaseManager::Client* client,
                    safe_browsing::CheckBrowseUrlType) {
        sb_client_future.SetValue(client);
        return false;
      });
  // The iframe should not be checked if the main frame is unsafe.
  EXPECT_CALL(*database_manager_, CheckBrowseUrl(frame_to_fill_url_, _, _, _))
      .Times(0);

  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(iframe_token, future.GetCallback());

  safe_browsing::SafeBrowsingDatabaseManager::Client* sb_client =
      sb_client_future.Get();
  ASSERT_TRUE(sb_client);
  sb_client->OnCheckBrowseUrlResult(
      main_frame_url_,
      safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kPhishing);
}

// Test that a local Safe Browsing check that times out reports `kCheckFailed`
// without sending a PhishGuard request.
TEST_F(ChromeOtpPhishGuardDelegateTest, LocalCheckTimeoutReportsCheckFailed) {
  ChromeAutofillClient::CreateForWebContents(web_contents());
  ChromePasswordManagerClient::CreateForWebContents(web_contents());
  EXPECT_CALL(*database_manager_, CheckBrowseUrl).WillOnce(Return(false));
  EXPECT_CALL(*database_manager_, CancelCheck);
  EXPECT_CALL(*database_manager_, IsDatabaseReady).Times(0);

  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(main_frame_token(), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  task_environment()->FastForwardBy(
      OtpFillingSafeBrowsingCheckerClient::kDefaultCheckDelay);
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kCheckFailed);
}

// Test that if the frame is not found (e.g. detached), it safely reports
// phishing.
TEST_F(ChromeOtpPhishGuardDelegateTest, FrameNotFoundReturnsPhishing) {
  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(test::MakeLocalFrameToken(),
                                    future.GetCallback());
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kPhishing);
}

// Test that if the frame has an opaque origin, it safely reports phishing.
TEST_F(ChromeOtpPhishGuardDelegateTest, OpaqueOriginFrameReturnsPhishing) {
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("data:text/html,<div>test</div>"), subframe);
  LocalFrameToken data_frame_token(subframe->GetFrameToken().value());

  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(data_frame_token, future.GetCallback());
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kPhishing);
}

// Test that non-HTTP/HTTPS frames like about:blank safely report phishing.
TEST_F(ChromeOtpPhishGuardDelegateTest, AboutBlankFrameReturnsPhishing) {
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  LocalFrameToken about_frame_token(subframe->GetFrameToken().value());

  base::test::TestFuture<OneTimeTokensPhishGuardVerdict> future;
  auto delegate = std::make_unique<ChromeOtpPhishGuardDelegate>(web_contents());
  delegate->StartOtpPhishGuardCheck(about_frame_token, future.GetCallback());
  EXPECT_EQ(future.Get(), OneTimeTokensPhishGuardVerdict::kPhishing);
}

}  // namespace autofill
