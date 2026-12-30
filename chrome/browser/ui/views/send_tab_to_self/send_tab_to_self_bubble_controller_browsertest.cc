// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_bubble_controller.h"

#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_page_handler.h"
#include "chrome/browser/signin/chrome_signin_pref_names.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toasts/toast_view.h"
#include "chrome/browser/ui/toolbar_controller_util.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/location_bar_bubble_delegate_view.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/page_context.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/send_tab_to_self/send_tab_to_self_model_observer.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/test/widget_test_api.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/ui/signin/promos/bubble_signin_promo_signin_button_view.h"
#include "chrome/browser/ui/signin/promos/bubble_signin_promo_view.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/consent_level.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/view_utils.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "components/signin/public/base/signin_switches.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "ui/views/widget/any_widget_observer.h"
#endif

namespace send_tab_to_self {

namespace {

using FormFactor = syncer::DeviceInfo::FormFactor;
using OsType = syncer::DeviceInfo::OsType;
using syncer::RemoteDeviceInfo;

using testing::AnyOf;
using testing::HasSubstr;
using testing::TestParamInfo;
using testing::Values;
using testing::WithParamInterface;

constexpr char kTargetDeviceId[] = "device_1";
constexpr char kTargetDeviceName[] = "device_name_1";
constexpr char16_t kTargetDeviceNameUtf16[] = u"device_name_1";

constexpr char kSecondDeviceId[] = "device_0";
constexpr char kSecondDeviceName[] = "device_name_0";

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Waits until a sign-in promo button receives its pressed callback, which is
// attached after a short delay to prevent accidental double clicks. Must be
// created before the promo is shown.
class SignInPromoButtonReadyWaiter {
 public:
  SignInPromoButtonReadyWaiter()
      : subscription_(
            ui::ElementTracker::GetElementTracker()
                ->AddCustomEventInAnyContextCallback(
                    kBubbleSignInPromoSignInButtonHasCallback,
                    base::BindRepeating(&SignInPromoButtonReadyWaiter::OnReady,
                                        base::Unretained(this)))) {}

  bool is_ready() const { return is_ready_; }

  [[nodiscard]] bool Wait() {
    return base::test::RunUntil([&]() { return is_ready_; });
  }

 private:
  void OnReady(ui::TrackedElement* element) { is_ready_ = true; }

  bool is_ready_ = false;
  base::CallbackListSubscription subscription_;
};

// Simulates a mouse click on `button`.
void ClickButton(views::Button* button) {
  views::test::ButtonTestApi(button).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON));
}

// Waits until the primary sign-in button in `promo_bubble` is clickable, then
// clicks it and waits until the promo widget is destroyed.
void ClickSignInPromoButtonAndWaitForClose(
    LocationBarBubbleDelegateView* promo_bubble,
    SignInPromoButtonReadyWaiter& button_ready_waiter) {
  ASSERT_TRUE(promo_bubble);
  views::Widget* promo_widget = promo_bubble->GetWidget();
  ASSERT_TRUE(promo_widget);
  views::Button* sign_in_button =
      views::Button::AsButton(promo_bubble->GetInitiallyFocusedView());
  ASSERT_TRUE(sign_in_button);
  ASSERT_TRUE(button_ready_waiter.Wait());
  views::test::WidgetDestroyedWaiter promo_destroyed_waiter(promo_widget);
  ClickButton(sign_in_button);
  promo_destroyed_waiter.Wait();
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

const char* DisplayReasonToString(EntryPointDisplayReason reason) {
  switch (reason) {
    case EntryPointDisplayReason::kOfferFeature:
      return "OfferFeature";
    case EntryPointDisplayReason::kOfferSignIn:
      return "OfferSignIn";
    case EntryPointDisplayReason::kOfferReauth:
      return "OfferReauth";
    case EntryPointDisplayReason::kInformNoTargetDevice:
      return "InformNoTargetDevice";
  }
  NOTREACHED();
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Returns the sign-in button inside a `BubbleSignInPromoDialogView`.
views::LabelButton* GetSignInPromoButton(
    LocationBarBubbleDelegateView* bubble_view) {
  if (!bubble_view || bubble_view->children().size() != 1u) {
    return nullptr;
  }
  auto* promo_view =
      views::AsViewClass<BubbleSignInPromoView>(bubble_view->children()[0]);
  if (!promo_view) {
    return nullptr;
  }
  return views::AsViewClass<views::LabelButton>(promo_view->GetSignInButton());
}

// Recursively searches `view` for a `views::Label` with the given `text`.
views::Label* FindLabelWithText(views::View* view, const std::u16string& text) {
  auto* label = views::AsViewClass<views::Label>(view);
  if (label && label->GetText() == text) {
    return label;
  }
  for (views::View* child : view->children()) {
    if (views::Label* result = FindLabelWithText(child, text)) {
      return result;
    }
  }
  return nullptr;
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

SendTabToSelfDeviceCount ExpectedPromoDeviceCount(
    EntryPointDisplayReason reason) {
  switch (reason) {
    case EntryPointDisplayReason::kOfferSignIn:
      return SendTabToSelfDeviceCount::kNoTargetDevicesBecauseSignedOut;
    case EntryPointDisplayReason::kOfferReauth:
      return SendTabToSelfDeviceCount::kNoTargetDevicesBecauseSigninPending;
    case EntryPointDisplayReason::kInformNoTargetDevice:
      return SendTabToSelfDeviceCount::kZeroDevices;
    case EntryPointDisplayReason::kOfferFeature:
      NOTREACHED();
  }
  NOTREACHED();
}

class TestSendTabToSelfModelObserver : public SendTabToSelfModelObserver {
 public:
  explicit TestSendTabToSelfModelObserver(SendTabToSelfModel* model) {
    observation_.Observe(model);
  }
  ~TestSendTabToSelfModelObserver() override = default;

  void OnEntryAddedLocally(const SendTabToSelfEntry* entry) override {
    future_.SetValue(*entry);
  }

  SendTabToSelfEntry WaitForNextEntry() { return future_.Take(); }

 private:
  base::test::TestFuture<SendTabToSelfEntry> future_;
  base::ScopedObservation<SendTabToSelfModel, SendTabToSelfModelObserver>
      observation_{this};
};

class SendTabToSelfBubbleControllerBrowserTest : public SigninBrowserTestBase {
 public:
  SendTabToSelfBubbleControllerBrowserTest() = default;

  void SetUpInProcessBrowserTestFixture() override {
    SigninBrowserTestBase::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&SendTabToSelfBubbleControllerBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<StubSendTabToSelfSyncService>();
        }));
  }

  void SetUpOnMainThread() override {
    SigninBrowserTestBase::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void ExpectToastShown(ToastId expected_id,
                        int message_id,
                        const std::u16string& replacement = u"",
                        const gfx::VectorIcon* expected_icon = nullptr) {
    ToastController* toast_controller = ToastController::From(browser());

    EXPECT_EQ(toast_controller->GetCurrentToastId(), expected_id);
    toasts::ToastView* toast_view = toast_controller->GetToastViewForTesting();
    ASSERT_TRUE(toast_view);

    std::u16string expected_text =
        replacement.empty()
            ? l10n_util::GetStringUTF16(message_id)
            : l10n_util::GetStringFUTF16(message_id, replacement);

    EXPECT_EQ(toast_view->label_for_testing()->GetText(), expected_text);

    if (expected_icon) {
      views::ImageView* icon_view = toast_view->icon_view_for_testing();
      ASSERT_TRUE(icon_view);
      ui::ImageModel image_model = icon_view->GetImageModel();
      ASSERT_TRUE(image_model.IsVectorIcon());
      // Comparing pointers is intended here as VectorIcons are global constants
      // and pointer equality guarantees they are the same icon.
      EXPECT_EQ(image_model.GetVectorIcon().vector_icon(), expected_icon);
    }
  }

  content::WebContents* GetActiveWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  SendTabToSelfBubbleController* NavigateToUrlAndGetController(
      const GURL& url) {
    content::WebContents* web_contents = GetActiveWebContents();
    EXPECT_TRUE(content::NavigateToURL(web_contents, url));
    return SendTabToSelfBubbleController::GetOrCreateForWebContents(
        web_contents);
  }

  StubSendTabToSelfSyncService* GetStubSyncService() {
    return static_cast<StubSendTabToSelfSyncService*>(
        SendTabToSelfSyncServiceFactory::GetForProfile(
            browser()->GetProfile()));
  }

  void WaitForBubbleShown(SendTabToSelfBubbleController* controller) {
    if (!controller->IsBubbleShown()) {
      ASSERT_TRUE(
          base::test::RunUntil([&]() { return controller->IsBubbleShown(); }));
    }
  }

  void ShowToolbarBubble(SendTabToSelfBubbleController* controller) {
    controller->ShowBubble(ShareEntryPoint::kToolbarIcon);
    if (!controller->IsBubbleShown()) {
      PinnedActionTestAccessor::WaitForAnimation(browser());
    }
    ASSERT_NO_FATAL_FAILURE(WaitForBubbleShown(controller));
  }

 protected:
  GURL empty_url() const {
    return embedded_test_server()->GetURL("/empty.html");
  }

  GURL title1_url() const {
    return embedded_test_server()->GetURL("/title1.html");
  }

  actions::ActionItem* GetSendTabToSelfActionItem() {
    return actions::ActionManager::Get().FindAction(
        kActionSendTabToSelf,
        BrowserActions::From(browser())->root_action_item());
  }

  views::BubbleAnchor ExpectedAvatarPillAnchor() {
    if (AvatarToolbarButtonInterface::CanShowForProfile(
            browser()->GetProfile())) {
      return views::BubbleAnchor(BrowserElements::From(browser())->GetElement(
          kToolbarAvatarButtonElementId));
    }
    return views::BubbleAnchor(
        BrowserView::GetBrowserViewForBrowser(browser()));
  }

  // Navigates the active tab to `empty_url()`, then opens a new foreground tab
  // so that the first tab is hidden, and returns the first tab's contents.
  content::WebContents* NavigateAndMoveTabToBackground() {
    content::WebContents* background_contents = GetActiveWebContents();
    EXPECT_TRUE(content::NavigateToURL(background_contents, empty_url()));
    chrome::AddTabAt(browser(), title1_url(), /*index=*/-1,
                     /*foreground=*/true);
    EXPECT_NE(GetActiveWebContents(), background_contents);
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return background_contents->GetVisibility() ==
             content::Visibility::HIDDEN;
    }));
    return background_contents;
  }

  // Invokes Send Tab to Self from the tab context menu of the tab at
  // `tab_index`, mirroring a right-click on a tab that does not select it.
  void ExecuteSendTabToSelfFromTabContextMenu(int tab_index) {
    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    tabs::TabInterface* tab = tab_strip_model->GetTabAtIndex(tab_index);
    ASSERT_TRUE(tab_strip_model->IsContextMenuCommandEnabled(
        tab, TabStripModel::CommandSendTabToSelf));
    tab_strip_model->ExecuteContextMenuCommand(
        tab, TabStripModel::CommandSendTabToSelf);
  }

  // Shows the Send Tab to Self bubble for the display reason configured on the
  // stub sync service, then closes it with `reason` and waits until the bubble
  // widget is destroyed.
  void ShowPromoAndCloseWithReason(views::Widget::ClosedReason reason) {
    SendTabToSelfBubbleController* controller =
        NavigateToUrlAndGetController(empty_url());
    ASSERT_TRUE(controller);
    ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
    LocationBarBubbleDelegateView* bubble_view =
        controller->send_tab_to_self_bubble_view();
    ASSERT_TRUE(bubble_view);
    views::Widget* bubble_widget = bubble_view->GetWidget();
    ASSERT_TRUE(bubble_widget);
    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    bubble_widget->CloseWithReason(reason);
    destroyed_waiter.Wait();
  }

  base::CallbackListSubscription create_services_subscription_;
};

// Verifies that sending a tab to a desktop device displays the success toast
// with the desktop icon.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       BubbleShowsToast_Desktop) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kDesktop);
  observer.WaitForNextEntry();

  const gfx::VectorIcon& expected_icon = features::IsRoundedIconsEnabled()
                                             ? kComputerCustomIcon
                                             : kHardwareComputerOldIcon;
  ExpectToastShown(ToastId::kSendTabToSelfSuccess,
                   IDS_SEND_TAB_TO_SELF_POST_SEND_SUCCESS_TOAST,
                   kTargetDeviceNameUtf16, &expected_icon);
}

// Verifies that sending a tab to a phone device displays the success toast
// with the phone icon.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       BubbleShowsToast_Phone) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kPhone);
  observer.WaitForNextEntry();

  const gfx::VectorIcon& expected_icon = features::IsRoundedIconsEnabled()
                                             ? kMobileIcon
                                             : kHardwareSmartphoneOldIcon;
  ExpectToastShown(ToastId::kSendTabToSelfSuccess,
                   IDS_SEND_TAB_TO_SELF_POST_SEND_SUCCESS_TOAST,
                   kTargetDeviceNameUtf16, &expected_icon);
}

// Verifies that sending a tab to a tablet device displays the success toast
// with the tablet icon.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       BubbleShowsToast_Tablet) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kTablet);
  observer.WaitForNextEntry();

  const gfx::VectorIcon& expected_icon =
      features::IsRoundedIconsEnabled() ? kTabletFilledIcon : kTabletOldIcon;
  ExpectToastShown(ToastId::kSendTabToSelfSuccess,
                   IDS_SEND_TAB_TO_SELF_POST_SEND_SUCCESS_TOAST,
                   kTargetDeviceNameUtf16, &expected_icon);
}

// Verifies that a throttled send result displays the throttled toast.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       BubbleShowsThrottledToast) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  sync_service->GetFakeSendTabToSelfModel()->SetSendResult(
      SendTabToSelfResult::kSuccessThrottled);

  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kDesktop);
  observer.WaitForNextEntry();

  const gfx::VectorIcon& expected_icon = features::IsRoundedIconsEnabled()
                                             ? kComputerCustomIcon
                                             : kHardwareComputerOldIcon;
  ExpectToastShown(ToastId::kSendTabToSelfSuccessThrottled,
                   IDS_SEND_TAB_TO_SELF_POST_SEND_THROTTLED_TOAST,
                   kTargetDeviceNameUtf16, &expected_icon);
}

// Verifies that sending a tab from the context menu displays the success toast.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ContextMenuShowsToast) {
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, empty_url()));

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  sync_service->GetFakeSendTabToSelfModel()->SetTargetDeviceInfoSortedList(
      {RemoteDeviceInfo(kTargetDeviceName, kTargetDeviceId,
                        FormFactor::kDesktop, OsType::kLinux, base::Time::Now(),
                        /*has_high_precision_timestamp=*/false)});

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents, ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);
  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);

  observer.WaitForNextEntry();

  const gfx::VectorIcon& expected_icon = features::IsRoundedIconsEnabled()
                                             ? kComputerCustomIcon
                                             : kHardwareComputerOldIcon;
  ExpectToastShown(ToastId::kSendTabToSelfSuccess,
                   IDS_SEND_TAB_TO_SELF_POST_SEND_SUCCESS_TOAST,
                   kTargetDeviceNameUtf16, &expected_icon);
}

// Verifies that a generic send failure displays the failure toast.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       BubbleShowsFailureToast) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  // Simulate failure by making the model not ready.
  sync_service->GetFakeSendTabToSelfModel()->SetIsReady(false);

  // `OnDeviceSelected()` asynchronously queries the renderer for scroll
  // position before calling `SendEntry()`, so wait for `SendEntry()` to run.
  base::test::TestFuture<const SendTabToSelfEntry*> future;
  sync_service->GetFakeSendTabToSelfModel()->SetSendEntryCallback(
      future.GetRepeatingCallback());

  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kDesktop);
  EXPECT_EQ(future.Get(), nullptr);

  // Verify that the failure toast is shown.
  const gfx::VectorIcon& expected_icon = features::IsRoundedIconsEnabled()
                                             ? vector_icons::kErrorIcon
                                             : vector_icons::kErrorOldIcon;
  ExpectToastShown(ToastId::kSendTabToSelfFailure,
                   IDS_SEND_TAB_TO_SELF_POST_SEND_FAILURE_TOAST, u"",
                   &expected_icon);
}

// Verifies that a no-internet send failure displays the offline failure toast.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       BubbleShowsNoInternetToast) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  sync_service->GetFakeSendTabToSelfModel()->SetSendResult(
      SendTabToSelfResult::kFailureNoInternetConnection);

  // `OnDeviceSelected()` asynchronously queries the renderer for scroll
  // position before calling `SendEntry()`, so wait for `SendEntry()` to run.
  base::test::TestFuture<const SendTabToSelfEntry*> future;
  sync_service->GetFakeSendTabToSelfModel()->SetSendEntryCallback(
      future.GetRepeatingCallback());

  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kDesktop);
  EXPECT_NE(future.Get(), nullptr);

  const gfx::VectorIcon& expected_icon = features::IsRoundedIconsEnabled()
                                             ? vector_icons::kErrorIcon
                                             : vector_icons::kErrorOldIcon;
  ExpectToastShown(ToastId::kSendTabToSelfNoInternetConnection,
                   IDS_SEND_TAB_TO_SELF_POST_SEND_NO_INTERNET_TOAST, u"",
                   &expected_icon);
}

// Tests that the scroll position is successfully generated and propagated
// when sending a tab from a scrolled page.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ScrollPositionPropagated_HappyPath) {
  // Using a page with significant content ensures the renderer can generate
  // a selector for the center of the viewport.
  GURL test_url =
      embedded_test_server()->GetURL("/send_tab_to_self/scroll.html");

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, test_url));

  // Scroll the page so that the scroll offset is greater than 0.
  EXPECT_TRUE(content::ExecJs(web_contents, "window.scrollTo(0, 100);"));

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  SendTabToSelfBubbleController* controller =
      SendTabToSelfBubbleController::GetOrCreateForWebContents(web_contents);
  // Increase the timeout for tests to avoid flakiness on slow bots.
  SendTabToSelfPageHandler::GetOrCreateForWebContents(web_contents)
      ->SetSelectorGenerationTimeoutForTesting(base::Seconds(2));

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  base::HistogramTester histogram_tester;
  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kDesktop);
  SendTabToSelfEntry entry = observer.WaitForNextEntry();

  // Test that the entry was added with the correct URL.
  EXPECT_EQ(web_contents->GetLastCommittedURL(), entry.GetURL());

  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationOutcome",
      ScrollPositionGenerationOutcome::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationTime", 1);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.ScrollPosition.SelectorLength", 1);

  // The scroll position should be populated from the successful extraction.
  EXPECT_FALSE(entry.GetPageContext().scroll_position.IsEmpty());
}

// Tests that when sending a tab on an empty page, no scroll position is
// attached and the `kPageNotScrolled` outcome is recorded.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ScrollPositionPropagated_EmptyPage) {
  GURL test_url = embedded_test_server()->GetURL("/empty.html");

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, test_url));

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  SendTabToSelfBubbleController* controller =
      SendTabToSelfBubbleController::GetOrCreateForWebContents(web_contents);
  // Increase the timeout for tests to avoid flakiness on slow bots.
  SendTabToSelfPageHandler::GetOrCreateForWebContents(web_contents)
      ->SetSelectorGenerationTimeoutForTesting(base::Seconds(2));

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  base::HistogramTester histogram_tester;
  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kDesktop);
  SendTabToSelfEntry entry = observer.WaitForNextEntry();

  // Test that the entry was added with the correct URL.
  EXPECT_EQ(web_contents->GetLastCommittedURL(), entry.GetURL());

  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationOutcome",
      ScrollPositionGenerationOutcome::kPageNotScrolled, 1);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationTime", 1);

  // The scroll position should be empty because the page has no content.
  EXPECT_TRUE(entry.GetPageContext().scroll_position.IsEmpty());
}

// Tests that when sending a tab on an unscrolled page, no scroll position is
// attached and the `kPageNotScrolled` outcome is recorded.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ScrollPositionPropagated_UnscrolledPage) {
  GURL test_url =
      embedded_test_server()->GetURL("/send_tab_to_self/scroll.html");

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, test_url));

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  SendTabToSelfBubbleController* controller =
      SendTabToSelfBubbleController::GetOrCreateForWebContents(web_contents);
  // Increase the timeout for tests to avoid flakiness on slow bots.
  SendTabToSelfPageHandler::GetOrCreateForWebContents(web_contents)
      ->SetSelectorGenerationTimeoutForTesting(base::Seconds(2));

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  base::HistogramTester histogram_tester;
  controller->OnDeviceSelected("device_1", "device_name_1",
                               FormFactor::kDesktop);
  SendTabToSelfEntry entry = observer.WaitForNextEntry();

  EXPECT_EQ(web_contents->GetLastCommittedURL(), entry.GetURL());

  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationOutcome",
      ScrollPositionGenerationOutcome::kPageNotScrolled, 1);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationTime", 1);

  // The scroll position should be empty because the page was not scrolled.
  EXPECT_TRUE(entry.GetPageContext().scroll_position.IsEmpty());
}

// Tests that scrolling to a specific target element generates a matching text
// fragment selector and records the `kSuccess` generation outcome.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ScrollPositionPropagated_ScrolledPage) {
  GURL test_url =
      embedded_test_server()->GetURL("/send_tab_to_self/scroll.html");

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, test_url));

  // Scroll the page so the target element's vertical midpoint moves to 35% of
  // the viewport height, where the reading position hit-test occurs.
  EXPECT_TRUE(content::ExecJs(web_contents, R"(
      new Promise(r => {
        const target = document.getElementById('target');
        const rect = target.getBoundingClientRect();
        const currentMidpointY = rect.top + rect.height / 2;
        const desiredMidpointY = window.innerHeight * 0.35;
        window.scrollBy(0, currentMidpointY - desiredMidpointY);
        requestAnimationFrame(() => requestAnimationFrame(r));
      });
    )"));

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  SendTabToSelfBubbleController* controller =
      SendTabToSelfBubbleController::GetOrCreateForWebContents(web_contents);
  // Increase the timeout for tests to avoid flakiness on slow bots.
  SendTabToSelfPageHandler::GetOrCreateForWebContents(web_contents)
      ->SetSelectorGenerationTimeoutForTesting(base::Seconds(2));

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  base::HistogramTester histogram_tester;
  controller->OnDeviceSelected(kTargetDeviceId, kTargetDeviceName,
                               FormFactor::kDesktop);
  SendTabToSelfEntry entry = observer.WaitForNextEntry();

  // Test that the entry was added with the correct URL.
  EXPECT_EQ(web_contents->GetLastCommittedURL(), entry.GetURL());

  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationOutcome",
      ScrollPositionGenerationOutcome::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationTime", 1);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.ScrollPosition.SelectorLength", 1);

  // The scroll position should be populated since the text is now in the
  // viewport.
  EXPECT_FALSE(entry.GetPageContext().scroll_position.IsEmpty());
  // Verify that the generated selector matches the middle words from the
  // target paragraph.
  EXPECT_THAT(entry.GetPageContext().scroll_position.text_fragment.text_start,
              AnyOf(HasSubstr("fox"), HasSubstr("jumps"), HasSubstr("dog")));
}

// Tests that when sending a tab on a scrolled page where the reading position
// has no text content (resulting in a link generation error), no scroll
// position is attached and the `kLinkGenerationError` outcome is recorded.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ScrollPositionPropagated_LinkGenerationError) {
  GURL test_url = embedded_test_server()->GetURL("/empty.html");

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, test_url));

  // Add a non-text scrollable element and scroll the page. The reading position
  // hit-test will land on a non-text element on a scrolled page, failing
  // selector generation with a link generation error.
  EXPECT_TRUE(content::ExecJs(
      web_contents,
      "document.body.style.margin = '0';"
      "document.body.innerHTML = '<div style=\"height: 5000px;\"></div>';"
      "window.scrollTo(0, 500);"));

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);

  SendTabToSelfBubbleController* controller =
      SendTabToSelfBubbleController::GetOrCreateForWebContents(web_contents);
  // Increase the timeout for tests to avoid flakiness on slow bots.
  SendTabToSelfPageHandler::GetOrCreateForWebContents(web_contents)
      ->SetSelectorGenerationTimeoutForTesting(base::Seconds(2));

  TestSendTabToSelfModelObserver observer(
      sync_service->GetSendTabToSelfModel());

  base::HistogramTester histogram_tester;
  controller->OnDeviceSelected("device_1", "device_name_1",
                               FormFactor::kDesktop);
  SendTabToSelfEntry entry = observer.WaitForNextEntry();

  EXPECT_EQ(web_contents->GetLastCommittedURL(), entry.GetURL());

  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationOutcome",
      ScrollPositionGenerationOutcome::kLinkGenerationError, 1);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.ScrollPosition.GenerationTime", 1);

  // The scroll position should be empty because link generation failed.
  EXPECT_TRUE(entry.GetPageContext().scroll_position.IsEmpty());
}

IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       HideBubbleOnNavigation) {
  content::WebContents* web_contents = GetActiveWebContents();
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(GURL("about:blank"));
  ASSERT_TRUE(controller);

  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);

  ShowToolbarBubble(controller);
  EXPECT_TRUE(controller->IsBubbleShown());

  // Navigate to a new URL. This should hide the bubble.
  ASSERT_TRUE(content::NavigateToURL(web_contents, GURL("chrome://flags")));
  EXPECT_FALSE(controller->IsBubbleShown());
}

IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ShowBubbleRecordsMetrics) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);
  // Set up 2 target devices.
  sync_service->GetFakeSendTabToSelfModel()->SetTargetDeviceInfoSortedList(
      {RemoteDeviceInfo(kSecondDeviceName, kSecondDeviceId,
                        FormFactor::kDesktop, OsType::kLinux, base::Time::Now(),
                        /*has_high_precision_timestamp=*/false),
       RemoteDeviceInfo(kTargetDeviceName, kTargetDeviceId,
                        FormFactor::kDesktop, OsType::kLinux, base::Time::Now(),
                        /*has_high_precision_timestamp=*/false)});

  base::HistogramTester histogram_tester;

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(GURL("about:blank"));
  ASSERT_TRUE(controller);

  ShowToolbarBubble(controller);
  EXPECT_TRUE(controller->IsBubbleShown());

  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount",
      static_cast<int>(SendTabToSelfDeviceCount::kTwoDevices), 1);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Verifies that the signed-out sign-in promo bubble renders with the Send Tab
// to Self title, body text, sign-in button label, and header illustration.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ShowPromoBubble) {
  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ShowToolbarBubble(controller);
  EXPECT_TRUE(controller->IsBubbleShown());
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_EQ(
      bubble_view->GetWindowTitle(),
      l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_TITLE));
  EXPECT_TRUE(bubble_view->ShouldShowCloseButton());
  EXPECT_FALSE(bubble_view->GetOkButton());
  EXPECT_NE(bubble_view->GetBubbleFrameView()->GetHeaderViewForTesting(),
            nullptr);
  EXPECT_NE(FindLabelWithText(bubble_view,
                              l10n_util::GetStringUTF16(
                                  IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BODY)),
            nullptr);
  views::LabelButton* sign_in_button = GetSignInPromoButton(bubble_view);
  ASSERT_TRUE(sign_in_button);
  EXPECT_EQ(sign_in_button->GetText(),
            l10n_util::GetStringUTF16(IDS_PROFILE_MENU_SIGNIN_PROMO_BUTTON));
}

// Verifies that the account-aware sign-in promo bubble renders with the user's
// given name on the sign-in button when a web-only account is available.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ShowAccountAwarePromoBubble) {
  AccountInfo account_info = identity_test_env()->MakeAccountAvailable(
      "elisa@example.com", {.set_cookie = true});
  AccountInfo::Builder builder(account_info);
  builder.SetFullName("Elisa Beckett");
  builder.SetGivenName("Elisa");
  identity_test_env()->UpdateAccountInfoForAccount(builder.Build());

  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ShowToolbarBubble(controller);
  EXPECT_TRUE(controller->IsBubbleShown());
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_EQ(
      bubble_view->GetWindowTitle(),
      l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_TITLE));
  EXPECT_FALSE(bubble_view->GetOkButton());
  EXPECT_NE(bubble_view->GetBubbleFrameView()->GetHeaderViewForTesting(),
            nullptr);
  EXPECT_NE(FindLabelWithText(bubble_view,
                              l10n_util::GetStringUTF16(
                                  IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BODY)),
            nullptr);
  views::LabelButton* sign_in_button = GetSignInPromoButton(bubble_view);
  ASSERT_TRUE(sign_in_button);
  EXPECT_EQ(sign_in_button->GetText(),
            l10n_util::GetStringFUTF16(
                IDS_SIGNIN_DICE_WEB_INTERCEPT_BUBBLE_CHROME_SIGNIN_ACCEPT_TEXT,
                u"Elisa"));
}

// Verifies that the reauth promo bubble renders with the Send Tab to Self
// verify title, body text, button label, and header illustration.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ShowVerifyPromoBubble) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  identity_test_env()->SetInvalidRefreshTokenForPrimaryAccount();
  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferReauth);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ShowToolbarBubble(controller);
  EXPECT_TRUE(controller->IsBubbleShown());
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_EQ(bubble_view->GetWindowTitle(),
            l10n_util::GetStringUTF16(
                IDS_SEND_TAB_TO_SELF_VERIFY_ITS_YOU_PROMO_TITLE));
  EXPECT_FALSE(bubble_view->GetOkButton());
  EXPECT_NE(bubble_view->GetBubbleFrameView()->GetHeaderViewForTesting(),
            nullptr);
  EXPECT_NE(
      FindLabelWithText(bubble_view,
                        l10n_util::GetStringUTF16(
                            IDS_SEND_TAB_TO_SELF_VERIFY_ITS_YOU_PROMO_LABEL)),
      nullptr);
  views::LabelButton* sign_in_button = GetSignInPromoButton(bubble_view);
  ASSERT_TRUE(sign_in_button);
  EXPECT_EQ(sign_in_button->GetText(),
            l10n_util::GetStringUTF16(IDS_PROFILES_VERIFY_ACCOUNT_BUTTON));
}

// Verifies that clicking the sign-in promo button before its short delay has
// elapsed is ignored, so a double click on the entry point that opened the
// promo cannot accidentally start the sign-in flow.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       IgnoresSigninPromoButtonClickBeforeDelay) {
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  SignInPromoButtonReadyWaiter button_ready_waiter;
  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  // Keep the promo open while waiting for the delay to elapse.
  bubble_view->set_close_on_deactivate(false);
  views::LabelButton* sign_in_button = GetSignInPromoButton(bubble_view);
  ASSERT_TRUE(sign_in_button);
  ASSERT_FALSE(button_ready_waiter.is_ready());

  ClickButton(sign_in_button);
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), bubble_view);
  EXPECT_FALSE(bubble_view->GetWidget()->IsClosed());
  EXPECT_TRUE(button_ready_waiter.Wait());
}

// Verifies that closing the signed-out sign-in promo with the close button
// records the dismiss metric without affecting the autofill promo dismiss
// count, since the Send Tab to Self promo is triggered by the user.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ClosingSigninPromoWithCloseButtonRecordsDismissal) {
  base::HistogramTester histogram_tester;
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);

  ASSERT_NO_FATAL_FAILURE(ShowPromoAndCloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked));

  histogram_tester.ExpectUniqueSample(
      "Signin.SignInPromo.DismissedCloseButton",
      signin_metrics::AccessPoint::kSendTabToSelfPromo, 1);
  histogram_tester.ExpectTotalCount("Signin.SignInPromo.DismissedEscapeKey", 0);
  EXPECT_EQ(browser()->GetProfile()->GetPrefs()->GetInteger(
                prefs::kAutofillSignInPromoDismissCountPerProfile),
            0);
}

// Verifies that closing the reauth promo with the escape key records the
// dismiss metric without affecting the account's autofill promo dismiss count.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ClosingReauthPromoWithEscapeKeyRecordsDismissal) {
  base::HistogramTester histogram_tester;
  AccountInfo account = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  identity_test_env()->SetInvalidRefreshTokenForPrimaryAccount();
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferReauth);

  ASSERT_NO_FATAL_FAILURE(
      ShowPromoAndCloseWithReason(views::Widget::ClosedReason::kEscKeyPressed));

  histogram_tester.ExpectUniqueSample(
      "Signin.SignInPromo.DismissedEscapeKey",
      signin_metrics::AccessPoint::kSendTabToSelfPromo, 1);
  histogram_tester.ExpectTotalCount("Signin.SignInPromo.DismissedCloseButton",
                                    0);
  EXPECT_EQ(SigninPrefs(*browser()->GetProfile()->GetPrefs())
                .GetAutofillSigninPromoDismissCount(account.GetGaiaId()),
            0);
}

// Verifies that closing the sign-in promo without an explicit user dismissal
// (e.g. when it loses focus) does not record any dismiss metric.
IN_PROC_BROWSER_TEST_F(SendTabToSelfBubbleControllerBrowserTest,
                       ClosingSigninPromoOnFocusLossDoesNotRecordDismissal) {
  base::HistogramTester histogram_tester;
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);

  ASSERT_NO_FATAL_FAILURE(
      ShowPromoAndCloseWithReason(views::Widget::ClosedReason::kLostFocus));

  histogram_tester.ExpectTotalCount("Signin.SignInPromo.DismissedCloseButton",
                                    0);
  histogram_tester.ExpectTotalCount("Signin.SignInPromo.DismissedEscapeKey", 0);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class SendTabToSelfAvatarPillPromoBrowserTest
    : public SendTabToSelfBubbleControllerBrowserTest,
      public WithParamInterface<EntryPointDisplayReason> {
 public:
  explicit SendTabToSelfAvatarPillPromoBrowserTest(
      bool anchor_to_avatar_pill = true) {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (anchor_to_avatar_pill) {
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
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    SendTabToSelfBubbleControllerBrowserTest::SetUpOnMainThread();
    // Ignore spurious window deactivation from parallel browser test shards so
    // bubbles are not unexpectedly closed while spinning run loops.
    views::DisableActivationChangeHandlingForTests();
    if (GetParam() == EntryPointDisplayReason::kOfferReauth ||
        GetParam() == EntryPointDisplayReason::kInformNoTargetDevice) {
      identity_test_env()->MakePrimaryAccountAvailable(
          "user@gmail.com", signin::ConsentLevel::kSignin);
    }
    if (GetParam() == EntryPointDisplayReason::kOfferReauth) {
      identity_test_env()->SetInvalidRefreshTokenForPrimaryAccount();
    }
    GetStubSyncService()->SetEntryPointDisplayReason(GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that when `kSendTabToSelfAnchorPromosToProfilePill` is enabled,
// sign-in, reauth, and no-target-device promo bubbles anchor to the avatar pill
// (or float in `BrowserView` when no avatar button is shown, such as on
// ChromeOS) without popping out the Send Tab to Self toolbar button and reset
// controller state when closed.
IN_PROC_BROWSER_TEST_P(SendTabToSelfAvatarPillPromoBrowserTest,
                       AnchorsPromoBubbleToAvatarPillAndResetsStateOnClose) {
  base::HistogramTester histogram_tester;
  PinnedActionTestAccessor accessor(browser(), kActionSendTabToSelf);
  actions::ActionItem* action_item = GetSendTabToSelfActionItem();
  ASSERT_TRUE(action_item);
  ASSERT_FALSE(accessor.IsPinnedOrPoppedOut());

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_FALSE(accessor.IsPoppedOut());
  EXPECT_TRUE(action_item->GetIsShowingBubble());
  EXPECT_TRUE(bubble_view->IsSameAnchor(ExpectedAvatarPillAnchor()));
  if (!AvatarToolbarButtonInterface::CanShowForProfile(
          browser()->GetProfile())) {
    EXPECT_EQ(bubble_view->arrow(), views::BubbleBorder::FLOAT);
  }
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.TargetDeviceCount",
                                      ExpectedPromoDeviceCount(GetParam()), 1);

  // Pop out the toolbar button before closing the avatar-pill promo to verify
  // that `OnWidgetDestroying()` does not hide an ephemerally shown toolbar
  // action that this bubble did not pop out.
  BrowserWindow::FromBrowser(browser())
      ->GetPinnedToolbarActions()
      ->ShowActionEphemerallyInToolbar(kActionSendTabToSelf, true);
  PinnedActionTestAccessor::WaitForAnimation(browser());
  EXPECT_TRUE(accessor.IsPoppedOut());

  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();

  EXPECT_TRUE(accessor.IsPoppedOut());
  EXPECT_FALSE(action_item->GetIsShowingBubble());
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), nullptr);
}

// Verifies that navigating to another shareable or unsupported page keeps
// avatar-pill-anchored sign-in, reauth, and no-target-device promo bubbles
// open, suppresses duplicate invocations, and still resets controller state
// when closed.
IN_PROC_BROWSER_TEST_P(SendTabToSelfAvatarPillPromoBrowserTest,
                       KeepsPromoBubbleOpenOnNavigation) {
  base::HistogramTester histogram_tester;
  actions::ActionItem* action_item = GetSendTabToSelfActionItem();
  ASSERT_TRUE(action_item);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);

  // Navigating to another HTTP page keeps the same promo bubble open.
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), title1_url()));
  EXPECT_FALSE(bubble_widget->IsClosed());
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), bubble_view);
  EXPECT_TRUE(action_item->GetIsShowingBubble());

  // Navigating to an unsupported chrome:// page also keeps the promo open.
  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), GURL("chrome://flags")));
  EXPECT_FALSE(bubble_widget->IsClosed());
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), bubble_view);
  EXPECT_TRUE(action_item->GetIsShowingBubble());

  // Re-invoking `ShowBubble()` while the promo is open is a no-op and does not
  // overwrite `entry_point_` or double-record invocation metrics.
  controller->ShowBubble(ShareEntryPoint::kContentMenu);
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), bubble_view);
  EXPECT_EQ(controller->entry_point(), ShareEntryPoint::kToolbarIcon);
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.InvokedEntryPoint",
                                      ShareEntryPoint::kToolbarIcon, 1);

  // Programmatically hiding the bubble still closes it and resets state.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  controller->HideBubble();
  destroyed_waiter.Wait();
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), nullptr);
  EXPECT_FALSE(action_item->GetIsShowingBubble());
}

// Verifies that switching away to another foreground tab still closes
// avatar-pill-anchored sign-in, reauth, and no-target-device promo bubbles and
// resets controller state.
IN_PROC_BROWSER_TEST_P(SendTabToSelfAvatarPillPromoBrowserTest,
                       HidesPromoBubbleOnTabSwitch) {
  actions::ActionItem* action_item = GetSendTabToSelfActionItem();
  ASSERT_TRUE(action_item);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);

  chrome::AddTabAt(browser(), GURL("about:blank"), /*index=*/-1,
                   /*foreground=*/true);
  destroyed_waiter.Wait();

  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), nullptr);
  EXPECT_FALSE(action_item->GetIsShowingBubble());
}

// Verifies that invoking Send Tab to Self from the tab context menu of a
// background tab shows the sign-in, reauth, or no-target-device promo anchored
// to the avatar pill (or floating in `BrowserView` when no avatar button is
// shown) instead of silently dropping it.
IN_PROC_BROWSER_TEST_P(SendTabToSelfAvatarPillPromoBrowserTest,
                       ShowsPromoBubbleFromBackgroundTabContextMenu) {
  base::HistogramTester histogram_tester;
  content::WebContents* background_contents = NavigateAndMoveTabToBackground();

  ASSERT_NO_FATAL_FAILURE(
      ExecuteSendTabToSelfFromTabContextMenu(/*tab_index=*/0));

  SendTabToSelfBubbleController* controller =
      SendTabToSelfBubbleController::FromWebContents(background_contents);
  ASSERT_TRUE(controller);
  ASSERT_NO_FATAL_FAILURE(WaitForBubbleShown(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_TRUE(bubble_view->IsSameAnchor(ExpectedAvatarPillAnchor()));
  EXPECT_EQ(controller->entry_point(), ShareEntryPoint::kTabMenu);
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.TargetDeviceCount",
                                      ExpectedPromoDeviceCount(GetParam()), 1);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    SendTabToSelfAvatarPillPromoBrowserTest,
    Values(
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
        EntryPointDisplayReason::kOfferSignIn,
        EntryPointDisplayReason::kOfferReauth,
#endif
        EntryPointDisplayReason::kInformNoTargetDevice),
    [](const TestParamInfo<EntryPointDisplayReason>& info) {
      return DisplayReasonToString(info.param);
    });

class SendTabToSelfToolbarPromoBrowserTest
    : public SendTabToSelfAvatarPillPromoBrowserTest {
 public:
  SendTabToSelfToolbarPromoBrowserTest()
      : SendTabToSelfAvatarPillPromoBrowserTest(
            /*anchor_to_avatar_pill=*/false) {}
};

// Verifies that when `kSendTabToSelfAnchorPromosToProfilePill` is disabled,
// toolbar-anchored sign-in, reauth, and no-target-device promo bubbles still
// close on navigation.
IN_PROC_BROWSER_TEST_P(SendTabToSelfToolbarPromoBrowserTest,
                       HidesPromoBubbleOnNavigation) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);

  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), GURL("chrome://flags")));
  destroyed_waiter.Wait();
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), nullptr);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    SendTabToSelfToolbarPromoBrowserTest,
    Values(
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
        EntryPointDisplayReason::kOfferSignIn,
        EntryPointDisplayReason::kOfferReauth,
#endif
        EntryPointDisplayReason::kInformNoTargetDevice),
    [](const TestParamInfo<EntryPointDisplayReason>& info) {
      return DisplayReasonToString(info.param);
    });

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
class SendTabToSelfAvatarPillSigninPromoFlowBrowserTest
    : public SendTabToSelfBubbleControllerBrowserTest {
 public:
  SendTabToSelfAvatarPillSigninPromoFlowBrowserTest() {
    feature_list_.InitAndEnableFeature(kSendTabToSelfAnchorPromosToProfilePill);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that accepting the avatar-pill sign-in promo signs in the web-only
// account and resumes the Send Tab to Self flow to show the device picker
// anchored to the toolbar button.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillSigninPromoFlowBrowserTest,
                       AcceptingSigninPromoResumesFlow) {
  // Ignore spurious window deactivation from parallel browser test shards so
  // neither the promo bubble nor the asynchronously opened device picker
  // bubble is closed before assertions run.
  views::DisableActivationChangeHandlingForTests();
  PinnedActionTestAccessor accessor(browser(), kActionSendTabToSelf);
  SetAccountsCookiesAndTokens({"user@gmail.com"});
  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  SignInPromoButtonReadyWaiter button_ready_waiter;
  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* promo_bubble =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(promo_bubble);
  EXPECT_FALSE(accessor.IsPoppedOut());
  EXPECT_TRUE(promo_bubble->IsSameAnchor(
      views::BubbleAnchor(BrowserElements::From(browser())->GetElement(
          kToolbarAvatarButtonElementId))));

  // Transition the stub sync service so that when the post-signin callback
  // invokes `ShowBubble()`, the device picker bubble is shown.
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);

  ASSERT_NO_FATAL_FAILURE(
      ClickSignInPromoButtonAndWaitForClose(promo_bubble, button_ready_waiter));
  ASSERT_NO_FATAL_FAILURE(WaitForBubbleShown(controller));

  EXPECT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  EXPECT_NE(controller->send_tab_to_self_bubble_view(), nullptr);
  EXPECT_TRUE(accessor.IsPoppedOut());
}

// Verifies that after a same-tab navigation keeps the avatar-pill sign-in
// promo open, accepting it signs in and shows the toolbar-anchored device
// picker, which then closes normally on subsequent navigation.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillSigninPromoFlowBrowserTest,
                       AcceptingSigninPromoAfterNavigationResumesFlow) {
  views::DisableActivationChangeHandlingForTests();
  PinnedActionTestAccessor accessor(browser(), kActionSendTabToSelf);
  SetAccountsCookiesAndTokens({"user@gmail.com"});
  StubSendTabToSelfSyncService* sync_service = GetStubSyncService();
  ASSERT_TRUE(sync_service);
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  SignInPromoButtonReadyWaiter button_ready_waiter;
  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* promo_bubble =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(promo_bubble);

  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), title1_url()));
  ASSERT_EQ(controller->send_tab_to_self_bubble_view(), promo_bubble);

  // Transition the stub sync service so that when the post-signin callback
  // invokes `ShowBubble()`, the device picker bubble is shown.
  sync_service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);

  ASSERT_NO_FATAL_FAILURE(
      ClickSignInPromoButtonAndWaitForClose(promo_bubble, button_ready_waiter));
  ASSERT_NO_FATAL_FAILURE(WaitForBubbleShown(controller));

  EXPECT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  LocationBarBubbleDelegateView* device_picker =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(device_picker);
  EXPECT_TRUE(accessor.IsPoppedOut());

  // The resumed device picker is anchored to the toolbar button, so navigating
  // away must dismiss it.
  views::Widget* picker_widget = device_picker->GetWidget();
  ASSERT_TRUE(picker_widget);
  views::test::WidgetDestroyedWaiter picker_destroyed_waiter(picker_widget);
  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), GURL("chrome://flags")));
  picker_destroyed_waiter.Wait();
  EXPECT_FALSE(controller->IsBubbleShown());
}

// Verifies that when `kSendTabToSelfAnchorPromosToProfilePill` is enabled, the
// toolbar-anchored device picker bubble still closes on navigation.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillSigninPromoFlowBrowserTest,
                       HidesDevicePickerBubbleOnNavigation) {
  views::DisableActivationChangeHandlingForTests();
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);

  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), title1_url()));
  destroyed_waiter.Wait();
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), nullptr);
}

// Verifies that in windows without an avatar toolbar button (such as popup
// windows), the sign-in promo floats centered in `BrowserView` and remains
// open across same-tab navigations.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillSigninPromoFlowBrowserTest,
                       PopupWindowWithoutAvatarButtonFloatsInBrowserWindow) {
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);
  BrowserWindowInterface* popup_browser =
      CreateBrowserForPopup(browser()->GetProfile());
  ASSERT_TRUE(popup_browser);
  // Ignore spurious window deactivation from parallel browser test shards once
  // the popup window has activated; suppressing activation before
  // `CreateBrowserForPopup()` hangs `WaitForBrowserSetLastActive()` on Windows.
  views::DisableActivationChangeHandlingForTests();
  ToolbarButtonProvider* toolbar_button_provider =
      ToolbarButtonProvider::From(popup_browser);
  ASSERT_TRUE(toolbar_button_provider);
  ASSERT_EQ(toolbar_button_provider->GetAvatarToolbarButtonInterface(),
            nullptr);

  content::WebContents* popup_contents =
      popup_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(popup_contents, empty_url()));
  SendTabToSelfBubbleController* controller =
      SendTabToSelfBubbleController::GetOrCreateForWebContents(popup_contents);
  ASSERT_TRUE(controller);

  controller->ShowBubble(ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller->IsBubbleShown());
  LocationBarBubbleDelegateView* promo_bubble =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(promo_bubble);
  BrowserView* popup_browser_view =
      BrowserView::GetBrowserViewForBrowser(popup_browser);
  ASSERT_TRUE(popup_browser_view);
  EXPECT_TRUE(
      promo_bubble->IsSameAnchor(views::BubbleAnchor(popup_browser_view)));
  EXPECT_EQ(promo_bubble->arrow(), views::BubbleBorder::FLOAT);

  // Navigating within the popup tab keeps the promo bubble open.
  ASSERT_TRUE(content::NavigateToURL(popup_contents, title1_url()));
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), promo_bubble);

  views::Widget* promo_widget = promo_bubble->GetWidget();
  ASSERT_TRUE(promo_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(promo_widget);
  promo_widget->CloseNow();
  destroyed_waiter.Wait();
  EXPECT_FALSE(controller->IsBubbleShown());
}

class SendTabToSelfAvatarPillOverflowBrowserTestBase
    : public SendTabToSelfBubbleControllerBrowserTest {
 public:
  explicit SendTabToSelfAvatarPillOverflowBrowserTestBase(
      bool use_webui_toolbar)
      : use_webui_toolbar_(use_webui_toolbar) {
    std::vector<base::test::FeatureRef> enabled_features = {
        kSendTabToSelfAnchorPromosToProfilePill};
    std::vector<base::test::FeatureRef> disabled_features;
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    // Disable the cross-device QR code promo so `kInformNoTargetDevice`
    // deterministically exercises `SendTabToSelfNoTargetDeviceBubbleView`.
    disabled_features.push_back(
        switches::kCrossDeviceSigninFromDesktopFollowup);
#endif
    if (use_webui_toolbar_) {
      enabled_features.insert(enabled_features.end(),
                              {features::kInitialWebUI, features::kWebUIToolbar,
                               features::kSkipIPCChannelPausingForNonGuests,
                               features::kWebUIInProcessResourceLoadingV2});
    } else {
      // `InProcessBrowserTest::Initialize()` enables global overflow prevention
      // by default for Views `ToolbarController`; disable it so toolbar
      // buttons can overflow in Views mode.
      ToolbarControllerUtil::SetPreventOverflowForTesting(false);
      disabled_features.insert(
          disabled_features.end(),
          {features::kInitialWebUI, features::kWebUIAvatarButton,
           features::kWebUIToolbar});
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  ~SendTabToSelfAvatarPillOverflowBrowserTestBase() override {
    if (!use_webui_toolbar_) {
      // Restore `InProcessBrowserTest`'s default setting.
      ToolbarControllerUtil::SetPreventOverflowForTesting(true);
    }
  }

  void SetUpOnMainThread() override {
    SendTabToSelfBubbleControllerBrowserTest::SetUpOnMainThread();
    views::DisableActivationChangeHandlingForTests();
    GetStubSyncService()->SetEntryPointDisplayReason(
        EntryPointDisplayReason::kOfferSignIn);
  }

  bool WaitForAvatarElementVisibility(bool visible) {
    return base::test::RunUntil([&]() {
      return (BrowserElements::From(browser())->GetElement(
                  kToolbarAvatarButtonElementId) != nullptr) == visible;
    });
  }

  void WaitForWebUIToolbarReady() {
    WaitForInitialWebUIToolbar(browser());

    content::WebContents* tab_contents = GetActiveWebContents();
    ASSERT_TRUE(tab_contents);
    tab_contents->Focus();

    WebUIToolbarWebView* webui_toolbar = GetWebUIToolbarWebView(browser());
    ASSERT_TRUE(webui_toolbar);
    content::WebContents* toolbar_web_contents =
        webui_toolbar->GetWebViewForTesting()->GetWebContents();
    ASSERT_TRUE(toolbar_web_contents);

    // Wait for `lazy_load.js` upgrades and flush Mojo state before clearing
    // `<readonly-omnibox>`'s startup range selection; leaving a non-collapsed
    // selection active while Shadow DOM slots update triggers a `DCHECK` in
    // `LayoutSelection` when a native toolbar bubble activates (b/586727469).
    ASSERT_TRUE(content::ExecJs(toolbar_web_contents, R"((async () => {
      await Promise.all([
        customElements.whenDefined('avatar-button'),
        customElements.whenDefined('location-bar'),
        customElements.whenDefined('readonly-omnibox'),
      ]);
      const app = document.querySelector('toolbar-app');
      await app.updateComplete;
    })())"));

    ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));

    ASSERT_TRUE(content::ExecJs(toolbar_web_contents, R"((async () => {
      const app = document.querySelector('toolbar-app');
      await app.updateComplete;
      const omnibox = app.shadowRoot?.querySelector('location-bar')
          ?.shadowRoot?.querySelector('readonly-omnibox');
      if (omnibox) {
        await omnibox.updateComplete;
        const input = omnibox.shadowRoot?.querySelector('#textInput')
            ?.inputElement;
        if (input) {
          input.setSelectionRange(0, 0);
          input.blur();
        }
      }
      let activeEl = document.activeElement;
      while (activeEl?.shadowRoot?.activeElement) {
        activeEl = activeEl.shadowRoot.activeElement;
      }
      activeEl?.blur();
      document.getSelection()?.removeAllRanges();
    })())"));
    ASSERT_TRUE(FinishWebUIAnimations(toolbar_web_contents));
    ASSERT_TRUE(WaitForAvatarElementVisibility(true));
  }

  void OverflowAvatarButton() {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    ASSERT_TRUE(browser_view);
    if (use_webui_toolbar_) {
      ASSERT_NO_FATAL_FAILURE(WaitForWebUIToolbarReady());
      WebUIToolbarWebView* webui_toolbar = GetWebUIToolbarWebView(browser());
      ASSERT_TRUE(webui_toolbar);
      // Inject a non-shrinking spacer into `toolbar-app` to force responsive
      // overflow without hitting OS minimum browser window widths.
      const int spacer_width = browser_view->GetBounds().width();
      ASSERT_EQ(true,
                content::EvalJs(
                    webui_toolbar->GetWebViewForTesting()->GetWebContents(),
                    content::JsReplace(
                        R"((() => {
            const app = document.querySelector('toolbar-app');
            let spacer = app.shadowRoot.querySelector('#test-spacer');
            if (!spacer) {
              spacer = document.createElement('div');
              spacer.id = 'test-spacer';
              spacer.style.flexShrink = '0';
              app.shadowRoot.appendChild(spacer);
            }
            spacer.style.width = $1 + 'px';
            app.layoutResponsiveControls();
            return true;
          })();)",
                        spacer_width)));
      ASSERT_TRUE(WaitForAvatarElementVisibility(false));
      return;
    }

    ToolbarView* toolbar = browser_view->toolbar();
    ASSERT_TRUE(toolbar);
    constexpr gfx::Size kDummySize(34, 34);
    int added_width = 0;
    while (added_width <= toolbar->width()) {
      auto dummy = std::make_unique<ToolbarButton>();
      dummy->SetPreferredSize(kDummySize);
      dummy->SetMinSize(kDummySize);
      dummy->GetViewAccessibility().SetName(u"dummy");
      dummy->SetVisible(true);
      toolbar->AddChildView(std::move(dummy));
      added_width += kDummySize.width();
      views::test::RunScheduledLayout(browser_view);
    }
    ASSERT_EQ(BrowserElements::From(browser())->GetElement(
                  kToolbarAvatarButtonElementId),
              nullptr);
  }

 protected:
  bool use_webui_toolbar() const { return use_webui_toolbar_; }

 private:
  const bool use_webui_toolbar_;
  base::test::ScopedFeatureList feature_list_;
};

class SendTabToSelfAvatarPillOverflowBrowserTest
    : public SendTabToSelfAvatarPillOverflowBrowserTestBase,
      public WithParamInterface<bool> {
 public:
  SendTabToSelfAvatarPillOverflowBrowserTest()
      : SendTabToSelfAvatarPillOverflowBrowserTestBase(GetParam()) {}
};

// Verifies that when the avatar button is overflowed (in both Views and WebUI
// toolbars), showing the Send Tab to Self promo pops out the avatar button,
// anchors the promo bubble to `kToolbarAvatarButtonElementId` without popping
// out `kActionSendTabToSelf`, and re-overflows the avatar button when closed.
IN_PROC_BROWSER_TEST_P(SendTabToSelfAvatarPillOverflowBrowserTest,
                       PopsOutOverflowedAvatarAndReoverflowsOnClose) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);
  ASSERT_NO_FATAL_FAILURE(OverflowAvatarButton());

  PinnedActionTestAccessor accessor(browser(), kActionSendTabToSelf);
  ASSERT_FALSE(accessor.IsPinnedOrPoppedOut());

  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));

  ui::TrackedElement* avatar_element =
      BrowserElements::From(browser())->GetElement(
          kToolbarAvatarButtonElementId);
  ASSERT_TRUE(avatar_element);

  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_FALSE(accessor.IsPoppedOut());
  EXPECT_TRUE(bubble_view->IsSameAnchor(views::BubbleAnchor(avatar_element)));

  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();
  if (!use_webui_toolbar()) {
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
  }

  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
}

// Verifies that when the avatar button is overflowed (in both Views and WebUI
// toolbars), an already-shown promo stays open across same-tab navigations
// while keeping the avatar button popped out, and re-overflows the avatar
// button once the tab is switched away.
IN_PROC_BROWSER_TEST_P(
    SendTabToSelfAvatarPillOverflowBrowserTest,
    KeepsOverflowedAvatarVisibleAcrossNavigationAndReoverflowsOnTabSwitch) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);
  ASSERT_NO_FATAL_FAILURE(OverflowAvatarButton());

  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(WaitForAvatarElementVisibility(true));

  // Same-tab navigation keeps both the promo bubble and the popped-out avatar
  // button visible.
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), title1_url()));
  if (!use_webui_toolbar()) {
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
  }
  EXPECT_FALSE(bubble_widget->IsClosed());
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), bubble_view);
  EXPECT_TRUE(WaitForAvatarElementVisibility(true));

  // Switching to another foreground tab closes the promo and releases overflow
  // prevention so the avatar button re-overflows.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  chrome::AddTabAt(browser(), GURL("about:blank"), /*index=*/-1,
                   /*foreground=*/true);
  destroyed_waiter.Wait();
  if (!use_webui_toolbar()) {
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
  }
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
}

INSTANTIATE_TEST_SUITE_P(,
                         SendTabToSelfAvatarPillOverflowBrowserTest,
                         Values(false, true),
                         [](const TestParamInfo<bool>& info) {
                           return info.param ? "WebUI" : "Views";
                         });

class SendTabToSelfAvatarPillViewsFallbackBrowserTest
    : public SendTabToSelfAvatarPillOverflowBrowserTestBase {
 public:
  SendTabToSelfAvatarPillViewsFallbackBrowserTest()
      : SendTabToSelfAvatarPillOverflowBrowserTestBase(
            /*use_webui_toolbar=*/false) {}
};

// Verifies that when `AvatarToolbarButton::RunWhenVisible()` falls back to a
// non-`AvatarToolbarButton` container view because the avatar button is hidden,
// `ShowBubbleWithAvatarAnchor()` rejects that fallback view and floats the
// promo in `BrowserView`.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillViewsFallbackBrowserTest,
                       HiddenAvatarButtonFallsBackToFloatingInBrowserWindow) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  AvatarToolbarButton* avatar_button =
      browser_view->toolbar()->avatar_toolbar_button();
  ASSERT_TRUE(avatar_button);
  avatar_button->SetVisible(false);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  controller->ShowBubble(ShareEntryPoint::kToolbarIcon);
  ASSERT_TRUE(controller->IsBubbleShown());
  LocationBarBubbleDelegateView* promo_bubble =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(promo_bubble);
  EXPECT_TRUE(promo_bubble->IsSameAnchor(views::BubbleAnchor(browser_view)));
  EXPECT_EQ(promo_bubble->arrow(), views::BubbleBorder::FLOAT);
}

class SendTabToSelfAvatarPillWebUIOverflowBrowserTest
    : public SendTabToSelfAvatarPillOverflowBrowserTestBase {
 public:
  SendTabToSelfAvatarPillWebUIOverflowBrowserTest()
      : SendTabToSelfAvatarPillOverflowBrowserTestBase(
            /*use_webui_toolbar=*/true) {}

  void SetInnerAvatarButtonHidden(bool hidden) {
    WebUIToolbarWebView* webui_toolbar = GetWebUIToolbarWebView(browser());
    ASSERT_TRUE(webui_toolbar);
    content::WebContents* toolbar_web_contents =
        webui_toolbar->GetWebViewForTesting()->GetWebContents();
    ASSERT_EQ(true,
              content::EvalJs(toolbar_web_contents, content::JsReplace(
                                                        R"((() => {
          document.querySelector('toolbar-app')
              .shadowRoot.querySelector('#avatar')
              .shadowRoot.querySelector('#button').style.display = $1;
          return true;
        })();)",
                                                        hidden ? "none" : "")));
  }

  void UnhideAvatarButtonAndWaitForPopOut() {
    base::test::TestFuture<ui::TrackedElement*> shown_future;
    base::CallbackListSubscription shown_subscription =
        ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
            kToolbarAvatarButtonElementId,
            BrowserElements::From(browser())->GetContext(),
            base::BindLambdaForTesting([&](ui::TrackedElement* element) {
              if (!shown_future.IsReady()) {
                shown_future.SetValue(element);
              }
            }));

    ASSERT_NO_FATAL_FAILURE(SetInnerAvatarButtonHidden(false));
    ASSERT_TRUE(shown_future.Wait());
  }
};

// Verifies that navigating to a new page while async WebUI `RunWhenVisible()`
// is pending cancels the pending promo so no bubble opens when the avatar
// button finishes popping out, overflow prevention is released, and subsequent
// `ShowBubble()` invocations succeed.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillWebUIOverflowBrowserTest,
                       NavigationWhileAvatarPopOutPendingCancelsPromo) {
  base::HistogramTester histogram_tester;
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);
  ASSERT_NO_FATAL_FAILURE(OverflowAvatarButton());

  // Hold the inner WebUI avatar button hidden while `NavigateToURL()` spins a
  // `RunLoop`, so `RunWhenVisible()` resolves deterministically after the
  // cross-document navigation commits.
  ASSERT_NO_FATAL_FAILURE(SetInnerAvatarButtonHidden(true));

  controller->ShowBubble(ShareEntryPoint::kToolbarIcon);
  // A duplicate `ShowBubble()` call with a different entry point while
  // `RunWhenVisible()` is pending must return early without overwriting
  // `entry_point_`, double-recording metrics, or acquiring a second lock.
  controller->ShowBubble(ShareEntryPoint::kContentMenu);
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->entry_point(), ShareEntryPoint::kToolbarIcon);
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.InvokedEntryPoint",
                                      ShareEntryPoint::kToolbarIcon, 1);

  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), GURL("chrome://version")));
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->entry_point(), std::nullopt);

  ASSERT_NO_FATAL_FAILURE(UnhideAvatarButtonAndWaitForPopOut());
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), nullptr);
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);

  // Invoking `ShowBubble()` again on the navigated page should open the promo.
  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  views::Widget* bubble_widget =
      controller->send_tab_to_self_bubble_view()->GetWidget();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseNow();
  destroyed_waiter.Wait();
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
}

// Verifies that switching to another foreground tab while async WebUI
// `RunWhenVisible()` is pending cancels the backgrounded tab's pending promo
// and releases overflow prevention once pop-out completes.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillWebUIOverflowBrowserTest,
                       TabSwitchWhileAvatarPopOutPendingCancelsPromo) {
  base::HistogramTester histogram_tester;
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);
  ASSERT_NO_FATAL_FAILURE(OverflowAvatarButton());
  ASSERT_NO_FATAL_FAILURE(SetInnerAvatarButtonHidden(true));

  controller->ShowBubble(ShareEntryPoint::kToolbarIcon);
  EXPECT_EQ(controller->entry_point(), ShareEntryPoint::kToolbarIcon);

  chrome::AddTabAt(browser(), GURL("about:blank"), /*index=*/-1,
                   /*foreground=*/true);
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->entry_point(), std::nullopt);

  ASSERT_NO_FATAL_FAILURE(UnhideAvatarButtonAndWaitForPopOut());
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
  EXPECT_FALSE(controller->IsBubbleShown());
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);
}

// Verifies that a promo requested from the tab context menu of a background tab
// while async WebUI `RunWhenVisible()` is pending still opens anchored to the
// avatar pill once the avatar button pops out, because the tab was already
// hidden when the promo was requested.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillWebUIOverflowBrowserTest,
                       BackgroundTabPromoOpensAfterAvatarPopOut) {
  base::HistogramTester histogram_tester;
  content::WebContents* background_contents = NavigateAndMoveTabToBackground();
  ASSERT_NO_FATAL_FAILURE(OverflowAvatarButton());
  // Keep the inner WebUI avatar button hidden so `RunWhenVisible()` stays
  // pending until the button is explicitly unhidden below.
  ASSERT_NO_FATAL_FAILURE(SetInnerAvatarButtonHidden(true));

  ASSERT_NO_FATAL_FAILURE(
      ExecuteSendTabToSelfFromTabContextMenu(/*tab_index=*/0));
  SendTabToSelfBubbleController* controller =
      SendTabToSelfBubbleController::FromWebContents(background_contents);
  ASSERT_TRUE(controller);
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->entry_point(), ShareEntryPoint::kTabMenu);

  ASSERT_NO_FATAL_FAILURE(UnhideAvatarButtonAndWaitForPopOut());
  ASSERT_NO_FATAL_FAILURE(WaitForBubbleShown(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_TRUE(bubble_view->IsSameAnchor(
      views::BubbleAnchor(BrowserElements::From(browser())->GetElement(
          kToolbarAvatarButtonElementId))));
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount",
      SendTabToSelfDeviceCount::kNoTargetDevicesBecauseSignedOut, 1);

  // Closing the promo releases the avatar pop-out so it overflows again.
  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseNow();
  destroyed_waiter.Wait();
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
}

// Verifies that if the user signs in while async WebUI `RunWhenVisible()` is
// pending, `ShowBubbleWithAvatarAnchor()` re-checks the display reason and
// aborts the stale sign-in promo cleanly without crashing or leaking overflow
// prevention.
IN_PROC_BROWSER_TEST_F(SendTabToSelfAvatarPillWebUIOverflowBrowserTest,
                       SignInWhileAvatarPopOutPendingCancelsPromo) {
  base::HistogramTester histogram_tester;
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);
  ASSERT_NO_FATAL_FAILURE(OverflowAvatarButton());
  ASSERT_NO_FATAL_FAILURE(SetInnerAvatarButtonHidden(true));

  controller->ShowBubble(ShareEntryPoint::kToolbarIcon);
  EXPECT_EQ(controller->entry_point(), ShareEntryPoint::kToolbarIcon);

  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);

  ASSERT_NO_FATAL_FAILURE(UnhideAvatarButtonAndWaitForPopOut());
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->entry_point(), std::nullopt);
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);
}

// Verifies that if the user signs in with no target devices while async WebUI
// `RunWhenVisible()` is pending for `kOfferSignIn`,
// `ShowBubbleWithAvatarAnchor()` aborts instead of morphing into
// `SendTabToSelfNoTargetDeviceBubbleView`.
IN_PROC_BROWSER_TEST_F(
    SendTabToSelfAvatarPillWebUIOverflowBrowserTest,
    SignInWithNoTargetDevicesWhileAvatarPopOutPendingCancelsPromo) {
  base::HistogramTester histogram_tester;
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);
  ASSERT_NO_FATAL_FAILURE(OverflowAvatarButton());
  ASSERT_NO_FATAL_FAILURE(SetInnerAvatarButtonHidden(true));

  controller->ShowBubble(ShareEntryPoint::kToolbarIcon);
  EXPECT_EQ(controller->entry_point(), ShareEntryPoint::kToolbarIcon);

  // Transition to another avatar-pill-anchored reason while pop-out is pending.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kInformNoTargetDevice);

  ASSERT_NO_FATAL_FAILURE(UnhideAvatarButtonAndWaitForPopOut());
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->entry_point(), std::nullopt);
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);
}

// Verifies that if the user signs out while async WebUI `RunWhenVisible()` is
// pending for `kInformNoTargetDevice`, `ShowBubbleWithAvatarAnchor()` aborts
// cleanly instead of morphing into a sign-in promo or crashing on a missing
// primary account.
IN_PROC_BROWSER_TEST_F(
    SendTabToSelfAvatarPillWebUIOverflowBrowserTest,
    SignOutWhileNoTargetDeviceAvatarPopOutPendingCancelsPromo) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kInformNoTargetDevice);

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);
  ASSERT_NO_FATAL_FAILURE(OverflowAvatarButton());
  ASSERT_NO_FATAL_FAILURE(SetInnerAvatarButtonHidden(true));

  controller->ShowBubble(ShareEntryPoint::kToolbarIcon);
  EXPECT_EQ(controller->entry_point(), ShareEntryPoint::kToolbarIcon);

  identity_test_env()->ClearPrimaryAccount();
  GetStubSyncService()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);

  ASSERT_NO_FATAL_FAILURE(UnhideAvatarButtonAndWaitForPopOut());
  EXPECT_TRUE(WaitForAvatarElementVisibility(false));
  EXPECT_FALSE(controller->IsBubbleShown());
  EXPECT_EQ(controller->entry_point(), std::nullopt);
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class SendTabToSelfNoTargetDeviceQrBubbleBrowserTest
    : public SendTabToSelfBubbleControllerBrowserTest {
 public:
  explicit SendTabToSelfNoTargetDeviceQrBubbleBrowserTest(
      bool qr_bubble_enabled = true,
      bool anchor_promos_to_avatar_pill = false) {
    std::vector<base::test::FeatureRef> enabled_features = {
        switches::kCrossDeviceSigninFromDesktop};
    std::vector<base::test::FeatureRef> disabled_features;
    if (qr_bubble_enabled) {
      enabled_features.push_back(
          switches::kCrossDeviceSigninFromDesktopFollowup);
    } else {
      disabled_features.push_back(
          switches::kCrossDeviceSigninFromDesktopFollowup);
    }
    if (anchor_promos_to_avatar_pill) {
      enabled_features.push_back(kSendTabToSelfAnchorPromosToProfilePill);
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    SendTabToSelfBubbleControllerBrowserTest::SetUpOnMainThread();
    primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
        "user@gmail.com", signin::ConsentLevel::kSignin);
    GetStubSyncService()->SetEntryPointDisplayReason(
        EntryPointDisplayReason::kInformNoTargetDevice);
  }

  views::Widget* ShowQrBubble(SendTabToSelfBubbleController* controller) {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         "CrossDeviceSigninQrBubbleViews");
    controller->ShowBubble(ShareEntryPoint::kToolbarIcon);
    return waiter.WaitIfNeededAndGet();
  }

 protected:
  AccountInfo primary_account_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that when no target device is available, `ShowBubble()` opens the
// cross-device QR code bubble and resets controller state when closed.
IN_PROC_BROWSER_TEST_F(SendTabToSelfNoTargetDeviceQrBubbleBrowserTest,
                       ShowsQrBubbleAndResetsStateOnClose) {
  base::HistogramTester histogram_tester;
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  views::Widget* bubble_widget = ShowQrBubble(controller);
  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), nullptr);
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.TargetDeviceCount",
                                      SendTabToSelfDeviceCount::kZeroDevices,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.SendTabToSelf",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseNow();
  destroyed_waiter.Wait();

  EXPECT_FALSE(controller->IsBubbleShown());
}

// Verifies that navigating to a new page keeps the cross-device QR code
// bubble open, matching other cross-device sign-in promos.
IN_PROC_BROWSER_TEST_F(SendTabToSelfNoTargetDeviceQrBubbleBrowserTest,
                       KeepsQrBubbleOpenOnNavigation) {
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  views::Widget* bubble_widget = ShowQrBubble(controller);
  ASSERT_TRUE(bubble_widget);

  ASSERT_TRUE(
      content::NavigateToURL(GetActiveWebContents(), GURL("chrome://flags")));
  EXPECT_FALSE(bubble_widget->IsClosed());
  EXPECT_TRUE(controller->IsBubbleShown());
}

// Verifies that when the primary account has a persistent auth error,
// `ShowBubble()` falls back to `SendTabToSelfNoTargetDeviceBubbleView`.
IN_PROC_BROWSER_TEST_F(SendTabToSelfNoTargetDeviceQrBubbleBrowserTest,
                       FallsBackToNoTargetDeviceBubbleOnAuthError) {
  base::HistogramTester histogram_tester;
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ShowToolbarBubble(controller);
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_NE(controller->send_tab_to_self_bubble_view(), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.SendTabToSelf",
      CrossDeviceSigninPromoShouldShowResult::kNotSignedIn, 1);
}

class SendTabToSelfNoTargetDeviceQrBubbleDisabledBrowserTest
    : public SendTabToSelfNoTargetDeviceQrBubbleBrowserTest {
 public:
  SendTabToSelfNoTargetDeviceQrBubbleDisabledBrowserTest()
      : SendTabToSelfNoTargetDeviceQrBubbleBrowserTest(
            /*qr_bubble_enabled=*/false) {}
};

// Verifies that when `switches::kCrossDeviceSigninFromDesktopFollowup` is
// disabled, `ShowBubble()` falls back to
// `SendTabToSelfNoTargetDeviceBubbleView` and still records the promo decision
// at the trigger.
IN_PROC_BROWSER_TEST_F(SendTabToSelfNoTargetDeviceQrBubbleDisabledBrowserTest,
                       FallsBackToNoTargetDeviceBubbleWhenFeatureDisabled) {
  base::HistogramTester histogram_tester;
  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ShowToolbarBubble(controller);
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_NE(controller->send_tab_to_self_bubble_view(), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.SendTabToSelf",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
}

class SendTabToSelfNoTargetDeviceQrBubbleWithAvatarAnchorBrowserTest
    : public SendTabToSelfNoTargetDeviceQrBubbleBrowserTest {
 public:
  SendTabToSelfNoTargetDeviceQrBubbleWithAvatarAnchorBrowserTest()
      : SendTabToSelfNoTargetDeviceQrBubbleBrowserTest(
            /*qr_bubble_enabled=*/true,
            /*anchor_promos_to_avatar_pill=*/true) {}
};

// Verifies that when both `kCrossDeviceSigninFromDesktopFollowup` and
// `kSendTabToSelfAnchorPromosToProfilePill` are enabled, the cross-device QR
// code bubble still takes precedence when eligible without popping out the
// Send Tab to Self toolbar button.
IN_PROC_BROWSER_TEST_F(
    SendTabToSelfNoTargetDeviceQrBubbleWithAvatarAnchorBrowserTest,
    QrBubbleTakesPrecedenceWhenAvatarAnchorEnabled) {
  PinnedActionTestAccessor accessor(browser(), kActionSendTabToSelf);
  ASSERT_FALSE(accessor.IsPinnedOrPoppedOut());

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  views::Widget* bubble_widget = ShowQrBubble(controller);
  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), nullptr);
  EXPECT_FALSE(accessor.IsPoppedOut());

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseNow();
  destroyed_waiter.Wait();
  EXPECT_FALSE(controller->IsBubbleShown());
}

// Verifies that when both `kCrossDeviceSigninFromDesktopFollowup` and
// `kSendTabToSelfAnchorPromosToProfilePill` are enabled and a persistent auth
// error prevents the QR code bubble, `SendTabToSelfNoTargetDeviceBubbleView`
// anchors to the avatar pill without popping out `kActionSendTabToSelf` and
// stays open across same-tab navigations.
IN_PROC_BROWSER_TEST_F(
    SendTabToSelfNoTargetDeviceQrBubbleWithAvatarAnchorBrowserTest,
    AuthErrorFallbackAnchorsToAvatarPillAndStaysOpenOnNavigation) {
  views::DisableActivationChangeHandlingForTests();
  PinnedActionTestAccessor accessor(browser(), kActionSendTabToSelf);
  ASSERT_FALSE(accessor.IsPinnedOrPoppedOut());

  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  SendTabToSelfBubbleController* controller =
      NavigateToUrlAndGetController(empty_url());
  ASSERT_TRUE(controller);

  ASSERT_NO_FATAL_FAILURE(ShowToolbarBubble(controller));
  LocationBarBubbleDelegateView* bubble_view =
      controller->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_FALSE(accessor.IsPoppedOut());
  EXPECT_TRUE(bubble_view->IsSameAnchor(ExpectedAvatarPillAnchor()));

  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), title1_url()));
  EXPECT_TRUE(controller->IsBubbleShown());
  EXPECT_EQ(controller->send_tab_to_self_bubble_view(), bubble_view);

  views::Widget* bubble_widget = bubble_view->GetWidget();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  controller->HideBubble();
  destroyed_waiter.Wait();
  EXPECT_FALSE(controller->IsBubbleShown());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

class SendTabToSelfContextMenuParamsTest
    : public SendTabToSelfBubbleControllerBrowserTest,
      public WithParamInterface<EntryPointDisplayReason> {
 public:
  SendTabToSelfContextMenuParamsTest() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    feature_list_.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
#endif
  }

 private:
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  base::test::ScopedFeatureList feature_list_;
#endif
};

// Verifies that the context menu offers a submenu or command item according to
// the device availability display reason.
IN_PROC_BROWSER_TEST_P(SendTabToSelfContextMenuParamsTest, VerifyMenuType) {
  const EntryPointDisplayReason display_reason = GetParam();
  const bool expect_submenu =
      display_reason == EntryPointDisplayReason::kOfferFeature;

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, GURL("about:blank")));

  StubSendTabToSelfSyncService* stts_sync_service = GetStubSyncService();
  ASSERT_TRUE(stts_sync_service);
  stts_sync_service->SetEntryPointDisplayReason(display_reason);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      TestRenderViewContextMenu::Create(web_contents, GURL("about:blank"));

  std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
      menu->GetMenuModelAndItemIndex(IDC_SEND_TAB_TO_SELF);
  ASSERT_TRUE(model_and_index.has_value());
  ui::MenuModel* model = model_and_index->first;
  size_t index = model_and_index->second;

  if (expect_submenu) {
    EXPECT_EQ(model->GetTypeAt(index), ui::MenuModel::TYPE_SUBMENU);
    EXPECT_NE(model->GetSubmenuModelAt(index), nullptr);
  } else {
    EXPECT_EQ(model->GetTypeAt(index), ui::MenuModel::TYPE_COMMAND);
    EXPECT_FALSE(model->GetSubmenuModelAt(index));
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    SendTabToSelfContextMenuParamsTest,
    Values(EntryPointDisplayReason::kOfferFeature,
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
           EntryPointDisplayReason::kOfferSignIn,
           EntryPointDisplayReason::kOfferReauth,
#endif
           EntryPointDisplayReason::kInformNoTargetDevice),
    [](const TestParamInfo<SendTabToSelfContextMenuParamsTest::ParamType>&
           info) { return DisplayReasonToString(info.param); });

}  // namespace

}  // namespace send_tab_to_self
