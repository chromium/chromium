// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_action_tab_helper.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/process/kill.h"
#include "base/run_loop.h"
#include "base/test/icu_test_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/text_selection/browser/manual_surrounding_text_local_frame.h"
#include "chrome/browser/text_selection/browser/selection_action_presenter.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

namespace text_selection {
namespace {

using ::testing::_;
using ::testing::Return;
using ::testing::ReturnRef;

class CountingSelectionActionPresenter : public SelectionActionPresenter {
 public:
  explicit CountingSelectionActionPresenter(int* external_hide_count = nullptr)
      : external_hide_count_(external_hide_count) {}

  void Show(tabs::TabInterface& tab,
            content::RenderFrameHost& source_frame,
            const gfx::Rect& anchor_rect_in_screen,
            const SelectionAction& primary_action,
            const ClassifiedSelection& selection) override {
    ++show_count_;
    last_anchor_rect_ = anchor_rect_in_screen;
  }

  void Hide() override {
    ++hide_count_;
    if (external_hide_count_) {
      ++(*external_hide_count_);
    }
  }

  int show_count() const { return show_count_; }
  int hide_count() const { return hide_count_; }
  const gfx::Rect& last_anchor_rect() const { return last_anchor_rect_; }

 private:
  int show_count_ = 0;
  int hide_count_ = 0;
  gfx::Rect last_anchor_rect_;
  raw_ptr<int> external_hide_count_ = nullptr;
};

// Initialized before `ChromeRenderViewHostTestHarness` constructs
// `content::BrowserTaskEnvironment` (and destroyed after it) to avoid TSan
// races with ThreadPool reads of `base::FeatureList` or global ICU defaults.
class ScopedFeatureListHolder {
 protected:
  explicit ScopedFeatureListHolder(
      const base::FieldTrialParams& feature_params) {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kTextSelectionActions, feature_params);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::ScopedRestoreICUDefaultLocale scoped_locale_{"en_US"};
  base::test::ScopedRestoreDefaultTimezone scoped_tz_{"America/Los_Angeles"};
};

class TextSelectionActionTabHelperTest
    : private ScopedFeatureListHolder,
      public ChromeRenderViewHostTestHarness {
 public:
  explicit TextSelectionActionTabHelperTest(
      const base::FieldTrialParams& feature_params = {})
      : ScopedFeatureListHolder(feature_params),
        ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    ON_CALL(tab_, GetContents()).WillByDefault(Return(web_contents()));
    ON_CALL(tab_, GetProfile()).WillByDefault(Return(profile()));
    ON_CALL(tab_, IsActivated()).WillByDefault(Return(true));
    ON_CALL(tab_, IsInNormalWindow()).WillByDefault(Return(true));
    ON_CALL(tab_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(tab_, RegisterWillDeactivate(_))
        .WillByDefault([this](tabs::TabInterface::WillDeactivateCallback cb) {
          return will_deactivate_callbacks_.Add(std::move(cb));
        });
    ON_CALL(tab_, RegisterWillDetach(_))
        .WillByDefault([this](tabs::TabInterface::WillDetach cb) {
          return will_detach_callbacks_.Add(std::move(cb));
        });

    auto presenter = std::make_unique<CountingSelectionActionPresenter>();
    presenter_ = presenter.get();
    helper_ = std::make_unique<TextSelectionActionTabHelper>(
        tab_, web_contents(),
        base::BindRepeating(&TextSelectionActionTabHelperTest::OnShowingUI,
                            base::Unretained(this)),
        std::move(presenter));
  }

  void TearDown() override {
    presenter_ = nullptr;
    helper_.reset();
    // Disconnect frame Mojo pipes and flush while `BrowserTaskEnvironment` is
    // still alive so fake receivers and callbacks tear down on the UI sequence.
    DeleteContents();
    base::RunLoop().RunUntilIdle();
    fake_frames_.clear();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  void NotifyTextSelectionChanged(content::RenderFrameHost* rfh,
                                  std::u16string_view selected_text) {
    // Mirror `RenderFrameHostImpl::TextSelectionChanged()`, which lazily
    // registers `rfh`'s view with `TextInputManager` before dispatching the
    // `WebContentsObserver` callback (required by `GetTextSelectionBounds()`).
    if (content::RenderWidgetHostView* view = rfh->GetView()) {
      std::ignore = view->GetSelectedText();
    }
    static_cast<content::WebContentsObserver*>(helper_.get())
        ->OnTextSelectionChanged(rfh, selected_text);
  }
  content::WebContentsObserver* web_contents_observer() {
    return helper_.get();
  }
  content::RenderWidgetHost::InputEventObserver* input_observer() {
    return helper_.get();
  }

  void SendLeftMouseEvent(content::RenderWidgetHost* rwh,
                          blink::WebInputEvent::Type type) {
    blink::WebMouseEvent event(
        type, blink::WebInputEvent::kNoModifiers,
        blink::WebInputEvent::GetStaticTimeStampForTests());
    event.button = blink::WebPointerProperties::Button::kLeft;
    input_observer()->OnInputEvent(
        *rwh, event,
        content::RenderWidgetHost::InputEventObserver::InputEventSource::
            kUnknown);
  }

  void ShowMatchedUI(ManualSurroundingTextLocalFrame& fake_frame,
                     const std::u16string& text = u"3:00 PM CET") {
    const int before_show = presenter_->show_count();
    NotifyTextSelectionChanged(main_rfh(), text);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return fake_frame.has_pending_callback(); }));
    fake_frame.Reply(u"Meet " + text + u" today", 5,
                     5 + static_cast<uint32_t>(text.size()));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return presenter_->show_count() == before_show + 1; }));
  }

  void OnShowingUI() {
    if (on_showing_ui_callback_) {
      on_showing_ui_callback_.Run();
    }
  }

  ManualSurroundingTextLocalFrame& AttachFakeLocalFrame(
      content::RenderFrameHost* rfh) {
    content::RenderFrameHostTester::For(rfh)->ResetLocalFrame();
    fake_frames_.push_back(std::make_unique<ManualSurroundingTextLocalFrame>());
    fake_frames_.back()->Init(rfh->GetRemoteAssociatedInterfaces());
    return *fake_frames_.back();
  }

  ui::UnownedUserDataHost user_data_host_;
  tabs::MockTabInterface tab_;
  base::RepeatingCallbackList<void(tabs::TabInterface*)>
      will_deactivate_callbacks_;
  base::RepeatingCallbackList<void(tabs::TabInterface*,
                                   tabs::TabInterface::DetachReason)>
      will_detach_callbacks_;
  std::unique_ptr<TextSelectionActionTabHelper> helper_;
  raw_ptr<CountingSelectionActionPresenter> presenter_ = nullptr;
  base::RepeatingClosure on_showing_ui_callback_;
  std::vector<std::unique_ptr<ManualSurroundingTextLocalFrame>> fake_frames_;
};

class TextSelectionActionTabHelperCustomBlockedHostsTest
    : public TextSelectionActionTabHelperTest {
 public:
  TextSelectionActionTabHelperCustomBlockedHostsTest()
      : TextSelectionActionTabHelperTest({{features::kBlockedCanvasHosts.name,
                                           ".Custom.Example.,  Canva.COM"}}) {}
};

TEST_F(TextSelectionActionTabHelperTest,
       RejectsMalformedAndMismatchedSurroundingTextReplies) {
  NavigateAndCommit(GURL("https://example.com/"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  int completion_count = 0;
  base::CallbackListSubscription sub =
      helper_->RegisterClassificationCompleteCallback(base::BindRepeating(
          [](int* count) { ++(*count); }, base::Unretained(&completion_count)));

  struct InvalidReply {
    std::u16string text;
    uint32_t start;
    uint32_t end;
  };
  const InvalidReply invalid_replies[] = {
      // Empty reply (e.g., Blink form-control endpoint).
      {u"", 0, 0},
      // Reversed / empty offsets.
      {u"Join at 3:00 PM CET today", 19, 8},
      {u"Join at 3:00 PM CET today", 8, 8},
      // Out-of-bounds end offset.
      {u"Join at 3:00 PM CET today", 8, 100},
      // Oversized surrounding text exceeding max_allowed_surrounding.
      {std::u16string(700, u'a') + u" 3:00 PM CET", 701, 712},
      // Selected slice exceeding kMaxSelectionChars (250).
      {std::u16string(255, u'a') + u" 3:00 PM CET", 0, 267},
      // Selected slice exceeding kMaxSelectionLines (3).
      {u"a\nb\nc\n3:00 PM CET", 0, 17},
      // Trimmed slice disagrees with the in-flight selection text.
      {u"Join at 4:00 PM CET today", 8, 19},
  };

  for (const InvalidReply& reply : invalid_replies) {
    const int before = completion_count;
    NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
    ASSERT_TRUE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return fake_frame.has_pending_callback(); }));

    fake_frame.Reply(reply.text, reply.start, reply.end);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !helper_->IsClassificationInFlightForSelection(u"3:00 PM CET");
    }));
    EXPECT_EQ(completion_count, before + 1);
    EXPECT_FALSE(helper_->GetCurrentMatch().has_value());
  }

  // Leading/trailing newlines around a valid selection slice are trimmed before
  // length/line validation and matching.
  NotifyTextSelectionChanged(main_rfh(), u"\n\n3:00 PM CET\n\n");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Join \n\n3:00 PM CET\n\n now", 5, 20);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->HasActiveEntityForSelection(u"3:00 PM CET"); }));

  // Too-short, oversized, and over-line-limit selections are rejected
  // synchronously before entering in-flight.
  const std::u16string rejected_selections[] = {
      u"3 PM",
      std::u16string(260, u'a'),
      u"a\nb\nc\n3:00 PM CET",
  };
  for (const std::u16string& text : rejected_selections) {
    NotifyTextSelectionChanged(main_rfh(), text);
    EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(text));
    EXPECT_FALSE(fake_frame.has_pending_callback());
  }
}

TEST_F(TextSelectionActionTabHelperTest,
       DefersKeyboardSelectionUntilShiftReleaseAndAvoidsIdleHideCalls) {
  NavigateAndCommit(GURL("https://example.com/"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  content::RenderWidgetHost* rwh = main_rfh()->GetRenderWidgetHost();
  const auto source =
      content::RenderWidgetHost::InputEventObserver::InputEventSource::kUnknown;

  // Scrolling while no UI is shown does not invoke Hide().
  blink::WebMouseWheelEvent wheel(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  input_observer()->OnInputEvent(*rwh, wheel, source);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(presenter_->hide_count(), 0);

  // Shift+Right defers classification until Shift itself is released.
  blink::WebKeyboardEvent shift_right(
      blink::WebInputEvent::Type::kRawKeyDown, blink::WebInputEvent::kShiftKey,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  shift_right.windows_key_code = ui::VKEY_RIGHT;
  input_observer()->OnInputEvent(*rwh, shift_right, source);

  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  EXPECT_FALSE(fake_frame.has_pending_callback());

  blink::WebKeyboardEvent right_up(
      blink::WebInputEvent::Type::kKeyUp, blink::WebInputEvent::kShiftKey,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  right_up.windows_key_code = ui::VKEY_RIGHT;
  input_observer()->OnInputEvent(*rwh, right_up, source);
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));

  blink::WebKeyboardEvent shift_up(
      blink::WebInputEvent::Type::kKeyUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  shift_up.windows_key_code = ui::VKEY_SHIFT;
  input_observer()->OnInputEvent(*rwh, shift_up, source);

  EXPECT_TRUE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Join at 3:00 PM CET today", 8, 19);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));

  // Tab deactivation preserves the active match and does not call Hide() when
  // no UI was ever displayed (unit tests supply empty selection bounds).
  task_environment()->FastForwardBy(base::Seconds(2));
  will_deactivate_callbacks_.Notify(&tab_);
  EXPECT_EQ(presenter_->show_count(), 0);
  EXPECT_EQ(presenter_->hide_count(), 0);
  EXPECT_TRUE(helper_->GetCurrentMatch().has_value());
}

TEST_F(TextSelectionActionTabHelperTest,
       IgnoresStaleRepliesNotifiesOnCancelAndPreservesMatchOnRightClick) {
  NavigateAndCommit(GURL("https://example.com/"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  int completion_count = 0;
  base::CallbackListSubscription sub =
      helper_->RegisterClassificationCompleteCallback(base::BindRepeating(
          [](int* count) { ++(*count); }, base::Unretained(&completion_count)));

  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));

  // Superseding the in-flight selection posts a cancellation notification and
  // ignores the earlier reply when it arrives.
  NotifyTextSelectionChanged(main_rfh(), u"4:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil([&]() { return completion_count == 1; }));
  fake_frame.Reply(u"Join at 3:00 PM CET today", 8, 19);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Join at 4:00 PM CET today", 8, 19);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->HasActiveEntityForSelection(u"4:00 PM CET"); }));
  EXPECT_EQ(completion_count, 2);

  // Right-click preserves the active match for the context menu.
  blink::WebMouseEvent right_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  right_down.button = blink::WebPointerProperties::Button::kRight;
  input_observer()->OnInputEvent(*main_rfh()->GetRenderWidgetHost(), right_down,
                                 content::RenderWidgetHost::InputEventObserver::
                                     InputEventSource::kUnknown);
  EXPECT_TRUE(helper_->HasActiveEntityForSelection(u"4:00 PM CET"));
}

TEST_F(TextSelectionActionTabHelperTest,
       RejectsErrorDocumentsUnfocusedAndEditableFramesAndClearsOnSubframeNav) {
  // Error pages must not trigger surrounding-text lookup.
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), GURL("https://broken.example/"), net::ERR_FAILED);
  FocusWebContentsOnMainFrame();
  ASSERT_TRUE(main_rfh()->IsErrorDocument());
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));

  // Establish an active match on the focused primary main frame.
  NavigateAndCommit(GURL("https://outer.example/"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_main = AttachFakeLocalFrame(main_rfh());
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return fake_main.has_pending_callback(); }));
  fake_main.Reply(u"Meet 3:00 PM CET", 5, 16);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->HasActiveEntityForSelection(u"3:00 PM CET"); }));

  // An unfocused cross-origin subframe must neither clear the main frame match
  // nor start a lookup.
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://iframe.example/a"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));
  ASSERT_NE(subframe, nullptr);
  ManualSurroundingTextLocalFrame& fake_subframe =
      AttachFakeLocalFrame(subframe);
  NotifyTextSelectionChanged(subframe, u"");
  EXPECT_TRUE(helper_->HasActiveEntityForSelection(u"3:00 PM CET"));
  NotifyTextSelectionChanged(subframe, u"4:00 PM CET");
  EXPECT_FALSE(fake_subframe.has_pending_callback());
  EXPECT_TRUE(helper_->HasActiveEntityForSelection(u"3:00 PM CET"));

  // Once focused, cross-document navigation of the selected subframe clears the
  // active match.
  FocusWebContentsOnFrame(subframe);
  NotifyTextSelectionChanged(subframe, u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_subframe.has_pending_callback(); }));
  fake_subframe.Reply(u"Meet 3:00 PM CET", 5, 16);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://iframe.example/b"), subframe);
  EXPECT_FALSE(helper_->GetCurrentMatch().has_value());

  // Focused editable elements and non-HTTP(S) URLs are rejected synchronously.
  FocusWebContentsOnMainFrame();
  content::RenderFrameHostTester::For(main_rfh())
      ->SimulateFocusedElementChanged(/*is_editable_element=*/true, false);
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  EXPECT_FALSE(fake_main.has_pending_callback());

  NavigateAndCommit(GURL("file:///tmp/schedule.html"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_file = AttachFakeLocalFrame(main_rfh());
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  EXPECT_FALSE(fake_file.has_pending_callback());
}

TEST_F(TextSelectionActionTabHelperTest, BlocksDefaultCanvasHosts) {
  int completion_count = 0;
  base::CallbackListSubscription sub =
      helper_->RegisterClassificationCompleteCallback(base::BindRepeating(
          [](int* count) { ++(*count); }, base::Unretained(&completion_count)));

  // Non-blocked hosts (including lookalike siblings/suffixes for `DomainIs`
  // boundary verification) remain eligible for surrounding-text lookup.
  const char* allowed_urls[] = {
      "https://example.com/schedule",
      "https://mail.google.com/mail/u/0",
      "https://notfigma.com/file/1",
  };
  for (const char* url : allowed_urls) {
    SCOPED_TRACE(url);
    NavigateAndCommit(GURL(url));
    FocusWebContentsOnMainFrame();
    ManualSurroundingTextLocalFrame& fake_frame =
        AttachFakeLocalFrame(main_rfh());

    NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return fake_frame.has_pending_callback(); }));
    fake_frame.Reply(u"Join at 3:00 PM CET today", 8, 19);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return helper_->GetCurrentMatch().has_value(); }));
  }

  const int completions_before_blocked = completion_count;
  const char* blocked_urls[] = {
      "https://docs.google.com/document/d/1",
      "https://sheets.google.com/spreadsheets/d/1",
      "https://slides.google.com/presentation/d/1",
      "https://figma.com/file/1",
      "https://www.figma.com/design/1",
      "https://canva.com/design/1",
      "https://www.canva.com/design/1",
  };
  for (const char* url : blocked_urls) {
    SCOPED_TRACE(url);
    NavigateAndCommit(GURL(url));
    FocusWebContentsOnMainFrame();
    ManualSurroundingTextLocalFrame& fake_frame =
        AttachFakeLocalFrame(main_rfh());

    NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
    EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
    EXPECT_FALSE(fake_frame.has_pending_callback());
    EXPECT_FALSE(helper_->GetCurrentMatch().has_value());
  }
  // Immediate rejections on ineligible hosts do not emit spurious completion
  // callbacks.
  EXPECT_EQ(completion_count, completions_before_blocked);

  // An allowed leaf iframe nested inside a blocked intermediate iframe is also
  // suppressed.
  NavigateAndCommit(GURL("https://outer.example/"));
  content::RenderFrameHost* middle =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://docs.google.com/document/d/1"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("middle"));
  content::RenderFrameHost* leaf =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://inner.example/"),
          content::RenderFrameHostTester::For(middle)->AppendChild("leaf"));
  FocusWebContentsOnFrame(leaf);
  ManualSurroundingTextLocalFrame& fake_leaf = AttachFakeLocalFrame(leaf);
  NotifyTextSelectionChanged(leaf, u"3:00 PM CET");
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  EXPECT_FALSE(fake_leaf.has_pending_callback());
}

TEST_F(TextSelectionActionTabHelperCustomBlockedHostsTest,
       CanonicalizesBlockedCanvasHostOverrides) {
  for (const char* url :
       {"https://custom.example/editor", "https://sub.custom.example/editor",
        "https://canva.com/design/1"}) {
    SCOPED_TRACE(url);
    NavigateAndCommit(GURL(url));
    FocusWebContentsOnMainFrame();
    ManualSurroundingTextLocalFrame& fake_frame =
        AttachFakeLocalFrame(main_rfh());

    NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
    EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
    EXPECT_FALSE(fake_frame.has_pending_callback());
  }

  // Hosts removed by the override are no longer blocked.
  NavigateAndCommit(GURL("https://docs.google.com/document/d/1"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Join at 3:00 PM CET today", 8, 19);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));
}

TEST_F(TextSelectionActionTabHelperTest,
       ShowsUIWithBoundsRetryExhaustionAndOnShowingCallback) {
  NavigateAndCommit(GURL("https://example.com/"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  std::vector<base::TimeTicks> call_times;
  const gfx::Rect expected_bounds(10, 20, 80, 20);
  helper_->SetSelectionBoundsProviderForTesting(base::BindRepeating(
      [](std::vector<base::TimeTicks>* times, gfx::Rect bounds,
         content::RenderFrameHost*) -> std::optional<gfx::Rect> {
        times->push_back(base::TimeTicks::Now());
        return times->size() >= 3 ? std::optional<gfx::Rect>(bounds)
                                  : std::nullopt;
      },
      base::Unretained(&call_times), expected_bounds));

  int showing_callbacks = 0;
  on_showing_ui_callback_ = base::BindRepeating(
      [](int* count, CountingSelectionActionPresenter* presenter) {
        EXPECT_EQ(presenter->show_count(), *count);
        ++(*count);
      },
      base::Unretained(&showing_callbacks), base::Unretained(presenter_));

  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Meet 3:00 PM CET", 5, 16);
  // Two retry ticks (50 ms each) supply valid bounds on the third attempt.
  // Record call timestamps instead of stepping with `FastForwardBy()` after
  // `RunUntil()`, because `RunUntil()` advances `MOCK_TIME` while waiting.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return presenter_->show_count() == 1; }));
  ASSERT_EQ(call_times.size(), 3u);
  EXPECT_EQ(call_times[1] - call_times[0], base::Milliseconds(50));
  EXPECT_EQ(call_times[2] - call_times[1], base::Milliseconds(50));
  EXPECT_EQ(showing_callbacks, 1);
  EXPECT_EQ(presenter_->last_anchor_rect(), expected_bounds);

  // A re-entrant dismissal inside `on_showing_ui_callback_` cancels `Show()`.
  on_showing_ui_callback_ = base::BindRepeating(
      [](int* count, TextSelectionActionTabHelper* helper) {
        ++(*count);
        helper->DismissUIForCurrentSelection();
      },
      base::Unretained(&showing_callbacks), base::Unretained(helper_.get()));
  NotifyTextSelectionChanged(main_rfh(), u"4:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Meet 4:00 PM CET", 5, 16);
  ASSERT_TRUE(base::test::RunUntil([&]() { return showing_callbacks == 2; }));
  EXPECT_EQ(presenter_->show_count(), 1);

  // Empty bounds stop retrying once the retry budget is exhausted.
  on_showing_ui_callback_.Reset();
  int bounds_calls = 0;
  helper_->SetSelectionBoundsProviderForTesting(base::BindRepeating(
      [](int* calls, content::RenderFrameHost*) -> std::optional<gfx::Rect> {
        ++(*calls);
        return gfx::Rect();
      },
      base::Unretained(&bounds_calls)));
  NotifyTextSelectionChanged(main_rfh(), u"5:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Meet 5:00 PM CET", 5, 16);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->HasActiveEntityForSelection(u"5:00 PM CET"); }));
  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_EQ(presenter_->show_count(), 1);
  EXPECT_EQ(bounds_calls, 11);
}

TEST_F(TextSelectionActionTabHelperTest,
       HidesVisibleUIOnInputResizeVisibilityFocusDetachAndDestroy) {
  NavigateAndCommit(GURL("https://example.com/"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  int total_hides = 0;
  auto presenter =
      std::make_unique<CountingSelectionActionPresenter>(&total_hides);
  CountingSelectionActionPresenter* raw_presenter = presenter.get();
  presenter_ = nullptr;
  helper_->SetPresenterForTesting(std::move(presenter));
  presenter_ = raw_presenter;
  helper_->SetSelectionBoundsProviderForTesting(base::BindRepeating(
      [](content::RenderFrameHost*) -> std::optional<gfx::Rect> {
        return gfx::Rect(10, 20, 80, 20);
      }));

  content::RenderWidgetHost* rwh = main_rfh()->GetRenderWidgetHost();
  const auto source =
      content::RenderWidgetHost::InputEventObserver::InputEventSource::kUnknown;

  // Scroll dismisses visible UI asynchronously.
  ASSERT_NO_FATAL_FAILURE(ShowMatchedUI(fake_frame));
  blink::WebMouseWheelEvent wheel(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  input_observer()->OnInputEvent(*rwh, wheel, source);
  ASSERT_TRUE(base::test::RunUntil([&]() { return total_hides == 1; }));

  // Escape dismisses visible UI asynchronously.
  ASSERT_NO_FATAL_FAILURE(ShowMatchedUI(fake_frame, u"4:00 PM CET"));
  blink::WebKeyboardEvent escape(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  escape.windows_key_code = ui::VKEY_ESCAPE;
  input_observer()->OnInputEvent(*rwh, escape, source);
  ASSERT_TRUE(base::test::RunUntil([&]() { return total_hides == 2; }));

  // Viewport resize dismisses visible UI once the WebContents size changes.
  ASSERT_NO_FATAL_FAILURE(ShowMatchedUI(fake_frame, u"5:00 PM CET"));
  const gfx::Size initial_size = web_contents()->GetSize();
  web_contents()->Resize(
      gfx::Rect(0, 0, initial_size.width() + 200, initial_size.height() + 100));
  ASSERT_NE(web_contents()->GetSize(), initial_size);
  web_contents_observer()->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_EQ(total_hides, 3);

  // Becoming hidden dismisses visible UI.
  ASSERT_NO_FATAL_FAILURE(ShowMatchedUI(fake_frame, u"6:00 PM CET"));
  web_contents()->WasHidden();
  EXPECT_EQ(total_hides, 4);
  web_contents()->WasShown();

  // Losing focus dismisses visible UI.
  ASSERT_NO_FATAL_FAILURE(ShowMatchedUI(fake_frame, u"7:00 PM CET"));
  web_contents_observer()->OnWebContentsLostFocus(rwh);
  EXPECT_EQ(total_hides, 5);

  // Tab detach dismisses visible UI.
  ASSERT_NO_FATAL_FAILURE(ShowMatchedUI(fake_frame, u"8:00 PM CET"));
  will_detach_callbacks_.Notify(&tab_,
                                tabs::TabInterface::DetachReason::kDelete);
  EXPECT_EQ(total_hides, 6);

  // Destroying the helper while UI is visible calls `Hide()`.
  ASSERT_NO_FATAL_FAILURE(ShowMatchedUI(fake_frame, u"9:00 PM CET"));
  presenter_ = nullptr;
  helper_.reset();
  EXPECT_EQ(total_hides, 7);
}

TEST_F(TextSelectionActionTabHelperTest,
       MouseDragGatesBlockedHostsAndMidFlightTeardownCancels) {
  int completion_count = 0;
  base::CallbackListSubscription sub =
      helper_->RegisterClassificationCompleteCallback(base::BindRepeating(
          [](int* count) { ++(*count); }, base::Unretained(&completion_count)));

  // Mouse drag on a blocked host neither enters in-flight nor emits a spurious
  // completion notification on mouse-up.
  NavigateAndCommit(GURL("https://docs.google.com/document/d/1"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& blocked_frame =
      AttachFakeLocalFrame(main_rfh());
  SendLeftMouseEvent(main_rfh()->GetRenderWidgetHost(),
                     blink::WebInputEvent::Type::kMouseDown);
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  SendLeftMouseEvent(main_rfh()->GetRenderWidgetHost(),
                     blink::WebInputEvent::Type::kMouseUp);
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  EXPECT_FALSE(blocked_frame.has_pending_callback());

  // Mouse drag on an allowed host whose focus turns editable before mouse-up is
  // also rejected before entering in-flight.
  NavigateAndCommit(GURL("https://example.com/"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& main_frame =
      AttachFakeLocalFrame(main_rfh());
  SendLeftMouseEvent(main_rfh()->GetRenderWidgetHost(),
                     blink::WebInputEvent::Type::kMouseDown);
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  content::RenderFrameHostTester::For(main_rfh())
      ->SimulateFocusedElementChanged(/*is_editable_element=*/true, false);
  SendLeftMouseEvent(main_rfh()->GetRenderWidgetHost(),
                     blink::WebInputEvent::Type::kMouseUp);
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  EXPECT_FALSE(main_frame.has_pending_callback());

  // Normal mouse drag on an allowed host defers until mouse-up, then completes
  // (confirming only this drag incremented `completion_count`).
  content::RenderFrameHostTester::For(main_rfh())
      ->SimulateFocusedElementChanged(/*is_editable_element=*/false, false);
  SendLeftMouseEvent(main_rfh()->GetRenderWidgetHost(),
                     blink::WebInputEvent::Type::kMouseDown);
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  SendLeftMouseEvent(main_rfh()->GetRenderWidgetHost(),
                     blink::WebInputEvent::Type::kMouseUp);
  EXPECT_TRUE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return main_frame.has_pending_callback(); }));
  main_frame.Reply(u"Meet 3:00 PM CET", 5, 16);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->HasActiveEntityForSelection(u"3:00 PM CET"); }));
  EXPECT_EQ(completion_count, 1);

  // Mid-flight `RenderFrameDeleted` cancels the in-flight lookup and posts one
  // completion notification.
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://iframe.example/a"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));
  ASSERT_NE(subframe, nullptr);
  FocusWebContentsOnFrame(subframe);
  ManualSurroundingTextLocalFrame& sub_frame = AttachFakeLocalFrame(subframe);
  NotifyTextSelectionChanged(subframe, u"4:00 PM CET");
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return sub_frame.has_pending_callback(); }));
  content::RenderFrameHostTester::For(subframe)->Detach();
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"4:00 PM CET"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return completion_count == 2; }));
  EXPECT_FALSE(helper_->GetCurrentMatch().has_value());

  // Mid-flight `PrimaryPageChanged` cancels the in-flight lookup and posts one
  // completion notification.
  FocusWebContentsOnMainFrame();
  NotifyTextSelectionChanged(main_rfh(), u"5:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return main_frame.has_pending_callback(); }));
  NavigateAndCommit(GURL("https://other.example/"));
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"5:00 PM CET"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return completion_count == 3; }));
  EXPECT_FALSE(helper_->GetCurrentMatch().has_value());
}

TEST_F(TextSelectionActionTabHelperTest,
       AcceptsNormalizedNbspCrLfAndNullSurroundingText) {
  NavigateAndCommit(GURL("https://example.com/"));
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  // `WebLocalFrameImpl::SelectionAsText()` converts NBSP (U+00A0) to ASCII
  // space, whereas Blink's `SurroundingText` preserves U+00A0.
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Meet 3:00\u00A0PM\u00A0CET today", 5, 16);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->HasActiveEntityForSelection(u"3:00 PM CET"); }));

  // On Windows, `SelectionAsText()` emits CRLF while `SurroundingText` emits
  // LF for multi-line selections.
  NotifyTextSelectionChanged(main_rfh(), u"Meet\r\n4:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Meet\n4:00 PM CET", 0, 16);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return helper_->HasActiveEntityForSelection(u"Meet\r\n4:00 PM CET");
  }));

  // `SelectedTextForClipboard()` strips embedded NULs while `SurroundingText`
  // can retain them.
  const std::u16string reply_with_nul(u"5:00 PM CET\0", 12);
  NotifyTextSelectionChanged(main_rfh(), u"5:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(reply_with_nul, 0, 12);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->HasActiveEntityForSelection(u"5:00 PM CET"); }));
}

TEST_F(TextSelectionActionTabHelperTest,
       ObservesPendingCommitFrameIgnoresOtherWebContentsAndClearsOnCrash) {
  NavigateAndCommit(GURL("https://example.com/"));
  FocusWebContentsOnMainFrame();
  const content::GlobalRenderFrameHostId initial_rfh_id =
      main_rfh()->GetGlobalId();

  // Recreate the helper while a cross-origin navigation is already pending
  // commit (skipped by `ForEachRenderFrameHost()`), then commit it and verify
  // input events still defer selection until mouse-up.
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("https://other.example/"), web_contents());
  navigation->ReadyToCommit();

  presenter_ = nullptr;
  helper_.reset();
  auto presenter = std::make_unique<CountingSelectionActionPresenter>();
  presenter_ = presenter.get();
  helper_ = std::make_unique<TextSelectionActionTabHelper>(
      tab_, web_contents(), base::RepeatingClosure(), std::move(presenter));
  navigation->Commit();
  ASSERT_NE(main_rfh()->GetGlobalId(), initial_rfh_id);
  FocusWebContentsOnMainFrame();

  content::RenderWidgetHost* main_rwh = main_rfh()->GetRenderWidgetHost();
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  main_rwh->ForwardMouseEvent(mouse_down);
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  EXPECT_FALSE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));

  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kLeft;
  main_rwh->ForwardMouseEvent(mouse_up);
  EXPECT_TRUE(helper_->IsClassificationInFlightForSelection(u"3:00 PM CET"));

  // A `RenderFrameHost` belonging to a different `WebContents` must not be
  // observed for input events.
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      other_contents.get(), GURL("https://third.example/"));
  web_contents_observer()->RenderFrameCreated(
      other_contents->GetPrimaryMainFrame());
  other_contents->GetPrimaryMainFrame()
      ->GetRenderWidgetHost()
      ->ForwardMouseEvent(mouse_down);
  NotifyTextSelectionChanged(main_rfh(), u"4:00 PM CET");
  EXPECT_TRUE(helper_->IsClassificationInFlightForSelection(u"4:00 PM CET"));

  // Primary main-frame crash before a selection clears in-progress drag state
  // even though its `RenderWidgetHost` is reused.
  SendLeftMouseEvent(main_rwh, blink::WebInputEvent::Type::kMouseDown);
  web_contents_observer()->PrimaryMainFrameRenderProcessGone(
      base::TERMINATION_STATUS_PROCESS_CRASHED);
  NotifyTextSelectionChanged(main_rfh(), u"5:00 PM CET");
  EXPECT_TRUE(helper_->IsClassificationInFlightForSelection(u"5:00 PM CET"));
}

}  // namespace
}  // namespace text_selection
