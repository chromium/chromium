// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_test_util.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/thread_restrictions.h"
#include "base/types/expected_macros.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/drag_and_release_tool_request.h"
#include "chrome/browser/actor/tools/find_and_highlight_tool_request.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_request.h"
#include "chrome/browser/actor/tools/history_tool_request.h"
#include "chrome/browser/actor/tools/media_control_tool_request.h"
#include "chrome/browser/actor/tools/move_mouse_tool_request.h"
#include "chrome/browser/actor/tools/navigate_tool_request.h"
#include "chrome/browser/actor/tools/page_tool_request.h"
#include "chrome/browser/actor/tools/password_manager/attempt_login/attempt_login_tool_request.h"
#include "chrome/browser/actor/tools/script_tool_request.h"
#include "chrome/browser/actor/tools/scroll_to_tool_request.h"
#include "chrome/browser/actor/tools/scroll_tool_request.h"
#include "chrome/browser/actor/tools/select_tool_request.h"
#include "chrome/browser/actor/tools/site_based_search_tool_request.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/template_url_search_tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/translate_page_tool_request.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/core/filters/bloom_filter.h"
#include "components/optimization_guide/core/hints/hints_manager.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/geometry/point.h"

namespace actor {

using ::content::RenderFrameHost;
using ::content::WebContents;
using ::optimization_guide::DocumentIdentifierUserData;
using ::optimization_guide::proto::Actions;
using ::optimization_guide::proto::ActivateWindowAction;
using ::optimization_guide::proto::ClickAction;
using ClickType = ::optimization_guide::proto::ClickAction::ClickType;
using ClickCount = ::optimization_guide::proto::ClickAction::ClickCount;
using ::optimization_guide::proto::CloseWindowAction;
using ::optimization_guide::proto::Coordinate;
using ::optimization_guide::proto::CreateTabAction;
using ::optimization_guide::proto::CreateWindowAction;
using ::optimization_guide::proto::DragAndReleaseAction;
using ::optimization_guide::proto::HistoryBackAction;
using ::optimization_guide::proto::HistoryForwardAction;
using ::optimization_guide::proto::MoveMouseAction;
using ::optimization_guide::proto::NavigateAction;
using ::optimization_guide::proto::ScrollAction;
using ::optimization_guide::proto::ScrollToAction;
using ::optimization_guide::proto::SelectAction;
using ::optimization_guide::proto::TypeAction;
using ::optimization_guide::proto::WaitAction;
using tabs::TabHandle;
using tabs::TabInterface;

namespace {

TabHandle GetTabHandleForFrame(content::RenderFrameHost& rfh) {
  auto* tab = TabInterface::GetFromContents(
      content::WebContents::FromRenderFrameHost(&rfh));
  CHECK(tab);
  return tab->GetHandle();
}

ActorSurfaceHandle GetActorSurfaceHandleForFrame(
    content::RenderFrameHost& rfh) {
  return ActorSurfaceHandle::From(GetTabHandleForFrame(rfh));
}

// Returns a configuration as a binary-serialized protobuf.
std::string CreateOptimizationGuideConfig(const std::string& blocked_host) {
  constexpr uint32_t kNumHashFunctions = 7;
  constexpr uint32_t kNumBits = 511;
  optimization_guide::BloomFilter blocklist_bloom_filter(kNumHashFunctions,
                                                         kNumBits);
  blocklist_bloom_filter.Add(blocked_host);
  std::string blocklist_bloom_filter_data(
      reinterpret_cast<const char*>(&blocklist_bloom_filter.bytes()[0]),
      blocklist_bloom_filter.bytes().size());

  optimization_guide::proto::Configuration config;
  optimization_guide::proto::OptimizationFilter* blocklist_optimization_filter =
      config.add_optimization_blocklists();
  blocklist_optimization_filter->set_optimization_type(
      optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK);
  blocklist_optimization_filter->mutable_bloom_filter()->set_num_hash_functions(
      kNumHashFunctions);
  blocklist_optimization_filter->mutable_bloom_filter()->set_num_bits(kNumBits);
  blocklist_optimization_filter->mutable_bloom_filter()->set_data(
      blocklist_bloom_filter_data);

  std::string encoded_config;
  config.SerializeToString(&encoded_config);
  return encoded_config;
}

}  // namespace

Actions MakeClick(RenderFrameHost& rfh,
                  int content_node_id,
                  ClickType click_type,
                  ClickCount click_count,
                  std::optional<actor::TaskId> task_id) {
  Actions actions;
  ClickAction* click = actions.add_actions()->mutable_click();
  click->mutable_target()->set_content_node_id(content_node_id);
  click->mutable_target()->mutable_document_identifier()->set_serialized_token(
      *DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken()));
  click->set_click_type(click_type);
  click->set_click_count(click_count);
  click->set_tab_id(GetTabHandleForFrame(rfh).raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeClick(TabHandle tab_handle,
                  const gfx::Point& click_point,
                  ClickType click_type,
                  ClickCount click_count,
                  std::optional<actor::TaskId> task_id) {
  Actions actions;
  ClickAction* click = actions.add_actions()->mutable_click();
  Coordinate* coordinate = click->mutable_target()->mutable_coordinate();
  coordinate->set_x(click_point.x());
  coordinate->set_y(click_point.y());
  click->set_click_type(click_type);
  click->set_click_count(click_count);
  click->set_tab_id(tab_handle.raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeHistoryBack(TabHandle tab_handle,
                        std::optional<actor::TaskId> task_id) {
  Actions actions;
  HistoryBackAction* back = actions.add_actions()->mutable_back();
  back->set_tab_id(tab_handle.raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeHistoryForward(TabHandle tab_handle,
                           std::optional<actor::TaskId> task_id) {
  Actions actions;
  HistoryForwardAction* forward = actions.add_actions()->mutable_forward();
  forward->set_tab_id(tab_handle.raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeMouseMove(RenderFrameHost& rfh,
                      int content_node_id,
                      std::optional<actor::TaskId> task_id) {
  Actions actions;
  MoveMouseAction* move = actions.add_actions()->mutable_move_mouse();
  move->mutable_target()->set_content_node_id(content_node_id);
  move->mutable_target()->mutable_document_identifier()->set_serialized_token(
      *DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken()));
  move->set_tab_id(GetTabHandleForFrame(rfh).raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeMouseMove(TabHandle tab_handle,
                      const gfx::Point& move_point,
                      std::optional<actor::TaskId> task_id) {
  Actions actions;
  MoveMouseAction* move = actions.add_actions()->mutable_move_mouse();
  Coordinate* coordinate = move->mutable_target()->mutable_coordinate();
  coordinate->set_x(move_point.x());
  coordinate->set_y(move_point.y());
  move->set_tab_id(tab_handle.raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeNavigate(tabs::TabHandle tab_handle,
                     std::string_view target_url,
                     std::optional<actor::TaskId> task_id) {
  Actions actions;
  NavigateAction* navigate = actions.add_actions()->mutable_navigate();
  navigate->mutable_url()->assign(target_url);
  navigate->set_tab_id(tab_handle.raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeCreateTab(SessionID window_id,
                      bool foreground,
                      std::optional<actor::TaskId> task_id) {
  Actions actions;
  CreateTabAction* create_tab = actions.add_actions()->mutable_create_tab();
  create_tab->set_foreground(foreground);
  create_tab->set_window_id(window_id.id());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeActivateWindow(SessionID window_id,
                           std::optional<actor::TaskId> task_id) {
  Actions actions;
  ActivateWindowAction* activate_window =
      actions.add_actions()->mutable_activate_window();
  activate_window->set_window_id(window_id.id());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeCreateWindow(std::optional<actor::TaskId> task_id) {
  Actions actions;
  actions.add_actions()->mutable_create_window();
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeCloseWindow(SessionID window_id,
                        std::optional<actor::TaskId> task_id) {
  Actions actions;
  CloseWindowAction* close_window =
      actions.add_actions()->mutable_close_window();
  close_window->set_window_id(window_id.id());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeType(RenderFrameHost& rfh,
                 int content_node_id,
                 std::string_view text,
                 bool follow_by_enter,
                 optimization_guide::proto::TypeAction::TypeMode mode,
                 std::optional<actor::TaskId> task_id) {
  // TODO(crbug.com/417270084): TypeAction currently only supports the
  // DELETE_EXISTING mode.
  CHECK_EQ(mode, optimization_guide::proto::TypeAction::TypeMode::
                     TypeAction_TypeMode_DELETE_EXISTING);

  Actions actions;
  TypeAction* type_action = actions.add_actions()->mutable_type();
  type_action->mutable_target()->set_content_node_id(content_node_id);
  type_action->mutable_target()
      ->mutable_document_identifier()
      ->set_serialized_token(*DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken()));
  type_action->set_text(text);
  type_action->set_mode(mode);
  type_action->set_follow_by_enter(follow_by_enter);
  type_action->set_tab_id(GetTabHandleForFrame(rfh).raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeType(TabHandle tab_handle,
                 const gfx::Point& type_point,
                 std::string_view text,
                 bool follow_by_enter,
                 optimization_guide::proto::TypeAction::TypeMode mode,
                 std::optional<actor::TaskId> task_id) {
  Actions actions;
  TypeAction* type_action = actions.add_actions()->mutable_type();
  Coordinate* coordinate = type_action->mutable_target()->mutable_coordinate();
  coordinate->set_x(type_point.x());
  coordinate->set_y(type_point.y());
  type_action->set_text(text);
  // TODO(crbug.com/409570203): Tests should set a mode.
  // Currently uses DELETE_EXISTING behavior in all cases.
  type_action->set_mode(mode);
  type_action->set_follow_by_enter(follow_by_enter);
  type_action->set_tab_id(tab_handle.raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

ScrollAction* MakeScrollHelper(RenderFrameHost& rfh,
                               Actions& actions,
                               float scroll_offset_x,
                               float scroll_offset_y) {
  CHECK(!scroll_offset_x || !scroll_offset_y)
      << "Scroll action supports only one axis at a time.";

  ScrollAction* scroll = actions.add_actions()->mutable_scroll();
  auto* tab = TabInterface::GetFromContents(
      content::WebContents::FromRenderFrameHost(&rfh));
  scroll->set_tab_id(tab->GetHandle().raw_value());

  if (scroll_offset_x > 0) {
    scroll->set_direction(ScrollAction::RIGHT);
    scroll->set_distance(scroll_offset_x);
  } else if (scroll_offset_x < 0) {
    scroll->set_direction(ScrollAction::LEFT);
    scroll->set_distance(-scroll_offset_x);
  }
  if (scroll_offset_y > 0) {
    scroll->set_direction(ScrollAction::DOWN);
    scroll->set_distance(scroll_offset_y);
  } else if (scroll_offset_y < 0) {
    scroll->set_direction(ScrollAction::UP);
    scroll->set_distance(-scroll_offset_y);
  }

  return scroll;
}

Actions MakeScroll(RenderFrameHost& rfh,
                   std::optional<int> content_node_id,
                   float scroll_offset_x,
                   float scroll_offset_y,
                   std::optional<actor::TaskId> task_id) {
  Actions actions;
  ScrollAction* scroll =
      MakeScrollHelper(rfh, actions, scroll_offset_x, scroll_offset_y);

  if (content_node_id.has_value()) {
    scroll->mutable_target()->set_content_node_id(content_node_id.value());
    scroll->mutable_target()
        ->mutable_document_identifier()
        ->set_serialized_token(
            *DocumentIdentifierUserData::GetDocumentIdentifier(
                rfh.GetGlobalFrameToken()));
  } else {
    CHECK(rfh.IsInPrimaryMainFrame())
        << "Empty target is only used to scroll the main frame";
  }
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeScroll(RenderFrameHost& rfh,
                   const gfx::Point& scroll_point,
                   float scroll_offset_x,
                   float scroll_offset_y,
                   std::optional<actor::TaskId> task_id) {
  Actions actions;
  ScrollAction* scroll =
      MakeScrollHelper(rfh, actions, scroll_offset_x, scroll_offset_y);

  Coordinate* coordinate = scroll->mutable_target()->mutable_coordinate();
  coordinate->set_x(scroll_point.x());
  coordinate->set_y(scroll_point.y());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeScrollTo(RenderFrameHost& rfh,
                     int content_node_id,
                     std::optional<actor::TaskId> task_id) {
  Actions actions;
  ScrollToAction* scroll_to = actions.add_actions()->mutable_scroll_to();
  auto* tab = TabInterface::GetFromContents(
      content::WebContents::FromRenderFrameHost(&rfh));
  scroll_to->set_tab_id(tab->GetHandle().raw_value());
  scroll_to->mutable_target()->set_content_node_id(content_node_id);
  scroll_to->mutable_target()
      ->mutable_document_identifier()
      ->set_serialized_token(*DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken()));
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeSelect(RenderFrameHost& rfh,
                   int content_node_id,
                   std::string_view value,
                   std::optional<actor::TaskId> task_id) {
  Actions actions;
  SelectAction* select_action = actions.add_actions()->mutable_select();
  select_action->mutable_target()->set_content_node_id(content_node_id);
  select_action->mutable_target()
      ->mutable_document_identifier()
      ->set_serialized_token(*DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken()));
  select_action->set_value(value);
  select_action->set_tab_id(GetTabHandleForFrame(rfh).raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeDragAndRelease(tabs::TabHandle tab_handle,
                           const gfx::Point& from_point,
                           const gfx::Point& to_point,
                           std::optional<actor::TaskId> task_id) {
  Actions actions;
  DragAndReleaseAction* drag_and_release =
      actions.add_actions()->mutable_drag_and_release();
  drag_and_release->mutable_from_target()->mutable_coordinate()->set_x(
      from_point.x());
  drag_and_release->mutable_from_target()->mutable_coordinate()->set_y(
      from_point.y());
  drag_and_release->mutable_to_target()->mutable_coordinate()->set_x(
      to_point.x());
  drag_and_release->mutable_to_target()->mutable_coordinate()->set_y(
      to_point.y());
  drag_and_release->set_tab_id(tab_handle.raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeDragAndRelease(content::RenderFrameHost& rfh,
                           int from_node_id,
                           int to_node_id,
                           std::optional<actor::TaskId> task_id) {
  Actions actions;
  DragAndReleaseAction* drag_and_release =
      actions.add_actions()->mutable_drag_and_release();

  drag_and_release->mutable_from_target()->set_content_node_id(from_node_id);
  drag_and_release->mutable_from_target()
      ->mutable_document_identifier()
      ->set_serialized_token(*DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken()));

  drag_and_release->mutable_to_target()->set_content_node_id(to_node_id);
  drag_and_release->mutable_to_target()
      ->mutable_document_identifier()
      ->set_serialized_token(*DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken()));

  drag_and_release->set_tab_id(GetTabHandleForFrame(rfh).raw_value());
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeWait(std::optional<base::TimeDelta> duration,
                 std::optional<TabHandle> observe_tab_handle,
                 std::optional<actor::TaskId> task_id) {
  Actions actions;
  WaitAction* wait = actions.add_actions()->mutable_wait();
  if (observe_tab_handle.has_value()) {
    // `observe_tab_id` holds a surface ID.
    wait->set_observe_tab_id(
        ActorSurfaceHandle::From(*observe_tab_handle).raw_value());
  }
  if (duration.has_value()) {
    wait->set_wait_time_ms(duration->InMilliseconds());
  }
  if (task_id.has_value()) {
    actions.set_task_id(task_id->value());
  }
  return actions;
}

Actions MakeScriptTool(content::RenderFrameHost& rfh,
                       const std::string& name,
                       const std::string& input_arguments,
                       std::optional<actor::TaskId> task_id) {
  Actions action;
  auto* script_tool = action.add_actions()->mutable_script_tool();
  script_tool->mutable_document_identifier()->set_serialized_token(
      *DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken()));
  script_tool->set_tool_name(name);
  script_tool->set_input_arguments(input_arguments);

  script_tool->set_tab_id(GetTabHandleForFrame(rfh).raw_value());
  if (task_id.has_value()) {
    action.set_task_id(task_id->value());
  }
  return action;
}

Actions MakePlayMedia(tabs::TabHandle tab_handle,
                      std::optional<actor::TaskId> task_id) {
  Actions action;
  auto* media_control_action = action.add_actions()->mutable_media_control();
  media_control_action->set_tab_id(tab_handle.raw_value());
  media_control_action->mutable_play();
  if (task_id.has_value()) {
    action.set_task_id(task_id->value());
  }
  return action;
}

Actions MakePauseMedia(tabs::TabHandle tab_handle,
                       std::optional<actor::TaskId> task_id) {
  Actions action;
  auto* media_control_action = action.add_actions()->mutable_media_control();
  media_control_action->set_tab_id(tab_handle.raw_value());
  media_control_action->mutable_pause();
  if (task_id.has_value()) {
    action.set_task_id(task_id->value());
  }
  return action;
}

Actions MakeSeekMedia(tabs::TabHandle tab_handle,
                      base::TimeDelta seek_time,
                      std::optional<actor::TaskId> task_id) {
  Actions action;
  auto* media_control_action = action.add_actions()->mutable_media_control();
  media_control_action->set_tab_id(tab_handle.raw_value());
  media_control_action->mutable_seek()->set_seek_time_milliseconds(
      seek_time.InMilliseconds());
  if (task_id.has_value()) {
    action.set_task_id(task_id->value());
  }
  return action;
}

Actions MakeTranslatePage(tabs::TabHandle tab_handle,
                          std::string target_language,
                          std::optional<actor::TaskId> task_id) {
  Actions action;
  auto* translate_page_action = action.add_actions()->mutable_translate_page();
  translate_page_action->set_tab_id(tab_handle.raw_value());
  if (!target_language.empty()) {
    translate_page_action->set_target_language(target_language);
  }
  if (task_id.has_value()) {
    action.set_task_id(task_id->value());
  }
  return action;
}

PageTarget MakeTarget(content::RenderFrameHost& rfh, int content_node_id) {
  std::string document_identifier =
      *DocumentIdentifierUserData::GetDocumentIdentifier(
          rfh.GetGlobalFrameToken());
  return PageTarget(DomNode{.node_id = content_node_id,
                            .document_identifier = document_identifier});
}

PageTarget MakeTarget(const gfx::Point& point) {
  return PageTarget(point);
}

std::unique_ptr<ToolRequest> MakeClickRequest(content::RenderFrameHost& rfh,
                                              int content_node_id,
                                              mojom::ClickType type,
                                              mojom::ClickCount count) {
  return std::make_unique<ClickToolRequest>(GetActorSurfaceHandleForFrame(rfh),
                                            MakeTarget(rfh, content_node_id),
                                            type, count);
}

std::unique_ptr<ToolRequest> MakeDirectElementActivationClickRequest(
    content::RenderFrameHost& rfh,
    int content_node_id) {
  return std::make_unique<ClickToolRequest>(
      GetActorSurfaceHandleForFrame(rfh), MakeTarget(rfh, content_node_id),
      mojom::ClickType::kLeftOnOccludedTarget, mojom::ClickCount::kSingle);
}

std::unique_ptr<ToolRequest> MakeClickRequest(TabInterface& tab,
                                              const gfx::Point& click_point,
                                              mojom::ClickType type,
                                              mojom::ClickCount count) {
  return std::make_unique<ClickToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), MakeTarget(click_point), type,
      count);
}

std::unique_ptr<ToolRequest> MakeHistoryBackRequest(TabInterface& tab) {
  return std::make_unique<HistoryBackToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()));
}

std::unique_ptr<ToolRequest> MakeHistoryForwardRequest(TabInterface& tab) {
  return std::make_unique<HistoryForwardToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()));
}

std::unique_ptr<ToolRequest> MakeReloadPageRequest(TabInterface& tab,
                                                   bool bypass_cache) {
  return std::make_unique<ReloadPageToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), bypass_cache);
}

std::unique_ptr<ToolRequest> MakeMouseMoveRequest(content::RenderFrameHost& rfh,
                                                  int content_node_id) {
  return std::make_unique<MoveMouseToolRequest>(
      GetActorSurfaceHandleForFrame(rfh), MakeTarget(rfh, content_node_id));
}

std::unique_ptr<ToolRequest> MakeMouseMoveRequest(
    TabInterface& tab,
    const gfx::Point& move_point) {
  return std::make_unique<MoveMouseToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), MakeTarget(move_point));
}
std::unique_ptr<ToolRequest> MakeNavigateRequest(TabInterface& tab,
                                                 std::string_view target_url) {
  return std::make_unique<NavigateToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), GURL(target_url));
}
std::unique_ptr<ToolRequest> MakeSiteBasedSearchRequest(
    TabInterface& tab,
    const GURL& site_url,
    std::string_view query,
    TabDisposition tab_disposition) {
  return std::make_unique<SiteBasedSearchToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), site_url, std::string(query),
      tab_disposition);
}
std::unique_ptr<ToolRequest> MakeTemplateUrlSearchRequest(
    TabInterface& tab,
    std::optional<GURL> site_url,
    std::string_view query,
    TabDisposition tab_disposition) {
  return std::make_unique<TemplateUrlSearchToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), std::move(site_url),
      std::string(query), tab_disposition);
}
std::unique_ptr<ToolRequest> MakeTypeRequest(content::RenderFrameHost& rfh,
                                             int content_node_id,
                                             std::string_view text,
                                             bool follow_by_enter) {
  // TODO(crbug.com/409570203): Tests should set a mode.
  return std::make_unique<TypeToolRequest>(
      GetActorSurfaceHandleForFrame(rfh), MakeTarget(rfh, content_node_id),
      text, follow_by_enter, TypeToolRequest::Mode::kReplace);
}
std::unique_ptr<ToolRequest> MakeTypeRequest(TabInterface& tab,
                                             const gfx::Point& type_point,
                                             std::string_view text,
                                             bool follow_by_enter) {
  return std::make_unique<TypeToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), MakeTarget(type_point), text,
      follow_by_enter, TypeToolRequest::Mode::kReplace);
}
std::unique_ptr<ToolRequest> MakeSelectRequest(
    content::RenderFrameHost& rfh,
    int content_node_id,
    std::string_view value,
    mojom::SelectAction::OptionMatchMode match_mode) {
  return std::make_unique<SelectToolRequest>(GetActorSurfaceHandleForFrame(rfh),
                                             MakeTarget(rfh, content_node_id),
                                             value, match_mode);
}

std::unique_ptr<ToolRequest> MakeScrollRequest(
    content::RenderFrameHost& rfh,
    std::optional<int> content_node_id,
    float scroll_offset_x,
    float scroll_offset_y) {
  CHECK(scroll_offset_x == 0.f || scroll_offset_y == 0.f);

  int node_id =
      content_node_id.has_value() ? *content_node_id : kRootElementDomNodeId;
  float distance = 0.f;
  ScrollToolRequest::Direction direction = ScrollToolRequest::Direction::kDown;

  if (scroll_offset_x > 0) {
    direction = ScrollToolRequest::Direction::kRight;
    distance = scroll_offset_x;
  } else if (scroll_offset_x < 0) {
    direction = ScrollToolRequest::Direction::kLeft;
    distance = -scroll_offset_x;
  }
  if (scroll_offset_y > 0) {
    direction = ScrollToolRequest::Direction::kDown;
    distance = scroll_offset_y;
  } else if (scroll_offset_y < 0) {
    direction = ScrollToolRequest::Direction::kUp;
    distance = -scroll_offset_y;
  }

  return std::make_unique<ScrollToolRequest>(GetActorSurfaceHandleForFrame(rfh),
                                             MakeTarget(rfh, node_id),
                                             direction, distance);
}

std::unique_ptr<ToolRequest> MakeScrollPageRequest(
    content::RenderFrameHost& rfh,
    std::optional<int> content_node_id,
    ScrollPageToolRequest::Granularity granularity,
    ScrollPageToolRequest::Direction direction) {
  return std::make_unique<ScrollPageToolRequest>(
      GetActorSurfaceHandleForFrame(rfh),
      MakeTarget(rfh, content_node_id.value_or(kRootElementDomNodeId)),
      granularity, direction);
}

std::unique_ptr<ToolRequest> MakeScrollToRequest(content::RenderFrameHost& rfh,
                                                 int content_node_id) {
  return std::make_unique<ScrollToToolRequest>(
      GetActorSurfaceHandleForFrame(rfh), MakeTarget(rfh, content_node_id));
}

std::unique_ptr<ToolRequest> MakeDragAndReleaseRequest(
    TabInterface& tab,
    const gfx::Point& from_point,
    const gfx::Point& to_point) {
  return std::make_unique<DragAndReleaseToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), MakeTarget(from_point),
      MakeTarget(to_point));
}
std::unique_ptr<ToolRequest> MakeWaitRequest(TabInterface* observe_tab) {
  // TODO(bokan): Move this the default in WaitToolRequest.
  constexpr base::TimeDelta kWaitTime = base::Seconds(3);
  return std::make_unique<WaitToolRequest>(
      kWaitTime, observe_tab
                     ? ActorSurfaceHandle::From(observe_tab->GetHandle())
                     : ActorSurfaceHandle::Null());
}

std::unique_ptr<ToolRequest> MakeCreateTabRequest(SessionID window_id,
                                                  bool foreground) {
  return std::make_unique<CreateTabToolRequest>(
      window_id.id(),
      foreground ? ::ui::mojom::WindowOpenDisposition::kNewForegroundTab
                 : ::ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
}

std::unique_ptr<ToolRequest> MakeActivateTabRequest(TabHandle tab) {
  return std::make_unique<ActivateTabToolRequest>(
      ActorSurfaceHandle::From(tab));
}

std::unique_ptr<ToolRequest> MakeCloseTabRequest(TabHandle tab) {
  return std::make_unique<CloseTabToolRequest>(ActorSurfaceHandle::From(tab));
}

std::unique_ptr<ToolRequest> MakeAttemptLoginRequest(
    TabInterface& tab,
    std::optional<PageTarget> password_button,
    std::optional<PageTarget> sign_in_with_google_button) {
  return std::make_unique<AttemptLoginToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), password_button,
      sign_in_with_google_button);
}

std::unique_ptr<ToolRequest> MakeAttemptLoginRequestByNodeIds(
    tabs::TabInterface& tab,
    std::optional<int> password_button_id,
    std::optional<int> sign_in_with_google_button_id) {
  content::RenderFrameHost& rfh = *tab.GetContents()->GetPrimaryMainFrame();
  std::optional<PageTarget> password_button;
  if (password_button_id) {
    password_button = MakeTarget(rfh, *password_button_id);
  }
  std::optional<PageTarget> sign_in_with_google_button;
  if (sign_in_with_google_button_id) {
    sign_in_with_google_button =
        MakeTarget(rfh, *sign_in_with_google_button_id);
  }
  return MakeAttemptLoginRequest(tab, password_button,
                                 sign_in_with_google_button);
}

std::unique_ptr<ToolRequest> MakeScriptToolRequest(
    content::RenderFrameHost& rfh,
    const std::string& name,
    const std::string& input_arguments) {
  return std::make_unique<ScriptToolRequest>(
      GetActorSurfaceHandleForFrame(rfh),
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(&rfh)
              ->token(),
      name, input_arguments);
}

std::unique_ptr<ToolRequest> MakePlayMediaRequest(
    tabs::TabInterface& tab,
    content::MediaSession::SuspendType suspend_type) {
  return std::make_unique<PlayMediaToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), suspend_type);
}

std::unique_ptr<ToolRequest> MakePauseMediaRequest(
    tabs::TabInterface& tab,
    content::MediaSession::SuspendType suspend_type) {
  return std::make_unique<PauseMediaToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), suspend_type);
}

std::unique_ptr<ToolRequest> MakeSeekMediaRequest(tabs::TabInterface& tab,
                                                  base::TimeDelta seek_time) {
  return std::make_unique<SeekMediaToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), seek_time);
}

std::unique_ptr<ToolRequest> MakeTranslatePageRequest(tabs::TabInterface& tab) {
  return std::make_unique<TranslatePageToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()));
}

std::unique_ptr<ToolRequest> MakeTranslatePageRequest(
    tabs::TabInterface& tab,
    std::string_view target_language) {
  return std::make_unique<TranslatePageToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), std::string(target_language));
}

std::unique_ptr<ToolRequest> MakeFindAndHighlightRequest(
    tabs::TabInterface& tab,
    const std::string& query) {
  return std::make_unique<FindAndHighlightToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()), query);
}

std::unique_ptr<ToolRequest> MakeGetScreenshotRequest(tabs::TabInterface& tab) {
  return std::make_unique<GetScreenshotToolRequest>(
      ActorSurfaceHandle::From(tab.GetHandle()));
}

std::vector<std::unique_ptr<ToolRequest>> ToRequestList(
    std::unique_ptr<ToolRequest> request) {
  std::vector<std::unique_ptr<ToolRequest>> vec;
  vec.push_back(std::move(request));
  return vec;
}

void ExpectOkResult(const mojom::ActionResult& result) {
  EXPECT_TRUE(IsOk(result))
      << "Expected OK result, got " << ToDebugString(result);
}

void ExpectOkResult(const ToolResult& result) {
  if (!result.Ok()) {
    const ToolError& error = *result.error();
    std::string_view message =
        error.message ? std::string_view(*error.message) : std::string_view();
    ADD_FAILURE() << "Expected OK result, got error " << error.code
                  << (message.empty() ? "" : ": ") << message;
  }
}

void ExpectOkResult(base::test::TestFuture<mojom::ActionResultPtr>& future) {
  const auto& result = *(future.Get());
  ExpectOkResult(result);
}

void ExpectOkResult(ActResultFuture& future) {
  const auto& action_results = future.Get();
  for (const auto& action_result : action_results) {
    ExpectOkResult(*action_result.tool_result.deprecated_action_result());
  }
}

void ExpectErrorResult(const ToolResult& result,
                       mojom::ActionResultCode expected_code) {
  if (result.Ok()) {
    ADD_FAILURE() << "Expected error code " << expected_code
                  << ", got OK result.";
    return;
  }
  EXPECT_EQ(result.error()->code, expected_code);
}

void ExpectErrorResult(ActResultFuture& future,
                       mojom::ActionResultCode expected_code) {
  const auto& action_results = future.Get();
  for (const auto& action_result : action_results) {
    if (!IsOk(*action_result.tool_result.deprecated_action_result())) {
      EXPECT_EQ(action_result.tool_result.deprecated_action_result()->code,
                expected_code);
      return;
    }
  }
  ADD_FAILURE() << "Expected error code " << expected_code
                << " not found in action results.";
}

void ExpectElementDisabledResultWithReason(ActResultFuture& future,
                                           std::string_view reason) {
  const auto& action_results = future.Get();
  ASSERT_EQ(1u, action_results.size());

  // The actor layer uses one result for one requested action.
  const mojom::ActionResultPtr& result =
      action_results[0].tool_result.deprecated_action_result();
  EXPECT_EQ(mojom::ActionResultCode::kElementDisabled, result->code);
  EXPECT_FALSE(result->requires_page_stabilization);

  std::string expected_message =
      "The target element is unavailable because it is ";
  expected_message += reason;
  expected_message += ".";
  EXPECT_EQ(expected_message, result->message);
}

std::optional<DomNode> GetDomNodeOnPage(content::RenderFrameHost& rfh,
                                        std::string_view query_selector) {
  const content::GlobalRenderFrameHostToken frame_token =
      rfh.GetGlobalFrameToken();
  ASSIGN_OR_RETURN(int node_id, content::GetDOMNodeId(rfh, query_selector));
  ASSIGN_OR_RETURN(
      std::string document_identifier,
      DocumentIdentifierUserData::GetDocumentIdentifier(frame_token));
  return DomNode{.node_id = node_id,
                 .document_identifier = std::move(document_identifier)};
}

std::optional<DomNode> GetDomNodeInIframe(content::RenderFrameHost& main_rfh,
                                          content::RenderFrameHost& iframe_rfh,
                                          std::string_view iframe_selector,
                                          std::string_view query_selector) {
  ASSIGN_OR_RETURN(int node_id,
                   iframe_rfh.IsCrossProcessSubframe()
                       ? content::GetDOMNodeId(iframe_rfh, query_selector)
                       : content::GetDOMNodeIdFromLocalSubframe(
                             main_rfh, iframe_selector, query_selector));
  // Unlike `GetDomNodeOnPage()`, use `GetOrCreateForCurrentDocument()` instead
  // of `GetDocumentIdentifier()` because newly navigated iframes may not have
  // `DocumentIdentifierUserData` attached yet.
  std::string document_identifier =
      DocumentIdentifierUserData::GetOrCreateForCurrentDocument(&iframe_rfh)
          ->serialized_token();
  return DomNode{.node_id = node_id,
                 .document_identifier = std::move(document_identifier)};
}

bool SetUpOptimizationGuideComponentBlocklist(const base::FilePath& path,
                                              const std::string& blocked_host) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  return base::WriteFile(path, CreateOptimizationGuideConfig(blocked_host));
}

void SetUpBlocklist(base::CommandLine* command_line,
                    const std::string& blocked_host) {
  command_line->AppendSwitchASCII(
      optimization_guide::kHintsProtoOverrideSwitch,
      base::Base64Encode(CreateOptimizationGuideConfig(blocked_host)));
}

void WaitForPostedTask() {
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
}

ExecutionEngineStateWaiter::ExecutionEngineStateWaiter(
    base::OnceClosure callback,
    ExecutionEngine& execution_engine,
    ExecutionEngine::State target_state)
    : callback_(std::move(callback)),
      execution_engine_(execution_engine.GetActSequenceWeakPtr()),
      target_state_(target_state) {
  execution_engine_->AddObserver(this);
}

ExecutionEngineStateWaiter::~ExecutionEngineStateWaiter() {
  if (execution_engine_) {
    execution_engine_->RemoveObserver(this);
  }
}

void ExecutionEngineStateWaiter::OnStateChanged(
    ExecutionEngine::State old_state,
    ExecutionEngine::State new_state) {
  if (new_state == target_state_) {
    std::move(callback_).Run();
  }
}

ActorTaskStateWaiter::ActorTaskStateWaiter(base::OnceClosure callback,
                                           ActorKeyedService& service,
                                           ActorTask& task,
                                           ActorTask::State target_state)
    : callback_(std::move(callback)),
      task_id_(task.id()),
      target_state_(target_state),
      subscription_(service.AddTaskStateChangedCallback(
          base::BindRepeating(&ActorTaskStateWaiter::StateChanged,
                              base::Unretained(this)))) {}

ActorTaskStateWaiter::~ActorTaskStateWaiter() = default;

void ActorTaskStateWaiter::StateChanged(ActorTask& task) {
  if (!callback_) {
    return;
  }

  if (task_id_ == task.id() && target_state_ == task.GetState()) {
    std::move(callback_).Run();
  }
}

ScopedExecutionEngineFactory::ScopedExecutionEngineFactory(
    ExecutionEngine::FactoryFunction factory) {
  CHECK(ExecutionEngine::GetFactoryFunctionForTesting().is_null());
  ExecutionEngine::GetFactoryFunctionForTesting() = factory;
}

ScopedExecutionEngineFactory::~ScopedExecutionEngineFactory() {
  ExecutionEngine::GetFactoryFunctionForTesting().Reset();
}

MockActorTaskDelegate::MockActorTaskDelegate() {
  ON_CALL(*this, CanAddTabToTask)
      .WillByDefault(::testing::Return(mojom::ActionResultCode::kOk));
  ON_CALL(*this, DidToolValidation)
      .WillByDefault(
          [](TaskId, const ToolRequest&, ToolValidationCallback callback) {
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
          });
  ON_CALL(*this, CanObserveActorSurface).WillByDefault(testing::Return(true));
}
MockActorTaskDelegate::~MockActorTaskDelegate() = default;

MockPolicyChecker::MockPolicyChecker(
    UrlBlockReason reason,
    std::optional<ContentValidationReason> content_reason)
    : reason_(reason), content_reason_(content_reason) {}
MockPolicyChecker::~MockPolicyChecker() = default;

EnterprisePolicyChecker::UrlBlockReason MockPolicyChecker::Evaluate(
    const GURL& url) const {
  return reason_;
}

bool MockPolicyChecker::HasUrlPolicy() const {
  return false;
}

void MockPolicyChecker::ValidateContentSentToRenderer(
    content::RenderFrameHost* frame,
    const std::string& content,
    ContentValidationCallback callback) const {
  if (!content_reason_) {
    // Silently drop the callback without running it.
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), *content_reason_));
}

const EnterprisePolicyChecker* NoEnterprisePolicyChecker() {
  static base::NoDestructor<MockPolicyChecker> checker(
      EnterprisePolicyChecker::UrlBlockReason::kNotBlocked,
      EnterprisePolicyChecker::ContentValidationReason::kAllowed);
  return checker.get();
}

const TaskSourceInfo& TestTaskSourceInfo() {
  static base::NoDestructor<TaskSourceInfo> task_source_info(
      TaskSourceInfo::Client::kTest);
  return *task_source_info.get();
}

void AddTabToTask(tabs::TabInterface& tab, ActorTask& actor_task) {
  base::test::TestFuture<mojom::ActionResultPtr> add_tab_future;
  actor_task.AddActorSurface(ActorSurfaceHandle::From(tab.GetHandle()),
                             /*stop_task_on_detach=*/true,
                             add_tab_future.GetCallback());
  ExpectOkResult(add_tab_future);
}

ScopedMockTabObservationResult::ScopedMockTabObservationResult(
    TabObservationResultOverrideCallback callback) {
  SetTabObservationResultOverrideForTesting(std::move(callback));
}

ScopedMockTabObservationResult::~ScopedMockTabObservationResult() {
  SetTabObservationResultOverrideForTesting(
      TabObservationResultOverrideCallback());
}

TestTabState::TestTabState(content::WebContents* web_contents) {
  if (web_contents) {
    ON_CALL(tab, GetContents).WillByDefault(::testing::Return(web_contents));
    ON_CALL(tab, GetProfile)
        .WillByDefault(::testing::Return(
            Profile::FromBrowserContext(web_contents->GetBrowserContext())));
  }
  ON_CALL(tab, RegisterWillDetach)
      .WillByDefault([this](tabs::TabInterface::WillDetach callback) {
        return will_detach_callback_list_.Add(std::move(callback));
      });
  ON_CALL(tab, GetUnownedUserDataHost())
      .WillByDefault(::testing::ReturnRef(user_data_host));

  if (web_contents) {
    actor_surface_tab_helper = std::make_unique<ActorSurfaceTabHelper>(tab);
  }
}

TestTabState::~TestTabState() {
  will_detach_callback_list_.Notify(&tab,
                                    tabs::TabInterface::DetachReason::kDelete);
}

ActorJournalRecorder::Entry::Entry() = default;

ActorJournalRecorder::Entry::Entry(const Entry&) = default;

ActorJournalRecorder::Entry& ActorJournalRecorder::Entry::operator=(
    const Entry&) = default;

ActorJournalRecorder::Entry::~Entry() = default;

ActorJournalRecorder::ActorJournalRecorder(AggregatedJournal& journal) {
  observation_.Observe(&journal);
}

ActorJournalRecorder::~ActorJournalRecorder() = default;

std::vector<ActorJournalRecorder::Entry> ActorJournalRecorder::GetEntries(
    std::string_view event) const {
  std::vector<Entry> entries;
  for (const Entry& entry : entries_) {
    if (entry.event == event) {
      entries.push_back(entry);
    }
  }
  return entries;
}

void ActorJournalRecorder::WillAddJournalEntry(
    const AggregatedJournal::Entry& entry) {
  Entry& recorded = entries_.emplace_back();
  recorded.type = entry.data->type;
  recorded.event = entry.data->event;
  recorded.task_id = entry.data->task_id;
  recorded.track_uuid = entry.data->track_uuid;
  for (const mojom::JournalDetailsPtr& detail : entry.data->details) {
    recorded.details.emplace(detail->key, detail->value);
  }
}

ScopedUnmanagedForTesting::ScopedUnmanagedForTesting(Profile* profile)
    : platform_override_(
          std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
              policy::ManagementServiceFactory::GetForPlatform(),
              policy::EnterpriseManagementAuthority::NONE)),
      profile_override_(
          std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
              policy::ManagementServiceFactory::GetForProfile(profile),
              policy::EnterpriseManagementAuthority::NONE)) {}

ScopedUnmanagedForTesting::~ScopedUnmanagedForTesting() = default;

FakeActorFlowDelegate::FakeActorFlowDelegate(ActorTaskUiOptions ui_options)
    : ui_options_(ui_options) {}

FakeActorFlowDelegate::~FakeActorFlowDelegate() = default;

ActorTaskUiOptions FakeActorFlowDelegate::GetUiOptions() const {
  return ui_options_;
}

base::WeakPtr<ActorFlowDelegate> FakeActorFlowDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace actor
