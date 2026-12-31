// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_CONVERTERS_EVENT_TRANSFORMATION_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_CONVERTERS_EVENT_TRANSFORMATION_H_

#include <optional>
#include <vector>

#include "base/containers/flat_set.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/browser_apis/tab_strip/adapters/tab_strip_model_adapter.h"
#include "components/browser_apis/tab_strip/events/event.h"
#include "components/browser_apis/tab_strip/tab_strip_api.mojom.h"
#include "components/browser_apis/tab_strip/tab_strip_api_events.mojom.h"
#include "components/browser_apis/tab_strip/types/path.h"
#include "components/tab_groups/tab_group_id.h"

namespace tabs_api::events {

// Utilities to convert external observation event types to native event::Event
// types. Unfortunately, external event types are not always easy to test, so
// some of the conversions are not covered by unit tests and must be covered in
// integration tests.

mojom::OnTabsCreatedEventPtr ToEvent(
    const tabs::TabHandle& handle,
    const tabs::TabCollection::Position& position,
    const tabs_api::TabStripModelAdapter& adapter);

// Converts a collection creation into an event. When `detached_collection` is
// non-null (for insertions from a detached collection), it is used directly as
// the event's subtree without a Data::Window wrapper.
mojom::OnCollectionCreatedEventPtr ToEvent(
    const tabs::TabCollectionHandle& handle,
    const tabs::TabCollection::Position& position,
    const tabs_api::TabStripModelAdapter& adapter,
    mojom::ContainerPtr detached_collection);

struct ClosedNodeInfo {
  tabs::TabCollection::NodeHandle handle;
  mojom::NodeCloseReason reason = mojom::NodeCloseReason::kUnknown;
};

mojom::OnNodesClosedEventPtr ToEvent(
    const std::vector<ClosedNodeInfo>& closed_nodes);

mojom::OnNodeMovedEventPtr ToEvent(
    const tabs::TabCollection::Position& to_position,
    const tabs::TabCollection::Position& from_position,
    const tabs::TabCollection::NodeHandle node_handle,
    const tabs_api::TabStripModelAdapter& adapter,
    std::optional<Path> from_path_override);

// The following tab data change builders return nullptr if `handle` no longer
// resolves to a live TabInterface.
mojom::OnDataChangedEventPtr ToEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle,
    TabChangeType change_type);

mojom::OnDataChangedEventPtr ToTabReplacedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle);

mojom::OnDataChangedEventPtr ToBlockedStateChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle);

mojom::OnDataChangedEventPtr ToAlertStateChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle);

mojom::OnDataChangedEventPtr ToUnderlineStateChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle);

mojom::OnDataChangedEventPtr ToCanCloseChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    tabs::TabHandle handle);

mojom::OnDataChangedEventPtr ToEvent(
    const TabGroupChange& tab_group_change,
    const tabs_api::TabStripModelAdapter& adapter);

mojom::OnDataChangedEventPtr ToEvent(
    const SplitTabChange& split_tab_change,
    const tabs_api::TabStripModelAdapter& adapter);

mojom::OnDataChangedEventPtr ToTabStripChangedEvent(
    const tabs_api::TabStripModelAdapter& adapter,
    bool is_closing);

std::vector<Event> ToEvent(const TabStripSelectionChange& selection,
                           const tabs_api::TabStripModelAdapter& adapter);

// Builds a data changed event for every tab with only the favicon field marked
// as changed. This is used to refresh theme-dependent favicons (e.g. the
// default favicon) after the color provider changes.
std::vector<Event> ToFaviconChangedEvents(
    const tabs_api::TabStripModelAdapter& adapter,
    bool default_favicons_only = false);

}  // namespace tabs_api::events

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_CONVERTERS_EVENT_TRANSFORMATION_H_
