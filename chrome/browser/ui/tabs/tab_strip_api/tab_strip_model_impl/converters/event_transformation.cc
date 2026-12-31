// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/event_transformation.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include "base/containers/flat_set.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/browser_apis/tab_strip/tab_strip_api_events.mojom.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/browser_apis/tab_strip/types/path.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_collection_observer.h"

namespace tabs_api::events {

namespace {

mojom::OnDataChangedEventPtr BuildTabChangeEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle,
    tabs_api::mojom::TabFieldMaskPtr mask) {
  tabs::TabInterface* tab = handle.Get();
  if (!tab) {
    return nullptr;
  }
  auto tab_change = mojom::TabChange::New();
  tab_change->data = tabs_api::converters::BuildMojoTab(
      tab, adapter.GetColorProvider(), adapter.GetTabStates(handle),
      adapter.GetDeviceScaleFactor());
  tab_change->mask = std::move(mask);
  return mojom::OnDataChangedEvent::NewTab(std::move(tab_change));
}

}  // namespace

mojom::OnTabsCreatedEventPtr ToEvent(
    const tabs::TabHandle& handle,
    const tabs::TabCollection::Position& position,
    const tabs_api::TabStripModelAdapter& adapter) {
  auto event = mojom::OnTabsCreatedEvent::New();

  auto tab_created = tabs_api::mojom::TabCreatedContainer::New();
  tab_created->position = tabs_api::Position(
      position.index, adapter.GetPathForCollection(position.parent_handle));
  const ui::ColorProvider& provider = adapter.GetColorProvider();
  auto mojo_tab = tabs_api::converters::BuildMojoTab(
      handle.Get(), provider, adapter.GetTabStates(handle),
      adapter.GetDeviceScaleFactor());

  tab_created->tab = std::move(mojo_tab);
  event->tabs.emplace_back(std::move(tab_created));

  return event;
}

mojom::OnCollectionCreatedEventPtr ToEvent(
    const tabs::TabCollectionHandle& handle,
    const tabs::TabCollection::Position& position,
    const tabs_api::TabStripModelAdapter& adapter,
    mojom::ContainerPtr detached_collection) {
  auto event = mojom::OnCollectionCreatedEvent::New();
  event->position = tabs_api::Position(
      position.index, adapter.GetPathForCollection(position.parent_handle));

  if (!detached_collection) {
    event->collection = tabs_api::mojom::Container::New();
    event->collection->data =
        tabs_api::converters::BuildMojoTabCollectionData(handle);
  } else {
    event->collection = std::move(detached_collection);
  }
  return event;
}

mojom::OnNodesClosedEventPtr ToEvent(
    const std::vector<ClosedNodeInfo>& closed_nodes) {
  auto event = mojom::OnNodesClosedEvent::New();

  for (const auto& entry : closed_nodes) {
    NodeId node_id = std::visit(
        []<typename T>(const T& handle) {
          if constexpr (std::is_same_v<T, tabs::TabHandle>) {
            return NodeId::FromTabHandle(handle);
          } else {
            static_assert(std::is_same_v<T, tabs::TabCollectionHandle>);
            return NodeId::FromTabCollectionHandle(handle);
          }
        },
        entry.handle);
    event->closed_nodes.push_back(
        mojom::ClosedNode::New(std::move(node_id), entry.reason));
  }

  return event;
}

mojom::OnNodeMovedEventPtr ToEvent(
    const tabs::TabCollection::Position& to_position,
    const tabs::TabCollection::Position& from_position,
    const tabs::TabCollection::NodeHandle node_handle,
    const tabs_api::TabStripModelAdapter& adapter,
    std::optional<Path> from_path_override) {
  enum NodeId::Type node_type;
  std::string handle;
  if (auto* tab_handle = std::get_if<tabs::TabHandle>(&node_handle)) {
    node_type = NodeId::Type::kContent;
    handle = base::NumberToString(tab_handle->raw_value());
  } else {
    auto* collection_handle =
        std::get_if<tabs::TabCollectionHandle>(&node_handle);
    node_type = NodeId::Type::kCollection;
    handle = base::NumberToString(collection_handle->raw_value());
  }
  NodeId id(node_type, handle);

  auto from = tabs_api::Position(
      from_position.index,
      from_path_override.has_value()
          ? std::move(*from_path_override)
          : adapter.GetPathForCollection(from_position.parent_handle));
  auto to = tabs_api::Position(
      to_position.index,
      adapter.GetPathForCollection(to_position.parent_handle));

  auto event = mojom::OnNodeMovedEvent::New();
  event->id = id;
  event->from = std::move(from);
  event->to = std::move(to);

  return event;
}

mojom::OnDataChangedEventPtr ToEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle,
    TabChangeType change_type) {
  return BuildTabChangeEvent(
      adapter, handle, tabs_api::converters::BuildTabFieldMask(change_type));
}

mojom::OnDataChangedEventPtr ToTabReplacedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle) {
  auto mask = tabs_api::converters::BuildTabFieldMask(TabChangeType::kAll);
  mask->network_state = true;
  return BuildTabChangeEvent(adapter, handle, std::move(mask));
}

mojom::OnDataChangedEventPtr ToBlockedStateChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle) {
  auto mask = tabs_api::mojom::TabFieldMask::New();
  mask->is_blocked = true;
  return BuildTabChangeEvent(adapter, handle, std::move(mask));
}

mojom::OnDataChangedEventPtr ToAlertStateChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle) {
  auto mask = tabs_api::mojom::TabFieldMask::New();
  mask->alert_states = true;
  mask->accessible_name = true;
  return BuildTabChangeEvent(adapter, handle, std::move(mask));
}

mojom::OnDataChangedEventPtr ToUnderlineStateChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle) {
  auto mask = tabs_api::mojom::TabFieldMask::New();
  mask->glic_underline = true;
  return BuildTabChangeEvent(adapter, handle, std::move(mask));
}

mojom::OnDataChangedEventPtr ToCanCloseChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle) {
  auto mask = tabs_api::mojom::TabFieldMask::New();
  mask->can_close = true;
  return BuildTabChangeEvent(adapter, handle, std::move(mask));
}

mojom::OnDataChangedEventPtr ToEvent(
    const TabGroupChange& tab_group_change,
    const tabs_api::TabStripModelAdapter& adapter) {
  CHECK_EQ(tab_group_change.type, TabGroupChange::Type::kVisualsChanged);
  auto tab_group_change_record = mojom::TabGroupChange::New();
  tab_group_change_record->data =
      tabs_api::converters::BuildMojoTabCollectionData(
          adapter.GetCollectionHandleForTabGroupId(tab_group_change.group))
          ->get_tab_group()
          .Clone();
  return mojom::OnDataChangedEvent::NewTabGroup(
      std::move(tab_group_change_record));
}

mojom::OnDataChangedEventPtr ToEvent(
    const SplitTabChange& split_tab_change,
    const tabs_api::TabStripModelAdapter& adapter) {
  auto split_change_record = mojom::SplitTabChange::New();
  split_change_record->data =
      tabs_api::converters::BuildMojoTabCollectionData(
          adapter.GetCollectionHandleForSplitTabId(split_tab_change.split_id))
          ->get_split_tab()
          .Clone();
  return mojom::OnDataChangedEvent::NewSplitTab(std::move(split_change_record));
}

mojom::OnDataChangedEventPtr ToTabStripChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    bool is_closing) {
  const tabs::TabCollection* root = adapter.GetRoot();
  CHECK(root);
  auto change = mojom::TabStripChange::New();
  auto data = mojom::TabStrip::New();
  data->id = NodeId::FromTabCollectionHandle(root->GetHandle());
  data->is_closing = is_closing;
  change->data = std::move(data);
  return mojom::OnDataChangedEvent::NewTabStrip(std::move(change));
}

std::vector<Event> ToEvent(const TabStripSelectionChange& selection,
                           const tabs_api::TabStripModelAdapter& adapter) {
  std::set<tabs::TabHandle> affected_tabs;

  if (selection.active_tab_changed()) {
    if (selection.old_state.active_tab_handle() != tabs::TabHandle::Null()) {
      affected_tabs.insert(selection.old_state.active_tab_handle());
    }
    if (selection.new_state.active_tab_handle() != tabs::TabHandle::Null()) {
      affected_tabs.insert(selection.new_state.active_tab_handle());
    }
  }

  if (selection.selection_changed()) {
    std::ranges::set_symmetric_difference(
        selection.old_state.selected_tabs(),
        selection.new_state.selected_tabs(),
        std::inserter(affected_tabs, affected_tabs.end()));
  }

  std::vector<Event> events;
  const ui::ColorProvider& color_provider = adapter.GetColorProvider();
  const float device_scale_factor = adapter.GetDeviceScaleFactor();
  for (const tabs::TabHandle& affected_tab : affected_tabs) {
    if (!adapter.GetIndexForHandle(affected_tab).has_value()) {
      continue;
    }

    const bool active_changed =
        selection.active_tab_changed() &&
        (selection.old_state.active_tab_handle() == affected_tab ||
         selection.new_state.active_tab_handle() == affected_tab);

    const bool selection_changed =
        selection.selection_changed() &&
        selection.old_state.IsSelected(affected_tab) !=
            selection.new_state.IsSelected(affected_tab);

    auto tab_change = mojom::TabChange::New();
    tabs::TabInterface* tab = affected_tab.Get();
    if (!tab) {
      continue;
    }
    tab_change->data = tabs_api::converters::BuildMojoTab(
        tab, color_provider, adapter.GetTabStates(affected_tab),
        device_scale_factor);
    tab_change->mask = tabs_api::converters::BuildTabFieldMaskForSelection(
        active_changed, selection_changed);
    // Monochrome and default favicons depend on the tab's focused/active
    // background contrast, so mark favicon dirty when is_active flips.
    if (active_changed) {
      TabUIHelper* ui_helper = TabUIHelper::From(tab);
      if (tab_change->data.favicon_kind == FaviconKind::kDefault ||
          (tab_change->data.favicon_kind == FaviconKind::kCustom && ui_helper &&
           ui_helper->IsMonochromeFavicon())) {
        tab_change->mask->favicon = true;
      }
    }

    events.push_back(mojom::OnDataChangedEvent::NewTab(std::move(tab_change)));
  }
  return events;
}

std::vector<Event> ToFaviconChangedEvents(
    const tabs_api::TabStripModelAdapter& adapter,
    bool default_favicons_only) {
  std::vector<Event> events;
  auto tabs = adapter.GetTabs();
  if (tabs.empty()) {
    return events;
  }

  const ui::ColorProvider& color_provider = adapter.GetColorProvider();
  const float device_scale_factor = adapter.GetDeviceScaleFactor();
  for (auto& handle : tabs) {
    tabs::TabInterface* tab = handle.Get();
    if (!tab) {
      continue;
    }
    if (default_favicons_only) {
      TabUIHelper* tab_ui_helper = TabUIHelper::From(tab);
      if (!tab_ui_helper || !tab_ui_helper->GetFavicon().IsImageGenerator()) {
        continue;
      }
    }

    auto tab_change = mojom::TabChange::New();
    tab_change->data = tabs_api::converters::BuildMojoTab(
        handle.Get(), color_provider, adapter.GetTabStates(handle),
        device_scale_factor);
    auto mask = tabs_api::mojom::TabFieldMask::New();
    mask->favicon = true;
    if (tab_change->data.is_crashed) {
      mask->crashed_favicon = true;
    }
    tab_change->mask = std::move(mask);

    events.push_back(mojom::OnDataChangedEvent::NewTab(std::move(tab_change)));
  }
  return events;
}
}  // namespace tabs_api::events
