// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/toasts/toast_service.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/enum_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/action_variants_reader.h"
#include "base/test/metrics/histogram_enum_reader.h"
#include "base/test/metrics/histogram_variants_reader.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/timer/timer.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/api/toast_registry.h"
#include "chrome/browser/ui/toasts/api/toast_specification.h"
#include "chrome/browser/ui/toasts/test/mock_toast_controller.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toasts/toast_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/multistep_filter/core/features.h"
#include "components/safe_browsing/core/common/features.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/base_window.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace {

using ToastIdEnumSet = base::EnumSet<ToastId>;

// Toast IDs that have been deprecated and no longer have a registered
// specification.
constexpr auto kDeprecatedToastIds =
    std::to_array<std::underlying_type_t<ToastId>>(
        {/*kLensOverlay=*/4, /*kAddedToComparisonTable=*/6,
         /*kClearBrowsingData=*/7, /*kPlusAddressOverride=*/8,
         /*kTabGroupSyncTabRemoved=*/12, /*kTabGroupSyncUserJoined=*/13,
         /*kTabGroupSyncRemovedFromGroup=*/14,
         /*kTabGroupSharingVersionUpToDate=*/19, /*kRecordReplay=*/29,
         /*kMultistepFilterSuggestion=*/31,
         /*kMultistepFilterSuggestionRecent=*/32,
         /*kAtMemorySpiiFetchErrorMessage=*/55});

ToastIdEnumSet GetNonDeprecatedToastIds() {
  auto result = ToastIdEnumSet::All();
  for (auto toast_id : kDeprecatedToastIds) {
    result.Remove(static_cast<ToastId>(toast_id));
  }
  return result;
}

ToastIdEnumSet GetActiveToastIds() {
  auto result = GetNonDeprecatedToastIds();
#if BUILDFLAG(IS_CHROMEOS)
  result.Remove(ToastId::kDefaultBrowserUpdateSuccess);
#endif
#if !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_LINUX)
  result.Remove(ToastId::kScheduledRestartOnIdle);
#endif
  return result;
}

class ToastServiceBrowserTest : public InProcessBrowserTest {
 public:
  void SetUp() override {
    feature_list_.InitWithFeaturesAndParameters(
        {{autofill::features::kAutofillAiWalletPrivatePasses, {}},
         {safe_browsing::kEsbAsASyncedSetting, {}},
         {features::kGlicActorUi, {{features::kGlicActorUiToastName, "true"}}},
         {multistep_filter::kMultistepFilter, {}},
         {features::kIndigo, {}},
         {autofill::features::kAutofillAmbientAutofill, {}},
         {autofill::features::kAutofillAmbientAutofillSuppression, {}},
         {dictation::kDictation, {}},
         {ttc::kTtc, {}}},
        /*disabled_features*/ {});
    InProcessBrowserTest::SetUp();
  }

 protected:
  BrowserWindowInterface* CreateAppPopupBrowser(Profile* profile) {
    BrowserWindowInterface* const app_popup_browser =
        CreateBrowserWindow(BrowserWindowCreateParams::CreateForAppPopup(
            "test_app_name", /*trusted_source=*/false, gfx::Rect(), profile,
            /*user_gesture=*/false));
    AddBlankTabAndShow(app_popup_browser);
    return app_popup_browser;
  }

  void VerifyShowAndCloseToasts(BrowserWindowInterface* browser_window) {
    ToastController* const toast_controller =
        ToastController::From(browser_window);
    ASSERT_TRUE(toast_controller);

    const gfx::Rect window_bounds = browser_window->GetWindow()->GetBounds();
    auto expect_toast_shown = [&](ToastId toast_id,
                                  base::test::TestFuture<void>& closed) {
      ToastParams params(toast_id);
      params.toast_close_callback =
          base::ScopedClosureRunner(closed.GetCallback());
      EXPECT_TRUE(toast_controller->MaybeShowToast(std::move(params)));
      EXPECT_TRUE(toast_controller->IsShowingToast());
      EXPECT_EQ(toast_controller->GetCurrentToastId(), toast_id);

      views::Widget* const widget =
          toast_controller->GetToastWidgetForTesting();
      ASSERT_TRUE(widget);
      EXPECT_TRUE(widget->IsVisible());
      toasts::ToastView* const toast_view =
          toast_controller->GetToastViewForTesting();
      ASSERT_TRUE(toast_view);

      const gfx::Rect toast_bounds = toast_view->GetBoundsInScreen();
      EXPECT_GE(toast_bounds.x(), window_bounds.x());
      EXPECT_LE(toast_bounds.right(), window_bounds.right());
    };

    // Tab-scoped toast (anchored to MultiContentsView) closes on timer expiry.
    base::test::TestFuture<void> tab_toast_closed;
    ASSERT_NO_FATAL_FAILURE(
        expect_toast_shown(ToastId::kLinkCopied, tab_toast_closed));
    toast_controller->GetToastCloseTimerForTesting()->FireNow();
    EXPECT_TRUE(tab_toast_closed.Wait());
    EXPECT_FALSE(toast_controller->IsShowingToast());

    // Global-scoped toast (anchored to TopContainerView) runs its close
    // callback when dismissed.
    base::test::TestFuture<void> global_toast_closed;
    ASSERT_NO_FATAL_FAILURE(
        expect_toast_shown(ToastId::kNonMilestoneUpdate, global_toast_closed));
    toast_controller->GetToastWidgetForTesting()->CloseNow();
    EXPECT_TRUE(global_toast_closed.Wait());
    EXPECT_FALSE(toast_controller->IsShowingToast());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that all ToastIds are registered with the toast registry owned by
// the toast service.
IN_PROC_BROWSER_TEST_F(ToastServiceBrowserTest, RegisterAllToastIds) {
  ToastService* const toast_service = ToastService::From(browser());
  const ToastRegistry* const toast_registry = toast_service->toast_registry();

  for (ToastId id : GetActiveToastIds()) {
    EXPECT_NE(toast_registry->GetToastSpecification(id), nullptr);
  }
}

// Verifies that every ToastId (including deprecated entries) has an entry in
// the ToastId enum in //tools/metrics/histograms/metadata/toasts/enums.xml.
IN_PROC_BROWSER_TEST_F(ToastServiceBrowserTest, AllToastIdsInEnumsXml) {
  std::optional<base::HistogramEnumEntryMap> enum_entries;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    enum_entries = base::ReadEnumFromEnumsXml("ToastId", "toasts");
  }
  ASSERT_TRUE(enum_entries.has_value())
      << "Failed to read ToastId enum from "
         "//tools/metrics/histograms/metadata/toasts/enums.xml";

  for (ToastId id : ToastIdEnumSet::All()) {
    EXPECT_TRUE(enum_entries->contains(std::to_underlying(id)))
        << "ToastId (" << std::to_underlying(id)
        << ") is missing from the ToastId enum in "
           "//tools/metrics/histograms/metadata/toasts/enums.xml";
  }
}

// Verifies that every active ToastId has a corresponding variant matching
// GetToastName() in the ToastName variants list in
// //tools/metrics/histograms/metadata/toasts/histograms.xml.
IN_PROC_BROWSER_TEST_F(ToastServiceBrowserTest, AllToastIdsInHistogramsXml) {
  std::optional<base::HistogramVariantsEntryMap> variants;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    variants = base::ReadVariantsFromHistogramsXml("ToastName", "toasts");
  }
  ASSERT_TRUE(variants.has_value())
      << "Failed to read ToastName variants from "
         "//tools/metrics/histograms/metadata/toasts/histograms.xml";

  for (ToastId id : GetNonDeprecatedToastIds()) {
    const std::string toast_name(GetToastName(id));
    EXPECT_TRUE(variants->contains(toast_name))
        << "Toast \"" << toast_name
        << "\" is missing from ToastName variants in "
           "//tools/metrics/histograms/metadata/toasts/histograms.xml";
  }
}

// Verifies that every registered toast with an action button or close button
// has a corresponding variant in //tools/metrics/actions/actions.xml.
IN_PROC_BROWSER_TEST_F(ToastServiceBrowserTest, InteractiveToastsInActionsXml) {
  std::vector<base::test::ActionVariantsEntryMap> action_button_variants;
  std::vector<base::test::ActionVariantsEntryMap> close_button_variants;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    action_button_variants = base::test::ReadActionVariantsForAction(
        "Toast.ActionButtonClicked", ".");
    close_button_variants = base::test::ReadActionVariantsForAction(
        "Toast.CloseButtonClicked", ".");
  }
  ASSERT_EQ(action_button_variants.size(), 1u)
      << "Failed to read Toast.ActionButtonClicked variants from "
         "//tools/metrics/actions/actions.xml";
  ASSERT_EQ(close_button_variants.size(), 1u)
      << "Failed to read Toast.CloseButtonClicked variants from "
         "//tools/metrics/actions/actions.xml";

  ToastService* const toast_service = ToastService::From(browser());
  const ToastRegistry* const toast_registry = toast_service->toast_registry();

  for (ToastId id : GetActiveToastIds()) {
    const ToastSpecification* const spec =
        toast_registry->GetToastSpecification(id);
    ASSERT_NE(spec, nullptr);
    const std::string toast_name(GetToastName(id));
    if (spec->action_button_string_id().has_value()) {
      EXPECT_TRUE(action_button_variants[0].contains(toast_name))
          << "Toast \"" << toast_name
          << "\" has an action button but is missing a '." << toast_name
          << "' variant for Toast.ActionButtonClicked in "
             "//tools/metrics/actions/actions.xml";
    }
    if (spec->has_close_button()) {
      EXPECT_TRUE(close_button_variants[0].contains(toast_name))
          << "Toast \"" << toast_name
          << "\" has a close button but is missing a '." << toast_name
          << "' variant for Toast.CloseButtonClicked in "
             "//tools/metrics/actions/actions.xml";
    }
  }
}

// Verifies that the ToastService and ToastController should exist for normal,
// pop-up, app, and app pop-up browser windows. The ToastService and
// ToastController should be null for other browser types since toasts are not
// supported on them.
IN_PROC_BROWSER_TEST_F(ToastServiceBrowserTest, ServiceExistForBrowserTypes) {
  EXPECT_TRUE(ToastService::From(browser()));
  EXPECT_TRUE(ToastController::From(browser()));
  Profile* const profile = browser()->GetProfile();

  BrowserWindowInterface* const popup_browser = CreateBrowserForPopup(profile);
  EXPECT_TRUE(ToastService::From(popup_browser));
  EXPECT_TRUE(ToastController::From(popup_browser));

  BrowserWindowInterface* const app_browser =
      CreateBrowserForApp("test_app_name", profile);
  EXPECT_TRUE(ToastService::From(app_browser));
  EXPECT_TRUE(ToastController::From(app_browser));

  BrowserWindowInterface* const app_popup_browser =
      CreateAppPopupBrowser(profile);
  EXPECT_TRUE(ToastService::From(app_popup_browser));
  EXPECT_TRUE(ToastController::From(app_popup_browser));

  BrowserWindowInterface* const pip_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForPictureInPicture(
          "test_app_name", /*trusted_source=*/false, profile,
          /*user_gesture=*/false));
  AddBlankTabAndShow(pip_browser);
  EXPECT_FALSE(ToastService::From(pip_browser));
  EXPECT_FALSE(ToastController::From(pip_browser));

  BrowserWindowInterface* const devtools_browser = CreateBrowserWindow(
      BrowserWindowCreateParams::CreateForDevTools(profile));
  AddBlankTabAndShow(devtools_browser);
  EXPECT_FALSE(ToastService::From(devtools_browser));
  EXPECT_FALSE(ToastController::From(devtools_browser));
}

IN_PROC_BROWSER_TEST_F(ToastServiceBrowserTest, ShowAndCloseToastInPopup) {
  BrowserWindowInterface* const popup_browser =
      CreateBrowserForPopup(browser()->GetProfile());
  VerifyShowAndCloseToasts(popup_browser);
}

IN_PROC_BROWSER_TEST_F(ToastServiceBrowserTest, ShowAndCloseToastInAppPopup) {
  BrowserWindowInterface* const app_popup_browser =
      CreateAppPopupBrowser(browser()->GetProfile());
  VerifyShowAndCloseToasts(app_popup_browser);
}

class ToastControllerFactoryBrowserTest : public InProcessBrowserTest {
 public:
  ToastControllerFactoryBrowserTest() {
    toast_controller_override_ =
        BrowserWindowFeatures::GetUserDataFactoryForTesting()
            .AddOverrideForTesting(base::BindRepeating(
                &ToastControllerFactoryBrowserTest::CreateToastController,
                base::Unretained(this)));
  }

  void TearDownOnMainThread() override {
    last_created_controller_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  MockToastController* ExpectInjectedController(BrowserWindowInterface* target,
                                                bool return_value) {
    auto* const controller = last_created_controller_.get();
    EXPECT_TRUE(controller);
    EXPECT_EQ(controller, ToastController::From(target));
    if (!controller) {
      return nullptr;
    }
    EXPECT_CALL(*controller, MaybeShowToast(testing::Field(
                                 &ToastParams::toast_id, ToastId::kLinkCopied)))
        .WillOnce(testing::Return(return_value));
    EXPECT_EQ(return_value, ToastController::From(target)->MaybeShowToast(
                                ToastParams(ToastId::kLinkCopied)));
    return controller;
  }

  raw_ptr<MockToastController> last_created_controller_ = nullptr;

 private:
  std::unique_ptr<ToastController> CreateToastController(
      BrowserWindowInterface& browser) {
    auto controller = std::make_unique<testing::NiceMock<MockToastController>>(
        &browser, ToastService::From(&browser)->toast_registry());
    last_created_controller_ = controller.get();
    return controller;
  }

  ui::UserDataFactory::ScopedOverride toast_controller_override_;
};

IN_PROC_BROWSER_TEST_F(ToastControllerFactoryBrowserTest,
                       UsesInjectedControllerForSupportedWindows) {
  auto* const normal_controller =
      ExpectInjectedController(browser(), /*return_value=*/false);

  BrowserWindowInterface* const app_browser =
      CreateBrowserForApp("test_app_name", browser()->GetProfile());
  auto* const app_controller =
      ExpectInjectedController(app_browser, /*return_value=*/true);
  EXPECT_NE(normal_controller, app_controller);

  BrowserWindowInterface* const popup_browser =
      CreateBrowserForPopup(browser()->GetProfile());
  auto* const popup_controller =
      ExpectInjectedController(popup_browser, /*return_value=*/true);
  EXPECT_NE(normal_controller, popup_controller);
  EXPECT_NE(app_controller, popup_controller);

  BrowserWindowInterface* const app_popup_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForAppPopup(
          "test_app_name", /*trusted_source=*/false, gfx::Rect(),
          browser()->GetProfile(), /*user_gesture=*/false));
  AddBlankTabAndShow(app_popup_browser);
  auto* const app_popup_controller =
      ExpectInjectedController(app_popup_browser, /*return_value=*/true);
  EXPECT_NE(normal_controller, app_popup_controller);
  EXPECT_NE(app_controller, app_popup_controller);
  EXPECT_NE(popup_controller, app_popup_controller);

  EXPECT_EQ(normal_controller, ToastController::From(browser()));
}

}  // namespace
