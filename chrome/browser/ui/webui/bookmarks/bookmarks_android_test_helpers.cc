// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_android_test_helpers.h"

#include <utility>

#include "base/functional/callback.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/page_navigator.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace bookmarks {

using ::testing::Return;

RecordingWebContentsDelegate::RecordingWebContentsDelegate() = default;
RecordingWebContentsDelegate::~RecordingWebContentsDelegate() = default;

content::WebContents* RecordingWebContentsDelegate::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  opened_urls_.push_back({params.url, params.disposition});
  return source;
}

void RecordingWebContentsDelegate::Clear() {
  opened_urls_.clear();
}

RecordingTabModel::RecordingTabModel(Profile* profile)
    : TestTabModel(profile) {}
RecordingTabModel::~RecordingTabModel() = default;

tabs::TabInterface* RecordingTabModel::OpenTab(const GURL& url,
                                               int index,
                                               bool foreground) {
  opened_tabs_.push_back({url, index, foreground});
  // Return a mock tab with a unique handle ID so `GetHandle()` produces a
  // non-null `tabs::TabHandle` for `CreateTabGroup()`.
  auto mock_tab = std::make_unique<tabs::MockTabInterface>();
  const uint32_t handle_id = next_handle_id_++;
  ON_CALL(*mock_tab, GetTabHandle()).WillByDefault(Return(handle_id));
  tabs::TabInterface* raw_tab = mock_tab.get();
  created_tabs_.push_back(std::move(mock_tab));
  return raw_tab;
}

std::optional<tab_groups::TabGroupId> RecordingTabModel::CreateTabGroup(
    const std::vector<tabs::TabHandle>& tabs) {
  grouped_tabs_ = tabs;
  created_group_id_ = tab_groups::TabGroupId::GenerateNew();
  // Simulate Java auto-assigning a non-grey color on group creation.
  visual_data_ = tab_groups::TabGroupVisualData(
      u"", tab_groups::TabGroupColorId::kBlue, /*is_collapsed=*/false);
  return created_group_id_;
}

std::optional<tab_groups::TabGroupVisualData>
RecordingTabModel::GetTabGroupVisualData(tab_groups::TabGroupId group_id) {
  if (created_group_id_.has_value() && group_id == *created_group_id_) {
    return visual_data_;
  }
  return std::nullopt;
}

void RecordingTabModel::SetTabGroupVisualData(
    tab_groups::TabGroupId group_id,
    const tab_groups::TabGroupVisualData& visual_data) {
  visual_data_group_id_ = group_id;
  visual_data_ = visual_data;
}

}  // namespace bookmarks
