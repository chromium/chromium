// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_drag_handler.h"

#include <algorithm>
#include <memory>
#include <optional>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/types/to_address.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/split_tab_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_link_drop_handler.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_layout_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/dragging/drag_session_data.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/class_property.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/events/event.h"
#include "ui/events/event_target.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_utils.h"

DEFINE_UI_CLASS_PROPERTY_TYPE(gfx::Vector2d*)

namespace {

// Stores the offset of the view's initial position to the target position
// it should be, relative to the source dragged view's origin.
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(gfx::Vector2d, kOffsetAtTabDragStart)

ui::mojom::DragEventSource EventSourceFromEvent(const ui::LocatedEvent& event) {
  return event.IsGestureEvent() ? ui::mojom::DragEventSource::kTouch
                                : ui::mojom::DragEventSource::kMouse;
}

const TabGroup& TabGroupDataFromNode(const TabCollectionNode& node) {
  CHECK_EQ(node.type(), TabCollectionNode::Type::GROUP);
  const auto* collection =
      static_cast<const tabs::TabGroupTabCollection*>(node.GetTabCollection());
  const auto* group_data = collection->GetTabGroup();
  CHECK(group_data);
  return *group_data;
}

// Determines the target model range from the container.
gfx::Range GetContainerRange(const TabCollectionNode& container_node,
                             const TabStripModel& tab_strip_model) {
  switch (container_node.type()) {
    case TabCollectionNode::Type::GROUP:
      return TabGroupDataFromNode(container_node).ListTabs();
    case TabCollectionNode::Type::PINNED:
      return gfx::Range(0, tab_strip_model.IndexOfFirstNonPinnedTab());
    case TabCollectionNode::Type::UNPINNED:
      return gfx::Range(tab_strip_model.IndexOfFirstNonPinnedTab(),
                        tab_strip_model.count());
    default:
      NOTREACHED();
  }
}

// Determines the target group ID from the container.
std::optional<tab_groups::TabGroupId> GetContainerGroupId(
    const TabCollectionNode& container_node,
    const TabStripModel& tab_strip_model) {
  if (container_node.type() == TabCollectionNode::Type::GROUP) {
    const auto& group = TabGroupDataFromNode(container_node);
    return group.id();
  }
  return std::nullopt;
}

// Returns the index for insertion before the given collection node.
int GetInsertionIndexForNode(const TabCollectionNode& node,
                             const TabStripModel& tab_strip_model) {
  if (node.type() == TabCollectionNode::Type::TAB) {
    return tab_strip_model.GetIndexOfTab(node.GetTabInterface());
  } else if (node.type() == TabCollectionNode::Type::GROUP) {
    const auto* group_collection =
        static_cast<const tabs::TabGroupTabCollection*>(
            node.GetTabCollection());
    const auto* group_data = group_collection->GetTabGroup();
    gfx::Range range = group_data->ListTabs();
    return range.start();
  } else if (node.type() == TabCollectionNode::Type::SPLIT) {
    const auto* split_collection =
        static_cast<const tabs::SplitTabCollection*>(node.GetTabCollection());
    const auto* split_data = split_collection->data();
    gfx::Range range = split_data->GetIndexRange();
    return range.start();
  }
  NOTREACHED() << "Unsupported Tab Collection Node";
}

}  // namespace

TabDragHandler::TabDragHandler(
    TabStripModel& tab_strip_model,
    RootTabCollectionNode& root_node,
    TabStripRegionView& tab_strip_region_view,
    base::RepeatingCallback<gfx::Rect()> get_draggable_bounds_callback)
    : tab_strip_model_(tab_strip_model),
      root_node_(root_node),
      tab_strip_region_view_(tab_strip_region_view),
      get_draggable_bounds_callback_(std::move(get_draggable_bounds_callback)),
      link_drop_handler_(
          std::make_unique<TabLinkDropHandler>(tab_strip_model)) {
  SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
}

TabDragHandler::~TabDragHandler() = default;

bool TabDragHandler::DoesIntersectRect(const views::View* target,
                                       const gfx::Rect& rect) const {
  return false;
}

void TabDragHandler::InitializeDrag(
    TabCollectionNode& node,
    const ui::ListSelectionModel& original_selection_model,
    const ui::LocatedEvent& event) {
  ResetDragState();
  // Do not start a drag while a focus-mode transition is animating (mirroring
  // `TabStrip::MaybeStartDrag()`), because an exiting ephemeral group stays
  // locked against moves and detaches until the transition ends.
  if (root_node_->GetController()->GetFocusTransition().has_value()) {
    return;
  }
  drag_controller_ = std::make_unique<TabDragController>();

  DragInitData drag_init_data;
  switch (node.type()) {
    case TabCollectionNode::Type::TAB:
      drag_init_data = GetDragInitDataForTabDrag(node);
      break;
    case TabCollectionNode::Type::GROUP:
      drag_init_data = GetDragInitDataForGroupHeaderDrag(node);
      break;
    default:
      NOTREACHED();
  }

  CHECK(drag_init_data.source_dragged_view);

  // The event source is not guaranteed to be the same as the source dragged
  // view (e.g. the tab group header view handles the event, while the tab
  // group view is considered the drag source).
  // Calculate the offset accordingly.
  std::unique_ptr<ui::Event> cloned_event = event.Clone();
  ui::LocatedEvent* located_event = cloned_event->AsLocatedEvent();
  if (event.target()) {
    event.target()->ConvertEventToTarget(drag_init_data.source_dragged_view,
                                         located_event);
  }
  const gfx::Point offset_from_source = located_event->location();

  if (drag_controller_->Init(this, drag_init_data.source_dragged_view,
                             drag_init_data.dragged_views, offset_from_source,
                             original_selection_model,
                             EventSourceFromEvent(event)) ==
      TabDragController::Liveness::kDeleted) {
    ResetDragState();
  }
}

TabDragHandler::DragInitData::DragInitData() = default;
TabDragHandler::DragInitData::~DragInitData() = default;
TabDragHandler::DragInitData::DragInitData(
    const TabDragHandler::DragInitData&) = default;
TabDragHandler::DragInitData& TabDragHandler::DragInitData::operator=(
    const TabDragHandler::DragInitData&) = default;

TabDragHandler::DragInitData TabDragHandler::GetDragInitDataForTabDrag(
    TabCollectionNode& source_node) {
  const auto& selected_tabs_indices =
      tab_strip_model_->selection_model().GetListSelectionModel();
  std::vector<tabs::TabInterface*> selected_tabs;
  for (int index : selected_tabs_indices.selected_indices()) {
    selected_tabs.push_back(tab_strip_model_->GetTabAtIndex(index));
  }
  DragInitData drag_init_data;
  drag_init_data.dragged_views.reserve(selected_tabs.size());

  const tabs::TabInterface* source_tab = source_node.GetTabInterface();

  std::map<tab_groups::TabGroupId, views::View*> dragged_groups;
  if (!source_tab->IsPinned()) {
    // A view must be added for each dragged group, in addition to the
    // tabs themselves. These must be inserted into `dragged_views` in the
    // order they appear within the tab strip.
    dragged_groups = GetFullySelectedGroups(selected_tabs);
  }

  for (tabs::TabInterface* tab : selected_tabs) {
    // Filter out selections that don't match the pinned state of the latest
    // selected tab.
    if (source_tab->IsPinned() != tab->IsPinned()) {
      continue;
    }

    if (auto group_id = tab->GetGroup()) {
      // If the tab belongs to a group that is fully selected, then add the
      // group's view first.
      if (auto it = dragged_groups.find(*group_id);
          it != dragged_groups.end()) {
        drag_init_data.dragged_views.push_back(it->second);
        dragged_groups.erase(it);
      }
    }

    size_t index = tab_strip_model_->GetIndexOfTab(tab);
    drag_init_data.list_selection_model.AddIndexToSelection(index);
    TabCollectionNode* selected_node =
        root_node_->GetNodeForHandle(tab->GetHandle());
    CHECK(selected_node);
    views::View* tab_view = selected_node->view();
    CHECK(tab_view);
    drag_init_data.dragged_views.push_back(tab_view);
    if (selected_node == &source_node) {
      drag_init_data.source_dragged_view = tab_view;
      drag_init_data.list_selection_model.set_active(index);
    }
  }
  drag_init_data.dragged_views.shrink_to_fit();
  return drag_init_data;
}

TabDragHandler::DragInitData TabDragHandler::GetDragInitDataForGroupHeaderDrag(
    TabCollectionNode& source_node) {
  DragInitData drag_init_data;
  auto* group_view = views::AsViewClass<TabGroupView>(source_node.view());
  CHECK(group_view);
  drag_init_data.source_dragged_view = group_view->group_header();
  CHECK(drag_init_data.source_dragged_view);
  drag_init_data.dragged_views.push_back(drag_init_data.source_dragged_view);
  for (const auto& child : source_node.children()) {
    if (child->type() == TabCollectionNode::Type::SPLIT) {
      for (const auto& split_child : child->children()) {
        drag_init_data.dragged_views.push_back(split_child->view());
      }
    } else {
      drag_init_data.dragged_views.push_back(child->view());
    }
  }
  return drag_init_data;
}

std::map<tab_groups::TabGroupId, views::View*>
TabDragHandler::GetFullySelectedGroups(
    const std::vector<tabs::TabInterface*>& selected_tabs) {
  std::map<tab_groups::TabGroupId, int> dragged_group_tab_counts;
  for (tabs::TabInterface* tab : selected_tabs) {
    if (auto group_id = tab->GetGroup()) {
      dragged_group_tab_counts[*group_id]++;
    }
  }

  std::map<tab_groups::TabGroupId, views::View*> selected_groups;
  for (const auto& [group_id, dragged_tab_count] : dragged_group_tab_counts) {
    const auto* group = tab_strip_model_->group_model()->GetTabGroup(group_id);
    CHECK(group);
    // Ephemeral groups only wrap focused ungrouped tabs and are removed on
    // detach, so selecting all of their tabs should drag the tabs rather than
    // the temporary group header.
    if (tab_strip_model_->IsEphemeralTabGroup(group_id)) {
      continue;
    }
    if (group->tab_count() == dragged_tab_count) {
      auto* selected_node = GetNodeForTabGroup(group_id);
      CHECK(selected_node);
      auto* group_view =
          views::AsViewClass<TabGroupView>(selected_node->view());
      CHECK(group_view);
      selected_groups.insert({group_id, group_view->group_header()});
    }
  }
  return selected_groups;
}

bool TabDragHandler::ContinueDrag(views::View& event_source_view,
                                  const ui::LocatedEvent& event) {
  if (!drag_controller_) {
    return false;
  }
  gfx::Point screen_location(event.location());
  ConvertPointToScreen(&event_source_view, &screen_location);

  // Dragging may start a blocking loop, which may allow this to be destroyed.
  auto ref = weak_factory_.GetWeakPtr();
  auto liveness = drag_controller_->Drag(screen_location, event.time_stamp());
  if (!ref) {
    return false;
  }
  if (liveness == TabDragController::Liveness::kDeleted) {
    ResetDragState();
    return false;
  }
  return true;
}

void TabDragHandler::EndDrag(EndDragReason reason) {
  // Note: we avoid ending the SystemDnD if the `EndDragReason` is "capture
  // lost" because some window managers on Wayland don't send exit events to tab
  // strips, which would cause this to incorrectly end the SystemDnD while the
  // drag is attaching to a new tab strip. See http://crbug.com/505023370 for an
  // example of this.
  if (TabDragController::IsSystemDnDSessionRunning() &&
      reason != EndDragReason::kCaptureLost) {
    TabDragController::OnSystemDnDEnded();
    return;
  }

  // Let TabDragController decide whether this reason should actually end the
  // drag (e.g. capture loss while dragging a detached window) and destroy
  // itself when appropriate.
  if (drag_controller_) {
    drag_controller_->EndDrag(reason);
  }
}

void TabDragHandler::HandleDraggedTabsIntoNode(const TabCollectionNode& node) {
  CHECK(drag_controller_);
  const auto& drag_session_data = drag_controller_->GetSessionData();

  const TabDragData* source_drag_data =
      drag_session_data.source_view_drag_data();
  const content::WebContents* source_contents = source_drag_data->contents;
  if (!source_contents) {
    return;
  }

  int target_index;
  std::optional<tab_groups::TabGroupId> target_group_id;
  if (node.type() == TabCollectionNode::Type::GROUP) {
    // If dragging into a group, then either put the dragged tabs into the
    // start/end if the source dragged tab is before/after the group, or move
    // all dragged tabs to the source dragged tab's position if it's already
    // in the group.
    const auto& group = TabGroupDataFromNode(node);
    target_group_id = group.id();
    int source_tab_index =
        tab_strip_model_->GetIndexOfWebContents(source_contents);
    auto group_indexes = group.ListTabs();
    if (source_tab_index < static_cast<int>(group_indexes.start())) {
      target_index = group_indexes.start();
    } else if (source_tab_index > static_cast<int>(group_indexes.end())) {
      target_index = group_indexes.end();
    } else {
      target_index = source_tab_index;
    }
  } else if (auto source_tab_group_id =
                 tabs::TabInterface::GetFromContents(source_contents)
                     ->GetGroup()) {
    // If the source dragged tab is in a group, and we're not entering a
    // group, then move the dragged tabs to be after the group.
    const auto* group =
        tab_strip_model_->group_model()->GetTabGroup(*source_tab_group_id);
    target_index = group->ListTabs().end();
  } else {
    target_index = tab_strip_model_->GetIndexOfWebContents(source_contents);
  }

  int num_dragged_tabs_before_target = 0;
  for (const TabDragData& tab_drag_data : drag_session_data.tab_drag_data_) {
    const content::WebContents* contents = tab_drag_data.contents;
    if (contents &&
        tab_strip_model_->GetIndexOfWebContents(contents) < target_index) {
      ++num_dragged_tabs_before_target;
    }
  }
  target_index = target_index - num_dragged_tabs_before_target;
  target_index = std::clamp(target_index, 0, tab_strip_model_->count() - 1);

  tab_strip_model_->MoveSelectedTabsTo(target_index, target_group_id);
}

TabDragContext* TabDragHandler::GetDragContext() {
  return this;
}

bool TabDragHandler::IsDragging() const {
  // We check if the drag controller is attached to this context instead of
  // `started_drag()` because `started_drag()` only becomes true after the
  // initial selection reset that occurs when a drag truly begins. If we
  // relied on `started_drag()`, the tab strip might incorrectly
  // expand a collapsed group during that initial selection change.
  return drag_controller_ && drag_controller_->attached_context() == this &&
         drag_controller_->active();
}

bool TabDragHandler::IsViewDragging(const views::View& view) const {
  if (!IsDragging()) {
    return false;
  }
  for (const TabDragData& tab_data :
       drag_controller_->GetSessionData().tab_drag_data_) {
    if (tab_data.attached_view &&
        &view == GetDraggedViewForAttachedView(tab_data.attached_view)) {
      return true;
    }
  }
  return false;
}

bool TabDragHandler::IsDraggingPinnedTabs() const {
  if (!drag_controller_) {
    return false;
  }
  const auto& drag_data = drag_controller_->GetSessionData().tab_drag_data_;
  return std::any_of(drag_data.cbegin(), drag_data.cend(),
                     [](const auto& tab_data) { return tab_data.pinned; });
}

bool TabDragHandler::IsDraggingGroups() const {
  if (!drag_controller_) {
    return false;
  }
  return !drag_controller_->GetSessionData().dragging_groups.empty();
}

std::optional<tab_groups::TabGroupId> TabDragHandler::GetDraggingGroupHeaderId()
    const {
  return drag_controller_ ? drag_controller_->GetSessionData().group_header_id()
                          : std::nullopt;
}

views::View* TabDragHandler::GetDraggedViewForAttachedView(
    views::View* view) const {
  CHECK(drag_controller_);
  if (auto* tab_view = views::AsViewClass<TabView>(view)) {
    const tabs::TabInterface* tab = tab_view->GetTabInterface();
    CHECK(tab);

    if (auto group_id = tab->GetGroup();
        group_id && drag_controller_->GetSessionData().dragging_groups.contains(
                        *group_id)) {
      // If the tab belongs to a group that is being dragged, return the group's
      // view instead.
      const TabCollectionNode* group_node = GetNodeForTabGroup(*group_id);
      CHECK(group_node);
      return group_node->view();
    }

    if (tab->IsSplit()) {
      // If the dragged tab view is in a split, return the split's tab view
      // instead.
      views::View* split_view = tab_view->parent();
      CHECK(views::IsViewClass<SplitTabView>(split_view));
      return split_view;
    }

    return tab_view;
  }

  CHECK(views::IsViewClass<TabGroupHeaderView>(view));
  views::View* group_view = view->parent();
  CHECK(views::IsViewClass<TabGroupView>(group_view));
  return group_view;
}

std::vector<views::View*> TabDragHandler::GetDraggedViews(
    const std::vector<views::View*>& attached_views) const {
  std::vector<views::View*> dragged_views;
  for (views::View* view : attached_views) {
    views::View* dragged_view = GetDraggedViewForAttachedView(view);
    CHECK(dragged_view);
    if (!std::ranges::contains(dragged_views, dragged_view)) {
      dragged_views.push_back(dragged_view);
    }
  }
  return dragged_views;
}

std::optional<gfx::Vector2d> TabDragHandler::GetOffsetFromSourceAtDragStart(
    View* view) const {
  gfx::Vector2d* offset = view->GetProperty(kOffsetAtTabDragStart);
  return offset ? std::make_optional(*offset) : std::nullopt;
}

std::optional<BrowserRootView::DropIndex>
TabDragHandler::GetLinkDropIndexForNode(
    const TabCollectionNode& node,
    std::optional<DragPositionHint> position_hint) const {
  return link_drop_handler_->GetDropIndexForNode(node, position_hint);
}

void TabDragHandler::OnTabWillBeAdded() {
  if (drag_controller_) {
    drag_controller_->EndDrag(EndDragReason::kModelAddedTab);
  }
}

void TabDragHandler::OnTabWillBeRemoved(content::WebContents* contents) {
  if (drag_controller_) {
    drag_controller_->OnTabWillBeRemoved(contents);
  }
}

bool TabDragHandler::CanAcceptEvent(const ui::Event& event) {
  // The drag context has to be able to process mouse events during the drag.
  // By default, this is predicated on visibility, but the handler should not
  // be visible. Instead, defer the check to the parent.
  return parent()->CanAcceptEvent(event);
}

void TabDragHandler::OnGestureEvent(ui::GestureEvent* event) {
  if (!drag_controller_) {
    return;
  }

  switch (event->type()) {
    case ui::EventType::kGestureScrollEnd:
    case ui::EventType::kScrollFlingStart:
    case ui::EventType::kGestureEnd:
      EndDrag(EndDragReason::kComplete);
      break;

    case ui::EventType::kGestureLongTap: {
      const auto& session_data = drag_controller_->GetSessionData();
      TabCollectionNode* source_node = nullptr;
      if (session_data.group_header_drag_data_) {
        source_node =
            GetNodeForTabGroup(session_data.group_header_drag_data_->group);
      } else {
        source_node =
            GetNodeForContents(session_data.source_dragged_contents());
      }

      if (source_node && source_node->view()) {
        views::View* source_view = source_node->view();
        ui::GestureEvent converted_event(*event, static_cast<View*>(this),
                                         source_view);

        // OnGestureEvent could start a blocking loop, so this may be destroyed.
        auto ref = weak_factory_.GetWeakPtr();
        source_view->OnGestureEvent(&converted_event);
        if (!ref) {
          return;
        }
      }

      EndDrag(EndDragReason::kCancel);
      break;
    }

    case ui::EventType::kGestureTapDown:
      EndDrag(EndDragReason::kCancel);
      break;

    case ui::EventType::kGestureScrollBegin:
    case ui::EventType::kGestureScrollUpdate:
      ContinueDrag(*this, *event);
      break;

    default:
      break;
  }

  event->SetHandled();
}

bool TabDragHandler::OnMouseDragged(const ui::MouseEvent& event) {
  return ContinueDrag(*this, event);
}

void TabDragHandler::OnMouseReleased(const ui::MouseEvent& event) {
  EndDrag(EndDragReason::kComplete);
}

bool TabDragHandler::GetDropFormats(
    int* formats,
    std::set<ui::ClipboardFormatType>* format_types) {
  if (!TabDragController::IsSystemDnDSessionRunning()) {
    return false;
  }
  format_types->insert(
      ui::ClipboardFormatType::CustomPlatformType(ui::kMimeTypeWindowDrag));
  return true;
}

bool TabDragHandler::CanDrop(const OSExchangeData& data) {
  return TabDragController::IsSystemDnDSessionRunning() &&
         data.HasCustomFormat(ui::ClipboardFormatType::CustomPlatformType(
             ui::kMimeTypeWindowDrag));
}

void TabDragHandler::OnDragEntered(const ui::DropTargetEvent& event) {
  CHECK(TabDragController::IsSystemDnDSessionRunning());
  TabDragController::OnSystemDnDUpdated(event);
}
int TabDragHandler::OnDragUpdated(const ui::DropTargetEvent& event) {
  // This can be false because we can still receive drag events after
  // TabDragController is destroyed due to the asynchronous nature of the
  // platform DnD.
  if (TabDragController::IsSystemDnDSessionRunning()) {
    TabDragController::OnSystemDnDUpdated(event);
    return ui::DragDropTypes::DRAG_MOVE;
  }
  return ui::DragDropTypes::DRAG_NONE;
}

void TabDragHandler::OnDragExited() {
  // See comment in OnDragUpdated().
  if (TabDragController::IsSystemDnDSessionRunning()) {
    TabDragController::OnSystemDnDExited();
  }
}

void TabDragHandler::OnMouseCaptureLost() {
  EndDrag(EndDragReason::kCaptureLost);
}

TabDragContext* TabDragHandler::GetContextForNewBrowser(
    BrowserView* browser_view) const {
  return browser_view->tab_strip_view()->GetDragContext();
}

void TabDragHandler::PrepareForDetachedWindowDrag(
    TabDragContext* source_context,
    const gfx::Point& point_in_screen) {
  auto* source_handler = static_cast<TabDragHandler*>(source_context);
  views::View* source_tab_strip =
      source_handler ? source_handler->tab_strip_region_view_->GetTabStripView()
                     : nullptr;
  if (root_node_->orientation() != TabStripOrientation::kHorizontal ||
      !source_handler || !source_handler->drag_controller_ ||
      source_handler->drag_controller_->GetSessionData()
          .attached_views()
          .empty() ||
      !source_tab_strip) {
    return;
  }

  const DragSessionData& drag_data =
      source_handler->drag_controller_->GetSessionData();

  // Collect unique dragged views and compute their combined width with overlap.
  const std::vector<views::View*> unique_dragged_views =
      source_handler->GetDraggedViews(drag_data.attached_views());
  int total_dragged_width = 0;
  for (size_t i = 0; i < unique_dragged_views.size(); ++i) {
    if (i > 0) {
      total_dragged_width -=
          GetChildOverlap(unique_dragged_views[i - 1], unique_dragged_views[i]);
    }
    total_dragged_width += unique_dragged_views[i]->width();
  }

  const int leading_padding =
      GetLeadingChildPadding(unique_dragged_views.front());
  const int trailing_padding =
      GetTrailingChildPadding(unique_dragged_views.back());
  int start_x = leading_padding;
  const gfx::Rect source_draggable_bounds =
      source_handler->get_draggable_bounds_callback_.Run();

  // Tabs detached horizontally (pulled past the tab strip's horizontal edges)
  // start at the beginning of the tab strip in the new window.
  // Tabs detached vertically preserve their leading offset from the source
  // window.
  const bool is_detaching_horizontally =
      (point_in_screen.x() < source_draggable_bounds.x()) ||
      (point_in_screen.x() >= source_draggable_bounds.right());

  if (!is_detaching_horizontally) {
    // Preserve the visual leading offset within the source tab strip.
    gfx::RectF visual_bounds = views::View::ConvertRectToTarget(
        unique_dragged_views.front(), source_tab_strip,
        gfx::RectF(unique_dragged_views.front()->GetLocalBounds()));
    int leading_x = source_tab_strip->GetMirroredXForRect(
        gfx::ToRoundedRect(visual_bounds));
    const int old_draggable_width = source_draggable_bounds.width();
    const int new_draggable_width =
        get_draggable_bounds_callback_.Run().width();
    // Scale leading offset proportionally if the new window's draggable tab
    // strip area is smaller.
    if (new_draggable_width < old_draggable_width && old_draggable_width > 0) {
      leading_x = base::ClampRound(
          leading_x *
          (static_cast<float>(new_draggable_width) / old_draggable_width));
    }
    const int max_start_x =
        std::max(leading_padding,
                 new_draggable_width - total_dragged_width - trailing_padding);
    start_x = std::clamp(leading_x, leading_padding, max_start_x);
  }

  detached_drag_range_ = gfx::Range(start_x, start_x + total_dragged_width);
}

views::View* TabDragHandler::GetTabForContents(content::WebContents* contents) {
  TabCollectionNode* node = GetNodeForContents(contents);
  return node ? node->view() : nullptr;
}

content::WebContents* TabDragHandler::GetContentsForTab(views::View* view) {
  if (auto* tab_view = views::AsViewClass<TabView>(view)) {
    const tabs::TabInterface* tab = tab_view->GetTabInterface();
    CHECK(tab);
    return tab->GetContents();
  }
  return nullptr;
}

bool TabDragHandler::IsTabDetachable(const views::View* view) const {
  if (const auto* tab_view = views::AsViewClass<TabView>(view)) {
    return !web_app::IsPinnedHomeTab(base::to_address(tab_strip_model_),
                                     tab_view->GetTabInterface());
  }
  return true;
}

void TabDragHandler::SetTabDetached(views::View* view) {}

views::View* TabDragHandler::GetTabGroupHeader(
    const tab_groups::TabGroupId& group_id) {
  TabCollectionNode* node = GetNodeForTabGroup(group_id);
  return node ? views::AsViewClass<TabGroupView>(node->view())->group_header()
              : nullptr;
}

std::optional<tab_groups::TabGroupId> TabDragHandler::GetTabGroupForHeader(
    const views::View* header_view) const {
  if (views::IsViewClass<TabGroupHeaderView>(header_view)) {
    if (const auto* group_view =
            views::AsViewClass<TabGroupView>(header_view->parent())) {
      return group_view->GetTabGroup().id();
    }
  }
  return std::nullopt;
}

TabStripModel* TabDragHandler::GetTabStripModel() {
  return base::to_address(tab_strip_model_);
}

TabDragController* TabDragHandler::GetDragController() {
  return drag_controller_.get();
}

void TabDragHandler::OwnDragController(
    std::unique_ptr<TabDragController> controller) {
  drag_controller_ = std::move(controller);
}

std::unique_ptr<TabDragController> TabDragHandler::ReleaseDragController() {
  return std::move(drag_controller_);
}

void TabDragHandler::DestroyDragController() {
  drag_controller_.reset();
}

void TabDragHandler::StartedDragging(const std::vector<views::View*>& views) {
  CHECK(drag_controller_);
  const auto& drag_data = drag_controller_->GetSessionData();
  if (drag_data.group_header_drag_data_.has_value()) {
    tab_groups::TabGroupId group_id = drag_data.group_header_drag_data_->group;
    const TabGroup* group =
        tab_strip_model_->group_model()->GetTabGroup(group_id);
    if (group && !group->visual_data()->is_collapsed() &&
        tab_strip_model_->GetFocusedGroup() != group_id) {
      drag_controller_->SetGroupHeaderWasCollapsedFromDrag(true);
      tab_groups::TabGroupVisualData new_data(group->visual_data()->title(),
                                              group->visual_data()->color(),
                                              /*is_collapsed=*/true);
      tab_strip_model_->ChangeTabGroupVisuals(group_id, new_data);
    }
  }

  if (gfx::NativeWindow source_window = GetWidget()->GetNativeWindow()) {
    const BrowserView* browser_view =
        BrowserView::GetBrowserViewForNativeWindow(source_window);

    const auto* state_controller =
        tabs::VerticalTabStripStateController::From(browser_view->browser());

    if (state_controller && state_controller->IsExpandOnHoverEnabled()) {
      expand_on_hover_lock_ =
          browser_view->tab_strip_view()->GetExpandOnHoverLock(
              ExpandOnHoverLockType::kKeepExpanded);
    }

    auto* tab_strip_view = views::AsViewClass<TabStripView>(
        tab_strip_region_view_->GetTabStripView());
    CHECK(tab_strip_view);
    for (views::ScrollView* scroll_view :
         {tab_strip_view->pinned_tabs_scroll_view(),
          tab_strip_view->unpinned_tabs_scroll_view()}) {
      CHECK(scroll_view);
      scroll_synchronizers_.push_back(
          scroll_view->EnableScrollSynchronization());
    }
  }

  // When attaching into a new window with a detached drag range, invalidate and
  // lay out the containers so dragged views have updated bounds before
  // recording their screen offsets.
  if (!detached_drag_range_.is_empty()) {
    InvalidateContainerLayouts();
  }

  // Several attached views may share one dragged view (e.g. the tabs of a
  // dragged group), so set up each dragged view once.
  const std::vector<views::View*> dragged_views = GetDraggedViews(views);
  for (views::View* dragged_view : dragged_views) {
    AcquireViewLayer(dragged_view);
    if (auto* group_view = views::AsViewClass<TabGroupView>(dragged_view)) {
      group_view->SetIsGroupDragging(true);
    }
  }

  if (!detached_drag_range_.is_empty() || !drag_data.dragging_groups.empty()) {
    if (views::Widget* widget = GetWidget()) {
      widget->LayoutRootViewIfNecessary();
    }
  }

  auto* source_dragged_view =
      GetDraggedViewForAttachedView(drag_controller_->GetSessionData()
                                        .source_view_drag_data()
                                        ->attached_view);
  CHECK(source_dragged_view);
  gfx::Point source_view_origin_in_screen =
      source_dragged_view->GetBoundsInScreen().origin();

  for (views::View* dragged_view : dragged_views) {
    gfx::Vector2d offset = dragged_view->GetBoundsInScreen().origin() -
                           source_view_origin_in_screen;
    dragged_view->SetProperty(kOffsetAtTabDragStart, offset);
  }
}

void TabDragHandler::DraggedTabsDetached() {
  expand_on_hover_lock_.reset();
  scroll_synchronizers_.clear();
  detached_drag_range_ = gfx::Range();
}

void TabDragHandler::StoppedDragging() {
  expand_on_hover_lock_.reset();
  scroll_synchronizers_.clear();

  if (!drag_controller_) {
    return;
  }

  if (!detached_drag_range_.is_empty()) {
    auto animate = root_node_->GetController()->ScopedAnimateLayout();
    detached_drag_range_ = gfx::Range();
    // Invalidate and synchronously lay out the root view while
    // ScopedAnimateLayout is active so tabs animate smoothly to their final
    // positions on drop.
    InvalidateContainerLayouts();
    if (views::Widget* widget = GetWidget()) {
      widget->LayoutRootViewIfNecessary();
    }
  }

  const DragSessionData& drag_data = drag_controller_->GetSessionData();
  for (views::View* dragged_view :
       GetDraggedViews(drag_data.attached_views())) {
    if (auto* group_view = views::AsViewClass<TabGroupView>(dragged_view)) {
      group_view->SetIsGroupDragging(false);
    }
    // The drop may have started a layout animation that slides the dragged
    // view into its final slot; keep its layer until that animation ends.
    TabCollectionAnimatingLayoutManager::HoldLayerWhileParentAnimates(
        dragged_view);
    ReleaseViewLayer(dragged_view);
    dragged_view->ClearProperty(kOffsetAtTabDragStart);
  }

  bool is_collapsed_group_drag = false;
  if (drag_data.group_header_drag_data_.has_value() &&
      tab_strip_model_->GetFocusedGroup() !=
          drag_data.group_header_drag_data_->group) {
    tab_groups::TabGroupId group_id = drag_data.group_header_drag_data_->group;
    if (drag_data.group_header_drag_data_->was_collapsed_from_drag) {
      const TabGroup* group =
          tab_strip_model_->group_model()->GetTabGroup(group_id);
      if (group && group->visual_data()->is_collapsed()) {
        tab_groups::TabGroupVisualData new_data(group->visual_data()->title(),
                                                group->visual_data()->color(),
                                                /*is_collapsed=*/false);
        tab_strip_model_->ChangeTabGroupVisuals(group_id, new_data);
      }
    }

    // Do not select tabs in the group if the group is collapsed, so that the
    // active tab remains unchanged and hidden tabs in collapsed groups are not
    // activated.
    if (!tab_strip_model_->IsGroupCollapsed(group_id)) {
      // Offset by 1 to account for the group header.
      const int drag_data_index =
          1 + drag_data.group_header_drag_data_->active_tab_index_within_group;
      const int index = tab_strip_model_->GetIndexOfWebContents(
          drag_data.tab_drag_data_[drag_data_index].contents);

      // The tabs in the group may have been closed during the drag.
      if (index != TabStripModel::kNoTab) {
        ui::ListSelectionModel selection;
        CHECK_GE(index, 0);
        selection.AddIndexToSelection(static_cast<size_t>(index));
        selection.set_active(static_cast<size_t>(index));
        selection.set_anchor(static_cast<size_t>(index));
        tab_strip_model_->SetSelectionFromModel(selection);
      }
    } else {
      is_collapsed_group_drag = true;
    }
  }

  if (!is_collapsed_group_drag) {
    if (auto* tab_strip_view = views::AsViewClass<TabStripView>(
            tab_strip_region_view_->GetTabStripView())) {
      tab_strip_view->OnTabDragEnded();
    }
  }
}

void TabDragHandler::SetDragControllerCallbackForTesting(
    base::OnceCallback<void(TabDragController*)> callback) {}

TabDragPositioningDelegate* TabDragHandler::GetPositioningDelegate() {
  // Positioning is implemented through `TabDragDelegate` on individual
  // containers.
  return nullptr;
}

bool TabDragHandler::NotifyCustomEvent(ui::CustomElementEventType event_type,
                                       views::View* view) {
  return views::ElementTrackerViews::GetInstance()->NotifyCustomEvent(
      event_type, GetDraggedViewForAttachedView(view));
}

TabCollectionNode* TabDragHandler::GetNodeForContents(
    content::WebContents* contents) {
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(contents);
  CHECK(tab);
  return root_node_->GetNodeForHandle(tab->GetHandle());
}

TabCollectionNode* TabDragHandler::GetNodeForTabGroup(
    const tab_groups::TabGroupId& group_id) {
  return const_cast<TabCollectionNode*>(
      std::as_const(*this).GetNodeForTabGroup(group_id));
}

const TabCollectionNode* TabDragHandler::GetNodeForTabGroup(
    const tab_groups::TabGroupId& group_id) const {
  const auto* group = tab_strip_model_->group_model()->GetTabGroup(group_id);
  CHECK(group);
  return root_node_->GetNodeForHandle(group->GetCollectionHandle());
}

void TabDragHandler::ResetDragState() {
  drag_controller_.reset();
  scroll_synchronizers_.clear();
  detached_drag_range_ = gfx::Range();
}

void TabDragHandler::InvalidateContainerLayouts() {
  if (auto* unpinned_node =
          root_node_->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED)) {
    if (unpinned_node->view()) {
      unpinned_node->view()->InvalidateLayout();
    }
  }
  if (auto* pinned_node =
          root_node_->GetChildNodeOfType(TabCollectionNode::Type::PINNED)) {
    if (pinned_node->view()) {
      pinned_node->view()->InvalidateLayout();
    }
  }
}

bool TabDragHandler::HandleDraggedTabsIntoPosition(
    const TabCollectionNode& container_node,
    const TabCollectionNode* target) {
  CHECK(drag_controller_);

  const auto& drag_session_data = drag_controller_->GetSessionData();

  auto container_range = GetContainerRange(container_node, *tab_strip_model_);
  int container_start_index = container_range.start();
  int container_end_index = container_range.end();
  std::optional<tab_groups::TabGroupId> target_group_id =
      GetContainerGroupId(container_node, *tab_strip_model_);

  int target_index = container_end_index;
  if (target) {
    target_index = GetInsertionIndexForNode(*target, *tab_strip_model_);
  }

  // Clamp the target index to the container's allowed range in the model.
  target_index =
      std::clamp(target_index, container_start_index, container_end_index);

  // Calculate adjustment for dragging tabs and check for No-Op.
  int num_dragged_tabs_before_target = 0;
  bool are_dragged_tabs_in_target_group = true;
  for (const TabDragData& tab_drag_data : drag_session_data.tab_drag_data_) {
    if (!tab_drag_data.contents) {
      continue;
    }
    int current_idx =
        tab_strip_model_->GetIndexOfWebContents(tab_drag_data.contents);
    CHECK(current_idx != TabStripModel::kNoTab);

    if (tabs::TabInterface::GetFromContents(tab_drag_data.contents)
            ->GetGroup() != target_group_id) {
      are_dragged_tabs_in_target_group = false;
    }

    if (current_idx < target_index) {
      ++num_dragged_tabs_before_target;
    }
  }
  int adjusted_target_index =
      std::max(0, target_index - num_dragged_tabs_before_target);

  // If all dragged tabs are already in the group, and the first dragged tab
  // is already at the target index, then consider this a no-op.
  const auto& selected_indices = tab_strip_model_->selection_model()
                                     .GetListSelectionModel()
                                     .selected_indices();
  CHECK(!selected_indices.empty());
  if (are_dragged_tabs_in_target_group &&
      *selected_indices.begin() == static_cast<size_t>(adjusted_target_index)) {
    return false;
  }

  if (auto dragged_group = GetDraggingGroupHeaderId()) {
    if (tab_strip_model_->GetFocusedGroup() == dragged_group) {
      return false;
    }
    tab_strip_model_->MoveGroupTo(*dragged_group, adjusted_target_index);
  } else {
    tab_strip_model_->MoveSelectedTabsTo(adjusted_target_index,
                                         target_group_id);
  }
  return true;
}

BEGIN_METADATA(TabDragHandler)
END_METADATA
