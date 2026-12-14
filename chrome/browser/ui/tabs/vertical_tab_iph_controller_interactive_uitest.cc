// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/infobars/confirm_infobar.h"
#include "chrome/browser/ui/webui/browser_command/browser_command_handler.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/confirm_infobar_delegate.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/user_education/common/user_education_data.h"
#include "components/user_education/common/user_education_storage_service.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/test/browser_test.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/webui/resources/js/browser_command/browser_command.mojom.h"
#include "url/gurl.h"

namespace {

struct DirectEntryVariantTestCase {
  const char* variant_param;
  int expected_title_id;
};

void ExecuteWhatsNewEnableVerticalTabsCommand(BrowserWindowInterface* browser) {
  mojo::Remote<browser_command::mojom::CommandHandler> remote;
  BrowserCommandHandler handler(
      remote.BindNewPipeAndPassReceiver(), browser->GetProfile(),
      {browser_command::mojom::Command::kEnableVerticalTabs},
      browser->GetTabStripModel()->GetActiveWebContents(), std::nullopt);
  handler.ExecuteCommand(browser_command::mojom::Command::kEnableVerticalTabs,
                         browser_command::mojom::ClickInfo::New(),
                         base::DoNothing());
}

}  // namespace

class VerticalTabIphControllerInteractiveUiTest
    : public InteractiveFeaturePromoTest {
 public:
  VerticalTabIphControllerInteractiveUiTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromosWithParams(
            {{feature_engagement::kIPHVerticalTabstripTutorialFeature,
              {{"x_min_tabs_for_promo", "2"}}},
             {feature_engagement::kIPH_VerticalTabsPostUndoFeature, {}}})) {}
  ~VerticalTabIphControllerInteractiveUiTest() override = default;
};

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       ShowsPromoWithoutShrinkageWhenMinTabsBelow20) {
  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
      }),
      WaitForPromo(feature_engagement::kIPHVerticalTabstripTutorialFeature));
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       ControlTutorialDoesNotShowUndoInfobar) {
  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
      }),
      WaitForPromo(feature_engagement::kIPHVerticalTabstripTutorialFeature),
      PressDefaultPromoButton(),
      EnsureNotPresent(ConfirmInfoBar::kInfoBarElementId));

  EXPECT_FALSE(tabs::VerticalTabStripStateController::From(browser())
                   ->ShouldDisplayVerticalTabs());
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       SymmetricalToggleDoesNotShowUndoInfobar) {
  auto* const controller =
      tabs::VerticalTabStripStateController::From(browser());

  RunTestSequence(
      Do([controller]() { controller->SetVerticalTabsEnabled(true); }),
      EnsureNotPresent(ConfirmInfoBar::kInfoBarElementId),
      Do([this, controller]() {
        controller->SetVerticalTabsEnabled(false);
        ExecuteWhatsNewEnableVerticalTabsCommand(browser());
      }),
      EnsureNotPresent(ConfirmInfoBar::kInfoBarElementId));

  EXPECT_TRUE(controller->ShouldDisplayVerticalTabs());
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       WhatsNewFirstTimeEntryShowsUndoInfobar) {
  RunTestSequence(
      Do([this]() { ExecuteWhatsNewEnableVerticalTabsCommand(browser()); }),
      WaitForShow(ConfirmInfoBar::kInfoBarElementId));

  EXPECT_TRUE(tabs::VerticalTabStripStateController::From(browser())
                  ->ShouldDisplayVerticalTabs());
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       DismissesWhenSwitchedBackManually) {
  RunTestSequence(
      Do([this]() { ExecuteWhatsNewEnableVerticalTabsCommand(browser()); }),
      WaitForShow(ConfirmInfoBar::kInfoBarElementId), Do([this]() {
        tabs::VerticalTabStripStateController::From(browser())
            ->SetVerticalTabsEnabled(false);
      }),
      WaitForHide(ConfirmInfoBar::kInfoBarElementId),
      CheckPromoRequested(feature_engagement::kIPH_VerticalTabsPostUndoFeature,
                          false));

  EXPECT_FALSE(tabs::VerticalTabStripStateController::From(browser())
                   ->ShouldDisplayVerticalTabs());
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       UndoButtonRevertsAndRecordsMetrics) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  RunTestSequence(
      Do([this]() { ExecuteWhatsNewEnableVerticalTabsCommand(browser()); }),
      WaitForShow(ConfirmInfoBar::kInfoBarElementId),
      PressButton(ConfirmInfoBar::kCancelButtonElementId),
      WaitForHide(ConfirmInfoBar::kInfoBarElementId),
      WaitForPromo(feature_engagement::kIPH_VerticalTabsPostUndoFeature),
      CheckViewProperty(
          user_education::HelpBubbleView::kBodyTextIdForTesting,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(IDS_VERTICAL_TABS_POST_UNDO_IPH_BODY)),
      CheckView(user_education::HelpBubbleView::kHelpBubbleElementIdForTesting,
                [](views::View* view) {
                  auto* const bubble =
                      views::AsViewClass<user_education::HelpBubbleView>(view);
                  return bubble &&
                         bubble->GetDefaultButtonForTesting() == nullptr &&
                         bubble->GetAnchorView() &&
                         bubble->GetAnchorView()->GetProperty(
                             views::kElementIdentifierKey) ==
                             kTabStripFrameGrabHandleElementId;
                }),
      PressClosePromoButton());

  EXPECT_FALSE(tabs::VerticalTabStripStateController::From(browser())
                   ->ShouldDisplayVerticalTabs());
  EXPECT_FALSE(browser()->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kVerticalTabsEnabled));
  histogram_tester.ExpectBucketCount(
      "TabStrip.Horizontal.EnteredMode",
      tabs::VerticalTabStripEntryPoint::kUndoInfoBar, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "SwitchToHorizontalTabStrip_FromUndoInfoBar"));
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       CloseButtonHidesInfobarAndKeepsVerticalTabs) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  RunTestSequence(
      Do([this]() { ExecuteWhatsNewEnableVerticalTabsCommand(browser()); }),
      WaitForShow(ConfirmInfoBar::kInfoBarElementId),
      PressButton(ConfirmInfoBar::kDismissButtonElementId),
      WaitForHide(ConfirmInfoBar::kInfoBarElementId),
      CheckPromoRequested(feature_engagement::kIPH_VerticalTabsPostUndoFeature,
                          false));

  EXPECT_TRUE(tabs::VerticalTabStripStateController::From(browser())
                  ->ShouldDisplayVerticalTabs());
  histogram_tester.ExpectBucketCount(
      "TabStrip.Horizontal.EnteredMode",
      tabs::VerticalTabStripEntryPoint::kUndoInfoBar, 0);
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "SwitchToHorizontalTabStrip_FromUndoInfoBar"));
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       DoesNotShowUndoInfobarInIncognitoBrowser) {
  BrowserWindowInterface* const incognito =
      CreateIncognitoBrowser(browser()->GetProfile());

  RunTestSequence(
      Do([this]() { ExecuteWhatsNewEnableVerticalTabsCommand(browser()); }),
      WaitForShow(ConfirmInfoBar::kInfoBarElementId),
      InContext(BrowserElements::From(incognito)->GetContext(),
                EnsureNotPresent(ConfirmInfoBar::kInfoBarElementId)),
      CheckResult(
          [incognito]() {
            return tabs::VerticalTabStripStateController::From(incognito)
                ->ShouldDisplayVerticalTabs();
          },
          true),
      CheckResult(
          [incognito]() {
            return infobars::ContentInfoBarManager::FromWebContents(
                       incognito->GetTabStripModel()->GetActiveWebContents())
                ->infobars()
                .size();
          },
          0u),
      PressButton(ConfirmInfoBar::kCancelButtonElementId),
      WaitForHide(ConfirmInfoBar::kInfoBarElementId));

  EXPECT_FALSE(tabs::VerticalTabStripStateController::From(browser())
                   ->ShouldDisplayVerticalTabs());
  EXPECT_FALSE(tabs::VerticalTabStripStateController::From(incognito)
                   ->ShouldDisplayVerticalTabs());
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       DoesNotShowUndoInfobarWhenTriggeredFromIncognito) {
  BrowserWindowInterface* const incognito =
      CreateIncognitoBrowser(browser()->GetProfile());

  RunTestSequence(
      Do([incognito]() {
        ExecuteWhatsNewEnableVerticalTabsCommand(incognito);
      }),
      InContext(BrowserElements::From(incognito)->GetContext(),
                EnsureNotPresent(ConfirmInfoBar::kInfoBarElementId)),
      EnsureNotPresent(ConfirmInfoBar::kInfoBarElementId),
      CheckResult(
          [incognito]() {
            return tabs::VerticalTabStripStateController::From(incognito)
                ->ShouldDisplayVerticalTabs();
          },
          true),
      CheckResult(
          [incognito]() {
            return infobars::ContentInfoBarManager::FromWebContents(
                       incognito->GetTabStripModel()->GetActiveWebContents())
                ->infobars()
                .size();
          },
          0u));
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       DoesNotShowUndoInfobarInGuestBrowser) {
  BrowserWindowInterface* const guest = CreateGuestBrowser();

  RunTestSequence(
      Do([this]() { ExecuteWhatsNewEnableVerticalTabsCommand(browser()); }),
      WaitForShow(ConfirmInfoBar::kInfoBarElementId),
      InContext(BrowserElements::From(guest)->GetContext(),
                EnsureNotPresent(ConfirmInfoBar::kInfoBarElementId)),
      CheckResult(
          [guest]() {
            return infobars::ContentInfoBarManager::FromWebContents(
                       guest->GetTabStripModel()->GetActiveWebContents())
                ->infobars()
                .size();
          },
          0u));
}

IN_PROC_BROWSER_TEST_F(VerticalTabIphControllerInteractiveUiTest,
                       UndoInfobarScopedToTriggeringProfile) {
  // Put the primary profile into vertical tabs before opening a second profile.
  tabs::VerticalTabStripStateController::From(browser())
      ->SetVerticalTabsEnabled(true);

  ProfileManager* const profile_manager = g_browser_process->profile_manager();
  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  BrowserWindowInterface* const second_browser = CreateBrowser(&second_profile);

  RunTestSequence(
      Do([second_browser]() {
        ExecuteWhatsNewEnableVerticalTabsCommand(second_browser);
      }),
      InContext(BrowserElements::From(second_browser)->GetContext(),
                WaitForShow(ConfirmInfoBar::kInfoBarElementId)),
      EnsureNotPresent(ConfirmInfoBar::kInfoBarElementId),
      CheckResult(
          [this]() {
            return infobars::ContentInfoBarManager::FromWebContents(
                       browser()->GetTabStripModel()->GetActiveWebContents())
                ->infobars()
                .size();
          },
          0u),
      // Switching the unrelated first profile back to horizontal tabs must not
      // dismiss the undo infobar in the triggering profile.
      Do([this]() {
        tabs::VerticalTabStripStateController::From(browser())
            ->SetVerticalTabsEnabled(false);
      }),
      InContext(BrowserElements::From(second_browser)->GetContext(),
                Steps(EnsurePresent(ConfirmInfoBar::kInfoBarElementId),
                      PressButton(ConfirmInfoBar::kCancelButtonElementId),
                      WaitForHide(ConfirmInfoBar::kInfoBarElementId))));

  EXPECT_FALSE(tabs::VerticalTabStripStateController::From(second_browser)
                   ->ShouldDisplayVerticalTabs());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

class VerticalTabIphDirectEntryInteractiveUiTest
    : public InteractiveFeaturePromoTest,
      public testing::WithParamInterface<DirectEntryVariantTestCase> {
 public:
  VerticalTabIphDirectEntryInteractiveUiTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromosWithParams(
            {{feature_engagement::kIPHVerticalTabstripTutorialFeature,
              {{"x_min_tabs_for_promo", "2"},
               {"x_iph_variant", GetParam().variant_param}}},
             {feature_engagement::kIPH_VerticalTabsPostUndoFeature, {}}})) {}
  ~VerticalTabIphDirectEntryInteractiveUiTest() override = default;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    VerticalTabIphDirectEntryInteractiveUiTest,
    testing::Values(
        DirectEntryVariantTestCase{"try_moving",
                                   IDS_VERTICAL_TABS_IPH_TRY_MOVING_TITLE},
        DirectEntryVariantTestCase{"see_more_titles",
                                   IDS_VERTICAL_TABS_IPH_SEE_MORE_TITLES_TITLE},
        DirectEntryVariantTestCase{"crowded_tabs",
                                   IDS_VERTICAL_TABS_IPH_CROWDED_TABS_TITLE}));

IN_PROC_BROWSER_TEST_P(VerticalTabIphDirectEntryInteractiveUiTest,
                       ShowsDirectEntryCopyAndSwitchesOnClick) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
      }),
      WaitForPromo(feature_engagement::kIPHVerticalTabstripTutorialFeature),
      CheckViewProperty(
          user_education::HelpBubbleView::kTitleTextIdForTesting,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(GetParam().expected_title_id)),
      CheckViewProperty(
          user_education::HelpBubbleView::kBodyTextIdForTesting,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(IDS_VERTICAL_TABS_IPH_SWITCH_BODY)),
      CheckViewProperty(
          user_education::HelpBubbleView::kDefaultButtonIdForTesting,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(IDS_VERTICAL_TABS_IPH_TRY_IT_NOW_BUTTON)),
      CheckViewProperty(
          user_education::HelpBubbleView::kFirstNonDefaultButtonIdForTesting,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(IDS_NO_THANKS)),
      PressDefaultPromoButton(),
      CheckResult(
          [this]() {
            return tabs::VerticalTabStripStateController::From(browser())
                ->ShouldDisplayVerticalTabs();
          },
          true),
      CheckResult(
          [this]() {
            return browser()->GetProfile()->GetPrefs()->GetBoolean(
                prefs::kVerticalTabsEnabled);
          },
          true),
      CheckResult(
          [this]() {
            const auto data =
                UserEducationServiceFactory::GetForBrowserContext(
                    browser()->GetProfile())
                    ->user_education_storage_service()
                    .ReadPromoData(feature_engagement::
                                       kIPHVerticalTabstripTutorialFeature);
            return data.has_value() && data->is_dismissed &&
                   data->last_dismissed_by ==
                       user_education::FeaturePromoClosedReason::kAction;
          },
          true),
      WaitForShow(ConfirmInfoBar::kInfoBarElementId),
      CheckView(
          ConfirmInfoBar::kInfoBarElementId,
          [](ConfirmInfoBar* info_bar) {
            return info_bar->GetDelegate()->GetIdentifier() ==
                       infobars::InfoBarDelegate::
                           VERTICAL_TABS_UNDO_INFOBAR_DELEGATE &&
                   info_bar->GetDelegate()->GetMessageText() ==
                       l10n_util::GetStringUTF16(
                           IDS_VERTICAL_TABS_UNDO_INFOBAR_MESSAGE);
          },
          true),
      CheckViewProperty(ConfirmInfoBar::kOkButtonElementId,
                        &views::MdTextButton::GetText,
                        l10n_util::GetStringUTF16(
                            IDS_VERTICAL_TABS_UNDO_INFOBAR_GOT_IT_BUTTON)),
      CheckViewProperty(ConfirmInfoBar::kCancelButtonElementId,
                        &views::MdTextButton::GetText,
                        l10n_util::GetStringUTF16(
                            IDS_VERTICAL_TABS_UNDO_INFOBAR_UNDO_BUTTON)),
      PressButton(ConfirmInfoBar::kOkButtonElementId),
      WaitForHide(ConfirmInfoBar::kInfoBarElementId),
      CheckResult(
          [this]() {
            return tabs::VerticalTabStripStateController::From(browser())
                ->ShouldDisplayVerticalTabs();
          },
          true),
      CheckPromoRequested(feature_engagement::kIPH_VerticalTabsPostUndoFeature,
                          false));

  histogram_tester.ExpectBucketCount("TabStrip.Vertical.EnteredMode",
                                     tabs::VerticalTabStripEntryPoint::kIph, 1);
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("SwitchToVerticalTabStrip_FromIph"));
}

class VerticalTabIphPostUndoInteractiveUiTest
    : public InteractiveFeaturePromoTest {
 public:
  VerticalTabIphPostUndoInteractiveUiTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromosWithParams(
            {{feature_engagement::kIPHVerticalTabstripTutorialFeature,
              {{"x_min_tabs_for_promo", "2"}, {"x_iph_variant", "try_moving"}}},
             {feature_engagement::kIPH_VerticalTabsPostUndoFeature, {}}})) {}
  ~VerticalTabIphPostUndoInteractiveUiTest() override = default;
};

IN_PROC_BROWSER_TEST_F(VerticalTabIphPostUndoInteractiveUiTest,
                       ShowsPostUndoIphAfterDirectEntryAndUndo) {
  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
        chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
      }),
      WaitForPromo(feature_engagement::kIPHVerticalTabstripTutorialFeature),
      PressDefaultPromoButton(), WaitForShow(ConfirmInfoBar::kInfoBarElementId),
      PressButton(ConfirmInfoBar::kCancelButtonElementId),
      WaitForHide(ConfirmInfoBar::kInfoBarElementId),
      WaitForPromo(feature_engagement::kIPH_VerticalTabsPostUndoFeature),
      CheckViewProperty(
          user_education::HelpBubbleView::kBodyTextIdForTesting,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(IDS_VERTICAL_TABS_POST_UNDO_IPH_BODY)),
      PressClosePromoButton());

  const auto data =
      UserEducationServiceFactory::GetForBrowserContext(browser()->GetProfile())
          ->user_education_storage_service()
          .ReadPromoData(feature_engagement::kIPH_VerticalTabsPostUndoFeature);
  ASSERT_TRUE(data.has_value());
  EXPECT_TRUE(data->is_dismissed);
}
