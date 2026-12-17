// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/performance_manager/test_support/page_discarding_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom-shared.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit.h"
#include "chrome/browser/resource_coordinator/tab_manager.h"
#include "chrome/browser/resource_coordinator/utils.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/performance_controls/memory_saver_bubble_controller.h"
#include "chrome/browser/ui/performance_controls/memory_saver_chip_tab_helper.h"
#include "chrome/browser/ui/performance_controls/test_support/memory_saver_interactive_test_mixin.h"
#include "chrome/browser/ui/recently_audible_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_interactive_test_mixin.h"
#include "chrome/browser/ui/views/performance_controls/memory_saver_bubble_view.h"
#include "chrome/browser/ui/views/performance_controls/memory_saver_resource_view.h"
#include "chrome/browser/ui/views/tabs/tab/tab_icon.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/webui/test_support/webui_interactive_test_mixin.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/public/user_tuning/prefs.h"
#include "components/prefs/pref_service.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "third_party/blink/public/common/switches.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/text/bytes_formatting.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "url/gurl.h"

using ::performance_manager::testing::ScopedSetAllPagesDiscardableForTesting;

namespace {
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFirstTabContents);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTabContents);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kThirdTabContents);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kPerformanceSettingsTab);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAudioIsAudible);

constexpr char kSkipPixelTestsReason[] = "Should only run in pixel_tests.";

constexpr char kDocumentWithAudio[] = "/autoplay_audio.html";
constexpr char kDocumentWithVideo[] = "/media/bigbuck-player.html";
constexpr char kDocumentWithForm[] = "/form_interaction.html";

// The URL to load in a secondary tab, opened to deactivate the discardable
// tab under test.
constexpr std::string_view kOtherPage = chrome::kChromeUINewTabURL;

}  // namespace

// Tests Discarding on pages with various types of content
class MemorySaverDiscardPolicyInteractiveTest
    : public MemorySaverInteractiveTestMixin<InteractiveBrowserTest>,
      public ::testing::WithParamInterface<bool> {
 public:
  MemorySaverDiscardPolicyInteractiveTest() {
    scoped_feature_list_.InitWithFeatureState(features::kWebContentsDiscard,
                                              GetParam());
  }
  ~MemorySaverDiscardPolicyInteractiveTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    InteractiveBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->StartAcceptingConnections();
  }

  void TearDownOnMainThread() override {
    EXPECT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
    InteractiveBrowserTest::TearDownOnMainThread();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    MemorySaverInteractiveTestMixin<InteractiveBrowserTest>::SetUpCommandLine(
        command_line);
    // Some builders are flaky due to slower loading interacting with
    // deferred commits.
    command_line->AppendSwitch(blink::switches::kAllowPreCommitInput);
  }

  auto PressKeyboard() {
    return Do(base::BindLambdaForTesting([=, this]() {
      // Send multiple key presses to reduce flakiness.
      ASSERT_TRUE(ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_A, false,
                                                  false, false, false));
      ASSERT_TRUE(ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_B, false,
                                                  false, false, false));
    }));
  }

  void OnRecentlyAudibleCallback(const ui::ElementIdentifier& contents_id,
                                 bool recently_audible) {
    if (recently_audible) {
      ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
          ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
              contents_id, BrowserElements::From(browser())->GetContext()),
          kAudioIsAudible);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(MemorySaverDiscardPolicyInteractiveTest,
                       TabWithVideoNotDiscarded) {
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kVideoIsPlaying);
  const char kPlayVideo[] = "(el) => { el.play(); }";
  const DeepQuery video = {"#video"};
  constexpr char kMediaIsPlaying[] =
      "(el) => { return el.currentTime > 0.1 && !el.paused && !el.ended && "
      "el.readyState > 2; }";

  StateChange video_is_playing;
  video_is_playing.event = kVideoIsPlaying;
  video_is_playing.where = video;
  video_is_playing.test_function = kMediaIsPlaying;

  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents,
                          embedded_test_server()->GetURL(kDocumentWithVideo)),
      ExecuteJsAt(kFirstTabContents, video, kPlayVideo),
      WaitForStateChange(kFirstTabContents, video_is_playing),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      TryDiscardTab(0), CheckTabIsDiscarded(0, false));
}

// Check that a tab playing audio in the background won't be discarded
IN_PROC_BROWSER_TEST_P(MemorySaverDiscardPolicyInteractiveTest,
                       TabWithAudioNotDiscarded) {
  const DeepQuery audio = {"audio"};

  base::CallbackListSubscription subscription =
      RecentlyAudibleHelper::FromWebContents(
          browser()->GetTabStripModel()->GetWebContentsAt(0))
          ->RegisterRecentlyAudibleChangedCallback(
              base::BindRepeating(&MemorySaverDiscardPolicyInteractiveTest::
                                      OnRecentlyAudibleCallback,
                                  base::Unretained(this), kFirstTabContents));

  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents,
                          embedded_test_server()->GetURL(kDocumentWithAudio)),
      ExecuteJsAt(kFirstTabContents, audio, "(el) => { el.play(); }"),
      WaitForEvent(kFirstTabContents, kAudioIsAudible),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      TryDiscardTab(0), CheckTabIsDiscarded(0, false));
}

// Check that a form in the background but was interacted with by the user
// won't be discarded
IN_PROC_BROWSER_TEST_P(MemorySaverDiscardPolicyInteractiveTest,
                       TabWithFormNotDiscarded) {
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kInputIsFocused);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kInputValueIsUpated);
  const DeepQuery input_text_box = {"#value"};

  StateChange input_is_focused;
  input_is_focused.event = kInputIsFocused;
  input_is_focused.where = input_text_box;
  input_is_focused.type = StateChange::Type::kExistsAndConditionTrue;
  input_is_focused.test_function =
      "(el) => { return el === document.activeElement; }";

  StateChange input_value_updated;
  input_value_updated.event = kInputValueIsUpated;
  input_value_updated.where = input_text_box;
  input_value_updated.type = StateChange::Type::kExistsAndConditionTrue;
  input_value_updated.test_function = "(el) => { return el.value !== 'test'; }";

  const GURL url = embedded_test_server()->GetURL(kDocumentWithForm);

  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, url),
      WaitForWebContentsReady(kFirstTabContents, url),

      // Move focus off of the omnibox
      MoveMouseTo(kFirstTabContents, input_text_box), ClickMouse(),

      // Wait until the input text box is focused and simulate typing a letter
      ExecuteJsAt(kFirstTabContents, input_text_box,
                  "() => { FocusTextField(); }"),

      WaitForStateChange(kFirstTabContents, input_is_focused), PressKeyboard(),
      WaitForStateChange(kFirstTabContents, input_value_updated),

      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage), 1),
      TryDiscardTab(0), CheckTabIsDiscarded(0, false));
}

// Check that tabs with enabled notifications won't be discarded
IN_PROC_BROWSER_TEST_P(MemorySaverDiscardPolicyInteractiveTest,
                       TabWithNotificationNotDiscarded) {
  // HTTPS because only secure origins can get the notification permission.
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  https_server.ServeFilesFromSourceDirectory(GetChromeTestDataDir());
  ASSERT_TRUE(https_server.Start());

  // Grant notification permission by default (only works for secure origins).
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS,
                                 ContentSetting::CONTENT_SETTING_ALLOW);
  RunTestSequence(InstrumentTab(kFirstTabContents, 0),
                  NavigateWebContents(
                      kFirstTabContents,
                      https_server.GetURL(
                          "a.test", "/notifications/notification_tester.html")),
                  AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
                  TryDiscardTab(0), CheckTabIsDiscarded(0, false));
}

// Tests the functionality of the Memory Saver page action chip
class MemorySaverChipInteractiveTest
    : public PageActionInteractiveTestMixin<
          MemorySaverInteractiveTestMixin<InteractiveBrowserTest>>,
      public ::testing::WithParamInterface<bool> {
 public:
  MemorySaverChipInteractiveTest() {
    scoped_feature_list_.InitWithFeatureState(features::kWebContentsDiscard,
                                              GetParam());
  }

  ~MemorySaverChipInteractiveTest() override = default;

  void SetUpOnMainThread() override {
    MemorySaverInteractiveTestMixin::SetUpOnMainThread();

    SetMemorySaverModeEnabled(true);

    // Discard tabs unconditionally in Chip tests.
    unconditionally_discard_pages_ =
        std::make_unique<ScopedSetAllPagesDiscardableForTesting>();
  }

  void TearDownOnMainThread() override {
    unconditionally_discard_pages_.reset();
    MemorySaverInteractiveTestMixin::TearDownOnMainThread();
  }

  views::BubbleDialogDelegate* GetMemorySaverBubble() {
    return memory_saver::MemorySaverBubbleController::From(browser())
        ->bubble_for_testing();
  }

  using PageActionInteractiveTestMixin::WaitForPageActionChipVisible;

  auto WaitForPageActionChipVisible() {
    MultiStep steps = WaitForPageActionChipVisible(kActionShowMemorySaverChip);
    return steps;
  }

  auto CheckChipIsExpandedState(bool is_expanded) {
    MultiStep steps = Steps(
        is_expanded ? WaitForPageActionChipVisible(kActionShowMemorySaverChip)
                    : WaitForPageActionIconVisible(kActionShowMemorySaverChip),
        // Check expanded status by seeing if chip has text.
        CheckResult(
            [this]() {
              return !page_actions::PageActionTestAccessor(
                          browser(), kActionShowMemorySaverChip)
                          .GetText()
                          .empty();
            },
            is_expanded));
    AddDescriptionPrefix(steps, "CheckChipIsExpandedState()");
    return steps;
  }

  // Discard and reload the tab at discard_tab_index the number of times the
  // memory saver page action chip can expand so subsequent discards
  // will result in the chip staying in its collapsed state
  auto DiscardTabUntilChipStopsExpanding(
      size_t discard_tab_index,
      size_t non_discard_tab_index,
      const ui::ElementIdentifier& contents_id) {
    MultiStep steps;
    for (int i = 0; i < MemorySaverChipTabHelper::kEducationCount; i++) {
      steps += Steps(SelectTab(kTabStripElementId, non_discard_tab_index),
                     DiscardAndReloadTab(discard_tab_index, contents_id),
                     CheckChipIsExpandedState(true));
    }
    AddDescriptionPrefix(steps, "DiscardTabUntilChipStopsExpanding()");
    return steps;
  }

  // Opens the bubble. Uses a keyboard-triggered invocation because the WebUI
  // page action's reopen suppressor only debounces *pointer* clicks that land
  // shortly after the bubble closed. Several tests dismiss the bubble and
  // immediately press the chip again (faster than any real user could), which
  // would otherwise be swallowed as a spurious reopen. The suppression window
  // itself must stay at its production value so that late WebUI pointer events
  // from MousePressPageActionButton() are still absorbed.
  auto PressPageActionButton() {
    MultiStep steps = Steps(
        WaitForPageActionButtonVisible(kActionShowMemorySaverChip),
        InvokePageAction(kActionShowMemorySaverChip, InputType::kKeyboard));
    AddDescriptionPrefix(steps, "PressPageActionButton()");
    return steps;
  }

  // With the new page action framework, a few tests explicitly require a
  // mouse-driven button press. Eg, in practice mouse click on the chip will
  // dismiss the associated bubble. Sending a key event directly to the chip
  // in tests will not. See crbug.com/395901614.
  auto MousePressPageActionButton() {
    MultiStep steps =
        Steps(WaitForPageActionButtonVisible(kActionShowMemorySaverChip),
              MoveMouseTo(kMemorySaverChipElementId), ClickMouse());
    AddDescriptionPrefix(steps, "MousePressPageActionButton()");
    return steps;
  }

  auto NameTab(int index, std::string name) {
    return NameViewRelative(
        kBrowserViewElementId, name,
        base::BindOnce(
            [](int index, BrowserView* browser_view) -> views::View* {
              auto* const model = browser_view->browser()->GetTabStripModel();
              if (index < 0 || index >= model->count()) {
                return nullptr;
              }
              return browser_view->tab_strip_view()->GetTabAnchorView(
                  model->GetTabAtIndex(index)->GetHandle());
            },
            index));
  }

  // Sets discard usage on the active tab for deterministic UI testing.
  auto SetTabPreDiscardMemoryUsage(size_t index, base::ByteSize usage) {
    return Do(base::BindLambdaForTesting([=, this]() {
      content::WebContents* web_contents =
          browser()->GetTabStripModel()->GetWebContentsAt(index);
      auto* pre_discard_resource_usage =
          performance_manager::user_tuning::UserPerformanceTuningManager::
              PreDiscardResourceUsage::FromWebContents(web_contents);
      pre_discard_resource_usage->UpdateDiscardInfo(
          usage, ::mojom::LifecycleUnitDiscardReason::PROACTIVE);
    }));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<ScopedSetAllPagesDiscardableForTesting>
      unconditionally_discard_pages_;
};

// Page Action Chip should appear expanded the first three times a tab is
// discarded and collapse all subsequent times
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest, PageActionChipShows) {
  RunTestSequence(InstrumentTab(kFirstTabContents, 0),
                  NavigateWebContents(kFirstTabContents, GetURL()),
                  AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
                  SelectTab(kTabStripElementId, 0),
                  EnsureNotPresent(kMemorySaverChipElementId),
                  DiscardTabUntilChipStopsExpanding(0, 1, kFirstTabContents),
                  SelectTab(kTabStripElementId, 1),
                  DiscardAndReloadTab(0, kFirstTabContents),
                  CheckChipIsExpandedState(false));
}

// Page Action chip should collapses after navigating to a tab without a chip
// TODO(crbug.com/436684093) Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_PageActionChipCollapseOnTabSwitch \
  DISABLED_PageActionChipCollapseOnTabSwitch
#else
#define MAYBE_PageActionChipCollapseOnTabSwitch \
  PageActionChipCollapseOnTabSwitch
#endif
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       MAYBE_PageActionChipCollapseOnTabSwitch) {
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GetURL()),
      EnsureNotPresent(kMemorySaverChipElementId),
      DiscardAndReloadTab(0, kFirstTabContents), CheckChipIsExpandedState(true),
      // Wait for the chip to be tracked as shown before switching tabs so
      // `WaitForHide()` waits for the tab-1 hide rather than completing before
      // tab 0's deferred show IPC arrives.
      WaitForShow(kMemorySaverChipElementId), SelectTab(kTabStripElementId, 1),
      WaitForHide(kMemorySaverChipElementId), SelectTab(kTabStripElementId, 0),
      CheckChipIsExpandedState(false), WaitForShow(kMemorySaverChipElementId),
      SelectTab(kTabStripElementId, 1), WaitForHide(kMemorySaverChipElementId));
}

// Page Action chip should stay collapsed when navigating between two
// discarded tabs
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       ChipCollapseRemainCollapse) {
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GetURL()),
      EnsureNotPresent(kMemorySaverChipElementId),
      DiscardAndReloadTab(0, kFirstTabContents), CheckChipIsExpandedState(true),
      DiscardAndReloadTab(1, kSecondTabContents),
      CheckChipIsExpandedState(true), SelectTab(kTabStripElementId, 0),
      WaitForShow(kFirstTabContents), CheckChipIsExpandedState(false),
      SelectTab(kTabStripElementId, 1), WaitForShow(kSecondTabContents),
      CheckChipIsExpandedState(false));
}

// Page Action chip is hidden when omnibox popup is open and shows after the
// popup is closed
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       ChipShowsAfterOmniboxPopupIsClosed) {
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GetURL()),
      EnsureNotPresent(kMemorySaverChipElementId),
      DiscardAndReloadTab(0, kFirstTabContents),
      // Wait for the chip to be tracked as shown before switching tabs so
      // `WaitForHide()` below waits for the tab-1 hide rather than completing
      // immediately while tab 0's initial show IPC is still in flight.
      WaitForShow(kMemorySaverChipElementId), SelectTab(kTabStripElementId, 1),
      WaitForHide(kMemorySaverChipElementId), SelectTab(kTabStripElementId, 0),
      WaitForShow(kMemorySaverChipElementId), FocusElement(kOmniboxElementId),
      // Start typing into the omnibox.
      EnterText(kOmniboxElementId, u"query"),
      WaitForHide(kMemorySaverChipElementId),
      // Clear the input.
      SendKeyPress(kFirstTabContents, ui::VKEY_ESCAPE),
      // Exit the editing mode.
      SendKeyPress(kFirstTabContents, ui::VKEY_ESCAPE),
      WaitForShow(kMemorySaverChipElementId));
}

// Page Action chip should only show on discarded non-chrome pages
// TODO(crbug.com/436684093) Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ChipShowsOnNonChromeSites DISABLED_ChipShowsOnNonChromeSites
#else
#define MAYBE_ChipShowsOnNonChromeSites ChipShowsOnNonChromeSites
#endif
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       MAYBE_ChipShowsOnNonChromeSites) {
  // Any Chrome page that can be reliably discarded. This was
  // previously the NTP, but NTP is sometimes ineligible for proactive tab
  // discard.
  constexpr std::string_view kDiscardableInternalPage =
      chrome::kChromeUIVersionURL;

  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kDiscardableInternalPage)),

      // Discards tab on non-chrome page
      DiscardAndReloadTab(0, kFirstTabContents), WaitForPageActionChipVisible(),
      // Wait for the chip to be tracked as shown before switching to tab 1 so
      // `WaitForHide()` below waits for tab 1's hide IPC.
      WaitForShow(kMemorySaverChipElementId),

      // Discards tab on chrome:// page
      TryDiscardTab(1), CheckTabIsDiscarded(1, true),
      SelectTab(kTabStripElementId, 1), WaitForHide(kMemorySaverChipElementId));
}

// Memory Saver Dialog bubble should close after clicking the "OK" button
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       CloseBubbleOnOkButtonClick) {
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      DiscardAndReloadTab(0, kFirstTabContents), PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      PressButton(MemorySaverBubbleView::kMemorySaverDialogOkButton),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId));
}

// Memory Saver dialog bubble should close after clicking on the "X"
// close button
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       CloseBubbleOnCloseButtonClick) {
  constexpr char kDialogCloseButton[] = "dialog_close_button";

  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      DiscardAndReloadTab(0, kFirstTabContents), PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      NameView(
          kDialogCloseButton, base::BindLambdaForTesting([&]() {
            return static_cast<views::View*>(
                GetMemorySaverBubble()->GetBubbleFrameView()->close_button());
          })),
      PressButton(kDialogCloseButton),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId));
}

// Memory Saver Dialog bubble should close after clicking on
// the page action chip again
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest, CloseBubbleOnChipClick) {
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      DiscardAndReloadTab(0, kFirstTabContents), PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      MousePressPageActionButton(),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId));
}

// Memory Saver dialog bubble should close when clicking to navigate to
// another tab
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest, CloseBubbleOnTabSwitch) {
  constexpr char kSecondTab[] = "second_tab";

  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      DiscardAndReloadTab(0, kFirstTabContents), PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      NameTab(1, kSecondTab), MoveMouseTo(kSecondTab), ClickMouse(),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId));
}

// TODO(crbug.com/407785192): Fix and re-enable
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       BubbleCorrectlyReportingMemorySaved) {
  // Simulate a page larger than the threshold for showing savings UI.
  static constexpr base::ByteSize kMemoryUsage = base::GiB(1);
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      DiscardAndReloadTab(0, kFirstTabContents),
      SetTabPreDiscardMemoryUsage(0, kMemoryUsage), PressPageActionButton(),
      WaitForShow(MemorySaverResourceView::
                      kMemorySaverResourceViewMemorySavingsElementId),
      CheckView(MemorySaverResourceView::
                    kMemorySaverResourceViewMemorySavingsElementId,
                [](views::Label* label) {
                  return label->GetText().find(ui::FormatBytes(kMemoryUsage)) !=
                         std::string::npos;
                })

  );
}

// Memory Saver Dialog bubble should add the site it is currently on
// to the exceptions list if the cancel button of the dialog bubble is clicked.
// Opening the dialog button again will cause the cancel button to give users
// the option to go to settings instead.
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       ModifyExceptionsListOnCancelButtonClick) {
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      DiscardAndReloadTab(0, kFirstTabContents), PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      CheckViewProperty(
          MemorySaverBubbleView::kMemorySaverDialogCancelButton,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(
              IDS_MEMORY_SAVER_DIALOG_BUTTON_ADD_TO_EXCLUSION_LIST)),
      // Clicking the dialog's cancel button should add the site to the
      // exception list
      PressButton(MemorySaverBubbleView::kMemorySaverDialogCancelButton),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      Do(base::BindLambdaForTesting([=, this]() {
        PrefService* const pref_service = browser()->GetProfile()->GetPrefs();
        const base::DictValue& discard_exception =
            pref_service->GetDict(performance_manager::user_tuning::prefs::
                                      kTabDiscardingExceptionsWithTime);
        EXPECT_EQ(1u, discard_exception.size());
        std::string current_site_host = browser()
                                            ->GetTabStripModel()
                                            ->GetActiveWebContents()
                                            ->GetURL()
                                            .GetHost();
        EXPECT_TRUE(discard_exception.contains(current_site_host));
      })),

      // Dialog's cancel button should now allow users to navigate to the
      // performance settings page
      PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      CheckViewProperty(
          MemorySaverBubbleView::kMemorySaverDialogCancelButton,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(IDS_MEMORY_SAVER_DIALOG_SETTINGS_BUTTON)),
      PressButton(MemorySaverBubbleView::kMemorySaverDialogCancelButton),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      Check(base::BindLambdaForTesting(
          [&]() { return browser()->GetTabStripModel()->count() == 3; })),
      InstrumentTab(kPerformanceSettingsTab, 2),
      WaitForWebContentsReady(
          kPerformanceSettingsTab,
          GURL(chrome::GetSettingsUrl(chrome::kPerformanceSubPage))));
}

// Memory Saver Dialog bubble's cancel button's state should be preserved
// for that tab even when navigating to another tab.
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       CancelButtonStatePreservedWhenSwitchingTabs) {
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL("a.test", "/title1.html")),
      AddInstrumentedTab(kSecondTabContents, GetURL("b.test", "/title1.html")),
      DiscardAndReloadTab(0, kFirstTabContents), TryDiscardTab(1),
      PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      // Add site to the exceptions list
      PressButton(MemorySaverBubbleView::kMemorySaverDialogCancelButton),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),

      // Check that the cancel button can go to settings page
      PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      CheckViewProperty(
          MemorySaverBubbleView::kMemorySaverDialogCancelButton,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(IDS_MEMORY_SAVER_DIALOG_SETTINGS_BUTTON)),
      MousePressPageActionButton(),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      // Second tab's cancel button should allow users to exclude the site
      // since this tab's site wasn't excluded yet
      SelectTab(kTabStripElementId, 1), WaitForShow(kSecondTabContents),
      Do([this]() { content::WaitForLoadStop(GetWebContentsAt(1)); }),
      WaitForPageActionChipVisible(), PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      CheckViewProperty(
          MemorySaverBubbleView::kMemorySaverDialogCancelButton,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(
              IDS_MEMORY_SAVER_DIALOG_BUTTON_ADD_TO_EXCLUSION_LIST)),
      MousePressPageActionButton(),
      WaitForHide(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      // Ensure that the first tab's cancel button continues to allow users
      // to navigate to the settings page even after we selected another tab
      SelectTab(kTabStripElementId, 0), WaitForShow(kFirstTabContents),
      Do([this]() { content::WaitForLoadStop(GetWebContentsAt(0)); }),
      PressPageActionButton(),
      WaitForShow(MemorySaverBubbleView::kMemorySaverDialogBodyElementId),
      CheckViewProperty(
          MemorySaverBubbleView::kMemorySaverDialogCancelButton,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(IDS_MEMORY_SAVER_DIALOG_SETTINGS_BUTTON)));
}

// The memory saver chip dialog renders a gauge style visualization that
// must be rendered correctly.
IN_PROC_BROWSER_TEST_P(MemorySaverChipInteractiveTest,
                       RenderVisualizationInDialog) {
  RunTestSequence(
      SetOnIncompatibleAction(OnIncompatibleAction::kSkipTest,
                              kSkipPixelTestsReason),
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      ForceRefreshMemoryMetrics(), DiscardAndReloadTab(0, kFirstTabContents),
      SetTabPreDiscardMemoryUsage(0, base::MiB(135)), PressPageActionButton(),
      WaitForShow(
          MemorySaverBubbleView::kMemorySaverDialogResourceViewElementId),
      Screenshot(MemorySaverBubbleView::kMemorySaverDialogResourceViewElementId,
                 /*screenshot_name=*/"MemorySaverResourceView",
                 /*baseline_cl=*/"5280502"));
}

class MemorySaverDiscardIndicatorIPHTest
    : public MemorySaverInteractiveTestMixin<InteractiveFeaturePromoTest>,
      public ::testing::WithParamInterface<bool> {
 public:
  MemorySaverDiscardIndicatorIPHTest()
      : MemorySaverInteractiveTestMixin(
            InteractiveFeaturePromoTestApi::UseDefaultTrackerAllowingPromos(
                {feature_engagement::kIPHDiscardRingFeature})) {
    scoped_feature_list_.InitWithFeatureState(features::kWebContentsDiscard,
                                              GetParam());
  }
  ~MemorySaverDiscardIndicatorIPHTest() override = default;

  void SetUpOnMainThread() override {
    MemorySaverInteractiveTestMixin::SetUpOnMainThread();
    SetMemorySaverModeEnabled(true);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(MemorySaverDiscardIndicatorIPHTest,
                       IPHAppearsWhenTabIsDiscarded) {
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      TryDiscardTab(0), CheckTabIsDiscarded(0, true),
      WaitForPromo(feature_engagement::kIPHDiscardRingFeature),
      PressNonDefaultPromoButton(), InstrumentTab(kThirdTabContents, 2),
      WaitForWebContentsReady(
          kThirdTabContents,
          GURL(chrome::GetSettingsUrl(chrome::kPerformanceSubPage))));
}

class MemorySaverImprovedFaviconTreatmentTest
    : public WebUiInteractiveTestMixin<
          MemorySaverInteractiveTestMixin<InteractiveBrowserTest>>,
      public ::testing::WithParamInterface<bool> {
 public:
  static auto IsShowingDiscardIndicator(bool showing) {
    return [showing](TabIcon* tab_icon) {
      return showing == tab_icon->GetShowingDiscardIndicator();
    };
  }

  MemorySaverImprovedFaviconTreatmentTest() {
    scoped_feature_list_.InitWithFeatureState(features::kWebContentsDiscard,
                                              GetParam());
  }
  ~MemorySaverImprovedFaviconTreatmentTest() override = default;

  void SetUpOnMainThread() override {
    MemorySaverInteractiveTestMixin::SetUpOnMainThread();
    SetMemorySaverModeEnabled(true);
  }
  TabStripRegionView* GetTabStripView() {
    return BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view();
  }

  TabIcon* GetTabIcon(int tab_index) {
    return views::AsViewClass<TabIcon>(
        GetTabStripView()
            ->GetTabAnchorView(browser()
                                   ->GetTabStripModel()
                                   ->GetTabAtIndex(tab_index)
                                   ->GetHandle())
            ->GetViewByElementId(kTabIconElementId));
  }

 private:
  const gfx::AnimationTestApi::RenderModeResetter disable_rich_animations_ =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(MemorySaverImprovedFaviconTreatmentTest,
                       FaviconTreatmentOnDiscard) {
  constexpr char kFirstTabFavicon[] = "first_tab_favicon";

  RunTestSequence(
      SetOnIncompatibleAction(OnIncompatibleAction::kSkipTest,
                              kSkipPixelTestsReason),
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(kSecondTabContents, GURL(kOtherPage)),
      TryDiscardTab(0), CheckTabIsDiscarded(0, true),
      NameView(kFirstTabFavicon, base::BindLambdaForTesting([&]() {
                 return views::AsViewClass<views::View>(GetTabIcon(0));
               })),
      WaitForEvent(kFirstTabFavicon, kDiscardAnimationFinishes),
      Screenshot(kFirstTabFavicon,
                 /*screenshot_name=*/"NoFadeSlightlySmallerFaviconOnDiscard",
                 /*baseline_cl=*/"5493847"));
}

IN_PROC_BROWSER_TEST_P(MemorySaverImprovedFaviconTreatmentTest,
                       DiscardRingTreatmentSetting) {
  constexpr char kFirstTabFavicon[] = "first_tab_favicon";
  const WebContentsInteractionTestUtil::DeepQuery
      discard_ring_treatment_setting = {
          "settings-ui",
          "settings-main",
          "settings-performance-page-index",
          "settings-performance-page",
          "settings-toggle-button#discardRingTreatmentToggleButton",
          "cr-toggle#control"};
  g_browser_process->local_state()->SetBoolean(
      performance_manager::user_tuning::prefs::kDiscardRingTreatmentEnabled,
      true);
  RunTestSequence(
      InstrumentTab(kFirstTabContents, 0),
      NavigateWebContents(kFirstTabContents, GetURL()),
      AddInstrumentedTab(
          kPerformanceSettingsTab,
          GURL(chrome::GetSettingsUrl(chrome::kPerformanceSubPage))),
      TryDiscardTab(0), CheckTabIsDiscarded(0, true),
      NameView(kFirstTabFavicon, base::BindLambdaForTesting([&]() {
                 return views::AsViewClass<views::View>(GetTabIcon(0));
               })),
      CheckView(kFirstTabFavicon, IsShowingDiscardIndicator(true)),
      ClickElement(kPerformanceSettingsTab, discard_ring_treatment_setting),
      WaitForButtonStateChange(kPerformanceSettingsTab,
                               discard_ring_treatment_setting, false),
      CheckView(kFirstTabFavicon, IsShowingDiscardIndicator(false)),
      ClickElement(kPerformanceSettingsTab, discard_ring_treatment_setting),
      WaitForButtonStateChange(kPerformanceSettingsTab,
                               discard_ring_treatment_setting, true),
      CheckView(kFirstTabFavicon, IsShowingDiscardIndicator(true)));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    MemorySaverDiscardPolicyInteractiveTest,
    testing::Bool(),
    [](const ::testing::TestParamInfo<
        MemorySaverDiscardPolicyInteractiveTest::ParamType>& info) {
      return info.param ? "RetainedWebContents" : "UnretainedWebContents";
    });

// TODO(crbug.com/404543902): Add cases for new Page Action framework.
INSTANTIATE_TEST_SUITE_P(,
                         MemorySaverChipInteractiveTest,
                         testing::Bool(),
                         [](const ::testing::TestParamInfo<
                             MemorySaverChipInteractiveTest::ParamType>& info) {
                           return info.param ? "RetainedWebContents"
                                             : "UnretainedWebContents";
                         });

INSTANTIATE_TEST_SUITE_P(
    ,
    MemorySaverDiscardIndicatorIPHTest,
    testing::Bool(),
    [](const ::testing::TestParamInfo<
        MemorySaverDiscardIndicatorIPHTest::ParamType>& info) {
      return info.param ? "RetainedWebContents" : "UnretainedWebContents";
    });

INSTANTIATE_TEST_SUITE_P(
    ,
    MemorySaverImprovedFaviconTreatmentTest,
    testing::Bool(),
    [](const ::testing::TestParamInfo<
        MemorySaverImprovedFaviconTreatmentTest::ParamType>& info) {
      return info.param ? "RetainedWebContents" : "UnretainedWebContents";
    });
