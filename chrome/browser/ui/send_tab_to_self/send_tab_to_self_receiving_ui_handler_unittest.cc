// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_receiving_ui_handler.h"

#include <memory>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace send_tab_to_self {

namespace {

using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SizeIs;
using ::testing::Values;
using ::testing::WithParamInterface;

constexpr char kLocalCacheGuid[] = "local_device";
constexpr char kSharedUrl[] = "https://www.example.com";

std::unique_ptr<KeyedService> BuildStubSyncService(
    content::BrowserContext* context) {
  std::unique_ptr<StubSendTabToSelfSyncService> service =
      std::make_unique<StubSendTabToSelfSyncService>();
  service->GetFakeSendTabToSelfModel()->SetLocalCacheGuid(kLocalCacheGuid);
  return service;
}

class SendTabToSelfReceivingUiHandlerUnitTest
    : public ChromeRenderViewHostTestHarness {
 public:
  FakeSendTabToSelfModel* model() {
    return static_cast<StubSendTabToSelfSyncService*>(
               SendTabToSelfSyncServiceFactory::GetForProfile(profile()))
        ->GetFakeSendTabToSelfModel();
  }

 protected:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        SendTabToSelfSyncServiceFactory::GetInstance(),
        base::BindRepeating(&BuildStubSyncService)}};
  }
};

// Verifies that incoming entries are deferred in the model when no active
// normal browser exists for the profile.
TEST_F(SendTabToSelfReceivingUiHandlerUnitTest,
       DisplayNewEntriesDefersWhenNoActiveBrowserExists) {
  base::HistogramTester histogram_tester;
  SendTabToSelfReceivingUiHandler handler(profile());

  std::vector<const SendTabToSelfEntry*> entries =
      model()->AddEntriesRemotely({{.url = GURL(kSharedUrl),
                                    .title = "Example",
                                    .target_device_cache_guid = kLocalCacheGuid,
                                    .shared_time = base::Time::Now()}});
  handler.DisplayNewEntries(entries);

  EXPECT_THAT(model()->GetUnopenedEntriesTargetedToLocalDevice(), SizeIs(1));
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.AutoOpenedImmediately", false, 1);
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.AutoOpenOutcome3",
                                    0);
}

class SendTabToSelfReceivingUiHandlerNonNormalBrowserTest
    : public SendTabToSelfReceivingUiHandlerUnitTest,
      public WithParamInterface<BrowserWindowInterface::Type> {};

// Verifies that non-normal browser window types are ignored in
// `OnBrowserActivated()` and `SwitchToLatestTabsOpenedInBackground()`.
TEST_P(SendTabToSelfReceivingUiHandlerNonNormalBrowserTest,
       IgnoresNonNormalBrowserWindows) {
  base::HistogramTester histogram_tester;
  SendTabToSelfReceivingUiHandler handler(profile());

  std::vector<const SendTabToSelfEntry*> entries =
      model()->AddEntriesRemotely({{.url = GURL(kSharedUrl),
                                    .title = "Example",
                                    .target_device_cache_guid = kLocalCacheGuid,
                                    .shared_time = base::Time::Now()}});
  handler.DisplayNewEntries(entries);
  ASSERT_THAT(model()->GetUnopenedEntriesTargetedToLocalDevice(), SizeIs(1));

  NiceMock<MockBrowserWindowInterface> non_normal_browser;
  EXPECT_CALL(non_normal_browser, GetType())
      .Times(2)
      .WillRepeatedly(Return(GetParam()));
  EXPECT_CALL(non_normal_browser, GetTabStripModel()).Times(0);

  handler.OnBrowserActivated(&non_normal_browser);
  handler.SwitchToLatestTabsOpenedInBackground(&non_normal_browser);

  EXPECT_THAT(model()->GetUnopenedEntriesTargetedToLocalDevice(), SizeIs(1));
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.AutoOpenOutcome3",
                                    0);
}

INSTANTIATE_TEST_SUITE_P(All,
                         SendTabToSelfReceivingUiHandlerNonNormalBrowserTest,
                         Values(BrowserWindowInterface::TYPE_POPUP,
                                BrowserWindowInterface::TYPE_APP,
                                BrowserWindowInterface::TYPE_DEVTOOLS,
                                BrowserWindowInterface::TYPE_APP_POPUP));

}  // namespace

}  // namespace send_tab_to_self
