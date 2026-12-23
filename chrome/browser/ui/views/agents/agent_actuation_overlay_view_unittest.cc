// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_actuation_overlay_view.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/delegating_layout_manager.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_drawing_test_utils.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace agents {
namespace {

constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

// Mimics ContentsContainerView's DelegatingLayoutManager pattern, where hidden
// overlays do not receive non-empty bounds until a parent layout pass runs
// after visibility changes.
class OverlayHostView : public views::View, public views::LayoutDelegate {
 public:
  OverlayHostView() {
    SetLayoutManager(std::make_unique<views::DelegatingLayoutManager>(this));
  }

  AgentActuationOverlayView* SetOverlay(
      std::unique_ptr<AgentActuationOverlayView> overlay) {
    overlay_ = AddChildView(std::move(overlay));
    return overlay_;
  }

  std::unique_ptr<AgentActuationOverlayView> TakeOverlay() {
    AgentActuationOverlayView* overlay = std::exchange(overlay_, nullptr);
    return RemoveChildViewT(overlay);
  }

  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    views::ProposedLayout layout;
    if (!size_bounds.is_fully_bounded()) {
      return layout;
    }
    const gfx::Size host_size(size_bounds.width().value(),
                              size_bounds.height().value());
    layout.host_size = host_size;
    if (overlay_) {
      const bool visible = overlay_->GetVisible();
      layout.child_layouts.emplace_back(
          overlay_.get(), visible, visible ? gfx::Rect(host_size) : gfx::Rect(),
          size_bounds);
    }
    return layout;
  }

 private:
  raw_ptr<AgentActuationOverlayView> overlay_ = nullptr;
};

class AgentActuationOverlayViewTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    service_ = std::make_unique<AgentService>(profile_.get());
    Agent agent(kExtensionId);
    Agent::Conversation conversation;
    conversation.id = "c1";
    agent.conversations.push_back(std::move(conversation));
    std::vector<Agent> agents;
    agents.push_back(std::move(agent));
    service_->SetAgentsForTesting(std::move(agents));

    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);

    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->SetBounds(gfx::Rect(0, 0, 800, 600));
    auto host = std::make_unique<OverlayHostView>();
    overlay_ = host->SetOverlay(
        std::make_unique<AgentActuationOverlayView>(nullptr, nullptr));
    host_ = widget_->SetContentsView(std::move(host));
    widget_->Show();
    views::test::RunScheduledLayout(widget_.get());
  }

  void TearDown() override {
    overlay_ = nullptr;
    host_ = nullptr;
    widget_.reset();
    web_contents_.reset();
    service_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  content::RenderViewHostTestEnabler rvh_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<AgentService> service_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<OverlayHostView> host_ = nullptr;
  raw_ptr<AgentActuationOverlayView> overlay_ = nullptr;
};

TEST_F(AgentActuationOverlayViewTest,
       WorkingBlocksInputAndTakeoverGiveBackTogglesState) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const tabs::TabHandle tab(42);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(web_contents_->ShouldIgnoreInputEventsForTesting());

  // Starting a task shows the pulsing overlay, blocks page input, and labels
  // the floating pill "Take over task".
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  views::test::RunScheduledLayout(host_);

  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_EQ(host_->GetLocalBounds(), overlay_->bounds());
  EXPECT_TRUE(overlay_->is_pulsing_for_testing());
  EXPECT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AGENTS_TAKE_OVER_TASK),
            overlay_->handoff_button_for_testing()->GetText());
  EXPECT_TRUE(overlay_->DoesIntersectRect(overlay_, gfx::Rect(10, 400, 1, 1)));

  // Clicking "Take over task" pauses actuation, releases input lock, allows
  // clicks outside the pill to pass through, and updates the pill label.
  ui::MouseEvent click(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                       base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON,
                       ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(overlay_->handoff_button_for_testing())
      .NotifyClick(click);
  views::test::RunScheduledLayout(host_);

  EXPECT_EQ(TabActivityState::kPausedByUser,
            service_->GetTabActivityState(tab));
  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_FALSE(overlay_->is_pulsing_for_testing());
  EXPECT_FALSE(web_contents_->ShouldIgnoreInputEventsForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AGENTS_GIVE_TASK_BACK),
            overlay_->handoff_button_for_testing()->GetText());
  EXPECT_FALSE(overlay_->DoesIntersectRect(overlay_, gfx::Rect(10, 400, 1, 1)));
  EXPECT_TRUE(overlay_->DoesIntersectRect(
      overlay_, overlay_->handoff_button_for_testing()->bounds()));

  // Clicking "Give task back" resumes actuation and re-engages the scrim.
  views::test::ButtonTestApi(overlay_->handoff_button_for_testing())
      .NotifyClick(click);
  EXPECT_EQ(TabActivityState::kWorking, service_->GetTabActivityState(tab));
  EXPECT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(overlay_->is_pulsing_for_testing());

  // Stopping the task atomically hides the overlay and releases the input lock.
  ASSERT_TRUE(service_->StopTask(kExtensionId, "c1"));
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(overlay_->is_pulsing_for_testing());
  EXPECT_FALSE(web_contents_->ShouldIgnoreInputEventsForTesting());
}

TEST_F(AgentActuationOverlayViewTest,
       BecomingVisibleOnAlreadyActiveTabInvalidatesParentLayout) {
  const tabs::TabHandle tab(99);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());
  views::test::RunScheduledLayout(host_);

  ASSERT_FALSE(overlay_->GetVisible());
  ASSERT_TRUE(overlay_->bounds().IsEmpty());
  ASSERT_FALSE(host_->needs_layout());
  ASSERT_FALSE(widget_->GetRootView()->needs_layout());

  // Activating a task on an already-displayed tab must invalidate the parent
  // container's layout so ContentsContainerView assigns bounds immediately.
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));

  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_TRUE(host_->needs_layout());
  EXPECT_TRUE(widget_->GetRootView()->needs_layout());

  views::test::RunScheduledLayout(widget_.get());
  EXPECT_FALSE(host_->needs_layout());
  EXPECT_EQ(host_->GetLocalBounds(), overlay_->bounds());
  EXPECT_FALSE(overlay_->handoff_button_for_testing()->bounds().IsEmpty());
}

TEST_F(AgentActuationOverlayViewTest,
       WebContentsDestroyedReleasesInputLockSafely) {
  const tabs::TabHandle tab(12);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  ASSERT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());

  web_contents_.reset();
  // Stopping the task after WebContents destruction should not crash.
  ASSERT_TRUE(service_->StopTask(kExtensionId, "c1"));
  EXPECT_FALSE(overlay_->GetVisible());
}

TEST_F(AgentActuationOverlayViewTest,
       DetachAndReattachToWidgetReleasesAndRestoresActuation) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const tabs::TabHandle tab(55);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  ASSERT_TRUE(overlay_->is_pulsing_for_testing());
  ASSERT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());

  // Detaching from the widget stops the animation and releases the input lock.
  overlay_ = nullptr;
  std::unique_ptr<AgentActuationOverlayView> detached = host_->TakeOverlay();
  EXPECT_FALSE(detached->is_pulsing_for_testing());
  EXPECT_FALSE(web_contents_->ShouldIgnoreInputEventsForTesting());

  // Re-attaching restores both the animation and the input lock.
  overlay_ = host_->SetOverlay(std::move(detached));
  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_TRUE(overlay_->is_pulsing_for_testing());
  EXPECT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());
}

TEST_F(AgentActuationOverlayViewTest, RespectsReducedMotionAndPaintsBorder) {
  auto disable_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  const tabs::TabHandle tab(66);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  views::test::RunScheduledLayout(widget_.get());

  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_FALSE(overlay_->is_pulsing_for_testing());

  // Even without rich animation, the border still paints non-transparent pixels
  // along the top edge.
  const SkBitmap bitmap = views::test::PaintViewToBitmap(overlay_);
  ASSERT_FALSE(bitmap.drawsNothing());
  int non_transparent_edge_pixels = 0;
  for (int x = 0; x < bitmap.width(); ++x) {
    if (SkColorGetA(bitmap.getColor(x, 1)) > 0) {
      ++non_transparent_edge_pixels;
    }
  }
  EXPECT_GT(non_transparent_edge_pixels, 100);
}

TEST_F(AgentActuationOverlayViewTest, ClampsHandoffButtonWithinNarrowBounds) {
  const tabs::TabHandle tab(77);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));

  widget_->SetBounds(gfx::Rect(0, 0, 60, 400));
  views::test::RunScheduledLayout(widget_.get());

  const gfx::Rect button_bounds =
      overlay_->handoff_button_for_testing()->bounds();
  EXPECT_GE(button_bounds.x(), 0);
  EXPECT_LE(button_bounds.right(), overlay_->width());
}

TEST_F(AgentActuationOverlayViewTest,
       InputAuditCallbackBlocksUserEventsAndAllowsDebuggerEvents) {
  blink::WebMouseEvent user_click(blink::WebInputEvent::Type::kMouseDown,
                                  blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks());
  EXPECT_FALSE(AgentActuationOverlayView::ShouldAllowWebInputEvent(user_click));

  blink::WebMouseEvent bidi_click(blink::WebInputEvent::Type::kMouseDown,
                                  blink::WebInputEvent::kFromDebugger,
                                  base::TimeTicks());
  EXPECT_TRUE(AgentActuationOverlayView::ShouldAllowWebInputEvent(bidi_click));

  blink::WebKeyboardEvent user_key(blink::WebInputEvent::Type::kRawKeyDown,
                                   blink::WebInputEvent::kNoModifiers,
                                   base::TimeTicks());
  EXPECT_FALSE(AgentActuationOverlayView::ShouldAllowWebInputEvent(user_key));

  blink::WebKeyboardEvent bidi_key(blink::WebInputEvent::Type::kRawKeyDown,
                                   blink::WebInputEvent::kFromDebugger,
                                   base::TimeTicks());
  EXPECT_TRUE(AgentActuationOverlayView::ShouldAllowWebInputEvent(bidi_key));
}

TEST_F(AgentActuationOverlayViewTest,
       HidingHostStopsPulseAnimationAndShowingResumes) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const tabs::TabHandle tab(88);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  ASSERT_TRUE(overlay_->is_pulsing_for_testing());

  host_->SetVisible(false);
  EXPECT_FALSE(overlay_->is_pulsing_for_testing());

  host_->SetVisible(true);
  EXPECT_TRUE(overlay_->is_pulsing_for_testing());
}

TEST_F(AgentActuationOverlayViewTest,
       ContentsWebViewDestroyedBeforeOverlayDoesNotDangle) {
  auto web_view = std::make_unique<views::WebView>(profile_.get());
  web_view->SetWebContents(web_contents_.get());
  auto overlay =
      std::make_unique<AgentActuationOverlayView>(nullptr, web_view.get());

  web_view->SetWebContents(nullptr);
  web_view.reset();
  overlay->RefreshForCurrentTab();
  EXPECT_FALSE(overlay->GetVisible());
}

TEST_F(AgentActuationOverlayViewTest,
       ReadingAndPausedByAgentHideOverlayAndDoNotBlockInput) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const tabs::TabHandle tab(101);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  ASSERT_TRUE(overlay_->GetVisible());
  ASSERT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());

  // Reading state hides the actuation overlay and releases input blocking.
  ASSERT_TRUE(service_->SetTabStates(
      kExtensionId, "c1",
      {{tab, Agent::Conversation::Task::TabState::kReading}}));
  EXPECT_EQ(TabActivityState::kReading, service_->GetTabActivityState(tab));
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(overlay_->is_pulsing_for_testing());
  EXPECT_FALSE(web_contents_->ShouldIgnoreInputEventsForTesting());

  // Agent-paused state also keeps the overlay hidden without blocking input.
  ASSERT_TRUE(service_->SetTabStates(
      kExtensionId, "c1",
      {{tab, Agent::Conversation::Task::TabState::kPaused}}));
  EXPECT_EQ(TabActivityState::kPausedByAgent,
            service_->GetTabActivityState(tab));
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(overlay_->is_pulsing_for_testing());
  EXPECT_FALSE(web_contents_->ShouldIgnoreInputEventsForTesting());

  // Returning to working state re-shows the overlay and re-engages input block.
  ASSERT_TRUE(service_->SetTabStates(
      kExtensionId, "c1",
      {{tab, Agent::Conversation::Task::TabState::kWorking}}));
  EXPECT_EQ(TabActivityState::kWorking, service_->GetTabActivityState(tab));
  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_TRUE(overlay_->is_pulsing_for_testing());
  EXPECT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());
}

TEST_F(AgentActuationOverlayViewTest,
       ContentsWebViewDestroyedWithLiveBrowserDoesNotFallThroughToActiveTab) {
  base::test::ScopedFeatureList feature_list(features::kAgents);
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;

  testing::NiceMock<MockBrowserWindowInterface> browser;
  TestTabStripModelDelegate delegate;
  TabStripModel tab_strip(&delegate, profile_.get());
  ON_CALL(browser, GetProfile()).WillByDefault(testing::Return(profile_.get()));
  ON_CALL(std::as_const(browser), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(browser, GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  ON_CALL(std::as_const(browser), GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  delegate.SetBrowserWindowInterface(&browser);

  auto tab_model = std::make_unique<tabs::TabModel>(
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr),
      &tab_strip);
  tabs::TabInterface* active_tab = tab_model.get();
  content::WebContents* active_contents = active_tab->GetContents();
  tab_strip.AppendTab(std::move(tab_model), /*foreground=*/true);

  AgentService* factory_service =
      AgentServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, factory_service);
  Agent agent(kExtensionId);
  Agent::Conversation conv;
  conv.id = "c1";
  agent.conversations.push_back(std::move(conv));
  factory_service->SetAgentsForTesting({agent});
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {active_tab->GetHandle()};
  ASSERT_TRUE(factory_service->StartTask(kExtensionId, "c1", task));

  auto web_view = std::make_unique<views::WebView>(profile_.get());
  web_view->SetWebContents(active_contents);
  overlay_ = nullptr;
  host_->TakeOverlay();
  overlay_ = host_->SetOverlay(
      std::make_unique<AgentActuationOverlayView>(&browser, web_view.get()));
  ASSERT_TRUE(overlay_->GetVisible());
  ASSERT_TRUE(active_contents->ShouldIgnoreInputEventsForTesting());

  // Destroying `web_view` must keep the overlay idle even when `browser` still
  // has an active working tab (never falling through to `GetActiveTab()`).
  web_view.reset();
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(active_contents->ShouldIgnoreInputEventsForTesting());
  overlay_->RefreshForCurrentTab();
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(active_contents->ShouldIgnoreInputEventsForTesting());

  overlay_ = nullptr;
  host_->TakeOverlay();
  tab_strip.CloseAllTabs();
}

TEST_F(AgentActuationOverlayViewTest,
       WebContentsDetachAndSwapReleasesAndReappliesInputBlock) {
  base::test::ScopedFeatureList feature_list(features::kAgents);
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;

  testing::NiceMock<MockBrowserWindowInterface> browser;
  TestTabStripModelDelegate delegate;
  TabStripModel tab_strip(&delegate, profile_.get());
  ON_CALL(browser, GetProfile()).WillByDefault(testing::Return(profile_.get()));
  ON_CALL(std::as_const(browser), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(browser, GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  ON_CALL(std::as_const(browser), GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  delegate.SetBrowserWindowInterface(&browser);

  auto make_tab = [&]() -> tabs::TabInterface* {
    auto model = std::make_unique<tabs::TabModel>(
        content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                          nullptr),
        &tab_strip);
    tabs::TabInterface* raw = model.get();
    tab_strip.AppendTab(std::move(model), /*foreground=*/true);
    return raw;
  };
  tabs::TabInterface* tab1 = make_tab();
  tabs::TabInterface* tab2 = make_tab();

  AgentService* factory_service =
      AgentServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, factory_service);
  Agent agent(kExtensionId);
  Agent::Conversation conv;
  conv.id = "c1";
  agent.conversations.push_back(std::move(conv));
  factory_service->SetAgentsForTesting({agent});
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab1->GetHandle()};
  ASSERT_TRUE(factory_service->StartTask(kExtensionId, "c1", task));

  auto* web_view =
      host_->AddChildView(std::make_unique<views::WebView>(profile_.get()));
  web_view->SetWebContents(tab1->GetContents());
  overlay_ = nullptr;
  host_->TakeOverlay();
  overlay_ = host_->SetOverlay(
      std::make_unique<AgentActuationOverlayView>(&browser, web_view));
  ASSERT_TRUE(overlay_->GetVisible());
  ASSERT_TRUE(tab1->GetContents()->ShouldIgnoreInputEventsForTesting());

  // Swapping to an idle tab releases the input lock on `tab1` and hides the
  // overlay.
  web_view->SetWebContents(tab2->GetContents());
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(tab1->GetContents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(tab2->GetContents()->ShouldIgnoreInputEventsForTesting());

  // Swapping back to the working tab re-engages the overlay and input block.
  web_view->SetWebContents(tab1->GetContents());
  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_TRUE(tab1->GetContents()->ShouldIgnoreInputEventsForTesting());

  // Detaching `WebContents` cleanly releases the input lock.
  web_view->SetWebContents(nullptr);
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(tab1->GetContents()->ShouldIgnoreInputEventsForTesting());

  overlay_ = nullptr;
  host_->TakeOverlay();
  host_->RemoveChildViewT(web_view);
  tab_strip.CloseAllTabs();
}

TEST_F(AgentActuationOverlayViewTest,
       WorkingMovesKeyboardFocusOffContentsViewAndRestoresOnPause) {
  auto* web_view =
      host_->AddChildView(std::make_unique<views::WebView>(profile_.get()));
  web_view->SetWebContents(web_contents_.get());
  ASSERT_EQ(views::View::FocusBehavior::ALWAYS, web_view->GetFocusBehavior());

  // Replace the default overlay with one tracking `web_view`.
  overlay_ = nullptr;
  host_->TakeOverlay();
  overlay_ = host_->SetOverlay(
      std::make_unique<AgentActuationOverlayView>(nullptr, web_view));
  const tabs::TabHandle tab(111);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  views::FocusManager* focus_manager = widget_->GetFocusManager();
  ASSERT_NE(nullptr, focus_manager);
  focus_manager->SetFocusedView(web_view);
  ASSERT_EQ(web_view, focus_manager->GetFocusedView());

  // Entering `kWorking` moves keyboard focus out of the blocked `WebView` to
  // the handoff button and makes `web_view` unfocusable so Tab cannot re-trap
  // focus inside the blocked renderer.
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  views::test::RunScheduledLayout(widget_.get());

  EXPECT_EQ(views::View::FocusBehavior::NEVER, web_view->GetFocusBehavior());
  EXPECT_EQ(overlay_->handoff_button_for_testing(),
            focus_manager->GetFocusedView());

  // User takeover (`kPausedByUser`) restores `web_view` focusability.
  ASSERT_TRUE(service_->PauseTabActuation(tab));
  EXPECT_EQ(views::View::FocusBehavior::ALWAYS, web_view->GetFocusBehavior());

  // Resuming actuation suppresses focusability again, and stopping restores it.
  ASSERT_TRUE(service_->ResumeTabActuation(tab));
  EXPECT_EQ(views::View::FocusBehavior::NEVER, web_view->GetFocusBehavior());
  ASSERT_TRUE(service_->StopTask(kExtensionId, "c1"));
  EXPECT_EQ(views::View::FocusBehavior::ALWAYS, web_view->GetFocusBehavior());

  overlay_ = nullptr;
  host_->TakeOverlay();
  host_->RemoveChildViewT(web_view);
}

TEST_F(AgentActuationOverlayViewTest, ShortAndEmptyViewportHidesHandoffButton) {
  const tabs::TabHandle tab(122);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  views::test::RunScheduledLayout(widget_.get());
  ASSERT_TRUE(overlay_->handoff_button_for_testing()->GetVisible());

  // When viewport height is smaller than `kPillTopMarginDip + button_height`,
  // the handoff button is hidden instead of overflowing past the bottom edge.
  widget_->SetBounds(gfx::Rect(0, 0, 400, 20));
  views::test::RunScheduledLayout(widget_.get());
  EXPECT_FALSE(overlay_->handoff_button_for_testing()->GetVisible());

  // Restoring sufficient viewport height shows the button again.
  widget_->SetBounds(gfx::Rect(0, 0, 400, 200));
  views::test::RunScheduledLayout(widget_.get());
  EXPECT_TRUE(overlay_->handoff_button_for_testing()->GetVisible());
}

TEST_F(AgentActuationOverlayViewTest, PausedByUserHitTestRespectsRtlBounds) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);
  ASSERT_TRUE(base::i18n::IsRTL());

  const tabs::TabHandle tab(133);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  ASSERT_TRUE(service_->PauseTabActuation(tab));
  views::test::RunScheduledLayout(widget_.get());

  // Position the button asymmetrically to exercise RTL coordinate mirroring
  // cleanly (non-centered `bounds()` vs `GetMirroredBounds()`).
  views::MdTextButton* button = overlay_->handoff_button_for_testing();
  const gfx::Size button_size = button->GetPreferredSize();
  button->SetBounds(20, 12, button_size.width(), button_size.height());
  const gfx::Rect mirrored = button->GetMirroredBounds();
  ASSERT_NE(button->bounds(), mirrored);

  // Event-space coordinates inside `GetMirroredBounds()` hit the button, while
  // unmirrored coordinates on the opposite side pass through to the page.
  EXPECT_TRUE(overlay_->DoesIntersectRect(
      overlay_, gfx::Rect(mirrored.CenterPoint(), gfx::Size(1, 1))));
  EXPECT_FALSE(overlay_->DoesIntersectRect(
      overlay_, gfx::Rect(button->bounds().CenterPoint(), gfx::Size(1, 1))));
}

TEST_F(AgentActuationOverlayViewTest,
       ActuationOverlayPrefGatesWorkingStateAndPreservesPausedHandoff) {
  base::test::ScopedFeatureList feature_list(features::kAgents);
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;

  testing::NiceMock<MockBrowserWindowInterface> browser;
  TestTabStripModelDelegate delegate;
  TabStripModel tab_strip(&delegate, profile_.get());
  ON_CALL(browser, GetProfile()).WillByDefault(testing::Return(profile_.get()));
  ON_CALL(std::as_const(browser), GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(browser, GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  ON_CALL(std::as_const(browser), GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  delegate.SetBrowserWindowInterface(&browser);

  auto tab_model = std::make_unique<tabs::TabModel>(
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr),
      &tab_strip);
  tabs::TabInterface* tab = tab_model.get();
  content::WebContents* contents = tab->GetContents();
  tab_strip.AppendTab(std::move(tab_model), /*foreground=*/true);

  AgentService* factory_service =
      AgentServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, factory_service);
  Agent agent(kExtensionId);
  Agent::Conversation conv;
  conv.id = "c1";
  agent.conversations.push_back(std::move(conv));
  factory_service->SetAgentsForTesting({agent});

  auto* web_view =
      host_->AddChildView(std::make_unique<views::WebView>(profile_.get()));
  web_view->SetWebContents(contents);
  overlay_ = nullptr;
  host_->TakeOverlay();
  overlay_ = host_->SetOverlay(
      std::make_unique<AgentActuationOverlayView>(&browser, web_view));

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab->GetHandle()};
  ASSERT_TRUE(factory_service->StartTask(kExtensionId, "c1", task));
  views::test::RunScheduledLayout(widget_.get());
  ASSERT_TRUE(overlay_->GetVisible());
  ASSERT_TRUE(overlay_->is_pulsing_for_testing());
  ASSERT_TRUE(contents->ShouldIgnoreInputEventsForTesting());
  ASSERT_EQ(views::View::FocusBehavior::NEVER, web_view->GetFocusBehavior());

  // Disabling the pref hides the working overlay and releases the input/focus
  // lock without altering the underlying tab activity state.
  PrefService* prefs = profile_->GetPrefs();
  prefs->SetBoolean(prefs::kAgentsShowActuationOverlay, false);
  EXPECT_EQ(TabActivityState::kWorking,
            factory_service->GetTabActivityState(tab->GetHandle()));
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(overlay_->is_pulsing_for_testing());
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());
  EXPECT_EQ(views::View::FocusBehavior::ALWAYS, web_view->GetFocusBehavior());
  EXPECT_FALSE(overlay_->DoesIntersectRect(overlay_, gfx::Rect(10, 400, 1, 1)));

  // Starting a task while the pref is off keeps the overlay hidden.
  ASSERT_TRUE(factory_service->StopTask(kExtensionId, "c1"));
  ASSERT_TRUE(factory_service->StartTask(kExtensionId, "c1", task));
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());

  // Re-enabling the pref restores the overlay, animation, and input lock.
  prefs->SetBoolean(prefs::kAgentsShowActuationOverlay, true);
  views::test::RunScheduledLayout(widget_.get());
  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_EQ(host_->GetLocalBounds(), overlay_->bounds());
  EXPECT_TRUE(overlay_->is_pulsing_for_testing());
  EXPECT_TRUE(contents->ShouldIgnoreInputEventsForTesting());
  EXPECT_EQ(views::View::FocusBehavior::NEVER, web_view->GetFocusBehavior());

  // Disabling the pref while already paused keeps "Give task back" visible so
  // the user is not stranded; clicking it hides the overlay without re-locking.
  ui::MouseEvent click(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                       base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON,
                       ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(overlay_->handoff_button_for_testing())
      .NotifyClick(click);
  views::test::RunScheduledLayout(widget_.get());
  ASSERT_EQ(TabActivityState::kPausedByUser,
            factory_service->GetTabActivityState(tab->GetHandle()));

  prefs->SetBoolean(prefs::kAgentsShowActuationOverlay, false);
  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AGENTS_GIVE_TASK_BACK),
            overlay_->handoff_button_for_testing()->GetText());
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());
  EXPECT_FALSE(overlay_->DoesIntersectRect(overlay_, gfx::Rect(10, 400, 1, 1)));
  EXPECT_TRUE(overlay_->DoesIntersectRect(
      overlay_, overlay_->handoff_button_for_testing()->bounds()));

  views::test::ButtonTestApi(overlay_->handoff_button_for_testing())
      .NotifyClick(click);
  EXPECT_EQ(TabActivityState::kWorking,
            factory_service->GetTabActivityState(tab->GetHandle()));
  EXPECT_FALSE(overlay_->GetVisible());
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());

  overlay_ = nullptr;
  host_->TakeOverlay();
  host_->RemoveChildViewT(web_view);
  tab_strip.CloseAllTabs();
}

TEST_F(AgentActuationOverlayViewTest,
       SetTabInputLockedReleasesAndReengagesScrimWhileKeepingTakeOverPill) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const tabs::TabHandle tab(101);
  overlay_->BindForTesting(service_.get(), tab, web_contents_.get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab};
  ASSERT_TRUE(service_->StartTask(kExtensionId, "c1", task));
  views::test::RunScheduledLayout(widget_.get());

  ASSERT_TRUE(overlay_->GetVisible());
  ASSERT_TRUE(overlay_->is_pulsing_for_testing());
  ASSERT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());
  ASSERT_TRUE(overlay_->DoesIntersectRect(overlay_, gfx::Rect(10, 400, 1, 1)));

  // Unlocking input drops the scrim input block and lets page clicks pass
  // through while keeping the pulsing border and "Take over task" pill active.
  ASSERT_TRUE(service_->SetTabInputLocked(kExtensionId, "c1", tab, false));
  EXPECT_EQ(TabActivityState::kWorking, service_->GetTabActivityState(tab));
  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_TRUE(overlay_->is_pulsing_for_testing());
  EXPECT_FALSE(web_contents_->ShouldIgnoreInputEventsForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AGENTS_TAKE_OVER_TASK),
            overlay_->handoff_button_for_testing()->GetText());
  EXPECT_FALSE(overlay_->DoesIntersectRect(overlay_, gfx::Rect(10, 400, 1, 1)));
  EXPECT_TRUE(overlay_->DoesIntersectRect(
      overlay_, overlay_->handoff_button_for_testing()->bounds()));

  // Re-locking re-engages IgnoreInputEvents and full-overlay click blocking.
  ASSERT_TRUE(service_->SetTabInputLocked(kExtensionId, "c1", tab, true));
  EXPECT_TRUE(overlay_->GetVisible());
  EXPECT_TRUE(web_contents_->ShouldIgnoreInputEventsForTesting());
  EXPECT_TRUE(overlay_->DoesIntersectRect(overlay_, gfx::Rect(10, 400, 1, 1)));
}

}  // namespace
}  // namespace agents
