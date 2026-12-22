// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial_params.h"
#include "base/run_loop.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_hotkey.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_ui_embedder.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/glic_wayfinding_controller.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/controls/label.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "url/gurl.h"

namespace glic {

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTab);

using GlicFeaturePromoBrowserTest =
    GlicBrowserTestMixin<InteractiveFeaturePromoTest>;

class GlicWayfindingTipBrowserTest : public GlicFeaturePromoBrowserTest {
 public:
  explicit GlicWayfindingTipBrowserTest(
      const base::FieldTrialParams& wayfinding_params = {})
      : GlicFeaturePromoBrowserTest(
            UseDefaultTrackerAllowingPromos(
                {feature_engagement::kIPHGlicAskGeminiWayfindingFeature,
                 feature_engagement::kIPHTabGroupsSaveV2CloseGroupFeature}),
            ClockMode::kUseDefaultClock) {
    // Disable new-tab daisy chaining by default so tests don't depend on
    // fieldtrial_testing_config; daisy-chaining tests override this.
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicAskGeminiWayfinding, wayfinding_params}},
        {features::kGlicDaisyChainNewTabs});
  }

  void TearDownOnMainThread() override {
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 false);
    GlicFeaturePromoBrowserTest::TearDownOnMainThread();
  }

 protected:
  // Records that the user has sent Gemini a prompt.
  auto SetPromptSent() {
    return Do([this]() {
      GetProfile()->GetPrefs()->SetTime(prefs::kGlicLastPromptTime,
                                        base::Time::Now());
    });
  }

  auto WaitForPanelHidden() {
    return PollUntil(
        [this]() {
          auto* instance = GetOnlyGlicInstance();
          return !instance || !instance->IsShowing();
        },
        "WaitForPanelHidden");
  }

  auto WaitForPanelShowing() {
    return PollUntil(
        [this]() {
          auto* instance = GetOnlyGlicInstance();
          return instance && instance->IsShowing();
        },
        "WaitForPanelShowing");
  }

  // Opens Glic the way the right-click menu does.
  auto OpenFromRightClick() {
    return Steps(Do([this]() {
                   coordinator().Toggle(
                       GetBrowser(), false,
                       mojom::InvocationSource::kWebContentsContextMenuPage);
                 }),
                 WaitForPanelShowing());
  }

  // Closes Glic the way the panel's close button does.
  auto CloseFromPanel() {
    return Steps(Do([this]() {
                   auto* instance =
                       GetInstanceForTab(GetTabListInterface()->GetActiveTab());
                   ASSERT_TRUE(instance);
                   instance->host().ClosePanel();
                 }),
                 WaitForPanelHidden());
  }

  // Checks that the tip isn't showing or waiting to show, after letting the
  // posted Wayfinding check run.
  auto CheckNoTip() {
    return CheckResult(
        [this]() {
          base::RunLoop().RunUntilIdle();
          auto* user_education =
              BrowserUserEducationInterface::From(GetBrowser());
          return user_education->IsFeaturePromoActive(
                     feature_engagement::kIPHGlicAskGeminiWayfindingFeature) ||
                 user_education->IsFeaturePromoQueued(
                     feature_engagement::kIPHGlicAskGeminiWayfindingFeature);
        },
        false, "CheckNoTip");
  }

  // Checks whether the tip is showing now. The tip hides itself after a while,
  // so a test that expects an action to close it checks right after the action
  // instead of waiting for the tip to hide.
  auto CheckTipShowing(bool showing) {
    return CheckResult(
        [this]() {
          base::RunLoop().RunUntilIdle();
          return BrowserUserEducationInterface::From(GetBrowser())
              ->IsFeaturePromoActive(
                  feature_engagement::kIPHGlicAskGeminiWayfindingFeature);
        },
        showing, "CheckTipShowing");
  }

  // The Glic instance bound to the first window's active tab, if any. Unlike
  // GetOnlyGlicInstance(), this works when there is more than one instance.
  GlicInstanceImpl* GetActiveTabInstance() {
    return GetInstanceForTab(GetTabListInterface()->GetActiveTab());
  }

  // Closes the Glic panel on the first window's active tab the way the panel's
  // close button does, and waits for it to close. Unlike CloseFromPanel(), this
  // works when there is more than one instance.
  auto CloseActiveTabPanel() {
    return Steps(Do([this]() {
                   GlicInstanceImpl* instance = GetActiveTabInstance();
                   ASSERT_TRUE(instance);
                   instance->host().ClosePanel();
                 }),
                 PollUntil(
                     [this]() {
                       GlicInstanceImpl* instance = GetActiveTabInstance();
                       return !instance || !instance->IsShowing();
                     },
                     "ActiveTabPanelClosed"));
  }

  // Opens Glic in the first window like OpenFromRightClick() and closes it
  // from the panel, for tests where Glic is also open in a second window.
  // OpenFromRightClick() and CloseFromPanel() expect a single Glic instance.
  auto OpenAndCloseInFirstWindow() {
    return Steps(Do([this]() { ASSERT_OK(ActivateWindow(GetBrowser())); }),
                 Do([this]() {
                   coordinator().Toggle(
                       GetBrowser(), false,
                       mojom::InvocationSource::kWebContentsContextMenuPage);
                 }),
                 PollUntil(
                     [this]() {
                       GlicInstanceImpl* instance = GetActiveTabInstance();
                       return instance && instance->IsShowing();
                     },
                     "FirstWindowGlicShowing"),
                 CloseActiveTabPanel());
  }

  // Opens Glic in a new second window the way the right-click menu does, and
  // waits for it to show. Sets `*second_window` to the new window and, if
  // given, `*instance` to the instance showing in it.
  auto OpenGlicInSecondWindow(BrowserWindowInterface** second_window,
                              GlicInstanceImpl** instance = nullptr) {
    return Steps(
        Do([this, second_window]() {
          *second_window = CreateAdditionalBrowserWindow();
          GlicKeyedServiceFactory::GetGlicKeyedService(GetProfile())
              ->ShowUI(*second_window,
                       mojom::InvocationSource::kWebContentsContextMenuPage);
        }),
        PollUntil(
            [this, second_window, instance]() {
              GlicInstanceImpl* shown =
                  GetInstanceForTab((*second_window)->GetActiveTabInterface());
              if (instance) {
                *instance = shown;
              }
              return shown && shown->IsShowing();
            },
            "SecondWindowGlicOpen"));
  }

  // Opens a foreground tab from `*instance` with the side panel showing.
  auto OpenTabFromPanel(GlicInstanceImpl** instance) {
    return Do([this, instance]() {
      (*instance)->CreateTab(embedded_test_server()->GetURL("/empty.html"),
                             /*open_in_background=*/false, std::nullopt,
                             base::DoNothing(),
                             /*show_side_panel=*/true);
    });
  }

  // Waits until `*instance`'s active embedder is `(*window)`'s active tab.
  auto WaitForPanelActiveIn(GlicInstanceImpl** instance,
                            BrowserWindowInterface** window,
                            std::string description) {
    return PollUntil(
        [instance, window]() {
          return (*instance)->GetActiveEmbedderTabForTesting() ==
                 (*window)->GetActiveTabInterface();
        },
        std::move(description));
  }

  auto CheckCueResult(WayfindingCueResult result, int count = 1) {
    return CheckResult(
        [this, result]() {
          return histograms_.GetBucketCount("Glic.Wayfinding.CueResult",
                                            result);
        },
        count, "CheckCueResult");
  }

  auto CheckCueCount(int count) {
    return CheckResult(
        [this]() {
          return GetProfile()->GetPrefs()->GetInteger(
              prefs::kGlicWayfindingCueCount);
        },
        count, "CheckCueCount");
  }

  auto SetLauncherEnabled(bool enabled) {
    return Do([enabled]() {
      g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                   enabled);
    });
  }

  auto CheckTipText(std::u16string expected_text) {
    return CheckViewProperty(
        user_education::HelpBubbleView::kBodyTextIdForTesting,
        &views::Label::GetText, std::move(expected_text));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::HistogramTester histograms_;
};

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest, UserCloseShowsTip) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

// When Feature Engagement's config blocks the tip, e.g. once the feature was
// used, the cue still plays without it.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       TipBlockedByConfigStillPlaysCue) {
  RunTestSequence(
      SetPromptSent(), Do([this]() {
        // Marking the feature as used makes User Education refuse the tip.
        BrowserUserEducationInterface::From(GetBrowser())
            ->NotifyFeaturePromoFeatureUsed(
                feature_engagement::kIPHGlicAskGeminiWayfindingFeature,
                FeaturePromoFeatureUsedAction::kIgnorePromoIfPresent);
      }),
      OpenFromRightClick(), CloseFromPanel(), CheckNoTip(),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

// Once the user has seen and dismissed the one-time tip, later closes (after
// the 24h cooldown) still play the button cue without showing the tip again.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       CueStillPlaysAfterTipWasDismissed) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckCueCount(1),
      PressButton(user_education::HelpBubbleView::kCloseButtonIdForTesting),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      Do([this]() {
        GetProfile()->GetPrefs()->ClearPref(prefs::kGlicWayfindingLastCueTime);
      }),
      OpenFromRightClick(), CloseFromPanel(), CheckNoTip(),
      CheckCueResult(WayfindingCueResult::kWouldCue, 2), CheckCueCount(2));
}

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest, TabCloseShowsTip) {
  RunTestSequence(
      SetPromptSent(), AddInstrumentedTab(kSecondTab, GURL("about:blank")),
      SelectTab(kTabStripElementId, 0), OpenFromRightClick(),
      Do([this]() { chrome::CloseTab(GetBrowser()); }),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest, NewTabPageShowsTip) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), Do([this]() {
        chrome::NewTab(GetBrowser(), NewTabTypes::kNewTabCommand);
      }),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest, ReopeningGlicClosesTip) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipShowing(true), OpenFromRightClick(), CheckTipShowing(false));
}

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest, NoTipBeforeAPromptIsSent) {
  RunTestSequence(OpenFromRightClick(), CloseFromPanel(), CheckNoTip(),
                  CheckCueResult(WayfindingCueResult::kWouldCue),
                  CheckCueCount(1));
}

// Switches to a tab that was already open. A new tab would bring Glic along
// when kGlicDaisyChainNewTabs is on.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest, NoTipOnTabSwitch) {
  RunTestSequence(
      SetPromptSent(), AddInstrumentedTab(kSecondTab, GURL("about:blank")),
      SelectTab(kTabStripElementId, 0), OpenFromRightClick(),
      SelectTab(kTabStripElementId, 1), WaitForPanelHidden(), CheckNoTip(),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

// Switching to a tab that navigated from another page to chrome://newtab/
// (so it has navigation history) does not show the tip.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       NoTipOnNavigatedNewTabPage) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab,
                         embedded_test_server()->GetURL("/empty.html")),
      NavigateWebContents(kSecondTab, chrome::ChromeUINewTabURLAsGURL()),
      SelectTab(kTabStripElementId, 0), SetPromptSent(), OpenFromRightClick(),
      SelectTab(kTabStripElementId, 1), WaitForPanelHidden(), CheckNoTip(),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

// User Education doesn't block toasts for this policy, so Wayfinding must.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       NoTipWhenPolicyTurnsOffPromotions) {
  RunTestSequence(Do([]() {
                    g_browser_process->local_state()->SetBoolean(
                        ::prefs::kPromotionsEnabled, false);
                  }),
                  SetPromptSent(), OpenFromRightClick(), CloseFromPanel(),
                  CheckNoTip(),
                  CheckCueResult(WayfindingCueResult::kPromotionsDisabled),
                  CheckCueCount(0));
}

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       NoTipWithinADayOfTheLastCue) {
  RunTestSequence(
      Do([this]() {
        GetProfile()->GetPrefs()->SetTime(prefs::kGlicWayfindingLastCueTime,
                                          base::Time::Now());
      }),
      SetPromptSent(), OpenFromRightClick(), CloseFromPanel(), CheckNoTip(),
      CheckCueResult(WayfindingCueResult::kNotEnoughTimeBetweenCues),
      CheckCueCount(0));
}

// Closing a daisy-chained tab while Glic is still open on the first tab does
// not show the tip or burn a cap; closing the remaining panel then shows it.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       DaisyChainedTabCloseThenPanelCloseShowsTip) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), Do([this]() {
        GetOnlyGlicInstance()->CreateTab(
            embedded_test_server()->GetURL("/empty.html"),
            /*open_in_background=*/false, std::nullopt, base::DoNothing(),
            /*show_side_panel=*/true);
      }),
      CheckResult([this]() { return GetTabListInterface()->GetTabCount(); }, 2,
                  "DaisyChainedTabCreated"),
      WaitForPanelShowing(), Do([this]() { chrome::CloseTab(GetBrowser()); }),
      WaitForPanelShowing(), CheckNoTip(), CheckCueCount(0), CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

// Switching to another tab where Glic is already open closes the Wayfinding
// tip.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       SwitchingToTabWithGlicOpenClosesTip) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), Do([this]() {
        GetOnlyGlicInstance()->CreateTab(
            embedded_test_server()->GetURL("/empty.html"),
            /*open_in_background=*/false, std::nullopt, base::DoNothing(),
            /*show_side_panel=*/true);
      }),
      CheckResult([this]() { return GetTabListInterface()->GetTabCount(); }, 2,
                  "DaisyChainedTabCreated"),
      WaitForPanelShowing(), CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipShowing(true), SelectTab(kTabStripElementId, 0),
      // WaitForPanelShowing() would pass too early: the selected tab shows its
      // inactive Glic UI right away, before the panel is reshown on it.
      PollUntil(
          [this]() {
            return GetOnlyGlicInstance()->GetActiveEmbedderTabForTesting() ==
                   GetTabListInterface()->GetActiveTab();
          },
          "PanelReshown"),
      CheckTipShowing(false));
}

// Closing the focused Glic panel with Esc counts as a user close and shows the
// tip.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest, EscKeyCloseShowsTip) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), Do([this]() {
        views::View* view =
            GetOnlyGlicInstance()->GetActiveEmbedder()->GetView().get();
        ASSERT_TRUE(view);
        view->RequestFocus();
        view->GetFocusManager()->ProcessAccelerator(
            ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
      }),
      WaitForPanelHidden(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

// Dismissing another IPH while Glic is open still allows the Wayfinding tip to
// show when Glic closes afterward.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       DismissingOtherIphWithPanelOpenThenCloseShowsTip) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(),
      MaybeShowPromo(feature_engagement::kIPHTabGroupsSaveV2CloseGroupFeature),
      PressButton(user_education::HelpBubbleView::kCloseButtonIdForTesting),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

// Another IPH showing when Glic closes skips the Wayfinding tip without burning
// a cap, and does not queue the tip behind the other IPH.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       OtherPromoShowingSkipsWithoutUsingCapAndDoesNotQueue) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(),
      MaybeShowPromo(feature_engagement::kIPHTabGroupsSaveV2CloseGroupFeature),
      CloseFromPanel(), CheckNoTip(),
      CheckCueResult(WayfindingCueResult::kPromoShowing), CheckCueCount(0),
      PressButton(user_education::HelpBubbleView::kCloseButtonIdForTesting),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      CheckNoTip(), CheckCueCount(0));
}

// Opening another side panel (replacing Glic) does not show the tip or burn a
// cap.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       ReplacedByAnotherSidePanelDoesNotShowTip) {
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), Do([this]() {
        SidePanelUI::From(GetBrowser())->Show(SidePanelEntryId::kBookmarks);
      }),
      WaitForPanelHidden(), CheckNoTip(), CheckCueCount(0));
}

// Opening Glic in a second window of the same profile closes the Wayfinding tip
// in the first window.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       ReopeningGlicInSecondWindowClosesTip) {
  BrowserWindowInterface* second_window = nullptr;
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(), CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipShowing(true), OpenGlicInSecondWindow(&second_window),
      CheckTipShowing(false));
}

// Closing a background tab bound to a Glic panel that is already open in a
// second window makes that panel re-report that it's showing. That doesn't
// close the Wayfinding tip in the first window.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       BackgroundTabCloseInSecondWindowKeepsTip) {
  BrowserWindowInterface* second_window = nullptr;
  GlicInstanceImpl* instance = nullptr;
  // Whether the second window's active tab is bound to `instance`, which is
  // showing.
  auto instance_showing_on_active_tab = [&]() {
    return GetInstanceForTab(second_window->GetActiveTabInterface()) ==
               instance &&
           instance->IsShowing();
  };
  RunTestSequence(
      SetPromptSent(), OpenGlicInSecondWindow(&second_window, &instance),
      // Daisy-chain a tab so the second window's first tab stays bound to the
      // open panel in the background.
      OpenTabFromPanel(&instance),
      CheckResult([&]() { return second_window->GetTabStripModel()->count(); },
                  2, "DaisyChainedTabCreated"),
      PollUntil(instance_showing_on_active_tab, "DaisyChainedGlicOpen"),
      OpenAndCloseInFirstWindow(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      Do([&]() {
        second_window->GetTabStripModel()->CloseWebContentsAt(
            0, TabCloseTypes::CLOSE_NONE);
      }),
      CheckResult(
          [&]() {
            base::RunLoop().RunUntilIdle();
            return second_window->GetTabStripModel()->count() == 1 &&
                   instance_showing_on_active_tab();
          },
          true, "PanelStillShowing"),
      CheckTipShowing(true));
}

// Showing a Glic panel that is already open in a second window in a tab of
// the first window (here a link it opens there) moves the panel, which closes
// the tip, even though the panel never stopped showing.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       MovingPanelFromSecondWindowClosesTip) {
  BrowserWindowInterface* second_window = nullptr;
  GlicInstanceImpl* moved_instance = nullptr;
  RunTestSequence(
      SetPromptSent(), OpenGlicInSecondWindow(&second_window, &moved_instance),
      OpenAndCloseInFirstWindow(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipShowing(true),
      // The tab opens in the most recently active window, the first one.
      OpenTabFromPanel(&moved_instance),
      CheckResult(
          [&]() {
            return GetActiveTabInstance() == moved_instance &&
                   moved_instance->IsShowing();
          },
          true, "PanelMovedToFirstWindow"),
      CheckTipShowing(false));
}

// Closing a panel that was moved to the first window reactivates it in the
// second window, where it's still visible. That isn't the user showing Glic,
// so the tip for the close stays up.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       ReactivatingPanelInSecondWindowKeepsTip) {
  BrowserWindowInterface* second_window = nullptr;
  GlicInstanceImpl* panel_instance = nullptr;
  BrowserWindowInterface* first_window = GetBrowser();
  RunTestSequence(
      SetPromptSent(), OpenGlicInSecondWindow(&second_window, &panel_instance),
      // The tab opens in the most recently active window, the first one.
      Do([this]() { ASSERT_OK(ActivateWindow(GetBrowser())); }),
      OpenTabFromPanel(&panel_instance),
      WaitForPanelActiveIn(&panel_instance, &first_window, "PanelMoved"),
      Do([&]() { panel_instance->host().ClosePanel(); }),
      WaitForPanelActiveIn(&panel_instance, &second_window,
                           "PanelReactivatedInSecondWindow"),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipShowing(true), CheckCueResult(WayfindingCueResult::kWouldCue));
}

// Detaching a Glic panel that is already open in a second window into a
// floating window shows it again, which closes the tip in the first window.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       DetachingPanelInSecondWindowClosesTip) {
  BrowserWindowInterface* second_window = nullptr;
  GlicInstanceImpl* panel_instance = nullptr;
  RunTestSequence(
      SetPromptSent(), OpenGlicInSecondWindow(&second_window, &panel_instance),
      OpenAndCloseInFirstWindow(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipShowing(true),
      Do([&]() { panel_instance->host().DetachPanel(); }),
      PollUntil([&]() { return panel_instance->IsDetached(); },
                "PanelDetached"),
      CheckTipShowing(false));
}

// Focusing a window where a Glic panel that moved to another window is still
// visible reactivates it there. That isn't the user showing Glic, so the tip
// stays up.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       FocusingWindowWithVisiblePanelKeepsTip) {
  BrowserWindowInterface* second_window = nullptr;
  BrowserWindowInterface* third_window = nullptr;
  GlicInstanceImpl* panel_instance = nullptr;
  RunTestSequence(
      SetPromptSent(), OpenGlicInSecondWindow(&second_window, &panel_instance),
      // The tab opens in the most recently active window, the third one.
      Do([&]() { third_window = CreateAdditionalBrowserWindow(); }),
      OpenTabFromPanel(&panel_instance),
      WaitForPanelActiveIn(&panel_instance, &third_window,
                           "PanelMovedToThirdWindow"),
      OpenAndCloseInFirstWindow(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipShowing(true),
      Do([&]() { ASSERT_OK(ActivateWindow(second_window)); }),
      WaitForPanelActiveIn(&panel_instance, &second_window,
                           "PanelActiveInSecondWindow"),
      CheckTipShowing(true));
}

// After a close reactivates the panel in the second window without reporting
// it, focusing that window still doesn't close the tip, but the reshow that a
// switch to the panel's tab sends does. The reshow is sent directly, with the
// trigger and source ReshowSidePanelForActivatedTab() uses, since in the race
// it arrives only after the reactivation.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipBrowserTest,
                       TabSwitchReshowOfReactivatedPanelClosesTip) {
  BrowserWindowInterface* second_window = nullptr;
  GlicInstanceImpl* panel_instance = nullptr;
  BrowserWindowInterface* first_window = GetBrowser();
  RunTestSequence(
      SetPromptSent(), OpenGlicInSecondWindow(&second_window, &panel_instance),
      // The tab opens in the most recently active window, the first one.
      Do([this]() { ASSERT_OK(ActivateWindow(GetBrowser())); }),
      OpenTabFromPanel(&panel_instance),
      WaitForPanelActiveIn(&panel_instance, &first_window, "PanelMoved"),
      Do([&]() { panel_instance->host().ClosePanel(); }),
      WaitForPanelActiveIn(&panel_instance, &second_window,
                           "PanelReactivatedInSecondWindow"),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipShowing(true),
      // Focusing the second window reshows its panel automatically.
      Do([&]() { ASSERT_OK(ActivateWindow(second_window)); }),
      CheckTipShowing(true), Do([&]() {
        SidePanelShowOptions side_panel_options{
            *second_window->GetActiveTabInterface()};
        side_panel_options.open_trigger = SidePanelOpenTrigger::kTabChanged;
        ShowOptions show_options{side_panel_options};
        show_options.invocation_source =
            mojom::InvocationSource::kReshowInactive;
        show_options.propagate_to_group = false;
        panel_instance->Show(show_options);
      }),
      CheckTipShowing(false));
}

class GlicWayfindingTipOneClickAwayBrowserTest
    : public GlicWayfindingTipBrowserTest {
 public:
  GlicWayfindingTipOneClickAwayBrowserTest()
      : GlicWayfindingTipBrowserTest({{"tip_variant", "one_click_away"}}) {
    local_hotkey_feature_.InitAndEnableFeature(features::kGlicHotkeyLocalScope);
  }

  void SetUpOnMainThread() override {
    GlicWayfindingTipBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
  }

 private:
  base::test::ScopedFeatureList local_hotkey_feature_;
};

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipOneClickAwayBrowserTest,
                       ShowsOneClickAwayText) {
  RunTestSequence(
      SetLauncherEnabled(true), SetPromptSent(), OpenFromRightClick(),
      CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipText(
          l10n_util::GetStringUTF16(IDS_GLIC_WAYFINDING_TIP_ONE_CLICK_AWAY)));
}

class GlicWayfindingTipLocalHotkeyBrowserTest
    : public GlicWayfindingTipBrowserTest {
 public:
  GlicWayfindingTipLocalHotkeyBrowserTest() {
    local_hotkey_feature_.InitAndEnableFeature(features::kGlicHotkeyLocalScope);
  }

  void SetUpOnMainThread() override {
    GlicWayfindingTipBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
  }

 private:
  base::test::ScopedFeatureList local_hotkey_feature_;
};

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipLocalHotkeyBrowserTest,
                       TipIncludesShortcutWhenHotkeyIsOn) {
  const std::u16string hotkey =
      GetLongFormShortcutText(GlicLauncherConfiguration::GetToggleHotkey());
  ASSERT_FALSE(hotkey.empty());
  RunTestSequence(
      SetLauncherEnabled(true), SetPromptSent(), OpenFromRightClick(),
      CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipText(l10n_util::GetStringFUTF16(
          IDS_GLIC_WAYFINDING_TIP_CLICK_OR_SHORTCUT, hotkey)));
}

// When local-scope hotkeys are enabled, the shortcut still shows even with the
// OS launcher disabled.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipLocalHotkeyBrowserTest,
                       TipIncludesShortcutWhenLauncherDisabled) {
  const std::u16string hotkey =
      GetLongFormShortcutText(GlicLauncherConfiguration::GetToggleHotkey());
  ASSERT_FALSE(hotkey.empty());
  RunTestSequence(
      SetLauncherEnabled(false), SetPromptSent(), OpenFromRightClick(),
      CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipText(l10n_util::GetStringFUTF16(
          IDS_GLIC_WAYFINDING_TIP_CLICK_OR_SHORTCUT, hotkey)));
}

IN_PROC_BROWSER_TEST_F(GlicWayfindingTipLocalHotkeyBrowserTest,
                       OmitsShortcutWhenHotkeyCleared) {
  RunTestSequence(
      SetLauncherEnabled(true), Do([]() {
        g_browser_process->local_state()->SetString(prefs::kGlicLauncherHotkey,
                                                    "");
      }),
      SetPromptSent(), OpenFromRightClick(), CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipText(
          l10n_util::GetStringUTF16(IDS_GLIC_WAYFINDING_TIP_CLICK_HERE)));
}

class GlicWayfindingTipNoUiBrowserTest : public GlicWayfindingTipBrowserTest {
 public:
  GlicWayfindingTipNoUiBrowserTest()
      : GlicWayfindingTipBrowserTest({{"show_ui", "false"}}) {}
};

// In the Control arm (`show_ui=false`), the cue is counted but no tip shows.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipNoUiBrowserTest,
                       ControlArmDoesNotShowTip) {
  RunTestSequence(SetPromptSent(), OpenFromRightClick(), CloseFromPanel(),
                  CheckNoTip(), CheckCueResult(WayfindingCueResult::kWouldCue),
                  CheckCueCount(1));
}

class GlicWayfindingTipNoLocalHotkeyBrowserTest
    : public GlicWayfindingTipBrowserTest {
 public:
  GlicWayfindingTipNoLocalHotkeyBrowserTest() {
    local_hotkey_feature_.InitAndDisableFeature(
        features::kGlicHotkeyLocalScope);
  }

 private:
  base::test::ScopedFeatureList local_hotkey_feature_;
};

// When local-scope hotkeys and the OS launcher are both off, the tip omits the
// shortcut.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipNoLocalHotkeyBrowserTest,
                       OmitsShortcutWhenLauncherDisabled) {
  RunTestSequence(
      SetLauncherEnabled(false), SetPromptSent(), OpenFromRightClick(),
      CloseFromPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckTipText(
          l10n_util::GetStringUTF16(IDS_GLIC_WAYFINDING_TIP_CLICK_HERE)));
}

class GlicWayfindingTipNewTabDaisyChainBrowserTest
    : public GlicWayfindingTipBrowserTest {
 public:
  GlicWayfindingTipNewTabDaisyChainBrowserTest() {
    daisy_chain_feature_.InitAndEnableFeature(features::kGlicDaisyChainNewTabs);
  }

 private:
  base::test::ScopedFeatureList daisy_chain_feature_;
};

// When new-tab daisy chaining keeps Glic open on a new tab page as a new
// conversation, opening a new tab does not show the tip or burn a cap; closing
// the daisy-chained panel afterward still shows the tip.
IN_PROC_BROWSER_TEST_F(GlicWayfindingTipNewTabDaisyChainBrowserTest,
                       NewTabDaisyChainingDoesNotShowTip) {
  GlicInstanceImpl* first_instance = nullptr;
  RunTestSequence(
      SetPromptSent(), OpenFromRightClick(),
      CheckResult(
          [this]() {
            return GetProfile()->GetPrefs()->GetBoolean(
                prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled);
          },
          true, "KeepSidePanelOpenOnNewTabsEnabled"),
      Do([this, &first_instance]() {
        first_instance = GetOnlyGlicInstance();
        ASSERT_NE(first_instance, nullptr);
        chrome::NewTab(GetBrowser(), NewTabTypes::kNewTabCommand);
      }),
      CheckResult([this]() { return GetTabListInterface()->GetTabCount(); }, 2,
                  "NewTabCreated"),
      // There are two instances now, so look up the new tab's.
      PollUntil(
          [this]() {
            GlicInstanceImpl* instance = GetActiveTabInstance();
            return instance && instance->IsShowing();
          },
          "NewTabGlicShowing"),
      CheckResult(
          [this, &first_instance]() {
            GlicInstanceImpl* second_instance = GetActiveTabInstance();
            return second_instance != nullptr &&
                   second_instance != first_instance;
          },
          true, "NewConversationInstanceCreated"),
      CheckNoTip(), CheckCueCount(0), CloseActiveTabPanel(),
      WaitForPromo(feature_engagement::kIPHGlicAskGeminiWayfindingFeature),
      CheckCueResult(WayfindingCueResult::kWouldCue), CheckCueCount(1));
}

}  // namespace

}  // namespace glic
