// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <tuple>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_bubble_delegate_view.h"
#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_bubble_controller.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync_device_info/remote_device_info.h"
#include "content/public/test/browser_test.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/layout/animating_layout_manager_test_util.h"
#include "ui/views/view_class_properties.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/signin/public/base/signin_switches.h"
#endif

namespace send_tab_to_self {

class SendTabToSelfBubbleTest;

namespace {

using FormFactor = syncer::DeviceInfo::FormFactor;
using OsType = syncer::DeviceInfo::OsType;
// Test suite for dialog tests that do not have Skia Gold baselines enabled via
// `*SendTabToSelfBubbleTest.*` in `pixel_tests.filter`.
using SendTabToSelfBubbleDialogTest = SendTabToSelfBubbleTest;
using syncer::RemoteDeviceInfo;
using ::testing::Bool;
using ::testing::Combine;
using ::testing::Values;
using ::testing::WithParamInterface;

class StubSendTabToSelfBubbleController : public SendTabToSelfBubbleController {
 public:
  explicit StubSendTabToSelfBubbleController(content::WebContents* web_contents)
      : SendTabToSelfBubbleController(web_contents) {}
  ~StubSendTabToSelfBubbleController() override = default;

  std::optional<send_tab_to_self::EntryPointDisplayReason>
  GetEntryPointDisplayReason() override {
    return reason_;
  }

  void SetEntryPointDisplayReason(
      std::optional<send_tab_to_self::EntryPointDisplayReason> reason) {
    reason_ = reason;
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(
            Profile::FromBrowserContext(GetWebContents().GetBrowserContext()));
    if (reason_ ==
        send_tab_to_self::EntryPointDisplayReason::kInformNoTargetDevice) {
      if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
        AccountInfo account_info = signin::MakePrimaryAccountAvailable(
            identity_manager, "user@host.com", signin::ConsentLevel::kSignin);
        signin::SimulateAccountImageFetch(
            identity_manager, account_info.GetAccountId(),
            "https://avatar.com/avatar.png",
            gfx::Image(gfx::test::CreateImageSkia(96, 96)));
      }
    } else if (reason_ ==
               send_tab_to_self::EntryPointDisplayReason::kOfferReauth) {
      if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
        signin::MakePrimaryAccountAvailable(identity_manager, "user@host.com",
                                            signin::ConsentLevel::kSignin);
      }
      signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);
    }
  }

  std::vector<RemoteDeviceInfo> GetValidDevices() override {
    const auto now = base::Time::Now();
    return {{"Device_1", "device_guid_1", FormFactor::kDesktop, OsType::kLinux,
             now - base::Days(0), /*has_high_precision_timestamp=*/false},
            {"Device_2", "device_guid_2", FormFactor::kPhone, OsType::kAndroid,
             now - base::Days(0), /*has_high_precision_timestamp=*/false},
            {"Device_3", "device_guid_3", FormFactor::kDesktop, OsType::kLinux,
             now - base::Days(1), /*has_high_precision_timestamp=*/false},
            {"Device_4", "device_guid_4", FormFactor::kPhone, OsType::kAndroid,
             now - base::Days(1), /*has_high_precision_timestamp=*/false},
            {"Device_5", "device_guid_5", FormFactor::kDesktop, OsType::kLinux,
             now - base::Days(5), /*has_high_precision_timestamp=*/false},
            {"Device_6", "device_guid_6", FormFactor::kPhone, OsType::kAndroid,
             now - base::Days(5), /*has_high_precision_timestamp=*/false}};
  }

 private:
  std::optional<send_tab_to_self::EntryPointDisplayReason> reason_ =
      send_tab_to_self::EntryPointDisplayReason::kOfferFeature;
};

}  // namespace

class SendTabToSelfBubbleTest : public DialogBrowserTest {
 public:
  SendTabToSelfBubbleTest() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    feature_list_.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
#endif
  }

  SendTabToSelfBubbleTest(const SendTabToSelfBubbleTest&) = delete;
  SendTabToSelfBubbleTest& operator=(const SendTabToSelfBubbleTest&) = delete;

  void SetUpInProcessBrowserTestFixture() override {
    DialogBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &SendTabToSelfBubbleTest::OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<StubSendTabToSelfSyncService>();
        }));
  }

  void SetUpOnMainThread() override {
    DialogBrowserTest::SetUpOnMainThread();

    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    std::unique_ptr<StubSendTabToSelfBubbleController> controller =
        std::make_unique<StubSendTabToSelfBubbleController>(web_contents);
    controller_ = controller.get();
    web_contents->SetUserData(StubSendTabToSelfBubbleController::UserDataKey(),
                              std::move(controller));
  }

  void TearDownOnMainThread() override {
    controller_ = nullptr;
    DialogBrowserTest::TearDownOnMainThread();
  }

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    if (name == "ShowDeviceList") {
      controller_->SetEntryPointDisplayReason(
          send_tab_to_self::EntryPointDisplayReason::kOfferFeature);
    } else if (name == "ShowSigninPromo") {
      controller_->SetEntryPointDisplayReason(
          send_tab_to_self::EntryPointDisplayReason::kOfferSignIn);
    } else if (name == "ShowVerifyPromo") {
      controller_->SetEntryPointDisplayReason(
          send_tab_to_self::EntryPointDisplayReason::kOfferReauth);
    } else {
      CHECK_EQ(name, "ShowNoTargetDevicePromo");
      controller_->SetEntryPointDisplayReason(
          send_tab_to_self::EntryPointDisplayReason::kInformNoTargetDevice);
    }
    ShowToolbarBubble();
  }

  void ShowToolbarBubble() {
    controller_->ShowBubble(ShareEntryPoint::kToolbarIcon);
    if (!controller_->IsBubbleShown()) {
      PinnedActionTestAccessor::WaitForAnimation(browser());
    }
    if (!controller_->IsBubbleShown()) {
      ASSERT_TRUE(
          base::test::RunUntil([&]() { return controller_->IsBubbleShown(); }));
    }
  }

 protected:
  raw_ptr<StubSendTabToSelfBubbleController> controller_ = nullptr;
  base::CallbackListSubscription create_services_subscription_;

 private:
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  base::test::ScopedFeatureList feature_list_;
#endif
};

// Verifies that the no-target-device promo bubble renders and matches the
// baseline screenshot.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleTest,
                       InvokeUi_ShowNoTargetDevicePromo) {
  // Last updated in crrev.com/c/3832669.
  set_baseline("3832669");
  ShowAndVerifyUi();
}

// Verifies that the device picker bubble opens and closes cleanly.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleDialogTest, InvokeUi_ShowDeviceList) {
  ShowAndVerifyUi();
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Verifies that the sign-in promo bubble opens and closes cleanly.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleDialogTest,
                       InvokeUi_ShowSigninPromo) {
  ShowAndVerifyUi();
}

// Verifies that the reauth promo bubble opens and closes cleanly.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleDialogTest,
                       InvokeUi_ShowVerifyPromo) {
  ShowAndVerifyUi();
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class SendTabToSelfBubbleParameterizedTest
    : public SendTabToSelfBubbleTest,
      public WithParamInterface<std::tuple<EntryPointDisplayReason, bool>> {
 public:
  SendTabToSelfBubbleParameterizedTest() {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (AnchorPromosToAvatarPill()) {
      enabled_features.push_back(kSendTabToSelfAnchorPromosToProfilePill);
    } else {
      disabled_features.push_back(kSendTabToSelfAnchorPromosToProfilePill);
    }
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    // Disable the cross-device QR code promo so `kInformNoTargetDevice`
    // deterministically exercises `SendTabToSelfNoTargetDeviceBubbleView`.
    disabled_features.push_back(
        switches::kCrossDeviceSigninFromDesktopFollowup);
#endif
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    SendTabToSelfBubbleTest::SetUpOnMainThread();
    controller_->SetEntryPointDisplayReason(DisplayReason());
  }

  EntryPointDisplayReason DisplayReason() const {
    return std::get<0>(GetParam());
  }

  bool AnchorPromosToAvatarPill() const { return std::get<1>(GetParam()); }

  bool ShouldAnchorToAvatarPill() const {
    return AnchorPromosToAvatarPill() &&
           DisplayReason() != EntryPointDisplayReason::kOfferFeature;
  }

  views::BubbleAnchor ExpectedAvatarPillAnchor() const {
    if (AvatarToolbarButtonInterface::CanShowForProfile(
            browser()->GetProfile())) {
      return views::BubbleAnchor(BrowserElements::From(browser())->GetElement(
          kToolbarAvatarButtonElementId));
    }
    return views::BubbleAnchor(
        BrowserView::GetBrowserViewForBrowser(browser()));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    SendTabToSelfBubbleParameterizedTest,
    Combine(Values(EntryPointDisplayReason::kOfferFeature,
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
                   EntryPointDisplayReason::kOfferSignIn,
                   EntryPointDisplayReason::kOfferReauth,
#endif
                   EntryPointDisplayReason::kInformNoTargetDevice),
            Bool()));

// Verifies that clicking the pinned Send Tab to Self toolbar button opens the
// bubble anchored to the expected target (avatar pill/fallback for promos when
// enabled, or the toolbar button otherwise) and ignores clicks while open.
IN_PROC_BROWSER_TEST_P(SendTabToSelfBubbleParameterizedTest,
                       BubbleTriggersCorrectlyWhenPinned) {
  // Pin send tab to self to the toolbar.
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  actions::ActionItem* browser_action_item =
      BrowserActions::From(browser())->root_action_item();
  auto* action_item = actions::ActionManager::Get().FindAction(
      kActionSendTabToSelf, browser_action_item);
  action_item->SetEnabled(true);
  action_item->SetVisible(true);
  PinnedToolbarActions* container =
      browser_view->toolbar_button_provider()->GetPinnedToolbarActions();
  container->UpdateActionState(kActionSendTabToSelf, true);
  PinnedActionTestAccessor::WaitForAnimation(browser());

  // Find the send tab to self button.
  PinnedActionTestAccessor accessor(browser(), kActionSendTabToSelf);
  EXPECT_TRUE(accessor.GetVisible());
  EXPECT_TRUE(accessor.GetEnabled());
  ASSERT_TRUE(accessor.GetElement());
  EXPECT_EQ(accessor.GetElement()->identifier(),
            kPinnedToolbarActionSendTabToSelfElementId);

  // Clicking the button triggers the bubble and confirm it is shown.
  EXPECT_EQ(action_item->GetInvokeCount(), 0);
  accessor.Click();
  if (!controller_->IsBubbleShown()) {
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return controller_->IsBubbleShown(); }));
  }
  ASSERT_TRUE(controller_->IsBubbleShown());
  LocationBarBubbleDelegateView* bubble_delegate =
      controller_->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_delegate);
  bubble_delegate->set_close_on_deactivate(false);
  if (ShouldAnchorToAvatarPill()) {
    EXPECT_TRUE(bubble_delegate->IsSameAnchor(ExpectedAvatarPillAnchor()));
    if (!AvatarToolbarButtonInterface::CanShowForProfile(
            browser()->GetProfile())) {
      EXPECT_EQ(bubble_delegate->arrow(), views::BubbleBorder::FLOAT);
    }
  } else {
    EXPECT_TRUE(bubble_delegate->IsSameAnchor(accessor.GetBubbleAnchor()));
  }
  EXPECT_TRUE(action_item->GetIsShowingBubble());
  EXPECT_EQ(action_item->GetInvokeCount(), 1);

  // Clicking the button while the bubble is shown skips executing the action
  // rather than re-triggering the bubble.
  accessor.Click();
  EXPECT_EQ(action_item->GetInvokeCount(), 1);
  EXPECT_TRUE(controller_->IsBubbleShown());
}

// Verifies that triggering the bubble when the Send Tab to Self action is
// unpinned anchors promos to the avatar pill (or floats in `BrowserView` when
// no avatar button is shown, such as on ChromeOS) without popping out the
// action button, while toolbar-anchored bubbles pop out and clean up on close.
IN_PROC_BROWSER_TEST_P(SendTabToSelfBubbleParameterizedTest,
                       BubbleTriggersCorrectlyWhenNotPinned) {
  PinnedActionTestAccessor accessor(browser(), kActionSendTabToSelf);

  // Ensure it is not pinned or popped out.
  ASSERT_FALSE(accessor.IsPinnedOrPoppedOut());

  // Trigger the bubble.
  ShowToolbarBubble();
  EXPECT_TRUE(controller_->IsBubbleShown());

  LocationBarBubbleDelegateView* bubble_delegate =
      controller_->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_delegate);
  if (ShouldAnchorToAvatarPill()) {
    EXPECT_FALSE(accessor.IsPoppedOut());
    EXPECT_FALSE(accessor.GetVisible());
    EXPECT_TRUE(bubble_delegate->IsSameAnchor(ExpectedAvatarPillAnchor()));
    if (!AvatarToolbarButtonInterface::CanShowForProfile(
            browser()->GetProfile())) {
      EXPECT_EQ(bubble_delegate->arrow(), views::BubbleBorder::FLOAT);
    }
  } else {
    // Confirm it is now popped out and anchored to the button.
    EXPECT_TRUE(accessor.IsPoppedOut());
    EXPECT_TRUE(accessor.GetVisible());
    EXPECT_FALSE(accessor.GetBubbleAnchor().IsNull());
    EXPECT_TRUE(bubble_delegate->IsSameAnchor(accessor.GetBubbleAnchor()));
  }

  // Close the bubble.
  bubble_delegate->GetWidget()->CloseNow();
  EXPECT_FALSE(controller_->IsBubbleShown());

  // Confirm it is no longer popped out.
  EXPECT_FALSE(accessor.IsPoppedOut());
}

// Verifies that calling `ShowBubble` while a bubble is already open returns
// early without recreating the bubble view.
IN_PROC_BROWSER_TEST_P(SendTabToSelfBubbleParameterizedTest,
                       ShowBubbleMultipleTimes) {
  // Call ShowBubble multiple times. The early return prevents re-creation.
  ShowToolbarBubble();
  LocationBarBubbleDelegateView* first_view =
      controller_->send_tab_to_self_bubble_view();
  EXPECT_TRUE(first_view);

  controller_->ShowBubble(ShareEntryPoint::kToolbarIcon);
  EXPECT_EQ(first_view, controller_->send_tab_to_self_bubble_view());
}

}  // namespace send_tab_to_self
