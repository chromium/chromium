// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/input/touch_selection_controller_client_aura.h"

#include <memory>

#include "base/command_line.h"
#include "base/json/json_reader.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "components/viz/common/hit_test/aggregated_hit_test_region.h"
#include "components/viz/common/hit_test/hit_test_query.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "content/browser/compositor/surface_utils.h"
#include "content/browser/renderer_host/render_widget_host_view_aura.h"
#include "content/browser/renderer_host/render_widget_host_view_child_frame.h"
#include "content/browser/renderer_host/render_widget_host_view_event_handler.h"
#include "content/browser/renderer_host/text_input_manager.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/synchronize_visual_properties_interceptor.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/switches.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/display_switches.h"
#include "ui/events/event_sink.h"
#include "ui/events/event_utils.h"
#include "ui/events/gesture_detection/gesture_configuration.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/test/motion_event_test_utils.h"
#include "ui/touch_selection/touch_editing_controller.h"
#include "ui/touch_selection/touch_selection_controller_test_api.h"
#include "ui/touch_selection/touch_selection_metrics.h"

namespace content {
namespace {

// Character dimensions in px, from the font size in `touch_selection.html`.
constexpr int kCharacterWidth = 15;
constexpr int kCharacterHeight = 15;

bool JSONToPoint(const std::string& str, gfx::PointF* point) {
  std::optional<base::Value> value =
      base::JSONReader::Read(str, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!value)
    return false;
  base::DictValue* root = value->GetIfDict();
  if (!root)
    return false;
  std::optional<double> x = root->FindDouble("x");
  std::optional<double> y = root->FindDouble("y");
  if (!x || !y)
    return false;
  point->set_x(*x);
  point->set_y(*y);
  return true;
}

gfx::RectF ConvertRectFToChildCoords(RenderWidgetHostViewAura* parent,
                                     RenderWidgetHostViewChildFrame* child,
                                     const gfx::RectF& rect) {
  return gfx::BoundingRect(
      child->TransformRootPointToViewCoordSpace(rect.origin()),
      child->TransformRootPointToViewCoordSpace(rect.bottom_right()));
}

// Converts a point from `view` coordinates to the coordinate system used by
// `generator_delegate`.
gfx::Point ConvertPointFromView(
    RenderWidgetHostViewAura* view,
    const ui::test::EventGeneratorDelegate* generator_delegate,
    const gfx::PointF& point_in_view) {
  gfx::Point point_in_generator = gfx::ToRoundedPoint(point_in_view);
  generator_delegate->ConvertPointFromTarget(view->GetNativeView(),
                                             &point_in_generator);
  return gfx::ScaleToRoundedPoint(point_in_generator,
                                  view->GetDeviceScaleFactor());
}

// A mock touch selection menu runner to use whenever a default one is not
// installed.
class TestTouchSelectionMenuRunner : public ui::TouchSelectionMenuRunner {
 public:
  TestTouchSelectionMenuRunner() : menu_opened_(false) {}

  TestTouchSelectionMenuRunner(const TestTouchSelectionMenuRunner&) = delete;
  TestTouchSelectionMenuRunner& operator=(const TestTouchSelectionMenuRunner&) =
      delete;

  ~TestTouchSelectionMenuRunner() override {}

 private:
  bool IsMenuAvailable(const ui::TouchSelectionMenuClient* client,
                       bool can_paste) const override {
    return true;
  }

  void OpenMenu(base::WeakPtr<ui::TouchSelectionMenuClient> client,
                const gfx::Rect& anchor_rect,
                const gfx::Size& handle_image_size,
                aura::Window* context,
                bool can_paste) override {
    menu_opened_ = true;
  }

  void CloseMenu() override { menu_opened_ = false; }

  bool IsRunning() const override { return menu_opened_; }

  bool menu_opened_;
};

}  // namespace

class TestTouchSelectionControllerClientAura
    : public TouchSelectionControllerClientAura,
      public TextInputManager::Observer {
 public:
  TestTouchSelectionControllerClientAura(RenderWidgetHostViewAura* rwhva,
                                         bool enable_all_menu_commands)
      : TouchSelectionControllerClientAura(rwhva),
        expected_event_(ui::SELECTION_HANDLES_SHOWN),
        enable_all_menu_commands_(enable_all_menu_commands) {
    show_quick_menu_immediately_for_test_ = true;
  }

  TestTouchSelectionControllerClientAura(
      const TestTouchSelectionControllerClientAura&) = delete;
  TestTouchSelectionControllerClientAura& operator=(
      const TestTouchSelectionControllerClientAura&) = delete;

  ~TestTouchSelectionControllerClientAura() override {}

  void InitWaitForSelectionEvent(ui::SelectionEventType expected_event) {
    DCHECK(!run_loop_);
    expected_event_ = expected_event;
    run_loop_ = std::make_unique<base::RunLoop>();
  }

  void InitWaitForHandleContextMenu() {
    DCHECK(!menu_run_loop_);
    waiting_for_handle_context_menu_ = true;
    menu_run_loop_ = std::make_unique<base::RunLoop>();
  }

  bool HandleContextMenu(const ContextMenuParams& params,
                         bool can_paste) override {
    bool handled = TouchSelectionControllerClientAura::HandleContextMenu(
        params, can_paste);
    if (menu_run_loop_ && waiting_for_handle_context_menu_) {
      waiting_for_handle_context_menu_ = false;
      menu_run_loop_->Quit();
    }
    return handled;
  }

  void InitWaitForSelectionUpdate() {
    DCHECK(!run_loop_);
    // Wait for selection change to ensure that the selected text is updated.
    waiting_for_selection_change_ = true;
    // Wait for bounds update to ensure that the TouchSelectionController has
    // processed the selection update (since it uses these bounds e.g. for
    // handle placement and to initiate long press drag selection).
    waiting_for_selection_bounds_update_ = true;
    rwhva_->GetTextInputManager()->AddObserver(this);
    run_loop_ = std::make_unique<base::RunLoop>();
  }

  void UpdateClientSelectionBounds(const gfx::SelectionBound& start,
                                   const gfx::SelectionBound& end) override {
    TouchSelectionControllerClientAura::UpdateClientSelectionBounds(start, end);
    if (run_loop_ && waiting_for_selection_bounds_update_) {
      waiting_for_selection_bounds_update_ = false;
      // Only quit the run loop once the selection and bounds have both updated.
      if (!waiting_for_selection_change_) {
        run_loop_->Quit();
      }
    }
  }

  void OnTextSelectionChanged(TextInputManager* text_input_manager,
                              RenderWidgetHostViewBase* updated_view) override {
    if (run_loop_ && waiting_for_selection_change_) {
      text_input_manager->RemoveObserver(this);
      waiting_for_selection_change_ = false;
      // Only quit the run loop once the selection and bounds have both updated.
      if (!waiting_for_selection_bounds_update_) {
        run_loop_->Quit();
      }
    }
  }

  void Wait() {
    DCHECK(run_loop_);
    run_loop_->Run();
    run_loop_.reset();
  }

  void WaitForHandleContextMenu() {
    DCHECK(menu_run_loop_);
    menu_run_loop_->Run();
    menu_run_loop_.reset();
  }

  ui::TouchSelectionControllerClient* GetActiveClient() {
    return active_client_;
  }

  ui::TouchSelectionMenuClient* GetActiveMenuClient() {
    return active_menu_client_;
  }

  bool ActiveClientIsInternal() const {
    return active_client_ == &internal_client_;
  }

  bool IsMagnifierVisible() const {
    return touch_selection_magnifier_ != nullptr;
  }

  bool IsHandlingSelectionDrag() const { return handle_drag_in_progress_; }

 private:
  // TouchSelectionControllerClientAura:
  void OnSelectionEvent(ui::SelectionEventType event) override {
    TouchSelectionControllerClientAura::OnSelectionEvent(event);
    if (run_loop_ && event == expected_event_)
      run_loop_->Quit();
  }

  bool IsCommandIdEnabled(int command_id, bool can_paste) const override {
    if (enable_all_menu_commands_) {
      return true;
    }
    return TouchSelectionControllerClientAura::IsCommandIdEnabled(command_id,
                                                                  can_paste);
  }

  bool waiting_for_handle_context_menu_ = false;
  bool waiting_for_selection_change_ = false;
  bool waiting_for_selection_bounds_update_ = false;
  ui::SelectionEventType expected_event_;
  std::unique_ptr<base::RunLoop> run_loop_;
  std::unique_ptr<base::RunLoop> menu_run_loop_;

  // When set to true, the TouchSelectionControllerClientAura criteria for
  // enabling menu commands is overridden and we instead enable all menu
  // commands. This is so that we can test behaviour related to showing/hiding
  // the menu without worrying about whether commands will be shown or not.
  bool enable_all_menu_commands_ = false;
};

class TouchSelectionControllerClientAuraTest : public ContentBrowserTest {
 public:
  TouchSelectionControllerClientAuraTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kTouchTextEditingRedesign);
  }

  TouchSelectionControllerClientAuraTest(
      const TouchSelectionControllerClientAuraTest&) = delete;
  TouchSelectionControllerClientAuraTest& operator=(
      const TouchSelectionControllerClientAuraTest&) = delete;

  ~TouchSelectionControllerClientAuraTest() override {}

 protected:
  // Starts the test server and navigates to the given url. Sets a large enough
  // size to the root window.  Returns after the navigation to the url is
  // complete.
  void StartTestWithPage(const std::string& url) {
    ASSERT_TRUE(embedded_test_server()->Start());
    GURL test_url(embedded_test_server()->GetURL(url));
    EXPECT_TRUE(NavigateToURL(shell(), test_url));
    aura::Window* content = shell()->web_contents()->GetContentNativeView();
    content->GetHost()->SetBoundsInPixels(gfx::Rect(800, 600));

    SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());
  }

  gfx::PointF GetPointInText(int cursor_index) const {
    gfx::PointF point;
    JSONToPoint(EvalJs(shell(), "get_top_left_of_text()").ExtractString(),
                &point);
    point.Offset(cursor_index * kCharacterWidth, 0.5f * kCharacterHeight);
    return point;
  }

  gfx::PointF GetPointInTextfield(int cursor_index) const {
    gfx::PointF point;
    JSONToPoint(EvalJs(shell(), "get_top_left_of_textfield()").ExtractString(),
                &point);
    point.Offset(cursor_index * kCharacterWidth, 0.5f * kCharacterHeight);
    return point;
  }

  gfx::PointF GetPointInsideEmptyTextfield() const {
    gfx::PointF point;
    JSONToPoint(
        EvalJs(shell(), "get_top_left_of_empty_textfield()").ExtractString(),
        &point);
    // Offset the point so that it is within the textfield.
    point.Offset(0.5f * kCharacterWidth, 0.5f * kCharacterHeight);
    return point;
  }

  RenderWidgetHostViewAura* GetRenderWidgetHostViewAura() {
    return static_cast<RenderWidgetHostViewAura*>(
        shell()->web_contents()->GetRenderWidgetHostView());
  }

  TestTouchSelectionControllerClientAura* selection_controller_client() {
    return static_cast<TestTouchSelectionControllerClientAura*>(
        GetRenderWidgetHostViewAura()->selection_controller_client());
  }

  // Performs a tap to place the cursor at `point`.
  void TapAndWaitForCursor(ui::test::EventGenerator& generator,
                           const gfx::Point& point) {
    selection_controller_client()->InitWaitForSelectionUpdate();
    generator.GestureTapAt(point);
    selection_controller_client()->Wait();
  }

  // Performs a long press to select the word at `point`.
  void SelectWithLongPress(ui::test::EventGenerator& generator,
                           const gfx::Point& point) {
    selection_controller_client()->InitWaitForSelectionUpdate();
    generator.PressTouch(point);
    selection_controller_client()->Wait();
  }

  // Performs a double press to select the word at `point`.
  void SelectWithDoublePress(ui::test::EventGenerator& generator,
                             const gfx::Point& point) {
    // Perform the first press and release, then wait for a selection update
    // before pressing again. This is to ensure that the next selection update
    // corresponds to the second press (otherwise, we might return too early if
    // the first selection update only happens after the second press). Note
    // that the event generator uses its own mock clock to set the touch event
    // times, so there shouldn't be an issue with double press timing even if
    // the first selection update is delayed.
    selection_controller_client()->InitWaitForSelectionUpdate();
    generator.PressTouch(point);
    generator.ReleaseTouch();
    selection_controller_client()->Wait();

    // Perform a second press to select the word at `point`.
    selection_controller_client()->InitWaitForSelectionUpdate();
    generator.PressTouch(point);
    selection_controller_client()->Wait();
  }

  // Performs touch moves to initiate selection dragging after a long press or
  // double press gesture. Note that the first two touch moves after the
  // initiating long press or double press don't produce selection updates,
  // since they are instead used to set up the selection drag (e.g. set the
  // selection base and extent).
  void InitiateTouchSelectionDragging(ui::test::EventGenerator& generator) {
    generator.MoveTouchBy(10, 0);
    generator.MoveTouchBy(10, 0);
  }

  // Performs a touch move to adjust the selection and waits for the
  // corresponding selection update. This assumes that there is currently a
  // selection drag in progress.
  void DragAndWaitForSelectionUpdate(ui::test::EventGenerator& generator,
                                     int x,
                                     int y) {
    CHECK(selection_controller_client()->IsHandlingSelectionDrag());
    selection_controller_client()->InitWaitForSelectionUpdate();
    generator.MoveTouchBy(x, y);
    selection_controller_client()->Wait();
  }

  void InitSelectionController(bool enable_all_menu_commands) {
    RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
    rwhva->SetSelectionControllerClientForTest(
        std::make_unique<TestTouchSelectionControllerClientAura>(
            rwhva, enable_all_menu_commands));
    // Simulate the start of a motion event sequence, since the tests assume it.
    rwhva->selection_controller()->WillHandleTouchEvent(
        ui::test::MockMotionEvent(ui::MotionEvent::Action::DOWN));
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    if (!ui::TouchSelectionMenuRunner::GetInstance())
      menu_runner_ = std::make_unique<TestTouchSelectionMenuRunner>();
    // Set a small tap slop.
    ui::GestureConfiguration::GetInstance()
        ->set_max_touch_move_in_pixels_for_click(5);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(blink::switches::kAllowPreCommitInput);
  }

  void WaitUntilMenuIsRunning(bool is_running) {
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return ui::TouchSelectionMenuRunner::GetInstance()->IsRunning() ==
             is_running;
    }));
  }

 private:
  void TearDownOnMainThread() override {
    menu_runner_ = nullptr;
    ContentBrowserTest::TearDownOnMainThread();
  }

  std::unique_ptr<TestTouchSelectionMenuRunner> menu_runner_;

  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       InitiallyInactive) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  EXPECT_EQ(
      GetRenderWidgetHostViewAura()->selection_controller()->active_status(),
      ui::TouchSelectionController::ActiveStatus::kInactive);
  EXPECT_EQ(GetRenderWidgetHostViewAura()
                ->selection_controller()
                ->GetVisibleRectBetweenBounds(),
            gfx::RectF());
  WaitUntilMenuIsRunning(/*is_running=*/false);
}

// Tests that long-pressing on a text brings up selection handles and the quick
// menu properly.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       LongPressSelection) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  // Long-press to select some text.
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());
  SelectWithLongPress(generator,
                      ConvertPointFromView(rwhva, generator.delegate(),
                                           GetPointInText(/*cursor_index=*/2)));

  // Touch selection should be active.
  EXPECT_EQ(rwhva->selection_controller()->active_status(),
            ui::TouchSelectionController::ActiveStatus::kSelectionActive);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some");
  EXPECT_EQ(rwhva->selection_controller()->GetVisibleRectBetweenBounds().size(),
            gfx::SizeF(4 * kCharacterWidth, kCharacterHeight));
  // Selection handles and menu should not be shown while the long press is
  // still being held down.
  ui::TouchSelectionControllerTestApi selection_controller_test_api(
      rwhva->selection_controller());
  EXPECT_FALSE(selection_controller_test_api.GetStartVisible());
  EXPECT_FALSE(selection_controller_test_api.GetEndVisible());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Release the long press.
  generator.ReleaseTouch();

  // Touch selection handles and menu should now be showing.
  EXPECT_EQ(rwhva->selection_controller()->active_status(),
            ui::TouchSelectionController::ActiveStatus::kSelectionActive);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some");
  EXPECT_EQ(rwhva->selection_controller()->GetVisibleRectBetweenBounds().size(),
            gfx::SizeF(4 * kCharacterWidth, kCharacterHeight));
  EXPECT_TRUE(selection_controller_test_api.GetStartVisible());
  EXPECT_TRUE(selection_controller_test_api.GetEndVisible());
  WaitUntilMenuIsRunning(/*is_running=*/true);
}

class TouchSelectionControllerClientAuraSiteIsolationTest
    : public TouchSelectionControllerClientAuraTest,
      public testing::WithParamInterface<bool> {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    TouchSelectionControllerClientAuraTest::SetUpCommandLine(command_line);
    IsolateAllSitesForTesting(command_line);
  }

  void SetUpOnMainThread() override {
    TouchSelectionControllerClientAuraTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    SetupCrossSiteRedirector(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  gfx::PointF GetPointInTextInFrame(RenderFrameHostImpl* frame,
                                    int cursor_index) {
    gfx::PointF point_in_text;
    JSONToPoint(EvalJs(frame, "get_top_left_of_text()").ExtractString(),
                &point_in_text);
    point_in_text.Offset(cursor_index * kCharacterWidth,
                         0.5f * kCharacterHeight);
    return point_in_text;
  }

  gfx::Point ConvertPointFromChildFrame(
      RenderFrameHostImpl* child_frame,
      const ui::test::EventGeneratorDelegate* generator_delegate,
      const gfx::PointF& point_in_child_view) {
    return ConvertPointFromView(
        GetRenderWidgetHostViewAura(), generator_delegate,
        static_cast<RenderWidgetHostViewChildFrame*>(
            child_frame->GetRenderWidgetHost()->GetView())
            ->TransformPointToRootCoordSpaceF(point_in_child_view));
  }
};

INSTANTIATE_TEST_SUITE_P(TouchSelectionForCrossProcessFramesTests,
                         TouchSelectionControllerClientAuraSiteIsolationTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(TouchSelectionControllerClientAuraSiteIsolationTest,
                       BasicSelectionIsolatedIframe) {
  GURL test_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  EXPECT_EQ(
      " Site A\n"
      "   +--Site A\n"
      "Where A = http://a.com/",
      DepictFrameTree(*root));
  TestNavigationObserver observer(shell()->web_contents());
  EXPECT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  InitSelectionController(true);

  // We need to load the desired subframe and then wait until it's stable, i.e.
  // generates no new frames for some reasonable time period: a stray frame
  // between touch selection's pre-handling of GestureLongPress and the
  // expected frame containing the selected region can confuse the
  // TouchSelectionController, causing it to fail to show selection handles.
  // Note this is an issue with the TouchSelectionController in general, and
  // not a property of this test.
  GURL child_url(
      embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(child, child_url));
  EXPECT_EQ(
      " Site A ------------ proxies for B\n"
      "   +--Site B ------- proxies for A\n"
      "Where A = http://a.com/\n"
      "      B = http://b.com/",
      DepictFrameTree(*root));

  // The child will change with the cross-site navigation. It shouldn't change
  // after this.
  child = root->child_at(0);
  WaitForHitTestData(child->current_frame_host());

  RenderWidgetHostViewChildFrame* child_view =
      static_cast<RenderWidgetHostViewChildFrame*>(
          child->current_frame_host()->GetRenderWidgetHost()->GetView());

  EXPECT_EQ(child_url, observer.last_navigation_url());
  EXPECT_TRUE(observer.last_navigation_succeeded());

  RenderWidgetHostViewAura* parent_view = GetRenderWidgetHostViewAura();
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            parent_view->selection_controller()->active_status());
  EXPECT_EQ(gfx::RectF(),
            parent_view->selection_controller()->GetVisibleRectBetweenBounds());

  // Long press some text in the iframe to show selection handles.
  ui::test::EventGenerator generator(
      GetRenderWidgetHostViewAura()->GetNativeView()->GetRootWindow());
  const gfx::Point point_in_text = ConvertPointFromChildFrame(
      child->current_frame_host(), generator.delegate(),
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/2));
  SelectWithLongPress(generator, point_in_text);
  generator.ReleaseTouch();

  // Check that selection is active and the quick menu is showing.
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_NE(gfx::RectF(),
            parent_view->selection_controller()->GetVisibleRectBetweenBounds());

  // Check that selection handles are cleared after tapping inside/outside the
  // iframe.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::SELECTION_HANDLES_CLEARED);
  const gfx::RectF rect_between_selection_bounds =
      parent_view->selection_controller()->GetRectBetweenBounds();
  if (GetParam()) {
    // Tap a point outside the iframe that doesn't overlap with the selection
    // handles or menu.
    const gfx::PointF point_outside_iframe(
        child_view->TransformPointToRootCoordSpaceF(gfx::PointF(-20.f, 0)).x(),
        rect_between_selection_bounds.left_center().y());
    generator.GestureTapAt(ConvertPointFromView(
        parent_view, generator.delegate(), point_outside_iframe));
  } else {
    // Tap a point inside the iframe that doesn't overlap with the selection
    // handles or menu.
    const gfx::PointF point_inside_iframe(
        rect_between_selection_bounds.right_center().x() + 10,
        rect_between_selection_bounds.right_center().y());
    generator.GestureTapAt(ConvertPointFromView(
        parent_view, generator.delegate(), point_inside_iframe));
  }
  selection_controller_client()->Wait();

  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            parent_view->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);
  EXPECT_EQ(gfx::RectF(),
            parent_view->selection_controller()->GetVisibleRectBetweenBounds());
}

// Failing in sanitizer runs: https://crbug.com/1405296
IN_PROC_BROWSER_TEST_P(TouchSelectionControllerClientAuraSiteIsolationTest,
                       DISABLED_BasicSelectionIsolatedScrollMainframe) {
  GURL test_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  EXPECT_EQ(
      " Site A\n"
      "   +--Site A\n"
      "Where A = http://a.com/",
      DepictFrameTree(*root));
  TestNavigationObserver observer(shell()->web_contents());
  EXPECT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  // Make sure mainframe can scroll.
  EXPECT_TRUE(ExecJs(shell()->web_contents(),
                     "document.body.style.height = '900px'; "
                     "document.body.style.overFlowY = 'scroll';"));

  InitSelectionController(true);

  // We need to load the desired subframe and then wait until it's stable, i.e.
  // generates no new frames for some reasonable time period: a stray frame
  // between touch selection's pre-handling of GestureLongPress and the
  // expected frame containing the selected region can confuse the
  // TouchSelectionController, causing it to fail to show selection handles.
  // Note this is an issue with the TouchSelectionController in general, and
  // not a property of this test.
  GURL child_url(
      embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(child, child_url));
  EXPECT_EQ(
      " Site A ------------ proxies for B\n"
      "   +--Site B ------- proxies for A\n"
      "Where A = http://a.com/\n"
      "      B = http://b.com/",
      DepictFrameTree(*root));

  // The child will change with the cross-site navigation. It shouldn't change
  // after this.
  child = root->child_at(0);
  WaitForHitTestData(child->current_frame_host());

  EXPECT_EQ(child_url, observer.last_navigation_url());
  EXPECT_TRUE(observer.last_navigation_succeeded());

  RenderWidgetHostViewAura* parent_view = GetRenderWidgetHostViewAura();
  ui::TouchSelectionController* selection_controller =
      parent_view->selection_controller();
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            selection_controller->active_status());
  EXPECT_EQ(gfx::RectF(), selection_controller->GetVisibleRectBetweenBounds());

  ui::TouchSelectionControllerTestApi selection_controller_test_api(
      selection_controller);

  RenderFrameProxyHost* child_proxy_host =
      child->render_manager()->GetProxyToParent();
  auto interceptor = std::make_unique<SynchronizeVisualPropertiesInterceptor>(
      child_proxy_host);

  // Long press some text in the iframe to show selection handles.
  ui::test::EventGenerator generator(
      GetRenderWidgetHostViewAura()->GetNativeView()->GetRootWindow());
  const gfx::Point point_in_text = ConvertPointFromChildFrame(
      child->current_frame_host(), generator.delegate(),
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/2));
  SelectWithLongPress(generator, point_in_text);
  generator.ReleaseTouch();

  // Check that selection is active and the quick menu is showing.
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            selection_controller->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_NE(gfx::RectF(), selection_controller->GetVisibleRectBetweenBounds());

  gfx::Point scroll_start_position(10, 10);
  gfx::Point scroll_end_position(10, 0);
  // Initiate a touch scroll of the main frame, and make sure when the selection
  // handles re-appear make sure they have the correct location.
  // 1) Send touch-down.
  ui::TouchEvent touch_down(
      ui::EventType::kTouchPressed, scroll_start_position,
      ui::EventTimeForNow(),
      ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  parent_view->OnTouchEvent(&touch_down);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            selection_controller->active_status());
  EXPECT_FALSE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/false);
  gfx::PointF initial_start_handle_position =
      selection_controller->GetStartPosition();

  // 2) Send touch-move.
  ui::TouchEvent touch_move(
      ui::EventType::kTouchMoved, scroll_end_position, ui::EventTimeForNow(),
      ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  parent_view->OnTouchEvent(&touch_move);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            selection_controller->active_status());
  EXPECT_FALSE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Start scrolling: touch handles should get hidden, while touch selection is
  // still active.
  ui::GestureEventDetails scroll_begin_details(
      ui::EventType::kGestureScrollBegin);
  scroll_begin_details.set_device_type(
      ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent scroll_begin(scroll_start_position.x(),
                                scroll_start_position.y(), 0,
                                ui::EventTimeForNow(), scroll_begin_details);
  parent_view->OnGestureEvent(&scroll_begin);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  EXPECT_TRUE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // GestureScrollUpdate
  gfx::Vector2dF scroll_delta = scroll_end_position - scroll_start_position;
  ui::GestureEventDetails scroll_update_details(
      ui::EventType::kGestureScrollUpdate, scroll_delta.x(), scroll_delta.y());
  scroll_update_details.set_device_type(
      ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent scroll_update(scroll_start_position.x(),
                                 scroll_start_position.y(), 0,
                                 ui::EventTimeForNow(), scroll_update_details);
  parent_view->OnGestureEvent(&scroll_update);
  EXPECT_TRUE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Make sure we wait for the scroll to actually happen.
  interceptor->WaitForRect();

  // Since the check below that compares the scroll_delta to the actual handle
  // movement requires use of TransformPointToRootCoordSpaceF() in
  // TouchSelectionControllerClientChildFrame::DidScroll(), we need to
  // make sure the post-scroll frames have rendered before the transform
  // can be trusted. This may point out a general concern with the timing
  // of the main-frame's did-stop-flinging IPC and the rendering of the
  // child frame's compositor frame.
  {
    base::RunLoop loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), TestTimeouts::tiny_timeout());
    loop.Run();
  }

  // End scrolling: touch handles should re-appear.
  ui::GestureEventDetails scroll_end_details(ui::EventType::kGestureScrollEnd);
  scroll_end_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent scroll_end(scroll_end_position.x(), scroll_end_position.y(),
                              0, ui::EventTimeForNow(), scroll_end_details);
  parent_view->OnGestureEvent(&scroll_end);
  EXPECT_FALSE(selection_controller_test_api.temporarily_hidden());
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // 3) Send touch-end.
  ui::TouchEvent touch_up(ui::EventType::kTouchReleased, scroll_end_position,
                          ui::EventTimeForNow(),
                          ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  parent_view->OnTouchEvent(&touch_up);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            selection_controller->active_status());
  EXPECT_FALSE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_NE(gfx::RectF(), selection_controller->GetVisibleRectBetweenBounds());

  // Make sure handles have moved.
  gfx::PointF final_start_handle_position =
      selection_controller->GetStartPosition();
  EXPECT_EQ(scroll_delta,
            final_start_handle_position - initial_start_handle_position);
}

// Test for https://crbug.com/522399466.
// Verifies that when a coordinate transform fails (e.g. if the embedding
// renderer omits the child's FrameSinkId from the hit-test data), the child
// frame's TouchSelectionControllerClient does not fall back to root-space
// coordinates, which could lead to coordinate redirection.
IN_PROC_BROWSER_TEST_P(
    TouchSelectionControllerClientAuraSiteIsolationTest,
    ConvertFromRootIgnoresTransformFailure_PoisonedHitTestRegion) {
  // Step 1: Navigate to page with cross-origin OOPIF.
  GURL test_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  ASSERT_TRUE(NavigateToURL(shell(), test_url));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  TestNavigationObserver observer(shell()->web_contents());
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  InitSelectionController(true);

  GURL child_url(
      embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
  ASSERT_TRUE(NavigateToURLFromRenderer(child, child_url));
  child = root->child_at(0);
  WaitForHitTestData(child->current_frame_host());

  RenderWidgetHostViewChildFrame* child_view =
      static_cast<RenderWidgetHostViewChildFrame*>(
          child->current_frame_host()->GetRenderWidgetHost()->GetView());
  RenderWidgetHostViewAura* parent_view = GetRenderWidgetHostViewAura();

  // Step 2: Trigger selection in the child frame to make it the active client.
  ui::test::EventGenerator generator(
      parent_view->GetNativeView()->GetRootWindow());
  const gfx::PointF child_text_point =
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/2);
  const gfx::Point press_point = ConvertPointFromChildFrame(
      child->current_frame_host(), generator.delegate(), child_text_point);
  SelectWithLongPress(generator, press_point);
  generator.ReleaseTouch();

  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  ASSERT_FALSE(selection_controller_client()->ActiveClientIsInternal())
      << "OOPIF child-frame client must be the active touch-selection client";

  // Record the iframe origin in root coords and the root-space points.
  // All child->root transforms are computed BEFORE poisoning.
  const gfx::PointF child_origin_in_root =
      child_view->TransformPointToRootCoordSpaceF(gfx::PointF());
  const gfx::PointF base_child =
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/0);
  const gfx::PointF extent_child =
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/4);
  const gfx::PointF base_root =
      child_view->TransformPointToRootCoordSpaceF(base_child);
  const gfx::PointF extent_root =
      child_view->TransformPointToRootCoordSpaceF(extent_child);
  ASSERT_GT(child_origin_in_root.x(), 5.f);
  ASSERT_GT(child_origin_in_root.y(), 5.f);

  // Sanity: with un-poisoned data, root->child transform succeeds.
  {
    gfx::PointF out;
    bool ok = parent_view->TransformPointToCoordSpaceForView(base_root,
                                                             child_view, &out);
    ASSERT_TRUE(ok);
    ASSERT_EQ(gfx::ToRoundedPoint(base_child), gfx::ToRoundedPoint(out));
  }

  // Step 3: Poison the hit-test data by replacing the child's FrameSinkId.
  // This simulates a compromised parent renderer omitting the child's ID.
  const viz::FrameSinkId child_fsid = child_view->GetFrameSinkId();
  const viz::FrameSinkId root_fsid = parent_view->GetRootFrameSinkId();
  ASSERT_TRUE(child_fsid.is_valid());
  ASSERT_TRUE(root_fsid.is_valid());

  const auto& query_map = GetHostFrameSinkManager()->GetDisplayHitTestQuery();
  auto it = query_map.find(root_fsid);
  ASSERT_NE(it, query_map.end());
  viz::HitTestQuery* query = it->second.get();

  std::vector<viz::AggregatedHitTestRegion> poisoned = query->GetHitTestData();
  bool replaced = false;
  for (auto& region : poisoned) {
    if (region.frame_sink_id == child_fsid) {
      region.frame_sink_id = viz::FrameSinkId(0xDEAD, 0xBEEF);
      replaced = true;
    }
  }
  ASSERT_TRUE(replaced) << "child FrameSinkId not found in aggregated data";
  query->OnAggregatedHitTestRegionListUpdated(poisoned);

  // Step 4: Verify that the transform now fails.
  gfx::PointF out_after(-1, -1);
  const bool ok_after = parent_view->TransformPointToCoordSpaceForView(
      base_root, child_view, &out_after);
  EXPECT_FALSE(ok_after) << "transform must fail when child FrameSinkId is "
                            "missing from aggregated hit-test data";
  EXPECT_EQ(gfx::ToRoundedPoint(base_root), gfx::ToRoundedPoint(out_after))
      << "on failure the out-param holds the untransformed root coordinate";
  EXPECT_NE(gfx::ToRoundedPoint(base_child), gfx::ToRoundedPoint(out_after));

  // Step 5: Try to drag selection handles. The transform failure should cause
  // the selection request to be dropped, so the selection should remain
  // unchanged.
  static_cast<ui::TouchSelectionControllerClient*>(
      selection_controller_client())
      ->SelectBetweenCoordinates(base_root, extent_root);

  // The handle drag was over B-local [0,4) of the textDiv, i.e. the word
  // "Some". If the bug is fixed, the coordinate conversion fails and the
  // selection request is dropped, so the selection should remain "Some".
  std::string selected =
      EvalJs(child->current_frame_host(), "window.getSelection().toString()")
          .ExtractString();
  EXPECT_EQ("Some", selected);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            parent_view->selection_controller()->active_status());
}

// Verifies that quick menu commands and selection queries on a child frame
// client are only enabled and executed when that child frame holds focus, and
// are not dispatched to a newly focused main frame even before async focus
// cleanup runs.
IN_PROC_BROWSER_TEST_P(TouchSelectionControllerClientAuraSiteIsolationTest,
                       QuickMenuAndSelectionCommandsRequireFocus) {
  GURL test_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  ASSERT_TRUE(NavigateToURL(shell(), test_url));
  auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  InitSelectionController(/*enable_all_menu_commands=*/false);

  GURL child_url(
      embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
  ASSERT_TRUE(NavigateToURLFromRenderer(child, child_url));
  child = root->child_at(0);
  WaitForHitTestData(child->current_frame_host());

  ASSERT_TRUE(ExecJs(root->current_frame_host(),
                     "window.getSelection().removeAllRanges();"));
  ASSERT_EQ(
      "", EvalJs(root->current_frame_host(), "window.getSelection().toString()")
              .ExtractString());

  RenderWidgetHostViewAura* parent_view = GetRenderWidgetHostViewAura();
  ui::test::EventGenerator generator(
      parent_view->GetNativeView()->GetRootWindow());
  const gfx::Point press_point = ConvertPointFromChildFrame(
      child->current_frame_host(), generator.delegate(),
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/2));
  SelectWithLongPress(generator, press_point);
  generator.ReleaseTouch();

  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  ASSERT_FALSE(selection_controller_client()->ActiveClientIsInternal());
  WaitUntilMenuIsRunning(/*is_running=*/true);

  // While the child frame holds focus, its menu client should report commands
  // enabled and its selected text available.
  ui::TouchSelectionMenuClient* child_menu_client =
      selection_controller_client()->GetActiveMenuClient();
  ASSERT_NE(child_menu_client, selection_controller_client());
  EXPECT_TRUE(
      selection_controller_client()->GetActiveClient()->IsClientFocused());
  EXPECT_TRUE(child_menu_client->ShouldShowQuickMenu(/*can_paste=*/false));
  EXPECT_TRUE(child_menu_client->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy),
      /*can_paste=*/false));
  EXPECT_TRUE(child_menu_client->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll),
      /*can_paste=*/false));
  EXPECT_EQ(u"Some", child_menu_client->GetSelectedText());

  // Synchronously shift focus to the main frame (before the posted focus-sync
  // task runs or the child commits a new frame).
  web_contents->SetFocusedFrame(root, /*source=*/nullptr);
  ASSERT_EQ(root, root->frame_tree().GetFocusedFrame());
  ASSERT_EQ(parent_view->GetFocusedWidget(), parent_view->host());

  // Even synchronously after focus shifts, the unfocused child client must
  // report itself unfocused, commands disabled, and selection text empty.
  EXPECT_FALSE(
      selection_controller_client()->GetActiveClient()->IsClientFocused());
  EXPECT_FALSE(child_menu_client->ShouldShowQuickMenu(/*can_paste=*/true));
  EXPECT_FALSE(
      static_cast<ui::TouchSelectionMenuClient*>(selection_controller_client())
          ->ShouldShowQuickMenu(/*can_paste=*/true));
  EXPECT_FALSE(child_menu_client->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy),
      /*can_paste=*/true));
  EXPECT_FALSE(child_menu_client->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll),
      /*can_paste=*/true));
  EXPECT_EQ(u"", child_menu_client->GetSelectedText());

  // Executing SelectAll on the unfocused child menu client must invalidate the
  // child client, hide touch selection, and not select text in the main frame.
  child_menu_client->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll), 0);
  EXPECT_TRUE(selection_controller_client()->ActiveClientIsInternal());
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            parent_view->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);
  EXPECT_EQ(
      "", EvalJs(root->current_frame_host(), "window.getSelection().toString()")
              .ExtractString());
}

// Verifies that when focus moves from a child OOPIF to the main frame (e.g. via
// `window.top.focus()`), stale touch selection handles and the quick menu owned
// by the child frame are automatically dismissed without requiring the child to
// submit a new compositor frame or the user to tap a menu command.
IN_PROC_BROWSER_TEST_P(
    TouchSelectionControllerClientAuraSiteIsolationTest,
    FocusChangeFromChildFrameDismissesTouchSelectionAndQuickMenu) {
  GURL test_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  ASSERT_TRUE(NavigateToURL(shell(), test_url));
  auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  InitSelectionController(/*enable_all_menu_commands=*/false);

  GURL child_url(
      embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
  ASSERT_TRUE(NavigateToURLFromRenderer(child, child_url));
  child = root->child_at(0);
  WaitForHitTestData(child->current_frame_host());

  RenderWidgetHostViewAura* parent_view = GetRenderWidgetHostViewAura();
  ui::test::EventGenerator generator(
      parent_view->GetNativeView()->GetRootWindow());
  const gfx::Point press_point = ConvertPointFromChildFrame(
      child->current_frame_host(), generator.delegate(),
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/2));
  SelectWithLongPress(generator, press_point);
  generator.ReleaseTouch();

  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  ASSERT_FALSE(selection_controller_client()->ActiveClientIsInternal());
  WaitUntilMenuIsRunning(/*is_running=*/true);

  ui::TouchSelectionMenuClient* child_menu_client =
      selection_controller_client()->GetActiveMenuClient();
  ASSERT_NE(child_menu_client, selection_controller_client());

  // Move focus to the main frame from the child frame.
  ASSERT_TRUE(ExecJs(child->current_frame_host(), "window.top.focus();"));
  ASSERT_EQ(root, root->frame_tree().GetFocusedFrame());
  ASSERT_EQ(parent_view->GetFocusedWidget(), parent_view->host());

  // Touch selection handles and quick menu must be dismissed automatically.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return selection_controller_client()->ActiveClientIsInternal() &&
           parent_view->selection_controller()->active_status() ==
               ui::TouchSelectionController::ActiveStatus::kInactive;
  }));
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Even a stale pointer to the child menu client must refuse execution.
  child_menu_client->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll), 0);
  child_menu_client->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy), 0);
  EXPECT_EQ(
      "", EvalJs(root->current_frame_host(), "window.getSelection().toString()")
              .ExtractString());
}

// Verifies that handle drag operations (SelectBetweenCoordinates) dispatched
// while a child frame client is active but no longer focused invalidate the
// child client and do not alter selection in the newly focused main frame.
IN_PROC_BROWSER_TEST_P(TouchSelectionControllerClientAuraSiteIsolationTest,
                       HandleDragInUnfocusedChildFrameRequiresFocus) {
  GURL test_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  ASSERT_TRUE(NavigateToURL(shell(), test_url));
  auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  InitSelectionController(/*enable_all_menu_commands=*/false);

  GURL child_url(
      embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
  ASSERT_TRUE(NavigateToURLFromRenderer(child, child_url));
  child = root->child_at(0);
  WaitForHitTestData(child->current_frame_host());

  ASSERT_TRUE(ExecJs(root->current_frame_host(),
                     "window.getSelection().removeAllRanges();"));

  RenderWidgetHostViewAura* parent_view = GetRenderWidgetHostViewAura();
  ui::test::EventGenerator generator(
      parent_view->GetNativeView()->GetRootWindow());
  const gfx::Point press_point = ConvertPointFromChildFrame(
      child->current_frame_host(), generator.delegate(),
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/2));
  SelectWithLongPress(generator, press_point);
  generator.ReleaseTouch();

  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  ASSERT_FALSE(selection_controller_client()->ActiveClientIsInternal());

  // Synchronously shift focus to the main frame so the child client is still
  // active in the manager but no longer focused.
  web_contents->SetFocusedFrame(root, /*source=*/nullptr);
  ASSERT_EQ(parent_view->GetFocusedWidget(), parent_view->host());

  static_cast<ui::TouchSelectionControllerClient*>(
      selection_controller_client())
      ->SelectBetweenCoordinates(gfx::PointF(0, 0), gfx::PointF(300, 300));

  EXPECT_TRUE(selection_controller_client()->ActiveClientIsInternal());
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            parent_view->selection_controller()->active_status());
  EXPECT_EQ(
      "", EvalJs(root->current_frame_host(), "window.getSelection().toString()")
              .ExtractString());
}

// Verifies the reverse direction: when the main frame owns touch selection and
// focus shifts to a child OOPIF, main-frame menu commands and queries are
// rejected and do not dispatch into the child frame.
IN_PROC_BROWSER_TEST_P(TouchSelectionControllerClientAuraSiteIsolationTest,
                       MainFrameSelectionCommandsRequireFocus) {
  GURL test_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  ASSERT_TRUE(NavigateToURL(shell(), test_url));
  auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  InitSelectionController(/*enable_all_menu_commands=*/false);

  GURL child_url(
      embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
  ASSERT_TRUE(NavigateToURLFromRenderer(child, child_url));
  child = root->child_at(0);
  WaitForHitTestData(child->current_frame_host());

  ASSERT_TRUE(ExecJs(root->current_frame_host(), R"(
    const div = document.createElement('div');
    div.id = 'textDiv';
    div.style.fontSize = '15px';
    div.textContent = 'Main frame text';
    document.body.insertBefore(div, document.body.firstChild);
    function get_top_left_of_text() {
      const r = div.getBoundingClientRect();
      return JSON.stringify({x: r.left, y: r.top});
    }
  )"));
  ASSERT_TRUE(ExecJs(child->current_frame_host(),
                     "window.getSelection().removeAllRanges();"));

  RenderWidgetHostViewAura* parent_view = GetRenderWidgetHostViewAura();
  ui::test::EventGenerator generator(
      parent_view->GetNativeView()->GetRootWindow());
  const gfx::Point press_point = ConvertPointFromView(
      parent_view, generator.delegate(),
      GetPointInTextInFrame(root->current_frame_host(), /*cursor_index=*/2));
  SelectWithLongPress(generator, press_point);
  generator.ReleaseTouch();

  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  ASSERT_TRUE(selection_controller_client()->ActiveClientIsInternal());
  WaitUntilMenuIsRunning(/*is_running=*/true);

  ui::TouchSelectionMenuClient* main_menu_client =
      selection_controller_client()->GetActiveMenuClient();
  ASSERT_EQ(main_menu_client, selection_controller_client());
  EXPECT_TRUE(main_menu_client->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll),
      /*can_paste=*/false));
  EXPECT_FALSE(main_menu_client->GetSelectedText().empty());

  // Shift focus synchronously to the child OOPIF.
  web_contents->SetFocusedFrame(child, /*source=*/nullptr);
  ASSERT_EQ(child, root->frame_tree().GetFocusedFrame());
  ASSERT_NE(parent_view->GetFocusedWidget(), parent_view->host());

  EXPECT_FALSE(main_menu_client->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy),
      /*can_paste=*/true));
  EXPECT_FALSE(main_menu_client->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll),
      /*can_paste=*/true));
  EXPECT_EQ(u"", main_menu_client->GetSelectedText());

  main_menu_client->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll), 0);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            parent_view->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);
  EXPECT_EQ("", EvalJs(child->current_frame_host(),
                       "window.getSelection().toString()")
                    .ExtractString());
}

// Tests that the selection handles in a child view have their bounds updated
// when the main view is resized.
IN_PROC_BROWSER_TEST_P(TouchSelectionControllerClientAuraSiteIsolationTest,
                       SelectionHandlesIsolatedIframeMainViewResized) {
  // Set the test page up.
  const GURL test_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  EXPECT_EQ(DepictFrameTree(*root),
            " Site A\n"
            "   +--Site A\n"
            "Where A = http://a.com/");
  TestNavigationObserver observer(shell()->web_contents());
  EXPECT_EQ(root->child_count(), 1u);
  FrameTreeNode* child = root->child_at(0);

  InitSelectionController(true);
  RenderWidgetHostViewAura* parent_view = GetRenderWidgetHostViewAura();
  parent_view->SetSize(gfx::Size(600, 500));
  WaitForHitTestData(root->current_frame_host());

  const GURL child_url(
      embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(child, child_url));
  EXPECT_EQ(DepictFrameTree(*root),
            " Site A ------------ proxies for B\n"
            "   +--Site B ------- proxies for A\n"
            "Where A = http://a.com/\n"
            "      B = http://b.com/");

  // The child will change with the cross-site navigation. It shouldn't change
  // after this.
  child = root->child_at(0);
  WaitForHitTestData(child->current_frame_host());

  RenderWidgetHostViewChildFrame* child_view =
      static_cast<RenderWidgetHostViewChildFrame*>(
          child->current_frame_host()->GetRenderWidgetHost()->GetView());

  EXPECT_EQ(child_url, observer.last_navigation_url());
  EXPECT_TRUE(observer.last_navigation_succeeded());

  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            parent_view->selection_controller()->active_status());
  EXPECT_EQ(gfx::RectF(),
            parent_view->selection_controller()->GetVisibleRectBetweenBounds());

  // Long press some text in the iframe to show selection handles.
  ui::test::EventGenerator generator(
      GetRenderWidgetHostViewAura()->GetNativeView()->GetRootWindow());
  const gfx::Point point_in_text = ConvertPointFromChildFrame(
      child->current_frame_host(), generator.delegate(),
      GetPointInTextInFrame(child->current_frame_host(), /*cursor_index=*/2));
  SelectWithLongPress(generator, point_in_text);
  generator.ReleaseTouch();

  // Selection handles should be shown.
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  const gfx::RectF initial_selection_bounds_in_parent_coords =
      parent_view->selection_controller()->GetRectBetweenBounds();
  EXPECT_NE(initial_selection_bounds_in_parent_coords, gfx::RectF());

  // Compute selection bounds in child view coordinates, to help determine the
  // expected selection bounds after resizing the parent view.
  const gfx::RectF initial_selection_bounds_in_child_coords =
      ConvertRectFToChildCoords(parent_view, child_view,
                                initial_selection_bounds_in_parent_coords);

  // Resize the parent view.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::SELECTION_HANDLES_MOVED);
  parent_view->SetSize(gfx::Size(200, 200));
  selection_controller_client()->Wait();

  // Resizing the parent view changes the position of the child view within this
  // parent, so we expect the selection handles to have moved and the selection
  // bounds in the parent view to have changed.
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            parent_view->selection_controller()->active_status());
  const gfx::RectF new_selection_bounds_in_parent_coords =
      parent_view->selection_controller()->GetRectBetweenBounds();
  EXPECT_NE(new_selection_bounds_in_parent_coords, gfx::RectF());
  EXPECT_NE(new_selection_bounds_in_parent_coords,
            initial_selection_bounds_in_parent_coords);
  // The selection bounds should remain the same in child view coordinates.
  EXPECT_EQ(ConvertRectFToChildCoords(parent_view, child_view,
                                      new_selection_bounds_in_parent_coords),
            initial_selection_bounds_in_child_coords);
}

IN_PROC_BROWSER_TEST_P(TouchSelectionControllerClientAuraSiteIsolationTest,
                       TouchSelectionDeactivatedAfterReload) {
  const GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  WaitForHitTestData(root->current_frame_host());

  InitSelectionController(true);

  {
    // Load touch selection test page into iframe.
    const GURL child_url(
        embedded_test_server()->GetURL("b.com", "/touch_selection.html"));
    EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), child_url));
    RenderFrameHostImpl* iframe = root->child_at(0)->current_frame_host();
    WaitForHitTestData(iframe);

    // Long press some text in the iframe to show selection handles.
    ui::test::EventGenerator generator(
        GetRenderWidgetHostViewAura()->GetNativeView()->GetRootWindow());
    const gfx::Point point_in_text = ConvertPointFromChildFrame(
        iframe, generator.delegate(),
        GetPointInTextInFrame(iframe, /*cursor_index=*/2));
    SelectWithLongPress(generator, point_in_text);
    generator.ReleaseTouch();
  }

  // Touch selection handles and menu should be active.
  EXPECT_EQ(
      ui::TouchSelectionController::ActiveStatus::kSelectionActive,
      GetRenderWidgetHostViewAura()->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/true);

  {
    // Reload web contents.
    TestNavigationObserver reload_observer(shell()->web_contents());
    shell()->web_contents()->GetController().Reload(
        content::ReloadType::NORMAL, false /*check_for_repost=*/);
    reload_observer.Wait();
  }

  InitSelectionController(true);
  // Touch selection handles and menu should be deactivated.
  EXPECT_EQ(
      ui::TouchSelectionController::ActiveStatus::kInactive,
      GetRenderWidgetHostViewAura()->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);
}

// Tests that tapping in a textfield brings up the insertion handle, but not the
// quick menu, initially. Then, successive taps on the insertion handle toggle
// the quick menu visibility.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       BasicInsertionFollowedByTapsOnHandle) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);
  EXPECT_EQ(gfx::RectF(),
            rwhva->selection_controller()->GetVisibleRectBetweenBounds());

  gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());

  // Tap inside the textfield and wait for the insertion handle to appear.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::INSERTION_HANDLE_SHOWN);

  gfx::Point point = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view, &point);
  generator.GestureTapAt(point);

  selection_controller_client()->Wait();

  // Check that insertion is active, but the quick menu is not showing.
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInsertionActive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Tap on the insertion handle; the quick menu should appear.
  gfx::Point handle_center = gfx::ToRoundedPoint(
      rwhva->selection_controller()->GetStartHandleRect().CenterPoint());
  generator.delegate()->ConvertPointFromTarget(native_view, &handle_center);
  generator.GestureTapAt(handle_center);
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_NE(gfx::RectF(),
            rwhva->selection_controller()->GetVisibleRectBetweenBounds());

  // Tap once more on the insertion handle; the quick menu should disappear.
  generator.GestureTapAt(handle_center);
  WaitUntilMenuIsRunning(/*is_running=*/false);
}

#if BUILDFLAG(IS_CHROMEOS)
// Tests that the text selection can be adjusted by touch dragging after a long
// press gesture on readable text.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       LongPressDragSelectionReadableText) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));

  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());

  // Long pressing on readable text should select the closest word.
  gfx::Point point_in_readable_text = gfx::ToRoundedPoint(GetPointInText(2));
  generator.delegate()->ConvertPointFromTarget(native_view,
                                               &point_in_readable_text);
  SelectWithLongPress(generator, point_in_readable_text);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(4 * kCharacterWidth, kCharacterHeight));

  // Drag after the long press to adjust the selection.
  InitiateTouchSelectionDragging(generator);

  // Move the end of the selection from "Some|" to "Some text|".
  DragAndWaitForSelectionUpdate(generator, 5 * kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some text");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(9 * kCharacterWidth, kCharacterHeight));

  // Move the end of the selection from "Some text|" to "Some t|".
  DragAndWaitForSelectionUpdate(generator, -3 * kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some t");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(6 * kCharacterWidth, kCharacterHeight));
}

// Tests that the text selection can be adjusted by touch dragging after a long
// press gesture on editable text.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       LongPressDragSelectionEditableText) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));

  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());

  // Long pressing on editable text should select the closest word.
  gfx::Point point_in_textfield = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view,
                                               &point_in_textfield);
  SelectWithLongPress(generator, point_in_textfield);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(4 * kCharacterWidth, kCharacterHeight));

  // Drag after the long press to adjust the selection.
  InitiateTouchSelectionDragging(generator);

  // Move the end of the selection from "Some|" to "Some editable|".
  DragAndWaitForSelectionUpdate(generator, 9 * kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some editable");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(13 * kCharacterWidth, kCharacterHeight));

  // Drag the end of the selection from "Some editable|" to "Some editabl|".
  DragAndWaitForSelectionUpdate(generator, -kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some editabl");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(12 * kCharacterWidth, kCharacterHeight));
}

// Tests that the text selection can be adjusted by touch dragging after a
// double press gesture on editable text.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       DoublePressDragSelection) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));

  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());

  // Double pressing on editable text should select the closest word.
  gfx::Point point_in_textfield = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view,
                                               &point_in_textfield);
  SelectWithDoublePress(generator, point_in_textfield);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(4 * kCharacterWidth, kCharacterHeight));

  // Drag after the double press to adjust the selection.
  InitiateTouchSelectionDragging(generator);

  // Move the end of the selection from "Some|" to "Some editable|".
  DragAndWaitForSelectionUpdate(generator, 9 * kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some editable");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(13 * kCharacterWidth, kCharacterHeight));

  // Drag the end of the selection from "Some editable|" to "Some editabl|".
  DragAndWaitForSelectionUpdate(generator, -kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some editabl");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(12 * kCharacterWidth, kCharacterHeight));
}

// Tests that touch selection dragging adjusts the selection using a direction
// strategy (roughly, expands by word and shrinks by character).
// TODO(crbug.com/467190524): Re-enable on all platforms (flaky).
// TODO(crbug.com/468430621): Re-enable this test on Linux.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       DISABLED_SelectionDraggingDirectionStrategy) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));

  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());

  // Double press in editable text to select the closest word.
  gfx::Point point_in_textfield = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view,
                                               &point_in_textfield);
  SelectWithDoublePress(generator, point_in_textfield);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(4 * kCharacterWidth, kCharacterHeight));

  // Drag the end of the selection from "Some|" to "Some edita|". The selection
  // should expand to the closest word boundary. Note that this creates an
  // offset of 3 characters between the drag position and end of the selection.
  InitiateTouchSelectionDragging(generator);
  DragAndWaitForSelectionUpdate(generator, 6 * kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some editable");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(13 * kCharacterWidth, kCharacterHeight));

  // Drag the end of the selection from "Some editable|" to "Some ed|". The
  // selection should shrink to the nearest character boundary, preserving the
  // offset between the drag position and end of the selection.
  DragAndWaitForSelectionUpdate(generator, -6 * kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some ed");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(7 * kCharacterWidth, kCharacterHeight));

  // Drag to remove the 3 character offset and move the end of the selection
  // from "Some ed|" to "Some edit|". Since we are adjusting within a word, the
  // selection expands with character granularity.
  DragAndWaitForSelectionUpdate(generator, 5 * kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some edit");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(9 * kCharacterWidth, kCharacterHeight));

  // Drag the end of the selection from "Some edit|" to "Some editable tex|".
  // Since we have expanded past a word boundary, the selection should expand
  // with word granularity again.
  DragAndWaitForSelectionUpdate(generator, 8 * kCharacterWidth, 0);
  EXPECT_EQ(rwhva->GetSelectedText(), u"Some editable text");
  EXPECT_EQ(rwhva->selection_controller()->GetRectBetweenBounds().size(),
            gfx::SizeF(18 * kCharacterWidth, kCharacterHeight));
}

// Tests that a magnifier is shown when touch selection dragging.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       SelectionDraggingShowsMagnifier) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));

  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());

  // Double press in textfield then start touch selection dragging.
  gfx::Point point_in_textfield = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view,
                                               &point_in_textfield);
  SelectWithDoublePress(generator, point_in_textfield);
  InitiateTouchSelectionDragging(generator);

  // Drag to move the selection.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::SELECTION_HANDLES_MOVED);
  generator.MoveTouchBy(8 * kCharacterWidth, 0);
  selection_controller_client()->Wait();
  // Magnifier should be shown while dragging.
  EXPECT_TRUE(selection_controller_client()->IsMagnifierVisible());

  // Release touch to end the drag.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::SELECTION_HANDLE_DRAG_STOPPED);
  generator.ReleaseTouch();
  selection_controller_client()->Wait();
  // Magnifier should be hidden after dragging stops.
  EXPECT_FALSE(selection_controller_client()->IsMagnifierVisible());
}

// Tests that tapping the caret toggles showing and hiding the quick menu.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest, TapOnCaret) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  const gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());

  // Mouse click inside the textfield to make a caret appear.
  selection_controller_client()->InitWaitForSelectionUpdate();
  gfx::Point point = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view, &point);
  generator.MoveMouseTo(point);
  generator.PressLeftButton();
  selection_controller_client()->Wait();
  EXPECT_EQ(rwhva->selection_controller()->active_status(),
            ui::TouchSelectionController::ActiveStatus::kInactive);
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Tap the caret to show an insertion handle and quick menu.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::INSERTION_HANDLE_SHOWN);
  selection_controller_client()->InitWaitForHandleContextMenu();
  generator.GestureTapAt(point);
  // Wait for both the insertion handle to be shown and for the context menu
  // event to be handled, since these might not occur in a fixed order.
  selection_controller_client()->Wait();
  selection_controller_client()->WaitForHandleContextMenu();
  EXPECT_EQ(rwhva->selection_controller()->active_status(),
            ui::TouchSelectionController::ActiveStatus::kInsertionActive);
  WaitUntilMenuIsRunning(/*is_running=*/true);

  // Tap the caret again to hide the quick menu. We advance the clock before
  // tapping again to avoid the tap being treated as a double tap.
  generator.AdvanceClock(base::Milliseconds(1000));
  selection_controller_client()->InitWaitForHandleContextMenu();
  generator.GestureTapAt(point);
  selection_controller_client()->WaitForHandleContextMenu();
  // The insertion handle should still be shown but menu should be hidden.
  EXPECT_EQ(rwhva->selection_controller()->active_status(),
            ui::TouchSelectionController::ActiveStatus::kInsertionActive);
  WaitUntilMenuIsRunning(/*is_running=*/false);
}

// Tests that the insertion handle and menu are hidden when a mouse event
// occurs, then can be shown again by tapping on the caret.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       HandleVisibilityAfterMouseEvent) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  const gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());

  // Tap inside the textfield to place a caret and show an insertion handle.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::INSERTION_HANDLE_SHOWN);
  gfx::Point caret_location = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view, &caret_location);
  generator.GestureTapAt(caret_location);
  selection_controller_client()->Wait();

  const gfx::RectF caret_bounds =
      rwhva->selection_controller()->GetVisibleRectBetweenBounds();
  EXPECT_NE(caret_bounds, gfx::RectF());
  EXPECT_EQ(rwhva->selection_controller()->active_status(),
            ui::TouchSelectionController::ActiveStatus::kInsertionActive);
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Move the mouse to hide the insertion handle.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::INSERTION_HANDLE_CLEARED);
  generator.SendMouseEnter();
  generator.MoveMouseBy(100, 100);
  selection_controller_client()->Wait();

  EXPECT_EQ(rwhva->selection_controller()->GetVisibleRectBetweenBounds(),
            gfx::RectF());
  EXPECT_EQ(rwhva->selection_controller()->active_status(),
            ui::TouchSelectionController::ActiveStatus::kInactive);
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Tap the caret to show the menu and make the insertion handle reappear. We
  // advance the clock before tapping to avoid it being treated as a double tap.
  generator.AdvanceClock(base::Milliseconds(1000));
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::INSERTION_HANDLE_SHOWN);
  generator.GestureTapAt(caret_location);
  selection_controller_client()->Wait();

  EXPECT_EQ(rwhva->selection_controller()->GetVisibleRectBetweenBounds(),
            caret_bounds);
  EXPECT_EQ(rwhva->selection_controller()->active_status(),
            ui::TouchSelectionController::ActiveStatus::kInsertionActive);
  WaitUntilMenuIsRunning(/*is_running=*/true);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
// Tests that touch selection dragging records a histogram entry.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       SelectionDraggingMetrics) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));

  base::HistogramTester histogram_tester;
  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());
  gfx::Point point_in_textfield = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view,
                                               &point_in_textfield);

  // Long press drag selection.
  SelectWithLongPress(generator, point_in_textfield);
  InitiateTouchSelectionDragging(generator);
  DragAndWaitForSelectionUpdate(generator, 9 * kCharacterWidth, 0);
  generator.ReleaseTouch();
  histogram_tester.ExpectBucketCount(ui::kTouchSelectionDragTypeHistogramName,
                                     ui::TouchSelectionDragType::kLongPressDrag,
                                     1);
  histogram_tester.ExpectTotalCount(ui::kTouchSelectionDragTypeHistogramName,
                                    1);

  // Double press drag selection. Close the menu if needed so that it doesn't
  // get in the way of the double press.
  ui::TouchSelectionMenuRunner::GetInstance()->CloseMenu();
  SelectWithDoublePress(generator, point_in_textfield);
  InitiateTouchSelectionDragging(generator);
  DragAndWaitForSelectionUpdate(generator, 10 * kCharacterWidth, 0);
  generator.ReleaseTouch();
  histogram_tester.ExpectBucketCount(
      ui::kTouchSelectionDragTypeHistogramName,
      ui::TouchSelectionDragType::kDoublePressDrag, 1);
  histogram_tester.ExpectTotalCount(ui::kTouchSelectionDragTypeHistogramName,
                                    2);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Tests that the quick menu is hidden whenever a touch point is active.
// Flaky: https://crbug.com/803576
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       DISABLED_QuickMenuHiddenOnTouch) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);
  EXPECT_EQ(gfx::RectF(),
            rwhva->selection_controller()->GetVisibleRectBetweenBounds());

  // Long-press on the text and wait for selection handles to appear.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::SELECTION_HANDLES_SHOWN);

  gfx::PointF point = GetPointInText(2);
  ui::GestureEventDetails long_press_details(ui::EventType::kGestureLongPress);
  long_press_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent long_press(point.x(), point.y(), 0, ui::EventTimeForNow(),
                              long_press_details);
  rwhva->OnGestureEvent(&long_press);

  selection_controller_client()->Wait();

  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_NE(gfx::RectF(),
            rwhva->selection_controller()->GetVisibleRectBetweenBounds());

  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow(),
                                     rwhva->GetNativeView());

  // Put the first finger down: the quick menu should get hidden.
  generator.PressTouchId(0);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Put a second finger down: the quick menu should remain hidden.
  generator.PressTouchId(1);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Lift the first finger up: the quick menu should still remain hidden.
  generator.ReleaseTouchId(0);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Lift the second finger up: the quick menu should re-appear.
  generator.ReleaseTouchId(1);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_NE(gfx::RectF(),
            rwhva->selection_controller()->GetVisibleRectBetweenBounds());
}

// Tests that the quick menu and touch handles are hidden during an scroll.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest, HiddenOnScroll) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  ui::TouchSelectionControllerTestApi selection_controller_test_api(
      rwhva->selection_controller());

  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kInactive,
            rwhva->selection_controller()->active_status());
  WaitUntilMenuIsRunning(/*is_running=*/false);
  EXPECT_EQ(gfx::RectF(),
            rwhva->selection_controller()->GetVisibleRectBetweenBounds());

  // Long-press on the text and wait for selection handles to appear.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::SELECTION_HANDLES_SHOWN);

  gfx::PointF point = GetPointInText(2);
  ui::GestureEventDetails long_press_details(ui::EventType::kGestureLongPress);
  long_press_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent long_press(point.x(), point.y(), 0, ui::EventTimeForNow(),
                              long_press_details);
  rwhva->OnGestureEvent(&long_press);

  selection_controller_client()->Wait();

  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  EXPECT_FALSE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_NE(gfx::RectF(),
            rwhva->selection_controller()->GetVisibleRectBetweenBounds());

  // Put a finger down: the quick menu should go away, while touch handles stay
  // there.
  ui::TouchEvent touch_down(
      ui::EventType::kTouchPressed, gfx::Point(10, 10), ui::EventTimeForNow(),
      ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  rwhva->OnTouchEvent(&touch_down);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  EXPECT_FALSE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Start scrolling: touch handles should get hidden, while touch selection is
  // still active.
  ui::GestureEventDetails scroll_begin_details(
      ui::EventType::kGestureScrollBegin);
  scroll_begin_details.set_device_type(
      ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent scroll_begin(10, 10, 0, ui::EventTimeForNow(),
                                scroll_begin_details);
  rwhva->OnGestureEvent(&scroll_begin);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  EXPECT_TRUE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // End scrolling: touch handles should re-appear.
  ui::GestureEventDetails scroll_end_details(ui::EventType::kGestureScrollEnd);
  scroll_end_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent scroll_end(10, 10, 0, ui::EventTimeForNow(),
                              scroll_end_details);
  rwhva->OnGestureEvent(&scroll_end);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  EXPECT_FALSE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Lift the finger up: the quick menu should re-appear.
  ui::TouchEvent touch_up(ui::EventType::kTouchReleased, gfx::Point(10, 10),
                          ui::EventTimeForNow(),
                          ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  rwhva->OnTouchEvent(&touch_up);
  EXPECT_EQ(ui::TouchSelectionController::ActiveStatus::kSelectionActive,
            rwhva->selection_controller()->active_status());
  EXPECT_FALSE(selection_controller_test_api.temporarily_hidden());
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_NE(gfx::RectF(),
            rwhva->selection_controller()->GetVisibleRectBetweenBounds());
}

// Tests that the magnifier is correctly shown for a swipe-to-move-cursor
// gesture.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       SwipeToMoveCursorMagnifier) {
  // Set the test page up.
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  gfx::NativeView native_view = rwhva->GetNativeView();
  ui::test::EventGenerator generator(native_view->GetRootWindow());
  EXPECT_FALSE(selection_controller_client()->IsMagnifierVisible());

  // Tap to focus the textfield.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::INSERTION_HANDLE_SHOWN);
  gfx::Point start = gfx::ToRoundedPoint(GetPointInTextfield(2));
  generator.delegate()->ConvertPointFromTarget(native_view, &start);
  generator.GestureTapAt(start);
  selection_controller_client()->Wait();

  // Swipe to move the cursor. We advance the clock before swiping to avoid the
  // start of the gesture being interpreted as a double press.
  generator.AdvanceClock(base::Milliseconds(1000));
  generator.GestureScrollSequenceWithCallback(
      start, start + gfx::Vector2d(100, 0), /*duration=*/base::Milliseconds(50),
      /*steps=*/5,
      base::BindLambdaForTesting([&](ui::EventType event_type,
                                     const gfx::Vector2dF& offset) {
        if (event_type == ui::EventType::kGestureScrollBegin) {
          selection_controller_client()->InitWaitForSelectionEvent(
              ui::INSERTION_HANDLE_MOVED);
        } else if (event_type == ui::EventType::kGestureScrollUpdate) {
          selection_controller_client()->Wait();
          EXPECT_TRUE(selection_controller_client()->IsMagnifierVisible());
          selection_controller_client()->InitWaitForSelectionEvent(
              ui::INSERTION_HANDLE_MOVED);
        }
      }));
  EXPECT_FALSE(selection_controller_client()->IsMagnifierVisible());
}

// Tests that the select all menu command works correctly.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       SelectAllCommand) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  ui::TouchSelectionControllerTestApi selection_controller_test_api(
      rwhva->selection_controller());
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Tap inside the textfield and wait for the insertion cursor to appear.
  TapAndWaitForCursor(generator,
                      ConvertPointFromView(rwhva, generator.delegate(),
                                           GetPointInTextfield(2)));

  // Select all command should be enabled.
  EXPECT_TRUE(
      selection_controller_client()->GetActiveMenuClient()->IsCommandIdEnabled(
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll),
          /*can_paste=*/true));

  // Execute select all command.
  selection_controller_client()->InitWaitForSelectionUpdate();
  selection_controller_client()->GetActiveMenuClient()->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll), 0);
  selection_controller_client()->Wait();

  // All text in the textfield should be selected. Touch handles and quick menu
  // should be shown and the select all command should now be disabled since all
  // text is already selected.
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_TRUE(selection_controller_test_api.GetStartVisible());
  EXPECT_TRUE(selection_controller_test_api.GetEndVisible());
  EXPECT_EQ(
      selection_controller_client()->GetActiveMenuClient()->GetSelectedText(),
      u"Some editable text");
  EXPECT_FALSE(
      selection_controller_client()->GetActiveMenuClient()->IsCommandIdEnabled(
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll),
          /*can_paste=*/true));
}

// Tests that the select word menu command works correctly.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       SelectWordCommand) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  ui::TouchSelectionControllerTestApi selection_controller_test_api(
      rwhva->selection_controller());
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Tap inside the textfield and wait for the insertion cursor to appear.
  TapAndWaitForCursor(generator,
                      ConvertPointFromView(rwhva, generator.delegate(),
                                           GetPointInTextfield(2)));

  // Select word command should be enabled.
  EXPECT_TRUE(
      selection_controller_client()->GetActiveMenuClient()->IsCommandIdEnabled(
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectWord),
          /*can_paste=*/true));

  // Execute select word command.
  selection_controller_client()->InitWaitForSelectionUpdate();
  selection_controller_client()->GetActiveMenuClient()->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectWord), 0);
  selection_controller_client()->Wait();

  // The closest word should be selected. Touch handles and quick menu should be
  // shown and the select word command should now be disabled since there is a
  // non-empty selection.
  WaitUntilMenuIsRunning(/*is_running=*/true);
  EXPECT_TRUE(selection_controller_test_api.GetStartVisible());
  EXPECT_TRUE(selection_controller_test_api.GetEndVisible());
  EXPECT_EQ(
      selection_controller_client()->GetActiveMenuClient()->GetSelectedText(),
      u"Some");
  EXPECT_FALSE(
      selection_controller_client()->GetActiveMenuClient()->IsCommandIdEnabled(
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectWord),
          /*can_paste=*/true));
}

// Tests that the select all and select word commands in the quick menu are
// disabled for empty textfields.
#if BUILDFLAG(IS_FUCHSIA)
// TODO(crbug.com/532769409): Re-enable this test on Fuchsia.
#define MAYBE_SelectCommandsEmptyTextfield DISABLED_SelectCommandsEmptyTextfield
#else
#define MAYBE_SelectCommandsEmptyTextfield SelectCommandsEmptyTextfield
#endif
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraTest,
                       MAYBE_SelectCommandsEmptyTextfield) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(false);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Long-press on an empty textfield, then release to make an insertion handle
  // appear.
  SelectWithLongPress(generator,
                      ConvertPointFromView(rwhva, generator.delegate(),
                                           GetPointInsideEmptyTextfield()));
  generator.ReleaseTouch();

  // Select all and select word commands should be disabled.
  EXPECT_FALSE(
      selection_controller_client()->GetActiveMenuClient()->IsCommandIdEnabled(
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll),
          /*can_paste=*/true));
  EXPECT_FALSE(
      selection_controller_client()->GetActiveMenuClient()->IsCommandIdEnabled(
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectWord),
          /*can_paste=*/true));

  // Close the menu.
  generator.PressKey(ui::VKEY_ESCAPE, 0);
}

class TouchSelectionControllerClientAuraScaleFactorTest
    : public TouchSelectionControllerClientAuraTest {
 public:
  static constexpr float kScaleFactor = 2.0f;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    TouchSelectionControllerClientAuraTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "2");
  }
};

// Tests that selection handles are properly positioned at 2x DSF.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraScaleFactorTest,
                       SelectionHandleCoordinates) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  const ui::TouchSelectionController* controller =
      rwhva->selection_controller();
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Long-press to select some text, then release to make selection handles
  // appear.
  SelectWithLongPress(
      generator,
      ConvertPointFromView(rwhva, generator.delegate(), GetPointInText(2)));
  generator.ReleaseTouch();

  // Selection bounds should be non-empty.
  const gfx::RectF initial_selection_bounds =
      controller->GetVisibleRectBetweenBounds();
  EXPECT_GT(initial_selection_bounds.width(), 0);
  EXPECT_EQ(initial_selection_bounds.height(), kCharacterHeight);

  // Handles should be shown just below the selection.
  const float start_handle_top = controller->GetStartHandleRect().y();
  const float end_handle_top = controller->GetEndHandleRect().y();
  EXPECT_EQ(start_handle_top, end_handle_top);
  EXPECT_LE(initial_selection_bounds.bottom(), end_handle_top);
  EXPECT_LE(end_handle_top, initial_selection_bounds.bottom() + 10);
}

// Tests that selection handle coordinates are updated after dragging at 2x DSF.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraScaleFactorTest,
                       SelectionHandleCoordinatesAfterDrag) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);

  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  const ui::TouchSelectionController* controller =
      rwhva->selection_controller();
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Long-press to select some text, then release to make selection handles
  // appear.
  SelectWithLongPress(
      generator,
      ConvertPointFromView(rwhva, generator.delegate(), GetPointInText(2)));
  generator.ReleaseTouch();
  const gfx::RectF start_handle_rect = controller->GetStartHandleRect();
  const gfx::RectF end_handle_rect = controller->GetEndHandleRect();
  // Drag to move the end handle one character left. Close the menu if needed
  // before dragging so that it doesn't get in the way.
  ui::TouchSelectionMenuRunner::GetInstance()->CloseMenu();
  generator.PressTouch(ConvertPointFromView(rwhva, generator.delegate(),
                                            end_handle_rect.CenterPoint()));
  DragAndWaitForSelectionUpdate(generator, -kScaleFactor * kCharacterWidth, 0);

  // The start handle should have remained in its initial position while the end
  // handle should have been dragged one character left.
  EXPECT_EQ(controller->GetStartHandleRect(), start_handle_rect);
  EXPECT_EQ(controller->GetEndHandleRect(),
            end_handle_rect - gfx::Vector2dF(kCharacterWidth, 0));
}

// Tests that the menu is correctly shown after dragging a selection handle.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraScaleFactorTest,
                       SelectionHandleDragShowsMenu) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));

  InitSelectionController(true);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  const ui::TouchSelectionController* controller =
      rwhva->selection_controller();
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Long-press to select some text, then release to make selection handles
  // appear.
  SelectWithLongPress(
      generator,
      ConvertPointFromView(rwhva, generator.delegate(), GetPointInText(2)));
  generator.ReleaseTouch();

  // Menu should be shown if no drag is in progress.
  WaitUntilMenuIsRunning(/*is_running=*/true);

  // Drag to move the end handle one character left. Close the menu before
  // dragging so that it doesn't get in the way.
  ui::TouchSelectionMenuRunner::GetInstance()->CloseMenu();
  generator.PressTouch(
      ConvertPointFromView(rwhva, generator.delegate(),
                           controller->GetEndHandleRect().CenterPoint()));
  DragAndWaitForSelectionUpdate(generator, -kScaleFactor * kCharacterWidth, 0);

  // Menu should remain hidden while dragging.
  WaitUntilMenuIsRunning(/*is_running=*/false);

  // Release touch to end the drag.
  generator.ReleaseTouch();

  // Menu should be shown after drag finishes.
  WaitUntilMenuIsRunning(/*is_running=*/true);
}

// Tests that the magnifier is correctly shown when dragging a selection handle.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraScaleFactorTest,
                       SelectionHandleDragShowsMagnifier) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));

  InitSelectionController(true);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  const ui::TouchSelectionController* controller =
      rwhva->selection_controller();
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Long-press to select some text, then release to make selection handles
  // appear.
  SelectWithLongPress(
      generator,
      ConvertPointFromView(rwhva, generator.delegate(), GetPointInText(2)));
  generator.ReleaseTouch();

  // Magnifier should be hidden if no drag is in progress.
  EXPECT_FALSE(selection_controller_client()->IsMagnifierVisible());

  // Drag to move the end handle one character left. Close the menu before
  // dragging so that it doesn't get in the way.
  ui::TouchSelectionMenuRunner::GetInstance()->CloseMenu();
  generator.PressTouch(
      ConvertPointFromView(rwhva, generator.delegate(),
                           controller->GetEndHandleRect().CenterPoint()));
  DragAndWaitForSelectionUpdate(generator, -kScaleFactor * kCharacterWidth, 0);

  // Magnifier should be shown while dragging the handle.
  EXPECT_TRUE(selection_controller_client()->IsMagnifierVisible());

  // Release touch to end the drag.
  generator.ReleaseTouch();

  // Magnifier should be hidden after the drag is released.
  EXPECT_FALSE(selection_controller_client()->IsMagnifierVisible());
}

// Tests that insertion handles are properly positioned at 2x DSF.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraScaleFactorTest,
                       InsertionHandleCoordinates) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Tap inside a textfield and wait for the insertion cursor to appear.
  TapAndWaitForCursor(generator,
                      ConvertPointFromView(rwhva, generator.delegate(),
                                           GetPointInTextfield(2)));

  // Cursor bounds should be a zero-width rect.
  const gfx::RectF cursor_bounds =
      rwhva->selection_controller()->GetVisibleRectBetweenBounds();
  EXPECT_EQ(cursor_bounds.size(), gfx::SizeF(0, kCharacterHeight));
  // Insertion handle should be shown just below the cursor.
  const gfx::RectF handle_rect =
      rwhva->selection_controller()->GetEndHandleRect();
  EXPECT_LE(cursor_bounds.bottom(), handle_rect.y());
  EXPECT_LE(handle_rect.y(), cursor_bounds.bottom() + 10);

  // Drag to move the cursor handle one character right.
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::INSERTION_HANDLE_MOVED);
  generator.PressTouch(ConvertPointFromView(rwhva, generator.delegate(),
                                            handle_rect.CenterPoint()));
  generator.MoveTouchBy(kScaleFactor * kCharacterWidth, 0);
  selection_controller_client()->Wait();

  // Cursor handle should have moved one character right.
  EXPECT_EQ(rwhva->selection_controller()->GetEndHandleRect(),
            handle_rect + gfx::Vector2dF(kCharacterWidth, 0));
}

// Tests that the magnifier is correctly shown when dragging a insertion handle.
IN_PROC_BROWSER_TEST_F(TouchSelectionControllerClientAuraScaleFactorTest,
                       InsertionHandleDragShowsMagnifier) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/touch_selection.html"));
  InitSelectionController(true);
  RenderWidgetHostViewAura* rwhva = GetRenderWidgetHostViewAura();
  ui::test::EventGenerator generator(rwhva->GetNativeView()->GetRootWindow());

  // Tap inside a textfield and wait for the insertion cursor to appear.
  TapAndWaitForCursor(generator,
                      ConvertPointFromView(rwhva, generator.delegate(),
                                           GetPointInTextfield(2)));

  // Magnifier should be hidden if no drag is in progress.
  EXPECT_FALSE(selection_controller_client()->IsMagnifierVisible());

  // Drag to move the cursor handle one character right.
  const gfx::RectF handle_rect =
      rwhva->selection_controller()->GetEndHandleRect();
  selection_controller_client()->InitWaitForSelectionEvent(
      ui::INSERTION_HANDLE_MOVED);
  generator.PressTouch(ConvertPointFromView(rwhva, generator.delegate(),
                                            handle_rect.CenterPoint()));
  generator.MoveTouchBy(kScaleFactor * kCharacterWidth, 0);
  selection_controller_client()->Wait();

  // Magnifier should be shown while dragging the handle.
  EXPECT_TRUE(selection_controller_client()->IsMagnifierVisible());

  // Release touch to end the drag.
  generator.ReleaseTouch();

  // Magnifier should be hidden after the drag is released.
  EXPECT_FALSE(selection_controller_client()->IsMagnifierVisible());
}

}  // namespace content
