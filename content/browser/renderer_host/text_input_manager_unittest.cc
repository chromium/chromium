// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/text_input_manager.h"

#include "base/command_line.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_factory.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/site_instance_group.h"
#include "content/browser/site_instance_impl.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/test/test_render_view_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/range/range.h"

namespace content {

class TextInputManagerTest : public RenderViewHostTestHarness {
 public:
  TextInputManagerTest() {
    IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());
  }
  ~TextInputManagerTest() override = default;
};

class TestTextInputManagerObserver : public TextInputManager::Observer {
 public:
  void OnUpdateTextInputStateCalled(TextInputManager* text_input_manager,
                                    RenderWidgetHostViewBase* updated_view,
                                    bool did_update_state) override {
    last_did_update_state_ = did_update_state;
    ++update_call_count_;
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void WaitForUpdate() {
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  bool last_did_update_state_ = false;
  int update_call_count_ = 0;
  base::OnceClosure quit_closure_;
};

#if BUILDFLAG(IS_WIN)
TEST_F(TextInputManagerTest, CustomPasswordFlagDoesNotRefocusNativePassword) {
  auto* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());
  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  state.flags = ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD;
  state.node_id = 1;
  manager->UpdateTextInputState(view, state);

  TestTextInputManagerObserver observer;
  manager->AddObserver(&observer);

  // Adding only the redundant custom password flag is not a state update.
  state.flags |= ui::TEXT_INPUT_FLAG_HAS_BEEN_CUSTOM_PASSWORD;
  manager->UpdateTextInputState(view, state);
  EXPECT_EQ(observer.update_call_count_, 1);
  EXPECT_FALSE(observer.last_did_update_state_);
  EXPECT_EQ(manager->GetTextInputState()->flags, state.flags);

  // Removing only the redundant custom password flag is also not an update.
  state.flags = ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD;
  manager->UpdateTextInputState(view, state);
  EXPECT_EQ(observer.update_call_count_, 2);
  EXPECT_FALSE(observer.last_did_update_state_);

  // Changing another flag at the same time remains a state update.
  state.flags |= ui::TEXT_INPUT_FLAG_HAS_BEEN_CUSTOM_PASSWORD |
                 ui::TEXT_INPUT_FLAG_AUTOCORRECT_OFF;
  manager->UpdateTextInputState(view, state);
  EXPECT_EQ(observer.update_call_count_, 3);
  EXPECT_TRUE(observer.last_did_update_state_);

  // A different node represents a genuine focus change that must update TSF.
  state.node_id = 2;
  manager->UpdateTextInputState(view, state);
  EXPECT_EQ(observer.update_call_count_, 4);
  EXPECT_TRUE(observer.last_did_update_state_);

  manager->RemoveObserver(&observer);
}
#endif  // BUILDFLAG(IS_WIN)

// Test that ImeCompositionRangeChanged clamps out-of-bounds character bounds.
TEST_F(TextInputManagerTest, ImeCompositionRangeChanged_Clamped) {
  RenderWidgetHostViewBase* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());

  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  // Make the view active in TextInputManager.
  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(view, state);

  view->SetBounds(gfx::Rect(0, 0, 800, 600));

  // Simulate an IPC to set character bounds that are out of bounds (negative
  // origin). Rect: x=-10, y=-10, w=50, h=50
  manager->ImeCompositionRangeChanged(view, gfx::Range(0, 1),
                                      {{gfx::Rect(-10, -10, 50, 50)}});

  const TextInputManager::CompositionRangeInfo* info =
      manager->GetCompositionRangeInfo();

  ASSERT_TRUE(info);
  ASSERT_EQ(info->character_bounds.size(), 1u);

  // Should be clamped to fit in (0, 0, 800, 600) -> (0, 0, 50, 50)
  gfx::Rect expected_bounds(0, 0, 50, 50);
  EXPECT_EQ(info->character_bounds[0], expected_bounds);
}

// Test that ImeCompositionRangeChanged does not clamp in-bounds character
// bounds.
TEST_F(TextInputManagerTest, ImeCompositionRangeChanged_InBounds) {
  RenderWidgetHostViewBase* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());

  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  // Make the view active in TextInputManager.
  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(view, state);

  view->SetBounds(gfx::Rect(0, 0, 800, 600));

  // In bounds rect: x=10, y=10, w=50, h=50
  manager->ImeCompositionRangeChanged(view, gfx::Range(0, 1),
                                      {{gfx::Rect(10, 10, 50, 50)}});

  const TextInputManager::CompositionRangeInfo* info =
      manager->GetCompositionRangeInfo();

  ASSERT_TRUE(info);
  ASSERT_EQ(info->character_bounds.size(), 1u);

  gfx::Rect expected_bounds(10, 10, 50, 50);
  EXPECT_EQ(info->character_bounds[0], expected_bounds);
}

// Test that SelectionBoundsChanged clamps out-of-bounds selection bounds.
TEST_F(TextInputManagerTest, SelectionBoundsChanged_Clamped) {
  RenderWidgetHostViewBase* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());

  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(view, state);

  view->SetBounds(gfx::Rect(0, 0, 800, 600));

  // Simulate SelectionBoundsChanged with out-of-bounds values.
  gfx::Rect out_of_bounds_rect(-10, -10, 10, 20);
  gfx::Rect out_of_bounds_box(-20, -20, 50, 50);

  manager->SelectionBoundsChanged(view, out_of_bounds_rect,
                                  base::i18n::LEFT_TO_RIGHT, out_of_bounds_rect,
                                  base::i18n::LEFT_TO_RIGHT, out_of_bounds_box,
                                  /*is_anchor_first=*/true);

  const TextInputManager::SelectionRegion* region =
      manager->GetSelectionRegion(view);

  ASSERT_TRUE(region);

  // Expected clamped bounds:
  EXPECT_EQ(region->anchor.edge_start(), gfx::PointF(0, 0));
  EXPECT_EQ(region->anchor.edge_end(), gfx::PointF(0, 20));
  EXPECT_EQ(region->focus.edge_start(), gfx::PointF(0, 0));
  EXPECT_EQ(region->focus.edge_end(), gfx::PointF(0, 20));

  EXPECT_EQ(region->caret_rect, gfx::Rect(0, 0, 10, 20));
  EXPECT_EQ(region->first_selection_rect, gfx::Rect(0, 0, 10, 20));
  EXPECT_EQ(region->bounding_box, out_of_bounds_box);
}

// Test that SelectionBoundsChanged clamps out-of-bounds selection bounds
// when anchor and focus are different.
TEST_F(TextInputManagerTest, SelectionBoundsChanged_Clamped_DifferentBounds) {
  RenderWidgetHostViewBase* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());

  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(view, state);

  view->SetBounds(gfx::Rect(0, 0, 800, 600));

  // Anchor is out-of-bounds top-left: (-20, -10, 10, 20) -> clamped to (0, 0,
  // 10, 20) Focus is out-of-bounds bottom-right: (810, 590, 10, 20) -> clamped
  // to (790, 580, 10, 20)
  gfx::Rect anchor_rect(-20, -10, 10, 20);
  gfx::Rect focus_rect(810, 590, 10, 20);
  gfx::Rect bounding_box(-20, -10, 840, 620);

  manager->SelectionBoundsChanged(view, anchor_rect, base::i18n::LEFT_TO_RIGHT,
                                  focus_rect, base::i18n::LEFT_TO_RIGHT,
                                  bounding_box,
                                  /*is_anchor_first=*/true);

  const TextInputManager::SelectionRegion* region =
      manager->GetSelectionRegion(view);

  ASSERT_TRUE(region);

  // Expected clamped bounds:
  EXPECT_EQ(region->anchor.edge_start(), gfx::PointF(0, 0));
  EXPECT_EQ(region->anchor.edge_end(), gfx::PointF(0, 20));

  EXPECT_EQ(region->focus.edge_start(), gfx::PointF(790, 580));
  EXPECT_EQ(region->focus.edge_end(), gfx::PointF(790, 600));

  EXPECT_EQ(region->first_selection_rect, gfx::Rect(0, 0, 10, 20));
  EXPECT_EQ(region->bounding_box, bounding_box);
}

// Test that an unfocused child frame cannot become the active view.
TEST_F(TextInputManagerTest, UnfocusedChildFrameCannotBecomeActive) {
  GURL parent_url("https://a.test/");
  NavigationSimulator::CreateRendererInitiated(parent_url, main_rfh())
      ->Commit();

  auto* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
  GURL child_url("https://b.test/");
  child_rfh =
      NavigationSimulator::NavigateAndCommitFromDocument(child_url, child_rfh);

  auto* main_view = static_cast<RenderWidgetHostViewBase*>(
      main_rfh()->GetRenderWidgetHost()->GetView());
  auto* child_view = static_cast<RenderWidgetHostViewBase*>(
      child_rfh->GetRenderWidgetHost()->GetView());

  TextInputManager* manager = main_view->GetTextInputManager();
  EXPECT_TRUE(manager);

  // Main frame is focused. Activate text input on main frame.
  ui::mojom::TextInputState main_state;
  main_state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  manager->UpdateTextInputState(main_view, main_state);

  EXPECT_EQ(main_view, manager->active_view_for_testing());
  EXPECT_EQ(main_rfh()->GetRenderWidgetHost(), manager->GetActiveWidget());

  // Attempt to activate text input from unfocused child frame.
  ui::mojom::TextInputState child_state;
  child_state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(child_view, child_state);

  // Active view and widget must remain unchanged (main frame).
  EXPECT_EQ(main_view, manager->active_view_for_testing());
  EXPECT_EQ(main_rfh()->GetRenderWidgetHost(), manager->GetActiveWidget());
}

// Test that transitions in active_view_ (from nullptr to a focused view whose
// TextInputState was already cached while unfocused, and from an active view to
// nullptr when it loses focus) report did_update_state = true to observers even
// when the view's TextInputState fields did not change.
TEST_F(TextInputManagerTest, ActiveViewTransitionMarksStateUpdated) {
  GURL parent_url("https://a.test/");
  NavigationSimulator::CreateRendererInitiated(parent_url, main_rfh())
      ->Commit();

  auto* child_rfh = static_cast<RenderFrameHostImpl*>(
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://b.test/"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("child")));

  auto* main_view = static_cast<RenderWidgetHostViewBase*>(
      main_rfh()->GetRenderWidgetHost()->GetView());
  auto* child_view = static_cast<RenderWidgetHostViewBase*>(
      child_rfh->GetRenderWidgetHost()->GetView());

  TextInputManager* manager = main_view->GetTextInputManager();
  ASSERT_TRUE(manager);

  TestTextInputManagerObserver observer;
  manager->AddObserver(&observer);

  // 1. While main_rfh is focused, child_view (unfocused) reports EMAIL input
  // state. Its state is cached, but active_view_ remains nullptr.
  ui::mojom::TextInputState email_state;
  email_state.type = ui::TEXT_INPUT_TYPE_EMAIL;
  email_state.node_id = 1;
  manager->UpdateTextInputState(child_view, email_state);
  EXPECT_EQ(nullptr, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 1);
  EXPECT_TRUE(observer.last_did_update_state_);

  // 2. Focus moves to child_rfh and the user taps the same email input,
  // sending the identical TextInputState. Because active_view_ transitions from
  // nullptr to child_view, did_update_state must be true.
  child_rfh->frame_tree_node()->frame_tree().SetFocusedFrame(
      child_rfh->frame_tree_node(), nullptr);
  email_state.show_ime_if_needed = true;
  manager->UpdateTextInputState(child_view, email_state);
  EXPECT_EQ(child_view, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 2);
  EXPECT_TRUE(observer.last_did_update_state_);

  // 3. Focus moves back to main_rfh while child_view sends another update with
  // the same TextInputState. Because active_view_ transitions from child_view
  // to nullptr, did_update_state must be true.
  static_cast<RenderFrameHostImpl*>(main_rfh())
      ->frame_tree_node()
      ->frame_tree()
      .SetFocusedFrame(
          static_cast<RenderFrameHostImpl*>(main_rfh())->frame_tree_node(),
          nullptr);
  manager->UpdateTextInputState(child_view, email_state);
  EXPECT_EQ(nullptr, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 3);
  EXPECT_TRUE(observer.last_did_update_state_);

  // 4. Focus returns to child_rfh again with the same cached TextInputState.
  // active_view_ transitions from nullptr to child_view, so did_update_state
  // must be true.
  child_rfh->frame_tree_node()->frame_tree().SetFocusedFrame(
      child_rfh->frame_tree_node(), nullptr);
  manager->UpdateTextInputState(child_view, email_state);
  EXPECT_EQ(child_view, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 4);
  EXPECT_TRUE(observer.last_did_update_state_);

  manager->RemoveObserver(&observer);
}

// Test that changing frame focus via WebContentsImpl::SetFocusedFrame or
// FrameTree::SetFocusedFrame updates active_view_ and notifies observers using
// the newly focused view's cached TextInputState without requiring a new
// UpdateTextInputState IPC, while clearing transient virtual-keyboard flags.
TEST_F(TextInputManagerTest, FocusChangeUpdatesActiveViewFromCachedState) {
  GURL parent_url("https://a.test/");
  NavigationSimulator::CreateRendererInitiated(parent_url, main_rfh())
      ->Commit();

  auto* child_rfh = static_cast<RenderFrameHostImpl*>(
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://b.test/"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("child")));

  auto* main_rfh_impl = static_cast<RenderFrameHostImpl*>(main_rfh());
  auto* main_view = static_cast<RenderWidgetHostViewBase*>(
      main_rfh()->GetRenderWidgetHost()->GetView());
  auto* child_view = static_cast<RenderWidgetHostViewBase*>(
      child_rfh->GetRenderWidgetHost()->GetView());

  // 1. Focus child_rfh and give it an active EMAIL TextInputState with
  // transient virtual-keyboard visibility flags set from a user tap.
  child_rfh->frame_tree_node()->SetFocusedFrame(nullptr);

  TextInputManager* manager = main_view->GetTextInputManager();
  ASSERT_TRUE(manager);

  TestTextInputManagerObserver observer;
  manager->AddObserver(&observer);

  ui::mojom::TextInputState email_state;
  email_state.type = ui::TEXT_INPUT_TYPE_EMAIL;
  email_state.node_id = 1;
  email_state.show_ime_if_needed = true;
  email_state.last_vk_visibility_request =
      ui::mojom::VirtualKeyboardVisibilityRequest::SHOW;
  manager->UpdateTextInputState(child_view, email_state);
  EXPECT_EQ(child_view, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 1);
  EXPECT_TRUE(observer.last_did_update_state_);
  ASSERT_TRUE(manager->GetTextInputState());
  EXPECT_TRUE(manager->GetTextInputState()->show_ime_if_needed);
  EXPECT_EQ(ui::mojom::VirtualKeyboardVisibilityRequest::SHOW,
            manager->GetTextInputState()->last_vk_visibility_request);

  // 2. Focus moves to main_rfh (which has TEXT_INPUT_TYPE_NONE) without
  // child_view sending a new UpdateTextInputState IPC. active_view_ is cleared
  // and observers are notified when the coalesced task runs.
  main_rfh_impl->frame_tree_node()->SetFocusedFrame(nullptr);
  observer.WaitForUpdate();
  EXPECT_EQ(nullptr, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 2);
  EXPECT_TRUE(observer.last_did_update_state_);

  // 3. Focus moves back to child_rfh without a new UpdateTextInputState IPC
  // (e.g., an already-focused <input> in a refocused subframe/guest).
  // active_view_ is restored to child_view from its cached TextInputState, and
  // transient virtual-keyboard flags are reset so the virtual keyboard is not
  // re-shown automatically.
  child_rfh->frame_tree_node()->SetFocusedFrame(nullptr);
  observer.WaitForUpdate();
  EXPECT_EQ(child_view, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 3);
  EXPECT_TRUE(observer.last_did_update_state_);
  ASSERT_TRUE(manager->GetTextInputState());
  EXPECT_FALSE(manager->GetTextInputState()->show_ime_if_needed);
  EXPECT_EQ(ui::mojom::VirtualKeyboardVisibilityRequest::NONE,
            manager->GetTextInputState()->last_vk_visibility_request);

  // 4. Focus moves to main_rfh (clearing active_view_), and then child_view
  // blurs its <input> and sends TEXT_INPUT_TYPE_NONE while unfocused. Its
  // cached state must be updated to NONE so refocusing child_rfh later does not
  // reactivate IME from stale state.
  main_rfh_impl->frame_tree_node()->SetFocusedFrame(nullptr);
  observer.WaitForUpdate();
  EXPECT_EQ(nullptr, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 4);

  ui::mojom::TextInputState none_state;
  none_state.type = ui::TEXT_INPUT_TYPE_NONE;
  manager->UpdateTextInputState(child_view, none_state);
  EXPECT_EQ(nullptr, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 5);
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(observer.last_did_update_state_);
#endif

  child_rfh->frame_tree_node()->SetFocusedFrame(nullptr);
  base::RunLoop flush_focus_update_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_focus_update_loop.QuitClosure());
  flush_focus_update_loop.Run();
  EXPECT_EQ(nullptr, manager->active_view_for_testing());
  EXPECT_EQ(observer.update_call_count_, 5);

  manager->RemoveObserver(&observer);
}

// Test that focus-change notifications are posted to top-of-loop and that
// destroying WebContents inside OnUpdateTextInputStateCalled does not crash.
TEST_F(TextInputManagerTest,
       FocusChangeObserverDestroyingWebContentsDoesNotCrash) {
  GURL parent_url("https://a.test/");
  NavigationSimulator::CreateRendererInitiated(parent_url, main_rfh())
      ->Commit();

  auto* child_rfh = static_cast<RenderFrameHostImpl*>(
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://b.test/"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("child")));

  auto* main_rfh_impl = static_cast<RenderFrameHostImpl*>(main_rfh());
  auto* main_view = static_cast<RenderWidgetHostViewBase*>(
      main_rfh()->GetRenderWidgetHost()->GetView());
  auto* child_view = static_cast<RenderWidgetHostViewBase*>(
      child_rfh->GetRenderWidgetHost()->GetView());

  child_rfh->frame_tree_node()->SetFocusedFrame(nullptr);

  TextInputManager* manager = main_view->GetTextInputManager();
  ASSERT_TRUE(manager);

  ui::mojom::TextInputState email_state;
  email_state.type = ui::TEXT_INPUT_TYPE_EMAIL;
  email_state.node_id = 1;
  manager->UpdateTextInputState(child_view, email_state);
  EXPECT_EQ(child_view, manager->active_view_for_testing());

  class DestroyingObserver : public TextInputManager::Observer {
   public:
    explicit DestroyingObserver(base::OnceClosure destroy_callback)
        : destroy_callback_(std::move(destroy_callback)) {}

    void OnUpdateTextInputStateCalled(TextInputManager* text_input_manager,
                                      RenderWidgetHostViewBase* updated_view,
                                      bool did_update_state) override {
      text_input_manager->RemoveObserver(this);
      if (destroy_callback_) {
        std::move(destroy_callback_).Run();
      }
    }

   private:
    base::OnceClosure destroy_callback_;
  };

  base::RunLoop run_loop;
  DestroyingObserver observer(base::BindLambdaForTesting([&]() {
                                DeleteContents();
                              }).Then(run_loop.QuitClosure()));
  manager->AddObserver(&observer);

  main_rfh_impl->DidFocusFrame();
  EXPECT_NE(nullptr, web_contents());
  run_loop.Run();
  EXPECT_EQ(nullptr, web_contents());
}

// Test that a popup widget's ability to become active depends on whether
// its creator frame is focused.
TEST_F(TextInputManagerTest, PopupActiveStateDependsOnCreatorFrameFocus) {
  GURL parent_url("https://a.test/");
  NavigationSimulator::CreateRendererInitiated(parent_url, main_rfh())
      ->Commit();

  auto* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
  GURL child_url("https://b.test/");
  child_rfh =
      NavigationSimulator::NavigateAndCommitFromDocument(child_url, child_rfh);

  auto* main_view = static_cast<RenderWidgetHostViewBase*>(
      main_rfh()->GetRenderWidgetHost()->GetView());
  TextInputManager* manager = main_view->GetTextInputManager();
  EXPECT_TRUE(manager);

  RenderFrameHostImpl* main_rfh_impl =
      static_cast<RenderFrameHostImpl*>(main_rfh());
  RenderFrameHostImpl* child_rfh_impl =
      static_cast<RenderFrameHostImpl*>(child_rfh);

  // 1. Create a popup widget view and associate its creator frame with the main
  // frame (which currently has focus).
  auto popup_widget = RenderWidgetHostFactory::Create(
      /*frame_tree=*/nullptr, main_rfh_impl->GetRenderWidgetHost()->delegate(),
      viz::FrameSinkId(1, 1),
      main_rfh_impl->GetSiteInstance()->group()->GetSafeRef(),
      main_rfh()->GetProcess()->GetNextRoutingID(),
      /*hidden=*/false,
      /*renderer_initiated_creation=*/false);
  auto popup_view =
      std::make_unique<TestRenderWidgetHostView>(popup_widget.get());
  popup_view->SetWidgetType(WidgetType::kPopup);
  EXPECT_EQ(manager, popup_view->GetTextInputManager());
  popup_widget->set_popup_creator_frame_id_for_testing(
      main_rfh()->GetGlobalId());

  // Since the creator frame (main frame) has focus, popup can become active.
  ui::mojom::TextInputState popup_state;
  popup_state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(popup_view.get(), popup_state);

  EXPECT_EQ(popup_view.get(), manager->active_view_for_testing());
  EXPECT_EQ(popup_widget.get(), manager->GetActiveWidget());

  // 2. Now create a popup whose creator frame is the unfocused child frame.
  auto unfocused_popup_widget = RenderWidgetHostFactory::Create(
      /*frame_tree=*/nullptr, child_rfh_impl->GetRenderWidgetHost()->delegate(),
      viz::FrameSinkId(2, 2),
      child_rfh_impl->GetSiteInstance()->group()->GetSafeRef(),
      child_rfh->GetProcess()->GetNextRoutingID(),
      /*hidden=*/false,
      /*renderer_initiated_creation=*/false);
  auto unfocused_popup_view =
      std::make_unique<TestRenderWidgetHostView>(unfocused_popup_widget.get());
  unfocused_popup_view->SetWidgetType(WidgetType::kPopup);
  EXPECT_EQ(manager, unfocused_popup_view->GetTextInputManager());
  unfocused_popup_widget->set_popup_creator_frame_id_for_testing(
      child_rfh->GetGlobalId());

  // Attempt to activate text input from popup of unfocused frame.
  manager->UpdateTextInputState(unfocused_popup_view.get(), popup_state);

  // Active view and widget must remain the focused popup, not the unfocused
  // popup.
  EXPECT_EQ(popup_view.get(), manager->active_view_for_testing());
  EXPECT_EQ(popup_widget.get(), manager->GetActiveWidget());

  // 3. Also verify a popup with no creator frame cannot become active.
  auto orphan_popup_widget = RenderWidgetHostFactory::Create(
      /*frame_tree=*/nullptr, main_rfh_impl->GetRenderWidgetHost()->delegate(),
      viz::FrameSinkId(3, 3),
      main_rfh_impl->GetSiteInstance()->group()->GetSafeRef(),
      main_rfh()->GetProcess()->GetNextRoutingID(),
      /*hidden=*/false,
      /*renderer_initiated_creation=*/false);
  auto orphan_popup_view =
      std::make_unique<TestRenderWidgetHostView>(orphan_popup_widget.get());
  orphan_popup_view->SetWidgetType(WidgetType::kPopup);
  EXPECT_EQ(manager, orphan_popup_view->GetTextInputManager());

  manager->UpdateTextInputState(orphan_popup_view.get(), popup_state);
  EXPECT_EQ(popup_view.get(), manager->active_view_for_testing());
  EXPECT_EQ(popup_widget.get(), manager->GetActiveWidget());
}

// Test that a root (non-popup, non-child-frame) widget that is not the primary
// main frame's widget, such as the main-frame widget of a page in the
// back-forward cache or a prerendered page, is never considered focused and
// cannot take over the active view. See crbug.com/574410501.
TEST_F(TextInputManagerTest, NonPrimaryRootWidgetCannotBecomeActive) {
  NavigationSimulator::CreateRendererInitiated(GURL("https://a.test/"),
                                               main_rfh())
      ->Commit();
  auto* main_rfh_impl = static_cast<RenderFrameHostImpl*>(main_rfh());
  auto* main_view = static_cast<RenderWidgetHostViewBase*>(
      main_rfh()->GetRenderWidgetHost()->GetView());
  TextInputManager* manager = main_view->GetTextInputManager();
  ASSERT_TRUE(manager);

  ui::mojom::TextInputState password_state;
  password_state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  manager->UpdateTextInputState(main_view, password_state);
  ASSERT_EQ(main_view, manager->active_view_for_testing());

  // A root widget sharing the WebContents delegate that is not the primary
  // main frame's widget.
  auto other_widget = RenderWidgetHostFactory::Create(
      /*frame_tree=*/nullptr, main_rfh_impl->GetRenderWidgetHost()->delegate(),
      viz::FrameSinkId(7, 7),
      main_rfh_impl->GetSiteInstance()->group()->GetSafeRef(),
      main_rfh()->GetProcess()->GetNextRoutingID(),
      /*hidden=*/true,
      /*renderer_initiated_creation=*/false);
  auto other_view =
      std::make_unique<TestRenderWidgetHostView>(other_widget.get());
  ASSERT_EQ(WidgetType::kFrame, other_view->GetWidgetType());
  ASSERT_EQ(manager, other_view->GetTextInputManager());

  EXPECT_TRUE(manager->IsViewFocused(main_view));
  EXPECT_FALSE(manager->IsViewFocused(other_view.get()));

  ui::mojom::TextInputState text_state;
  text_state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(other_view.get(), text_state);
  EXPECT_EQ(main_view, manager->active_view_for_testing());
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_PASSWORD,
            manager->GetTextInputTypeForViewForTesting(main_view));

  // A focus resync must not promote the non-primary view either.
  manager->SyncActiveViewWithFocus(other_view.get());
  EXPECT_EQ(main_view, manager->active_view_for_testing());
}

class SelectionBoundsCountingObserver : public TextInputManager::Observer {
 public:
  void OnSelectionBoundsChanged(
      TextInputManager* text_input_manager,
      RenderWidgetHostViewBase* updated_view) override {
    ++selection_bounds_changed_count_;
    last_updated_view_ = updated_view;
  }

  int selection_bounds_changed_count_ = 0;
  raw_ptr<RenderWidgetHostViewBase> last_updated_view_ = nullptr;
};

// Test that GetSelectionRegion() returns a SelectionRegion constructed from the
// active view's EditContext selection bounds when non-empty, notifies
// OnSelectionBoundsChanged when they change, and preserves the underlying DOM
// selection region when EditContext bounds are empty or cleared.
TEST_F(TextInputManagerTest, SelectionRegionUsesEditContextSelectionBounds) {
  RenderWidgetHostViewBase* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());
  ASSERT_TRUE(view);
  view->SetBounds(gfx::Rect(0, 0, 800, 600));

  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  SelectionBoundsCountingObserver observer;
  manager->AddObserver(&observer);

  // Set initial DOM selection bounds.
  const gfx::Rect dom_caret(10, 20, 0, 18);
  manager->SelectionBoundsChanged(view, dom_caret, base::i18n::LEFT_TO_RIGHT,
                                  dom_caret, base::i18n::LEFT_TO_RIGHT,
                                  dom_caret, /*is_anchor_first=*/true);
  EXPECT_EQ(observer.selection_bounds_changed_count_, 1);

  // Activate the view with an empty EditContext selection rect (as when
  // updateSelectionBounds() has not yet been called). GetSelectionRegion()
  // should continue to return the DOM selection.
  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  state.edit_context_selection_bounds = gfx::Rect();
  manager->UpdateTextInputState(view, state);

  const TextInputManager::SelectionRegion* region =
      manager->GetSelectionRegion(view);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->bounding_box, dom_caret);
  const int count_before_edit_context =
      observer.selection_bounds_changed_count_;

  // Providing non-empty EditContext selection bounds updates
  // GetSelectionRegion() and notifies OnSelectionBoundsChanged.
  const gfx::Rect edit_context_bounds(300, 200, 2, 19);
  state.edit_context_selection_bounds = edit_context_bounds;
  manager->UpdateTextInputState(view, state);
  EXPECT_EQ(observer.selection_bounds_changed_count_,
            count_before_edit_context + 1);
  EXPECT_EQ(observer.last_updated_view_, view);

  region = manager->GetSelectionRegion(view);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->anchor.edge_start(), gfx::PointF(300, 200));
  EXPECT_EQ(region->anchor.edge_end(), gfx::PointF(300, 219));
  EXPECT_EQ(region->anchor.type(), gfx::SelectionBound::CENTER);
  EXPECT_EQ(region->focus.edge_start(), gfx::PointF(302, 200));
  EXPECT_EQ(region->focus.edge_end(), gfx::PointF(302, 219));
  EXPECT_EQ(region->focus.type(), gfx::SelectionBound::CENTER);
  EXPECT_EQ(region->bounding_box, edit_context_bounds);
  EXPECT_EQ(region->caret_rect, edit_context_bounds);
  EXPECT_EQ(region->first_selection_rect, edit_context_bounds);

  // A subsequent DOM SelectionBoundsChanged updates the underlying DOM
  // selection without overwriting the active EditContext SelectionRegion.
  const gfx::Rect new_dom_caret(15, 25, 0, 18);
  manager->SelectionBoundsChanged(
      view, new_dom_caret, base::i18n::LEFT_TO_RIGHT, new_dom_caret,
      base::i18n::LEFT_TO_RIGHT, new_dom_caret, /*is_anchor_first=*/true);
  region = manager->GetSelectionRegion(view);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->bounding_box, edit_context_bounds);

  // Clearing EditContext selection bounds falls back to the latest DOM
  // selection and notifies OnSelectionBoundsChanged.
  const int count_before_clear = observer.selection_bounds_changed_count_;
  state.edit_context_selection_bounds.reset();
  manager->UpdateTextInputState(view, state);
  EXPECT_EQ(observer.selection_bounds_changed_count_, count_before_clear + 1);
  region = manager->GetSelectionRegion(view);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->bounding_box, new_dom_caret);

  manager->RemoveObserver(&observer);
}

// Test that EditContext selection bounds in both GetSelectionRegion() and
// GetTextSelectionBounds() are clamped to edit_context_control_bounds when
// non-empty (e.g., when a caret in a scrollable EditContext container scrolls
// behind a fixed top toolbar or below the editor surface), and fall back to
// clamping against the viewport rect when edit_context_control_bounds is empty.
TEST_F(TextInputManagerTest, EditContextSelectionBoundsClampedToControlBounds) {
  RenderWidgetHostViewBase* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());
  ASSERT_TRUE(view);
  view->SetBounds(gfx::Rect(0, 0, 800, 600));
  view->Focus();

  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  SelectionBoundsCountingObserver observer;
  manager->AddObserver(&observer);

  // Visible editor container sits below a 145px top toolbar: y in [145, 550].
  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  state.edit_context_control_bounds = gfx::Rect(0, 145, 800, 405);

  // 1. Caret scrolled above the editor container into the top toolbar (y=100).
  state.edit_context_selection_bounds = gfx::Rect(300, 100, 2, 19);
  manager->UpdateTextInputState(view, state);

  const gfx::Rect expected_top_clamped(300, 145, 2, 19);
  EXPECT_EQ(manager->GetTextSelectionBounds(), expected_top_clamped);
  const TextInputManager::SelectionRegion* region =
      manager->GetSelectionRegion(view);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->bounding_box, expected_top_clamped);
  EXPECT_EQ(region->caret_rect, expected_top_clamped);
  EXPECT_EQ(region->focus.edge_start(), gfx::PointF(302, 145));
  EXPECT_EQ(region->focus.edge_end(), gfx::PointF(302, 164));

  // 2. Caret scrolled below the bottom of the editor container (y=560 > 550).
  const int count_before_bottom = observer.selection_bounds_changed_count_;
  state.edit_context_selection_bounds = gfx::Rect(300, 560, 2, 19);
  manager->UpdateTextInputState(view, state);
  EXPECT_EQ(observer.selection_bounds_changed_count_, count_before_bottom + 1);

  const gfx::Rect expected_bottom_clamped(300, 531, 2, 19);
  EXPECT_EQ(manager->GetTextSelectionBounds(), expected_bottom_clamped);
  region = manager->GetSelectionRegion(view);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->bounding_box, expected_bottom_clamped);

  // 3. When edit_context_control_bounds is empty, selection bounds fall back
  // to clamping against the full viewport (0, 0, 800, 600).
  state.edit_context_control_bounds = gfx::Rect();
  state.edit_context_selection_bounds = gfx::Rect(300, 100, 2, 19);
  manager->UpdateTextInputState(view, state);

  const gfx::Rect expected_unclamped_in_toolbar(300, 100, 2, 19);
  EXPECT_EQ(manager->GetTextSelectionBounds(), expected_unclamped_in_toolbar);
  region = manager->GetSelectionRegion(view);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->bounding_box, expected_unclamped_in_toolbar);

  manager->RemoveObserver(&observer);
}

// Runs |callback| the first time an observer is told about an update for
// |target_view|, simulating synchronous re-entrancy from inside the
// notification (see content/browser/SECURITY.md).
class ReentrantUpdateObserver : public TextInputManager::Observer {
 public:
  ReentrantUpdateObserver(RenderWidgetHostViewBase* target_view,
                          base::OnceClosure callback)
      : target_view_(target_view), callback_(std::move(callback)) {}

  void OnUpdateTextInputStateCalled(TextInputManager* text_input_manager,
                                    RenderWidgetHostViewBase* updated_view,
                                    bool did_update_state) override {
    if (updated_view != target_view_ || !callback_) {
      return;
    }
    text_input_manager->RemoveObserver(this);
    std::move(callback_).Run();
  }

 private:
  raw_ptr<RenderWidgetHostViewBase, DisableDanglingPtrDetection> target_view_;
  base::OnceClosure callback_;
};

class TextInputManagerReentrancyTest : public TextInputManagerTest {
 protected:
  // Commits a cross-site child frame, and makes the main frame the active
  // text input view.
  void SetUpMainAndChild() {
    NavigationSimulator::CreateRendererInitiated(GURL("https://a.test/"),
                                                 main_rfh())
        ->Commit();
    child_rfh_ = static_cast<RenderFrameHostImpl*>(
        NavigationSimulator::NavigateAndCommitFromDocument(
            GURL("https://b.test/"),
            RenderFrameHostTester::For(main_rfh())->AppendChild("child")));
    main_view_ = static_cast<RenderWidgetHostViewBase*>(
        main_rfh()->GetRenderWidgetHost()->GetView());
    child_view_ = static_cast<RenderWidgetHostViewBase*>(
        child_rfh_->GetRenderWidgetHost()->GetView());
    manager_ = main_view_->GetTextInputManager();
    ASSERT_TRUE(manager_);
    ASSERT_EQ(manager_, child_view_->GetTextInputManager());

    ui::mojom::TextInputState state;
    state.type = ui::TEXT_INPUT_TYPE_TEXT;
    manager_->UpdateTextInputState(main_view_, state);
    ASSERT_EQ(main_view_, manager_->active_view_for_testing());

    // Move focus to the child frame, so that its text input update replaces
    // the main frame as the active view.
    child_rfh_->frame_tree_node()->frame_tree().SetFocusedFrame(
        child_rfh_->frame_tree_node(), nullptr);
  }

  void UpdateChildTextInputState() {
    ui::mojom::TextInputState state;
    state.type = ui::TEXT_INPUT_TYPE_TEXT;
    manager_->UpdateTextInputState(child_view_, state);
  }

  raw_ptr<RenderFrameHostImpl, DisableDanglingPtrDetection> child_rfh_ =
      nullptr;
  raw_ptr<RenderWidgetHostViewBase, DisableDanglingPtrDetection> main_view_ =
      nullptr;
  raw_ptr<RenderWidgetHostViewBase, DisableDanglingPtrDetection> child_view_ =
      nullptr;
  raw_ptr<TextInputManager, DisableDanglingPtrDetection> manager_ = nullptr;
};

// Regression test for crbug.com/568937999. When a newly focused view replaces
// the active view, observers are notified that the previously active view lost
// its text input state. An observer may synchronously destroy the WebContents
// and its TextInputManager. UpdateTextInputState() must not touch the
// destroyed TextInputManager after that notification returns.
TEST_F(TextInputManagerReentrancyTest,
       WebContentsDestroyedDuringActiveViewReset) {
  ASSERT_NO_FATAL_FAILURE(SetUpMainAndChild());

  bool contents_deleted = false;
  ReentrantUpdateObserver observer(main_view_,
                                   base::BindLambdaForTesting([&]() {
                                     DeleteContents();
                                     contents_deleted = true;
                                   }));
  manager_->AddObserver(&observer);

  UpdateChildTextInputState();
  EXPECT_TRUE(contents_deleted);
}

// Same as above, but the observer only unregisters the newly focused child
// view without destroying it (e.g. the view moving to another
// TextInputManager). The TextInputManager survives, and the still-alive,
// focused view must not become the active view of a TextInputManager it is no
// longer registered with.
TEST_F(TextInputManagerReentrancyTest, ViewUnregisteredDuringActiveViewReset) {
  ASSERT_NO_FATAL_FAILURE(SetUpMainAndChild());

  bool child_unregistered = false;
  ReentrantUpdateObserver observer(main_view_,
                                   base::BindLambdaForTesting([&]() {
                                     manager_->Unregister(child_view_);
                                     child_unregistered = true;
                                   }));
  manager_->AddObserver(&observer);

  UpdateChildTextInputState();
  EXPECT_TRUE(child_unregistered);
  EXPECT_FALSE(manager_->IsRegistered(child_view_));
  EXPECT_EQ(nullptr, manager_->active_view_for_testing());
}

TEST_F(TextInputManagerTest, IsPasswordLike) {
  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  EXPECT_FALSE(TextInputManager::IsPasswordLike(state));

  state.type = ui::TEXT_INPUT_TYPE_CONTENT_EDITABLE;
  state.flags = ui::TEXT_INPUT_FLAG_SPELLCHECK_ON;
  EXPECT_FALSE(TextInputManager::IsPasswordLike(state));

  // Native password input.
  state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  state.flags = 0;
  EXPECT_TRUE(TextInputManager::IsPasswordLike(state));

  // Revealed password input (type switched back to text).
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  state.flags = ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD;
  EXPECT_TRUE(TextInputManager::IsPasswordLike(state));

  // Heuristic custom password field, including contenteditable.
  state.type = ui::TEXT_INPUT_TYPE_CONTENT_EDITABLE;
  state.flags = ui::TEXT_INPUT_FLAG_HAS_BEEN_CUSTOM_PASSWORD;
  EXPECT_TRUE(TextInputManager::IsPasswordLike(state));
}

// Test that a password field's selection is cached as same-length bullets and
// not exported.
TEST_F(TextInputManagerTest, PasswordSelectionIsMasked) {
  auto* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());
  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  manager->UpdateTextInputState(view, state);
  EXPECT_FALSE(manager->IsViewSelectionMasked(view));
  manager->SelectionChanged(view, u"secret", 0u, gfx::Range(0, 6),
                            /*set_by_script=*/false);

  EXPECT_TRUE(manager->IsViewSelectionMasked(view));
  EXPECT_EQ(manager->GetTextSelection(view)->selected_text(),
            std::u16string(6, u'\u2022'));
  EXPECT_TRUE(view->GetSelectedText().empty());
  EXPECT_EQ(view->GetSelectedTextLength(), 6u);
}

// Test that a selection cached before the password state arrives is masked,
// observers are re-notified, and it stays masked after the field stops being
// a password.
TEST_F(TextInputManagerTest, SelectionBeforePasswordStateIsMasked) {
  auto* view =
      static_cast<RenderWidgetHostViewBase*>(rvh()->GetWidget()->GetView());
  TextInputManager* manager = view->GetTextInputManager();
  ASSERT_TRUE(manager);

  class SelectionObserver : public TextInputManager::Observer {
   public:
    void OnTextSelectionChanged(
        TextInputManager* text_input_manager,
        RenderWidgetHostViewBase* updated_view) override {
      ++call_count;
    }
    int call_count = 0;
  } observer;
  base::ScopedObservation<TextInputManager, TextInputManager::Observer>
      observation(&observer);
  observation.Observe(manager);

  manager->SelectionChanged(view, u"secret", 0u, gfx::Range(0, 6),
                            /*set_by_script=*/false);
  EXPECT_EQ(view->GetSelectedText(), u"secret");

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  manager->UpdateTextInputState(view, state);
  EXPECT_TRUE(view->GetSelectedText().empty());
  EXPECT_EQ(observer.call_count, 2);

  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(view, state);
  EXPECT_TRUE(view->GetSelectedText().empty());
}

// Regression test for crbug.com/513787983: a password selection in a frame
// that is not the active view is still masked.
TEST_F(TextInputManagerTest, OtherActiveViewDoesNotUnmaskSelection) {
  NavigationSimulator::CreateRendererInitiated(GURL("https://a.test/"),
                                               main_rfh())
      ->Commit();
  auto* child_rfh = static_cast<RenderFrameHostImpl*>(
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://b.test/"),
          RenderFrameHostTester::For(main_rfh())->AppendChild("child")));
  auto* main_rfh_impl = static_cast<RenderFrameHostImpl*>(main_rfh());
  auto* main_view = static_cast<RenderWidgetHostViewBase*>(
      main_rfh()->GetRenderWidgetHost()->GetView());
  auto* child_view = static_cast<RenderWidgetHostViewBase*>(
      child_rfh->GetRenderWidgetHost()->GetView());
  TextInputManager* manager = main_view->GetTextInputManager();
  ASSERT_TRUE(manager);

  // Focus a password field in the child, then move focus to a text field in
  // the main frame.
  child_rfh->frame_tree_node()->frame_tree().SetFocusedFrame(
      child_rfh->frame_tree_node(), nullptr);
  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  manager->UpdateTextInputState(child_view, state);
  main_rfh_impl->frame_tree_node()->frame_tree().SetFocusedFrame(
      main_rfh_impl->frame_tree_node(), nullptr);
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  manager->UpdateTextInputState(main_view, state);
  ASSERT_EQ(manager->active_view_for_testing(), main_view);

  class BroadcastObserver : public WebContentsObserver {
   public:
    explicit BroadcastObserver(WebContents* web_contents)
        : WebContentsObserver(web_contents) {}
    void OnTextSelectionChanged(RenderFrameHost* rfh,
                                std::u16string_view selected_text) override {
      last_selected_text = std::u16string(selected_text);
    }
    std::u16string last_selected_text = u"unset";
  } observer(web_contents());

  static_cast<blink::mojom::LocalFrameHost*>(child_rfh)->TextSelectionChanged(
      u"secret", 0u, gfx::Range(0, 6), /*has_selection=*/true,
      /*set_by_script=*/false);
  EXPECT_TRUE(child_view->GetSelectedText().empty());
  EXPECT_TRUE(observer.last_selected_text.empty());
}

}  // namespace content
