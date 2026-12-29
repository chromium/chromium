// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/account_switching_bubble.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/signin/account_switching_manager_factory.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/themes/theme_syncable_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/account_switching_confirmation_bubble.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button_state_manager.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_preview_data.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/browser/test_account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/test/test_sync_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_test.h"
#include "google_apis/gaia/gaia_auth_test_util.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/themes.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/client_view.h"

namespace {

constexpr char kBubbleWidgetName[] = "AccountSwitchingBubbleViews";
constexpr char kConfirmationBubbleWidgetName[] =
    "AccountSwitchingConfirmationBubbleViews";
constexpr char kPrimaryEmail[] = "primary@gmail.com";
constexpr char16_t kPrimaryEmail16[] = u"primary@gmail.com";
constexpr char kTargetEmail[] = "target@gmail.com";
constexpr char16_t kTargetEmail16[] = u"target@gmail.com";
constexpr char kThirdEmail[] = "third@gmail.com";

std::unique_ptr<KeyedService> CreateTestAccountPreviewDataService(
    content::BrowserContext*) {
  return std::make_unique<signin::TestAccountPreviewDataService>();
}

class AccountSwitchingBubbleBrowserTest : public SigninBrowserTestBase {
 public:
  AccountSwitchingBubbleBrowserTest() {
    feature_list_.InitWithFeatures(
        {switches::kEnableAccountPreviewData,
         switches::kEnableAccountPreviewSwitchingAccount},
        {});
  }

  ~AccountSwitchingBubbleBrowserTest() override = default;

  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);
    AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&CreateTestAccountPreviewDataService));
  }

  void SetUpEligibleAccounts() {
    primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
        kPrimaryEmail, signin::ConsentLevel::kSignin);
    primary_account_ = AccountInfo::Builder(primary_account_)
                           .SetFullName("Primary User")
                           .SetGivenName("Primary")
                           .Build();
    identity_test_env()->UpdateAccountInfoForAccount(primary_account_);

    target_account_ = identity_test_env()->MakeAccountAvailable(kTargetEmail);
    target_account_ =
        AccountInfo::Builder(target_account_)
            .SetFullName("Target User")
            .SetGivenName("Target")
            .SetAvatarImage(gfx::test::CreateImage(64, 64, SK_ColorBLUE))
            .Build();
    identity_test_env()->UpdateAccountInfoForAccount(target_account_);

    third_account_ = identity_test_env()->MakeAccountAvailable(kThirdEmail);

    const base::Time past_grace_period =
        base::Time::Now() -
        signin::AccountSwitchingManager::kPrimaryAccountSigninGracePeriod;
    SigninPrefs(*GetProfile()->GetPrefs())
        .SetChromeLastSigninTime(primary_account_.GetGaiaId(),
                                 past_grace_period);

    signin::AccountPreviewDataService::AccountPreviewPreference pref;
    pref.gaia_id = target_account_.GetGaiaId();
    pref.preferred_data_types.push_back(
        {syncer::PASSWORDS, signin::SyncDataQuartile::kAboveQ3});
    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
    GetTestAccountPreviewDataService()->SetPreferredAccountForSwitching(pref);

    signin::AccountPreviewData target_preview;
    target_preview.counts[syncer::PASSWORDS] = 36;
    target_preview.counts[syncer::BOOKMARKS] = 1234;
    GetTestAccountPreviewDataService()->SetPreviewDataForAccount(
        target_account_.GetGaiaId(), target_preview);

    AvatarToolbarButtonTestAccessor avatar_accessor(browser());
    if (avatar_accessor.GetState() != AvatarToolbarButtonState::kNormal) {
      GetAvatarButton()->ClearActiveStateForTesting();
    }
    ASSERT_TRUE(
        avatar_accessor.WaitForState(AvatarToolbarButtonState::kNormal));
    ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  }

  AvatarToolbarButtonInterface* GetAvatarButton() {
    ToolbarButtonProvider* provider = ToolbarButtonProvider::From(browser());
    return provider ? provider->GetAvatarToolbarButtonInterface() : nullptr;
  }

  void ExpectAvatarPillExpanded(bool expanded,
                                bool expect_empty_when_collapsed = true) {
    AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
    ASSERT_TRUE(avatar_button);
    AvatarToolbarButtonTestAccessor avatar_accessor(browser());
    EXPECT_EQ(avatar_button->HasExplicitButtonState(), expanded);
    const int pill_message_id =
        switches::IsAccountPreviewSwitchingAccountNewProfileArm()
            ? IDS_AVATAR_BUTTON_CREATE_PROFILE
            : IDS_AVATAR_BUTTON_SWITCH_ACCOUNT;
    const std::u16string switch_pill_text =
        l10n_util::GetStringUTF16(pill_message_id);
    if (expanded) {
      EXPECT_TRUE(avatar_accessor.WaitForText(switch_pill_text));
    } else if (expect_empty_when_collapsed) {
      EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
    } else {
      // Account mutations (such as signing in a replacement primary account or
      // entering a persistent auth error) can legitimately activate another
      // non-explicit state (e.g. `kOnSignin` or `kSigninPending`).
      EXPECT_TRUE(avatar_accessor.WaitForTextNotEqual(switch_pill_text));
    }
  }

  signin::TestAccountPreviewDataService* GetTestAccountPreviewDataService() {
    return static_cast<signin::TestAccountPreviewDataService*>(
        AccountPreviewDataServiceFactory::GetForProfile(GetProfile()));
  }

  signin::AccountSwitchingManager* GetAccountSwitchingManager() {
    return AccountSwitchingManagerFactory::GetForProfile(GetProfile());
  }

  AccountSwitchingBubbleData MakeBubbleData() const {
    AccountSwitchingBubbleData bubble_data;
    bubble_data.primary_account = primary_account_;
    bubble_data.target_account = target_account_;
    return bubble_data;
  }

  views::Widget* ShowPromoViaManagerAndWaitForBubble() {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kBubbleWidgetName);
    GetAccountSwitchingManager()->TriggerStartupEvaluationForTesting();
    EXPECT_TRUE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
    return waiter.WaitIfNeededAndGet();
  }

 protected:
  AccountInfo primary_account_;
  AccountInfo target_account_;
  AccountInfo third_account_;

 private:
  gfx::ScopedAnimationDurationScaleMode zero_duration_mode_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};
  base::test::ScopedFeatureList feature_list_;
  base::AutoReset<std::optional<base::TimeDelta>> startup_delay_override_{
      signin::AccountSwitchingManager::SetStartupEvaluationDelayForTesting(
          base::Days(1))};
};

class AccountSwitchingBubbleNewProfileArmBrowserTest
    : public AccountSwitchingBubbleBrowserTest {
 public:
  AccountSwitchingBubbleNewProfileArmBrowserTest() {
    arm_feature_list_.InitAndEnableFeatureWithParameters(
        switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "new_profile"}});
  }

 private:
  base::test::ScopedFeatureList arm_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       ShowBubbleRendersBothEmailsAndButtons) {
  SetUpEligibleAccounts();

  ExpectAvatarPillExpanded(false);

  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(bubble_widget->IsVisible());
  EXPECT_TRUE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  ExpectAvatarPillExpanded(true);

  views::WidgetDelegate* widget_delegate = bubble_widget->widget_delegate();
  ASSERT_TRUE(widget_delegate);
  EXPECT_TRUE(widget_delegate->ShouldShowCloseButton());
  EXPECT_EQ(widget_delegate->GetWindowTitle(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_PHONE));

  views::BubbleDialogDelegate* bubble_delegate =
      widget_delegate->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);
  EXPECT_FALSE(bubble_delegate->ShouldCloseOnDeactivate());
  EXPECT_EQ(bubble_delegate->arrow(), views::BubbleBorder::TOP_RIGHT);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  auto* tracker = views::ElementTrackerViews::GetInstance();

  auto* description = views::AsViewClass<views::Label>(tracker->GetUniqueView(
      kAccountSwitchingBubbleDescriptionElementId, context));
  ASSERT_TRUE(description);
  EXPECT_EQ(description->GetText(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_PHONE));

  auto* target_email_label =
      views::AsViewClass<views::Label>(tracker->GetUniqueView(
          kAccountSwitchingBubbleTargetAccountEmailElementId, context));
  ASSERT_TRUE(target_email_label);
  EXPECT_EQ(target_email_label->GetText(), kTargetEmail16);

  auto* target_counts_label =
      views::AsViewClass<views::Label>(tracker->GetUniqueView(
          kAccountSwitchingBubbleTargetAccountCountsElementId, context));
  ASSERT_TRUE(target_counts_label);
  EXPECT_EQ(target_counts_label->GetText(),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_COUNTS_SUMMARY,
                l10n_util::GetPluralStringFUTF16(
                    IDS_ACCOUNT_SWITCHING_BUBBLE_PASSWORDS_COUNT, 36),
                l10n_util::GetPluralStringFUTF16(IDS_BOOKMARKS_COUNT, 1234)));

  auto* footnote_label =
      views::AsViewClass<views::Label>(tracker->GetUniqueView(
          kAccountSwitchingBubbleFootnoteElementId, context));
  ASSERT_TRUE(footnote_label);
  EXPECT_EQ(footnote_label->GetText(),
            l10n_util::GetStringFUTF16(IDS_ACCOUNT_SWITCHING_BUBBLE_FOOTER,
                                       kPrimaryEmail16));

  EXPECT_GT(description->height(), 0);
  EXPECT_GT(target_email_label->height(), 0);
  EXPECT_GT(target_counts_label->height(), 0);
  EXPECT_GT(footnote_label->height(), 0);

  auto* accept_button =
      views::AsViewClass<views::MdTextButton>(tracker->GetUniqueView(
          kAccountSwitchingBubbleAcceptButtonElementId, context));
  ASSERT_TRUE(accept_button);
  EXPECT_EQ(accept_button->GetText(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_ACCEPT_BUTTON_LABEL));
  EXPECT_EQ(accept_button->GetStyle(), ui::ButtonStyle::kProminent);

  auto* decline_button =
      views::AsViewClass<views::MdTextButton>(tracker->GetUniqueView(
          kAccountSwitchingBubbleDeclineButtonElementId, context));
  ASSERT_TRUE(decline_button);
  EXPECT_EQ(decline_button->GetText(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_CANCEL_BUTTON_LABEL));
  EXPECT_EQ(decline_button->GetStyle(), ui::ButtonStyle::kTonal);

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  SigninViewController::From(browser())->CloseBubbleSignin();
  destroyed_waiter.Wait();
  ExpectAvatarPillExpanded(false);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       RendersCountsVariantsAndDeviceFormFactors) {
  SetUpEligibleAccounts();

  struct TestCase {
    sync_pb::SyncEnums_DeviceFormFactor form_factor;
    absl::flat_hash_map<syncer::DataType, size_t> counts;
    std::vector<signin::PreferredDataTypeInfo> preferred_data_types;
    std::u16string expected_title;
    int expected_body_id;
    std::optional<std::u16string> expected_counts_text;
  };
  const TestCase test_cases[] = {
      {
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET,
          .counts = {{syncer::PASSWORDS, 10}, {syncer::BOOKMARKS, 0}},
          .expected_title = l10n_util::GetStringUTF16(
              IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_TABLET),
          .expected_body_id =
              IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_TABLET,
          .expected_counts_text = l10n_util::GetPluralStringFUTF16(
              IDS_ACCOUNT_SWITCHING_BUBBLE_PASSWORDS_COUNT, 10),
      },
      {
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
          .counts = {{syncer::PASSWORDS, 20},
                     {syncer::BOOKMARKS, 1},
                     {syncer::EXTENSIONS, 5}},
          .preferred_data_types =
              {{.data_type = syncer::EXTENSIONS,
                .quartile = signin::SyncDataQuartile::kAboveQ3},
               {.data_type = syncer::BOOKMARKS,
                .quartile = signin::SyncDataQuartile::kMedianToQ3},
               {.data_type = syncer::PASSWORDS,
                .quartile = signin::SyncDataQuartile::kBelowQ1}},
          .expected_title = l10n_util::GetStringUTF16(
              IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_COMPUTER),
          .expected_body_id =
              IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_COMPUTER,
          .expected_counts_text = l10n_util::GetStringFUTF16(
              IDS_ACCOUNT_SWITCHING_BUBBLE_COUNTS_SUMMARY,
              l10n_util::GetPluralStringFUTF16(IDS_EXTENSIONS_COUNT, 5),
              l10n_util::GetPluralStringFUTF16(IDS_BOOKMARKS_COUNT, 1)),
      },
      {
          .form_factor = sync_pb::
              SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_UNSPECIFIED,
          .counts = {},
          .expected_title = l10n_util::GetStringUTF16(
              IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_OTHER_DEVICE),
          .expected_body_id =
              IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_OTHER_DEVICE,
          .expected_counts_text = std::nullopt,
      },
  };

  for (const TestCase& test_case : test_cases) {
    AccountSwitchingBubbleData bubble_data;
    bubble_data.primary_account = primary_account_;
    bubble_data.target_account = target_account_;
    bubble_data.target_counts = test_case.counts;
    bubble_data.target_preference.gaia_id = target_account_.GetGaiaId();
    bubble_data.target_preference.preferred_data_types =
        test_case.preferred_data_types;
    bubble_data.target_preference.other_device_info.form_factor =
        test_case.form_factor;

    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kBubbleWidgetName);
    base::ScopedClosureRunner close_handle =
        SigninViewController::From(browser())->ShowAccountSwitchingBubble(
            bubble_data, base::DoNothing());
    views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(bubble_widget);

    EXPECT_EQ(bubble_widget->widget_delegate()->GetWindowTitle(),
              test_case.expected_title);

    ui::ElementContext context =
        views::ElementTrackerViews::GetContextForWidget(bubble_widget);
    auto* tracker = views::ElementTrackerViews::GetInstance();

    auto* description = views::AsViewClass<views::Label>(tracker->GetUniqueView(
        kAccountSwitchingBubbleDescriptionElementId, context));
    ASSERT_TRUE(description);
    EXPECT_EQ(description->GetText(),
              l10n_util::GetStringUTF16(test_case.expected_body_id));

    views::View* counts_view = tracker->GetFirstMatchingView(
        kAccountSwitchingBubbleTargetAccountCountsElementId, context);
    if (test_case.expected_counts_text.has_value()) {
      ASSERT_NE(counts_view, nullptr);
      auto* counts_label = views::AsViewClass<views::Label>(counts_view);
      ASSERT_TRUE(counts_label);
      EXPECT_TRUE(counts_label->GetMultiLine());
      EXPECT_EQ(counts_label->GetText(), *test_case.expected_counts_text);
    } else {
      EXPECT_EQ(counts_view, nullptr);
    }

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    close_handle.RunAndReset();
    destroyed_waiter.Wait();
  }
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleNewProfileArmBrowserTest,
                       NewProfileArmUsesArmSpecificDescriptionAndPill) {
  SetUpEligibleAccounts();

  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  ExpectAvatarPillExpanded(true);

  views::WidgetDelegate* widget_delegate = bubble_widget->widget_delegate();
  ASSERT_TRUE(widget_delegate);
  EXPECT_EQ(widget_delegate->GetWindowTitle(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_PHONE));

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  auto* tracker = views::ElementTrackerViews::GetInstance();
  auto* description = views::AsViewClass<views::Label>(tracker->GetUniqueView(
      kAccountSwitchingBubbleDescriptionElementId, context));
  ASSERT_TRUE(description);
  EXPECT_EQ(description->GetText(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_PHONE));

  auto* accept_button =
      views::AsViewClass<views::LabelButton>(tracker->GetUniqueView(
          kAccountSwitchingBubbleAcceptButtonElementId, context));
  ASSERT_TRUE(accept_button);
  EXPECT_EQ(
      accept_button->GetText(),
      l10n_util::GetStringUTF16(
          IDS_SIGNIN_DICE_WEB_INTERCEPT_BUBBLE_CREATE_PROFILE_BUTTON_LABEL));

  auto* footnote_label =
      views::AsViewClass<views::Label>(tracker->GetUniqueView(
          kAccountSwitchingBubbleFootnoteElementId, context));
  ASSERT_TRUE(footnote_label);
  EXPECT_EQ(footnote_label->GetText(),
            l10n_util::GetStringFUTF16(IDS_ACCOUNT_SWITCHING_BUBBLE_FOOTER,
                                       kPrimaryEmail16));

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  SigninViewController::From(browser())->CloseBubbleSignin();
  destroyed_waiter.Wait();
  ExpectAvatarPillExpanded(false);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleNewProfileArmBrowserTest,
                       AcceptButtonStartsAsyncSwitchInManager) {
  SetUpEligibleAccounts();
  // Keep new-profile creation pending so the test only verifies the async
  // switch transition without spawning a real profile during teardown.
  GetAccountSwitchingManager()->SetNewProfileCreationCallbackForTesting(
      base::DoNothing());

  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  ExpectAvatarPillExpanded(true);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  auto* accept_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingBubbleAcceptButtonElementId, context));
  ASSERT_TRUE(accept_button);

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  views::test::ButtonTestApi(accept_button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();

  ExpectAvatarPillExpanded(false);
  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  EXPECT_TRUE(GetAccountSwitchingManager()->IsSwitchInProgressForTesting());
  EXPECT_EQ(
      identity_manager()->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
      primary_account_.GetAccountId());
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       AcceptButtonStartsSwitchInManager) {
  SetUpEligibleAccounts();

  base::HistogramTester histogram_tester;
  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  ASSERT_TRUE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  ExpectAvatarPillExpanded(true);
  histogram_tester.ExpectUniqueSample("Signin.AccountSwitchingPromo.ShownCount",
                                      1, 1);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  auto* accept_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingBubbleAcceptButtonElementId, context));
  ASSERT_TRUE(accept_button);

  views::NamedWidgetShownWaiter confirmation_waiter(
      views::test::AnyWidgetTestPasskey{}, kConfirmationBubbleWidgetName);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  views::test::ButtonTestApi(accept_button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();

  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  EXPECT_FALSE(GetAccountSwitchingManager()->IsSwitchInProgressForTesting());
  EXPECT_EQ(
      identity_manager()->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
      target_account_.GetAccountId());
  EXPECT_TRUE(identity_manager()->HasAccountWithRefreshToken(
      primary_account_.GetAccountId()));
  EXPECT_TRUE(
      SigninPrefs(*GetProfile()->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), target_account_.GetGaiaId()));
  EXPECT_EQ(SigninPrefs(*GetProfile()->GetPrefs())
                .GetAccountSwitchingPromoShownCount(
                    primary_account_.GetGaiaId(), target_account_.GetGaiaId()),
            1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kAccountSwitchingPromo, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      signin::AccountSwitchingPromoResult::kAccepted, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.AcceptedAtShownCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", true, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.BubbleDismissReason", 0);

  // Post-switch in-profile confirmation bubble and "Account changed" avatar
  // pill appear on the current browser window and collapse on "Got it".
  views::Widget* confirmation_widget = confirmation_waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(confirmation_widget);
  EXPECT_TRUE(confirmation_widget->IsVisible());
  AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
  ASSERT_TRUE(avatar_button);
  EXPECT_TRUE(avatar_button->HasExplicitButtonState());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_ACCOUNT_SWITCHED)));
  EXPECT_EQ(confirmation_widget->widget_delegate()->GetWindowTitle(),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_TITLE,
                kTargetEmail16));

  ui::ElementContext confirmation_context =
      views::ElementTrackerViews::GetContextForWidget(confirmation_widget);
  auto* got_it_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingConfirmationBubbleActionButtonElementId,
          confirmation_context));
  ASSERT_TRUE(got_it_button);
  views::test::WidgetDestroyedWaiter confirmation_destroyed(
      confirmation_widget);
  views::test::ButtonTestApi(got_it_button).NotifyClick(ui::test::TestEvent());
  confirmation_destroyed.Wait();

  EXPECT_FALSE(avatar_button->HasExplicitButtonState());
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       DeclineButtonRecordsExplicitDismissalInManager) {
  SetUpEligibleAccounts();

  base::HistogramTester histogram_tester;
  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  ASSERT_TRUE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  ExpectAvatarPillExpanded(true);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  auto* decline_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingBubbleDeclineButtonElementId, context));
  ASSERT_TRUE(decline_button);

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  views::test::ButtonTestApi(decline_button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();

  ExpectAvatarPillExpanded(false);
  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  EXPECT_FALSE(GetAccountSwitchingManager()->IsSwitchInProgressForTesting());
  EXPECT_EQ(SigninPrefs(*GetProfile()->GetPrefs())
                .GetAccountSwitchingPromoExplicitDismissalCount(
                    primary_account_.GetGaiaId(), target_account_.GetGaiaId()),
            1);
  EXPECT_FALSE(GetAccountSwitchingManager()->CanShowPromoForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      signin::AccountSwitchingPromoResult::kDeclined, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.BubbleDismissReason", 0);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       CloseButtonAndEscReportDismissedWithoutExplicitDecline) {
  SetUpEligibleAccounts();

  using DismissReason = signin::AccountSwitchingPromoBubbleDismissReason;
  const struct {
    views::Widget::ClosedReason close_reason;
    DismissReason expected_dismiss_reason;
  } kCases[] = {
      {views::Widget::ClosedReason::kCloseButtonClicked,
       DismissReason::kCloseButton},
      {views::Widget::ClosedReason::kEscKeyPressed, DismissReason::kEscapeKey},
  };
  for (const auto& test_case : kCases) {
    base::HistogramTester histogram_tester;
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kBubbleWidgetName);
    base::test::TestFuture<signin::AccountSwitchingPromoResult> result_future;
    base::ScopedClosureRunner close_handle =
        SigninViewController::From(browser())->ShowAccountSwitchingBubble(
            MakeBubbleData(), result_future.GetCallback());

    views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(bubble_widget);
    ExpectAvatarPillExpanded(true);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    bubble_widget->CloseWithReason(test_case.close_reason);
    destroyed_waiter.Wait();

    ExpectAvatarPillExpanded(false);
    EXPECT_EQ(result_future.Get(),
              signin::AccountSwitchingPromoResult::kDismissed);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitchingPromo.BubbleDismissReason",
        test_case.expected_dismiss_reason, 1);
  }

  // Also verify closing via the `X` button flows back into
  // `AccountSwitchingManager` as an ignore (not an explicit dismissal).
  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();

  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  EXPECT_FALSE(GetAccountSwitchingManager()->IsSwitchInProgressForTesting());
  EXPECT_EQ(SigninPrefs(*GetProfile()->GetPrefs())
                .GetAccountSwitchingPromoExplicitDismissalCount(
                    primary_account_.GetGaiaId(), target_account_.GetGaiaId()),
            0);
  EXPECT_EQ(SigninPrefs(*GetProfile()->GetPrefs())
                .GetAccountSwitchingPromoIgnoreCount(
                    primary_account_.GetGaiaId(), target_account_.GetGaiaId()),
            1);
  EXPECT_FALSE(GetAccountSwitchingManager()->CanShowPromoForTesting());
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       ClosesOnAccountInvalidationAndIgnoresUnrelatedChanges) {
  SetUpEligibleAccounts();

  auto show_and_verify_closes_ignored = [&](auto trigger) {
    base::HistogramTester histogram_tester;
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kBubbleWidgetName);
    base::test::TestFuture<signin::AccountSwitchingPromoResult> result_future;
    base::ScopedClosureRunner close_handle =
        SigninViewController::From(browser())->ShowAccountSwitchingBubble(
            MakeBubbleData(), result_future.GetCallback());
    views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(bubble_widget);
    ExpectAvatarPillExpanded(true);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    trigger();
    destroyed_waiter.Wait();
    ExpectAvatarPillExpanded(false, /*expect_empty_when_collapsed=*/false);
    EXPECT_EQ(result_future.Get(),
              signin::AccountSwitchingPromoResult::kIgnored);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitchingPromo.BubbleDismissReason",
        signin::AccountSwitchingPromoBubbleDismissReason::kAccountInvalidated,
        1);
  };

  // Unrelated third account token removal and transient errors on the target
  // account must not close the bubble.
  {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kBubbleWidgetName);
    base::test::TestFuture<signin::AccountSwitchingPromoResult> result_future;
    base::ScopedClosureRunner close_handle =
        SigninViewController::From(browser())->ShowAccountSwitchingBubble(
            MakeBubbleData(), result_future.GetCallback());
    views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(bubble_widget);

    identity_test_env()->RemoveRefreshTokenForAccount(
        third_account_.GetAccountId());
    EXPECT_TRUE(bubble_widget->IsVisible());
    EXPECT_FALSE(result_future.IsReady());

    identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
        target_account_.GetAccountId(),
        GoogleServiceAuthError::FromServiceUnavailable("transient"));
    EXPECT_TRUE(bubble_widget->IsVisible());
    EXPECT_FALSE(result_future.IsReady());
    ExpectAvatarPillExpanded(true);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    close_handle.RunAndReset();
    destroyed_waiter.Wait();
    ExpectAvatarPillExpanded(false);
    EXPECT_EQ(result_future.Get(),
              signin::AccountSwitchingPromoResult::kIgnored);
  }
  third_account_ = identity_test_env()->MakeAccountAvailable(kThirdEmail);
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      target_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

  // Primary account persistent auth error closes the bubble.
  show_and_verify_closes_ignored([&]() {
    identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
        primary_account_.GetAccountId(),
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  });
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

  // Target account persistent auth error closes the bubble.
  show_and_verify_closes_ignored([&]() {
    identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
        target_account_.GetAccountId(),
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  });
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      target_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

  // Primary account removed while keeping tokens closes the bubble.
  show_and_verify_closes_ignored([&]() {
    auto* mutator = identity_manager()->GetPrimaryAccountMutator();
    ASSERT_TRUE(mutator);
    ASSERT_TRUE(mutator->RemovePrimaryAccountButKeepTokens(
        signin_metrics::ProfileSignout::kSignoutForAccountSwitching));
  });
  auto* mutator = identity_manager()->GetPrimaryAccountMutator();
  ASSERT_EQ(mutator->SetPrimaryAccount(primary_account_.GetAccountId(),
                                       signin::ConsentLevel::kSignin,
                                       signin_metrics::AccessPoint::kStartPage),
            signin::PrimaryAccountMutator::PrimaryAccountError::kNoError);
  SigninPrefs(*GetProfile()->GetPrefs())
      .SetChromeLastSigninTime(primary_account_.GetGaiaId(),
                               base::Time::Now() -
                                   signin::AccountSwitchingManager::
                                       kPrimaryAccountSigninGracePeriod);

  // Target refresh token removed closes the bubble.
  show_and_verify_closes_ignored([&]() {
    identity_test_env()->RemoveRefreshTokenForAccount(
        target_account_.GetAccountId());
  });
  target_account_ = identity_test_env()->MakeAccountAvailable(kTargetEmail);

  // Primary account cleared while shown via AccountSwitchingManager closes the
  // bubble and clears the active promo state.
  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  ExpectAvatarPillExpanded(true);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  identity_test_env()->ClearPrimaryAccount();
  destroyed_waiter.Wait();
  ExpectAvatarPillExpanded(false);
  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());

  // Primary refresh token removed closes the bubble.
  primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
      kPrimaryEmail, signin::ConsentLevel::kSignin);
  target_account_ = identity_test_env()->MakeAccountAvailable(kTargetEmail);
  show_and_verify_closes_ignored([&]() {
    identity_test_env()->RemoveRefreshTokenForAccount(
        primary_account_.GetAccountId());
  });
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       ClosingBrowserWindowReportsIgnoredToManager) {
  SetUpEligibleAccounts();

  base::HistogramTester histogram_tester;
  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  ASSERT_TRUE(GetAccountSwitchingManager()->IsPromoActiveForTesting());

  // Keep a second browser window open so closing `browser()` does not start
  // browser process shutdown.
  BrowserWindowInterface* other_browser = CreateBrowser(GetProfile());
  ASSERT_TRUE(other_browser);

  CloseBrowserSynchronously(browser());

  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  EXPECT_FALSE(GetAccountSwitchingManager()->IsSwitchInProgressForTesting());
  EXPECT_FALSE(GetAccountSwitchingManager()->CanShowPromoForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      signin::AccountSwitchingPromoResult::kIgnored, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.BubbleDismissReason",
      signin::AccountSwitchingPromoBubbleDismissReason::kOther, 1);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       ManagerShutdownClosesBubbleWithoutThrottling) {
  SetUpEligibleAccounts();

  base::HistogramTester histogram_tester;
  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  ASSERT_TRUE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  ExpectAvatarPillExpanded(true);

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  GetAccountSwitchingManager()->Shutdown();
  destroyed_waiter.Wait();

  ExpectAvatarPillExpanded(false);
  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  EXPECT_TRUE(GetAccountSwitchingManager()->CanShowPromoForTesting());
  EXPECT_EQ(SigninPrefs(*GetProfile()->GetPrefs())
                .GetAccountSwitchingPromoIgnoreCount(
                    primary_account_.GetGaiaId(), target_account_.GetGaiaId()),
            0);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      signin::AccountSwitchingPromoResult::kIgnored, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.BubbleDismissReason",
      signin::AccountSwitchingPromoBubbleDismissReason::kOther, 1);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       AvatarPillAccessibilityAndClickDismissesBubble) {
  SetUpEligibleAccounts();

  AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
  ASSERT_TRUE(avatar_button);
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  const std::u16string normal_accessibility_label =
      avatar_accessor.GetAccessibilityLabel();
  ASSERT_FALSE(normal_accessibility_label.empty());
  EXPECT_TRUE(
      avatar_accessor.WaitForAccessibilityDescription(std::u16string()));
  ExpectAvatarPillExpanded(false);

  // Verify `SetExplicitButtonState()` does not fire a delayed screen-reader
  // alert announcement (since the anchored prompt dialog itself takes focus),
  // sets the accessible name to "Switch account?" with the profile/account
  // tooltip as the accessible description, and dismisses the bubble without
  // opening the Profile Menu when clicked.
  base::MockCallback<base::OnceCallback<void(std::u16string)>>
      announce_callback;
  EXPECT_CALL(announce_callback, Run).Times(0);
  avatar_button->SetAnnounceCallbackForTesting(announce_callback.Get());

  {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kBubbleWidgetName);
    base::test::TestFuture<signin::AccountSwitchingPromoResult> result_future;
    base::ScopedClosureRunner close_handle =
        SigninViewController::From(browser())->ShowAccountSwitchingBubble(
            MakeBubbleData(), result_future.GetCallback());
    views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(bubble_widget);

    ExpectAvatarPillExpanded(true);
    const std::u16string pill_text =
        l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_SWITCH_ACCOUNT);
    EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(pill_text));
    EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(
        normal_accessibility_label));

    // Wait past `AvatarToolbarButtonInterface::kAccessibilityAnnouncementDelay`
    // (500ms) to verify no delayed alert announcement was posted.
    base::RunLoop announce_wait_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, announce_wait_loop.QuitClosure(), base::Milliseconds(550));
    announce_wait_loop.Run();
    testing::Mock::VerifyAndClearExpectations(&announce_callback);

    base::HistogramTester histogram_tester;
    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    avatar_accessor.Click();
    destroyed_waiter.Wait();

    ExpectAvatarPillExpanded(false);
    EXPECT_TRUE(
        avatar_accessor.WaitForAccessibilityLabel(normal_accessibility_label));
    EXPECT_TRUE(
        avatar_accessor.WaitForAccessibilityDescription(std::u16string()));
    EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
    EXPECT_EQ(result_future.Get(),
              signin::AccountSwitchingPromoResult::kDismissed);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitchingPromo.BubbleDismissReason",
        signin::AccountSwitchingPromoBubbleDismissReason::kAvatarPill, 1);
  }

  // Pressing the expanded pill via accelerator while shown through
  // `AccountSwitchingManager` also dismisses the bubble (recording an ignore,
  // not an explicit decline) without opening the Profile Menu.
  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);
  ExpectAvatarPillExpanded(true);

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  avatar_button->ButtonPressed(/*is_source_accelerator=*/true);
  destroyed_waiter.Wait();

  ExpectAvatarPillExpanded(false);
  EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  EXPECT_FALSE(GetAccountSwitchingManager()->IsSwitchInProgressForTesting());
  EXPECT_EQ(SigninPrefs(*GetProfile()->GetPrefs())
                .GetAccountSwitchingPromoExplicitDismissalCount(
                    primary_account_.GetGaiaId(), target_account_.GetGaiaId()),
            0);
  EXPECT_EQ(SigninPrefs(*GetProfile()->GetPrefs())
                .GetAccountSwitchingPromoIgnoreCount(
                    primary_account_.GetGaiaId(), target_account_.GetGaiaId()),
            1);
  EXPECT_FALSE(GetAccountSwitchingManager()->CanShowPromoForTesting());

  // Once the pill has collapsed, clicking the avatar button restores its
  // default action of opening the Profile Menu (which resolves promo info
  // asynchronously before showing).
  avatar_accessor.Click();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return ProfileMenuCoordinator::From(browser())->IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       CloseNowInvokesOnCloseAndClearsControllerState) {
  SetUpEligibleAccounts();

  base::HistogramTester histogram_tester;
  SigninViewController* controller = SigninViewController::From(browser());
  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                       kBubbleWidgetName);
  base::test::TestFuture<signin::AccountSwitchingPromoResult> result_future;
  base::ScopedClosureRunner close_handle =
      controller->ShowAccountSwitchingBubble(MakeBubbleData(),
                                             result_future.GetCallback());
  views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(bubble_widget);
  base::WeakPtr<views::Widget> weak_widget = bubble_widget->GetWeakPtr();
  ExpectAvatarPillExpanded(true);
  EXPECT_TRUE(controller->ShowsOrHasPendingBubble());

  // `Widget::CloseNow()` destroys the delegate before invoking
  // `override_close_`, and must still invoke `on_close` so
  // `SigninViewController` releases and deletes the widget.
  bubble_widget->CloseNow();
  EXPECT_FALSE(controller->ShowsOrHasPendingBubble());
  ExpectAvatarPillExpanded(false);
  EXPECT_EQ(result_future.Get(), signin::AccountSwitchingPromoResult::kIgnored);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.BubbleDismissReason",
      signin::AccountSwitchingPromoBubbleDismissReason::kOther, 1);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_widget; }));
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleBrowserTest,
                       LateInteractionsBeforeDeferredDeletionDoNotCrash) {
  SetUpEligibleAccounts();

  enum class CloseTrigger { kAvatarPill, kAccountInvalidation };
  enum class LateAction { kEscape, kAccept, kDecline, kCloseButton };
  using DismissReason = signin::AccountSwitchingPromoBubbleDismissReason;

  SigninViewController* controller = SigninViewController::From(browser());
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  for (CloseTrigger trigger :
       {CloseTrigger::kAvatarPill, CloseTrigger::kAccountInvalidation}) {
    for (LateAction action : {LateAction::kEscape, LateAction::kAccept,
                              LateAction::kDecline, LateAction::kCloseButton}) {
      SCOPED_TRACE(testing::Message()
                   << "trigger=" << static_cast<int>(trigger)
                   << " action=" << static_cast<int>(action));
      base::HistogramTester histogram_tester;
      views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                           kBubbleWidgetName);
      base::test::TestFuture<signin::AccountSwitchingPromoResult> result_future;
      base::ScopedClosureRunner close_handle =
          controller->ShowAccountSwitchingBubble(MakeBubbleData(),
                                                 result_future.GetCallback());
      views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
      ASSERT_TRUE(bubble_widget);
      base::WeakPtr<views::Widget> weak_widget = bubble_widget->GetWeakPtr();
      ExpectAvatarPillExpanded(true);

      // Look up buttons before closing because hiding the widget removes them
      // from `ElementTrackerViews`.
      ui::ElementContext context =
          views::ElementTrackerViews::GetContextForWidget(bubble_widget);
      auto* tracker = views::ElementTrackerViews::GetInstance();
      auto* accept_button =
          views::AsViewClass<views::LabelButton>(tracker->GetUniqueView(
              kAccountSwitchingBubbleAcceptButtonElementId, context));
      auto* decline_button =
          views::AsViewClass<views::LabelButton>(tracker->GetUniqueView(
              kAccountSwitchingBubbleDeclineButtonElementId, context));
      ASSERT_TRUE(accept_button);
      ASSERT_TRUE(decline_button);

      views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
      switch (trigger) {
        case CloseTrigger::kAvatarPill:
          avatar_accessor.Click();
          break;
        case CloseTrigger::kAccountInvalidation:
          identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
              target_account_.GetAccountId(),
              GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                  GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                      UNKNOWN));
          break;
      }

      // `SigninViewController` hides the widget synchronously and defers
      // destruction via `DeleteSoon()`, while `ui::DialogModel` stays alive.
      ASSERT_TRUE(weak_widget);
      EXPECT_FALSE(weak_widget->IsVisible());
      ASSERT_FALSE(weak_widget->IsClosed());
      EXPECT_FALSE(controller->ShowsOrHasPendingBubble());
      EXPECT_TRUE(result_future.IsReady());

      switch (action) {
        case LateAction::kEscape:
          EXPECT_TRUE(weak_widget->client_view()->AcceleratorPressed(
              ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)));
          break;
        case LateAction::kAccept:
          views::test::ButtonTestApi(accept_button)
              .NotifyClick(ui::test::TestEvent());
          break;
        case LateAction::kDecline:
          views::test::ButtonTestApi(decline_button)
              .NotifyClick(ui::test::TestEvent());
          break;
        case LateAction::kCloseButton:
          weak_widget->CloseWithReason(
              views::Widget::ClosedReason::kCloseButtonClicked);
          break;
      }
      if (weak_widget) {
        EXPECT_TRUE(weak_widget->IsClosed());
      }

      destroyed_waiter.Wait();
      EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_widget; }));

      const bool is_pill = trigger == CloseTrigger::kAvatarPill;
      EXPECT_EQ(result_future.Get(),
                is_pill ? signin::AccountSwitchingPromoResult::kDismissed
                        : signin::AccountSwitchingPromoResult::kIgnored);
      histogram_tester.ExpectUniqueSample(
          "Signin.AccountSwitchingPromo.BubbleDismissReason",
          is_pill ? DismissReason::kAvatarPill
                  : DismissReason::kAccountInvalidated,
          1);
      ExpectAvatarPillExpanded(false, /*expect_empty_when_collapsed=*/is_pill);

      if (!is_pill) {
        identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
            target_account_.GetAccountId(),
            GoogleServiceAuthError::AuthErrorNone());
      }
    }
  }
}

IN_PROC_BROWSER_TEST_F(
    AccountSwitchingBubbleBrowserTest,
    SynchronousWidgetDestructionInOnCloseReportsExpectedResult) {
  SetUpEligibleAccounts();

  using DismissReason = signin::AccountSwitchingPromoBubbleDismissReason;
  AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
  ASSERT_TRUE(avatar_button);

  auto run_case = [&](const char* label, auto trigger_close,
                      views::Widget::ClosedReason expected_close_reason,
                      signin::AccountSwitchingPromoResult expected_result,
                      DismissReason expected_dismiss_reason,
                      bool expect_destroyed_before_result,
                      bool expect_empty_pill_when_collapsed = true) {
    SCOPED_TRACE(label);
    base::HistogramTester histogram_tester;
    base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner>
        anchor_future;
    avatar_button->RunWhenVisible(anchor_future.GetCallback());
    auto [anchor, keep_visible] = anchor_future.Take();
    ASSERT_FALSE(anchor.IsNull());

    std::unique_ptr<views::Widget> widget;
    std::optional<views::Widget::ClosedReason> observed_close_reason;
    std::optional<signin::AccountSwitchingPromoResult> observed_result;
    bool widget_destroyed_when_result_ran = false;

    widget = CreateAccountSwitchingBubble(
        *identity_manager(), *avatar_button, anchor, std::move(keep_visible),
        MakeBubbleData(),
        base::BindLambdaForTesting(
            [&](signin::AccountSwitchingPromoResult result) {
              widget_destroyed_when_result_ran = (widget == nullptr);
              observed_result = result;
            }),
        base::BindLambdaForTesting([&](views::Widget::ClosedReason reason) {
          observed_close_reason = reason;
          widget.reset();
        }));
    ASSERT_TRUE(widget);
    widget->Show();
    ExpectAvatarPillExpanded(true);

    trigger_close(widget.get());

    EXPECT_EQ(widget, nullptr);
    EXPECT_EQ(observed_close_reason, expected_close_reason);
    EXPECT_EQ(observed_result, expected_result);
    EXPECT_EQ(widget_destroyed_when_result_ran, expect_destroyed_before_result);
    ExpectAvatarPillExpanded(false, expect_empty_pill_when_collapsed);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitchingPromo.BubbleDismissReason",
        expected_dismiss_reason, 1);
  };

  run_case(
      "avatar_pill",
      [&](views::Widget*) {
        avatar_button->ButtonPressed(/*is_source_accelerator=*/false);
      },
      views::Widget::ClosedReason::kUnspecified,
      signin::AccountSwitchingPromoResult::kDismissed,
      DismissReason::kAvatarPill, /*expect_destroyed_before_result=*/true);

  run_case(
      "account_invalidation",
      [&](views::Widget*) {
        identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
            target_account_.GetAccountId(),
            GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
      },
      views::Widget::ClosedReason::kUnspecified,
      signin::AccountSwitchingPromoResult::kIgnored,
      DismissReason::kAccountInvalidated,
      /*expect_destroyed_before_result=*/true,
      /*expect_empty_pill_when_collapsed=*/false);
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      target_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

  run_case(
      "close_button",
      [](views::Widget* widget) {
        widget->CloseWithReason(
            views::Widget::ClosedReason::kCloseButtonClicked);
      },
      views::Widget::ClosedReason::kCloseButtonClicked,
      signin::AccountSwitchingPromoResult::kDismissed,
      DismissReason::kCloseButton, /*expect_destroyed_before_result=*/true);

  run_case(
      "escape_key",
      [](views::Widget* widget) {
        widget->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
      },
      views::Widget::ClosedReason::kEscKeyPressed,
      signin::AccountSwitchingPromoResult::kDismissed,
      DismissReason::kEscapeKey, /*expect_destroyed_before_result=*/true);

  run_case(
      "unspecified",
      [](views::Widget* widget) {
        widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
      },
      views::Widget::ClosedReason::kUnspecified,
      signin::AccountSwitchingPromoResult::kIgnored, DismissReason::kOther,
      /*expect_destroyed_before_result=*/true);

  // `CloseNow()` fires `OnDialogDestroying()` (and therefore `result_callback`)
  // before `OnNativeWidgetDestroyed()` invokes `on_close`.
  run_case(
      "close_now", [](views::Widget* widget) { widget->CloseNow(); },
      views::Widget::ClosedReason::kUnspecified,
      signin::AccountSwitchingPromoResult::kIgnored, DismissReason::kOther,
      /*expect_destroyed_before_result=*/false);
}

class AccountSwitchingBubbleNewProfileArmCreationBrowserTest
    : public AccountSwitchingBubbleNewProfileArmBrowserTest {
 public:
  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    AccountSwitchingBubbleNewProfileArmBrowserTest::
        OnWillCreateBrowserContextServices(context);
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));
  }

  void SetUpOnMainThread() override {
    AccountSwitchingBubbleNewProfileArmBrowserTest::SetUpOnMainThread();
    EnableAutomaticIssueOfAccessTokensForAllProfiles();
    test_url_loader_factory()->SetInterceptor(base::BindLambdaForTesting(
        [this, factory = test_url_loader_factory()](
            const network::ResourceRequest& request) {
          const std::string path = request.url.GetPath();
          if (path == "/GetCheckConnectionInfo") {
            factory->AddResponse(request.url.spec(), "[]");
          } else if (path == "/ListAccounts") {
            std::vector<gaia::CookieParams> accounts;
            if (!primary_account_.IsEmpty()) {
              accounts.push_back({std::string(primary_account_.GetEmail()),
                                  primary_account_.GetGaiaId(),
                                  /*valid=*/true, /*signed_out=*/false,
                                  /*verified=*/true});
            }
            if (!target_account_.IsEmpty()) {
              accounts.push_back({std::string(target_account_.GetEmail()),
                                  target_account_.GetGaiaId(),
                                  /*valid=*/true, /*signed_out=*/false,
                                  /*verified=*/true});
            }
            factory->AddResponse(
                request.url.spec(),
                gaia::CreateListAccountsResponseInBinaryFormat(accounts));
          } else if (path == "/oauth/multilogin") {
            factory->AddResponse(request.url.spec(),
                                 R"()]}'{"status":"OK","cookies":[]})");
          }
        }));
  }

  void TearDownOnMainThread() override {
    test_url_loader_factory()->SetInterceptor({});
    AccountSwitchingBubbleNewProfileArmBrowserTest::TearDownOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(AccountSwitchingBubbleNewProfileArmCreationBrowserTest,
                       AcceptButtonExecutesProfileCreationAndCompletesSwitch) {
  SetUpEligibleAccounts();

  base::HistogramTester histogram_tester;
  views::Widget* bubble_widget = ShowPromoViaManagerAndWaitForBubble();
  ASSERT_TRUE(bubble_widget);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  auto* accept_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingBubbleAcceptButtonElementId, context));
  ASSERT_TRUE(accept_button);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  views::test::ButtonTestApi(accept_button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();

  EXPECT_FALSE(GetAccountSwitchingManager()->IsPromoActiveForTesting());
  EXPECT_TRUE(GetAccountSwitchingManager()->IsSwitchInProgressForTesting());

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  Profile* new_profile = new_browser->GetProfile();
  ASSERT_NE(new_profile, GetProfile());

  SigninViewController* new_controller =
      SigninViewController::From(new_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return new_controller->ShowsModalDialog(); }));
  EXPECT_TRUE(GetAccountSwitchingManager()->IsSwitchInProgressForTesting());

  // While the new profile's conditional FRE is active (before the confirmation
  // bubble appears), the avatar pill must not show "Making Chrome yours".
  AvatarToolbarButtonTestAccessor new_avatar_accessor(new_browser);
  EXPECT_EQ(new_avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_TRUE(new_avatar_accessor.WaitForText(std::u16string()));

  views::NamedWidgetShownWaiter confirmation_waiter(
      views::test::AnyWidgetTestPasskey{}, kConfirmationBubbleWidgetName);
  ThemeService* new_theme_service =
      ThemeServiceFactory::GetForProfile(new_profile);
  new_theme_service->SetUserColorAndBrowserColorVariant(
      SK_ColorGREEN, ui::mojom::BrowserColorVariant::kTonalSpot);
  new_theme_service->GetThemeSyncableService()->NotifyOnSyncStartedForTesting(
      ThemeSyncableService::ThemeSyncState::kApplied);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetAccountSwitchingManager()->IsSwitchInProgressForTesting();
  }));
  EXPECT_TRUE(
      SigninPrefs(*GetProfile()->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), target_account_.GetGaiaId()));
  EXPECT_EQ(SigninPrefs(*GetProfile()->GetPrefs())
                .GetAccountSwitchingPromoShownCount(
                    primary_account_.GetGaiaId(), target_account_.GetGaiaId()),
            1);
  EXPECT_FALSE(GetAccountSwitchingManager()->CanShowPromoForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      signin::AccountSwitchingPromoResult::kAccepted, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", true, 1);

  // Post-creation new-profile confirmation bubble and "Profile created" avatar
  // pill appear on the newly created profile's browser window.
  views::Widget* confirmation_widget = confirmation_waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(confirmation_widget);
  EXPECT_TRUE(confirmation_widget->IsVisible());
  EXPECT_TRUE(new_controller->IsShowingBubbleWidget(confirmation_widget));
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());

  ToolbarButtonProvider* new_provider =
      ToolbarButtonProvider::From(new_browser);
  ASSERT_TRUE(new_provider);
  AvatarToolbarButtonInterface* new_avatar_button =
      new_provider->GetAvatarToolbarButtonInterface();
  ASSERT_TRUE(new_avatar_button);
  EXPECT_TRUE(new_avatar_button->HasExplicitButtonState());
  EXPECT_TRUE(new_avatar_accessor.WaitForText(
      l10n_util::GetStringUTF16(IDS_AVATAR_BUTTON_PROFILE_CREATED)));
  EXPECT_EQ(confirmation_widget->widget_delegate()->GetWindowTitle(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_NEW_PROFILE_CONFIRMATION_BUBBLE_TITLE));

  ui::ElementContext confirmation_context =
      views::ElementTrackerViews::GetContextForWidget(confirmation_widget);
  auto* close_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingConfirmationBubbleActionButtonElementId,
          confirmation_context));
  ASSERT_TRUE(close_button);
  views::test::WidgetDestroyedWaiter confirmation_destroyed(
      confirmation_widget);
  views::test::ButtonTestApi(close_button).NotifyClick(ui::test::TestEvent());
  confirmation_destroyed.Wait();

  EXPECT_FALSE(new_avatar_button->HasExplicitButtonState());
  EXPECT_TRUE(new_avatar_accessor.WaitForText(std::u16string()));
  EXPECT_FALSE(new_controller->ShowsOrHasPendingBubble());
}

}  // namespace
