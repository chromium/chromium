// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices_page_handler.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices.mojom.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using base::test::TestFuture;
using send_tab_to_self::EntryPointDisplayReason;
using send_tab_to_self::FakeSendTabToSelfModel;
using send_tab_to_self::StubSendTabToSelfSyncService;
using syncer::DeviceInfo;
using syncer::RemoteDeviceInfo;
using tabs_from_other_devices::mojom::DeviceFormFactor;
using tabs_from_other_devices::mojom::Page;
using tabs_from_other_devices::mojom::PageHandler;
using tabs_from_other_devices::mojom::SendTabToSelfStatePtr;
using tabs_from_other_devices::mojom::TargetDevice;
using testing::_;
using testing::AllOf;
using testing::ElementsAre;
using testing::Field;
using testing::IsEmpty;
using testing::Mock;
using testing::NiceMock;
using testing::Not;
using testing::Pointee;
using testing::Return;

constexpr char kExampleUrl[] = "https://example.com/article";
constexpr char kPhoneGuid[] = "phone_guid";
constexpr char kPhoneName[] = "Pixel 9 Pro Fold";
constexpr char kTabletGuid[] = "tablet_guid";
constexpr char kTabletName[] = "Pixel Tablet";
constexpr char kDesktopGuid[] = "desktop_guid";
constexpr char kDesktopName[] = "Work MacBook Pro";
constexpr char kWatchGuid[] = "watch_guid";
constexpr char kWatchName[] = "Pixel Watch";

RemoteDeviceInfo MakeTargetDevice(const std::string& name,
                                  const std::string& guid,
                                  DeviceInfo::FormFactor form_factor,
                                  base::Time last_updated) {
  return RemoteDeviceInfo(name, guid, form_factor, DeviceInfo::OsType::kAndroid,
                          last_updated,
                          /*has_high_precision_timestamp=*/true);
}

auto MatchesTargetDevice(const char* guid,
                         const char* name,
                         DeviceFormFactor form_factor) {
  return Pointee(AllOf(
      Field(&TargetDevice::cache_guid, guid), Field(&TargetDevice::name, name),
      Field(&TargetDevice::form_factor, form_factor),
      Field(&TargetDevice::last_active_time_display, Not(IsEmpty()))));
}

class MockPage : public Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              OnSendTabToSelfStateChanged,
              (SendTabToSelfStatePtr state),
              (override));

 private:
  mojo::Receiver<Page> receiver_{this};
};

class TabsFromOtherDevicesPageHandlerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  TabsFromOtherDevicesPageHandlerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    ON_CALL(browser_window_interface_, RegisterBrowserDidClose(_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback callback) {
              return browser_close_callbacks_.Add(std::move(callback));
            });
    ON_CALL(browser_window_interface_, GetActiveTabInterface())
        .WillByDefault([this]() { return active_tab_; });

    SetActiveWebContents(web_contents());
    NavigateAndCommit(GURL(kExampleUrl));
    web_contents()->UpdateTitleForEntry(
        web_contents()->GetController().GetLastCommittedEntry(),
        u"Example Article");

    GetSttsModel()->SetTargetDeviceInfoSortedList({
        MakeTargetDevice(kPhoneName, kPhoneGuid, DeviceInfo::FormFactor::kPhone,
                         base::Time::Now() - base::Minutes(2)),
        MakeTargetDevice(kTabletName, kTabletGuid,
                         DeviceInfo::FormFactor::kTablet,
                         base::Time::Now() - base::Minutes(24)),
        MakeTargetDevice(kDesktopName, kDesktopGuid,
                         DeviceInfo::FormFactor::kDesktop,
                         base::Time::Now() - base::Hours(1)),
        MakeTargetDevice(kWatchName, kWatchGuid,
                         DeviceInfo::FormFactor::kWearable,
                         base::Time::Now() - base::Days(2)),
    });

    host_web_contents_ = CreateTestWebContents();
    webui::SetBrowserWindowInterface(host_web_contents_.get(),
                                     &browser_window_interface_);
    handler_ = std::make_unique<TabsFromOtherDevicesPageHandler>(
        handler_remote_.BindNewPipeAndPassReceiver(),
        mock_page_.BindAndGetRemote(), profile(), host_web_contents_.get());
  }

  void TearDown() override {
    handler_.reset();
    handler_remote_.reset();
    if (host_web_contents_) {
      webui::SetBrowserWindowInterface(host_web_contents_.get(), nullptr);
    }
    host_web_contents_.reset();
    extra_web_contents_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {
        TestingProfile::TestingFactory{
            SendTabToSelfSyncServiceFactory::GetInstance(),
            base::BindRepeating(
                [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                  return std::make_unique<StubSendTabToSelfSyncService>();
                })},
    };
  }

  StubSendTabToSelfSyncService* GetSttsService() {
    return static_cast<StubSendTabToSelfSyncService*>(
        SendTabToSelfSyncServiceFactory::GetForProfile(profile()));
  }

  FakeSendTabToSelfModel* GetSttsModel() {
    return GetSttsService()->GetFakeSendTabToSelfModel();
  }

  void SetActiveWebContents(content::WebContents* contents) {
    if (contents) {
      ON_CALL(mock_tab_, GetContents()).WillByDefault(Return(contents));
      active_tab_ = &mock_tab_;
    } else {
      active_tab_ = nullptr;
    }
  }

  void NotifyBrowserClosed() {
    browser_close_callbacks_.Notify(&browser_window_interface_);
  }

  SendTabToSelfStatePtr FetchState() {
    TestFuture<SendTabToSelfStatePtr> future;
    handler_remote_->GetSendTabToSelfState(future.GetCallback());
    return future.Take();
  }

 protected:
  NiceMock<MockBrowserWindowInterface> browser_window_interface_;
  tabs::MockTabInterface mock_tab_;
  raw_ptr<tabs::TabInterface> active_tab_ = nullptr;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)>
      browser_close_callbacks_;

  NiceMock<MockPage> mock_page_;
  mojo::Remote<PageHandler> handler_remote_;
  std::unique_ptr<TabsFromOtherDevicesPageHandler> handler_;
  std::unique_ptr<content::WebContents> extra_web_contents_;
  std::unique_ptr<content::WebContents> host_web_contents_;
};

// Verifies that `GetSendTabToSelfState()` returns the active tab metadata,
// `can_send = true`, and sorted target devices with mapped form factors and
// localized recency labels.
TEST_F(TabsFromOtherDevicesPageHandlerTest,
       GetSendTabToSelfStateReturnsActiveTabAndTargetDevices) {
  SendTabToSelfStatePtr state = FetchState();
  ASSERT_TRUE(state->active_tab);
  EXPECT_EQ(state->active_tab->title, "Example Article");
  EXPECT_EQ(state->active_tab->url, GURL(kExampleUrl));
  EXPECT_TRUE(state->active_tab->can_send);

  EXPECT_THAT(state->target_devices,
              ElementsAre(MatchesTargetDevice(kPhoneGuid, kPhoneName,
                                              DeviceFormFactor::kPhone),
                          MatchesTargetDevice(kTabletGuid, kTabletName,
                                              DeviceFormFactor::kTablet),
                          MatchesTargetDevice(kDesktopGuid, kDesktopName,
                                              DeviceFormFactor::kDesktop),
                          MatchesTargetDevice(kWatchGuid, kWatchName,
                                              DeviceFormFactor::kUnknown)));
}

// Verifies that non-HTTP(S) active tab URLs (such as `about:blank`) keep the
// target devices populated while setting `can_send` to false.
TEST_F(TabsFromOtherDevicesPageHandlerTest,
       NonSendableUrlSetsCanSendFalseWhileKeepingTargetDevices) {
  NavigateAndCommit(GURL("about:blank"));

  SendTabToSelfStatePtr state = FetchState();
  ASSERT_TRUE(state->active_tab);
  EXPECT_EQ(state->active_tab->url, GURL("about:blank"));
  EXPECT_FALSE(state->active_tab->can_send);
  EXPECT_THAT(state->target_devices, Not(IsEmpty()));
}

// Verifies that non-`kOfferFeature` display reasons, an unready STTS model,
// and an empty target device list yield empty target devices and
// `can_send = false`.
TEST_F(TabsFromOtherDevicesPageHandlerTest,
       UnavailableOrUnreadySttsYieldsEmptyDevicesAndCanSendFalse) {
  constexpr std::array<std::optional<EntryPointDisplayReason>, 4> kReasons = {
      std::nullopt,
      EntryPointDisplayReason::kOfferSignIn,
      EntryPointDisplayReason::kOfferReauth,
      EntryPointDisplayReason::kInformNoTargetDevice,
  };
  for (std::optional<EntryPointDisplayReason> reason : kReasons) {
    GetSttsService()->SetEntryPointDisplayReason(reason);
    SendTabToSelfStatePtr state = FetchState();
    ASSERT_TRUE(state->active_tab);
    EXPECT_FALSE(state->active_tab->can_send);
    EXPECT_THAT(state->target_devices, IsEmpty());
  }

  GetSttsService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);
  GetSttsModel()->SetIsReady(false);
  SendTabToSelfStatePtr unready_state = FetchState();
  ASSERT_TRUE(unready_state->active_tab);
  EXPECT_FALSE(unready_state->active_tab->can_send);
  EXPECT_THAT(unready_state->target_devices, IsEmpty());

  // Empty target device list while display reason is still `kOfferFeature`
  // (e.g. device expiration race) keeps `can_send` false and devices empty.
  GetSttsModel()->SetIsReady(true);
  GetSttsModel()->SetTargetDeviceInfoSortedList({});
  SendTabToSelfStatePtr expired_state = FetchState();
  ASSERT_TRUE(expired_state->active_tab);
  EXPECT_FALSE(expired_state->active_tab->can_send);
  EXPECT_THAT(expired_state->target_devices, IsEmpty());
}

// Verifies that detached or closing browsers, browser close notifications,
// embedding browser reparenting, and cross-profile active tabs are handled
// safely.
TEST_F(TabsFromOtherDevicesPageHandlerTest,
       HandlesDetachedClosingReparentedBrowserAndCrossProfileTab) {
  // Detached host WebContents (no embedding browser) returns null `active_tab`
  // with populated devices.
  std::unique_ptr<content::WebContents> detached_host = CreateTestWebContents();
  NiceMock<MockPage> detached_page;
  mojo::Remote<PageHandler> detached_remote;
  TabsFromOtherDevicesPageHandler detached_handler(
      detached_remote.BindNewPipeAndPassReceiver(),
      detached_page.BindAndGetRemote(), profile(), detached_host.get());
  TestFuture<SendTabToSelfStatePtr> detached_future;
  detached_remote->GetSendTabToSelfState(detached_future.GetCallback());
  SendTabToSelfStatePtr detached_state = detached_future.Take();
  EXPECT_FALSE(detached_state->active_tab);
  EXPECT_THAT(detached_state->target_devices, Not(IsEmpty()));

  // Closing (`IsDeleteScheduled()`) browser returns null `active_tab`.
  NiceMock<MockBrowserWindowInterface> closing_browser;
  ON_CALL(closing_browser, IsDeleteScheduled()).WillByDefault(Return(true));
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> closing_cbs;
  ON_CALL(closing_browser, RegisterBrowserDidClose(_))
      .WillByDefault([&](BrowserWindowInterface::BrowserDidCloseCallback cb) {
        return closing_cbs.Add(std::move(cb));
      });
  webui::SetBrowserWindowInterface(detached_host.get(), &closing_browser);
  TestFuture<SendTabToSelfStatePtr> closing_future;
  detached_remote->GetSendTabToSelfState(closing_future.GetCallback());
  EXPECT_FALSE(closing_future.Take()->active_tab);
  webui::SetBrowserWindowInterface(detached_host.get(), nullptr);

  // Closing the tracked browser pushes null `active_tab` via
  // `EmbeddingBrowserTracker` while retaining target devices.
  ASSERT_TRUE(FetchState()->active_tab);
  TestFuture<SendTabToSelfStatePtr> close_future;
  EXPECT_CALL(mock_page_, OnSendTabToSelfStateChanged(_))
      .WillOnce([&](SendTabToSelfStatePtr state) {
        close_future.SetValue(std::move(state));
      });
  NotifyBrowserClosed();
  SendTabToSelfStatePtr after_close = close_future.Take();
  EXPECT_FALSE(after_close->active_tab);
  EXPECT_THAT(after_close->target_devices, Not(IsEmpty()));

  // Embedding browser reparenting pushes updated active tab state from
  // `kExampleUrl` to `kSecondUrl`, then null when detached.
  constexpr char kSecondUrl[] = "https://chromium.org/docs";
  extra_web_contents_ = CreateTestWebContents();
  content::WebContentsTester::For(extra_web_contents_.get())
      ->NavigateAndCommit(GURL(kSecondUrl));

  NiceMock<MockBrowserWindowInterface> second_browser;
  tabs::MockTabInterface second_tab;
  ON_CALL(second_tab, GetContents())
      .WillByDefault(Return(extra_web_contents_.get()));
  ON_CALL(second_browser, GetActiveTabInterface())
      .WillByDefault(Return(&second_tab));
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> second_close_cbs;
  ON_CALL(second_browser, RegisterBrowserDidClose(_))
      .WillByDefault([&](BrowserWindowInterface::BrowserDidCloseCallback cb) {
        return second_close_cbs.Add(std::move(cb));
      });

  webui::SetBrowserWindowInterface(detached_host.get(),
                                   &browser_window_interface_);
  TestFuture<SendTabToSelfStatePtr> initial_reparent_future;
  detached_remote->GetSendTabToSelfState(initial_reparent_future.GetCallback());
  SendTabToSelfStatePtr initial_reparent_state = initial_reparent_future.Take();
  ASSERT_TRUE(initial_reparent_state->active_tab);
  EXPECT_EQ(initial_reparent_state->active_tab->url, GURL(kExampleUrl));
  detached_page.FlushForTesting();

  TestFuture<SendTabToSelfStatePtr> reparent_push_future;
  EXPECT_CALL(detached_page, OnSendTabToSelfStateChanged(_))
      .WillOnce([&](SendTabToSelfStatePtr state) {
        reparent_push_future.SetValue(std::move(state));
      });
  webui::SetBrowserWindowInterface(detached_host.get(), &second_browser);
  SendTabToSelfStatePtr reparented_state = reparent_push_future.Take();
  ASSERT_TRUE(reparented_state->active_tab);
  EXPECT_EQ(reparented_state->active_tab->url, GURL(kSecondUrl));

  TestFuture<SendTabToSelfStatePtr> detach_push_future;
  EXPECT_CALL(detached_page, OnSendTabToSelfStateChanged(_))
      .WillOnce([&](SendTabToSelfStatePtr state) {
        detach_push_future.SetValue(std::move(state));
      });
  // Clear the embedding browser reference before stack-local `second_browser`
  // is destroyed so `detached_host` does not retain a dangling pointer.
  webui::SetBrowserWindowInterface(detached_host.get(), nullptr);
  EXPECT_FALSE(detach_push_future.Take()->active_tab);

  // An active tab belonging to a different `BrowserContext` (OTR profile) must
  // not expose its title or URL in `active_tab`.
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> otr_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  content::WebContentsTester::For(otr_contents.get())
      ->NavigateAndCommit(GURL("https://example.org/private"));
  otr_contents->UpdateTitleForEntry(
      otr_contents->GetController().GetLastCommittedEntry(), u"Private Tab");
  SetActiveWebContents(otr_contents.get());
  webui::SetBrowserWindowInterface(host_web_contents_.get(),
                                   &browser_window_interface_);
  SendTabToSelfStatePtr cross_profile_state = FetchState();
  EXPECT_FALSE(cross_profile_state->active_tab);
  EXPECT_THAT(cross_profile_state->target_devices, Not(IsEmpty()));
  SetActiveWebContents(nullptr);
}

// Verifies that `NotifyStateChanged()` deduplicates unchanged state snapshots
// after `GetSendTabToSelfState()` primes the cache.
TEST_F(TabsFromOtherDevicesPageHandlerTest,
       BrowserCloseDeduplicatesUnchangedState) {
  SetActiveWebContents(nullptr);
  // Prime the cached snapshot with null `active_tab`.
  ASSERT_FALSE(FetchState()->active_tab);

  // Closing the browser produces the same snapshot and pushes no duplicate.
  EXPECT_CALL(mock_page_, OnSendTabToSelfStateChanged(_)).Times(0);
  NotifyBrowserClosed();
  mock_page_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&mock_page_);
}

}  // namespace
