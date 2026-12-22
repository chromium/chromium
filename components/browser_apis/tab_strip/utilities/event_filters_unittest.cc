// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_apis/tab_strip/utilities/event_filters.h"

#include "base/strings/string_number_conversions.h"
#include "components/browser_apis/tab_strip/tab_strip_api.mojom.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs_api::events {
namespace {

TEST(EventFiltersTest, FilterEvents) {
  std::vector<tabs_api::mojom::TabsEventPtr> events;

  auto tabs_created_event = tabs_api::mojom::OnTabsCreatedEvent::New();
  tabs_created_event->tabs.push_back(
      tabs_api::mojom::TabCreatedContainer::New());
  tabs_created_event->tabs.push_back(
      tabs_api::mojom::TabCreatedContainer::New());
  events.push_back(tabs_api::mojom::TabsEvent::NewTabsCreatedEvent(
      std::move(tabs_created_event)));

  auto nodes_closed_event = tabs_api::mojom::OnNodesClosedEvent::New();
  nodes_closed_event->closed_nodes.push_back(tabs_api::mojom::ClosedNode::New(
      tabs_api::NodeId(tabs_api::NodeId::Type::kContent, "111"),
      tabs_api::mojom::NodeCloseReason::kClosed));
  events.push_back(tabs_api::mojom::TabsEvent::NewNodesClosedEvent(
      std::move(nodes_closed_event)));

  auto tab_moved_event = tabs_api::mojom::OnNodeMovedEvent::New();
  tab_moved_event->id =
      tabs_api::NodeId(tabs_api::NodeId::Type::kContent, "222");
  events.push_back(tabs_api::mojom::TabsEvent::NewNodeMovedEvent(
      std::move(tab_moved_event)));

  auto tab_change = tabs_api::mojom::TabChange::New();
  tab_change->data.id =
      tabs_api::NodeId(tabs_api::NodeId::Type::kContent, "333");
  tab_change->mask = tabs_api::mojom::TabFieldMask::New();
  events.push_back(tabs_api::mojom::TabsEvent::NewDataChangedEvent(
      tabs_api::mojom::OnDataChangedEvent::NewTab(std::move(tab_change))));

  auto group_change = tabs_api::mojom::TabGroupChange::New();
  group_change->data = tabs_api::mojom::TabGroup::New();
  group_change->data->id =
      tabs_api::NodeId(tabs_api::NodeId::Type::kCollection, "444");
  events.push_back(tabs_api::mojom::TabsEvent::NewDataChangedEvent(
      tabs_api::mojom::OnDataChangedEvent::NewTabGroup(
          std::move(group_change))));

  auto created_event = tabs_api::mojom::OnCollectionCreatedEvent::New();
  events.push_back(tabs_api::mojom::TabsEvent::NewCollectionCreatedEvent(
      std::move(created_event)));

  auto created_tabs = FilterForTabsCreatedEvents(events);
  auto closed_nodes = FilterForNodesClosedEvents(events);
  auto moved_tabs = FilterForNodeMovedEvents(events);
  auto created_groups = FilterForCollectionCreatedEvents(events);
  auto data_changed_events = FilterForDataChangedEvents(events);

  EXPECT_EQ(created_tabs.size(), 1u);
  EXPECT_EQ(created_tabs[0]->tabs.size(), 2u);

  EXPECT_EQ(closed_nodes.size(), 1u);
  EXPECT_EQ(closed_nodes[0]->closed_nodes[0]->id.Id(), "111");

  EXPECT_EQ(moved_tabs.size(), 1u);
  EXPECT_EQ(moved_tabs[0]->id.Id(), "222");

  EXPECT_EQ(created_groups.size(), 1u);
  EXPECT_NE(created_groups[0], nullptr);

  ASSERT_TRUE(data_changed_events[0]->is_tab());
  EXPECT_EQ(data_changed_events[0]->get_tab()->data.id.Id(), "333");

  ASSERT_TRUE(data_changed_events[1]->is_tab_group());
  EXPECT_EQ(data_changed_events[1]->get_tab_group()->data->id.Id(), "444");
}

}  // namespace
}  // namespace tabs_api::events
