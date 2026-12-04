// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_ANDROID_TEST_HELPERS_H_
#define CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_ANDROID_TEST_HELPERS_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/functional/callback_forward.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents_delegate.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

class Profile;

namespace content {
class NavigationHandle;
struct OpenURLParams;
class WebContents;
}  // namespace content

namespace tabs {
class MockTabInterface;
}  // namespace tabs

namespace bookmarks {

// Captures `WebContents::OpenURL()` calls dispatched by
// `OpenBookmarksAndroid()` for in-place, new-tab, and Incognito navigations.
// (`content/public/test/` does not provide a shared `WebContentsDelegate` mock
// for `OpenURLFromTab()`.)
class RecordingWebContentsDelegate : public content::WebContentsDelegate {
 public:
  struct OpenedUrl {
    GURL url;
    ui::mojom::WindowOpenDisposition disposition;
  };

  RecordingWebContentsDelegate();
  RecordingWebContentsDelegate(const RecordingWebContentsDelegate&) = delete;
  RecordingWebContentsDelegate& operator=(const RecordingWebContentsDelegate&) =
      delete;
  ~RecordingWebContentsDelegate() override;

  // content::WebContentsDelegate:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override;

  const std::vector<OpenedUrl>& opened_urls() const { return opened_urls_; }
  void Clear();

 private:
  std::vector<OpenedUrl> opened_urls_;
};

// TODO(crbug.com/415351293): Replace `RecordingTabModel` with
// `OwningTestTabModel` once its `TabListInterface` methods (`OpenTab()`,
// `CreateTabGroup()`, and `SetTabGroupVisualData()`) are implemented.
// Currently, `TestTabModel` and `OwningTestTabModel` leave those methods as
// `NOTIMPLEMENTED()` stubs, and `MockTabListInterface` does not inherit from
// `TabModel` (which is required for `TabModelList::GetTabModelForWebContents()`
// lookup).
class RecordingTabModel : public TestTabModel {
 public:
  struct OpenedTab {
    GURL url;
    int index;
    bool foreground;
  };

  explicit RecordingTabModel(Profile* profile);
  RecordingTabModel(const RecordingTabModel&) = delete;
  RecordingTabModel& operator=(const RecordingTabModel&) = delete;
  ~RecordingTabModel() override;

  // TestTabModel:
  tabs::TabInterface* OpenTab(const GURL& url,
                              int index,
                              bool foreground) override;
  std::optional<tab_groups::TabGroupId> CreateTabGroup(
      const std::vector<tabs::TabHandle>& tabs) override;
  std::optional<tab_groups::TabGroupVisualData> GetTabGroupVisualData(
      tab_groups::TabGroupId group_id) override;
  void SetTabGroupVisualData(
      tab_groups::TabGroupId group_id,
      const tab_groups::TabGroupVisualData& visual_data) override;

  const std::vector<OpenedTab>& opened_tabs() const { return opened_tabs_; }
  const std::vector<tabs::TabHandle>& grouped_tabs() const {
    return grouped_tabs_;
  }
  const std::optional<tab_groups::TabGroupId>& created_group_id() const {
    return created_group_id_;
  }
  const std::optional<tab_groups::TabGroupId>& visual_data_group_id() const {
    return visual_data_group_id_;
  }
  const std::optional<tab_groups::TabGroupVisualData>& visual_data() const {
    return visual_data_;
  }

 private:
  uint32_t next_handle_id_ = 1;
  std::vector<std::unique_ptr<tabs::MockTabInterface>> created_tabs_;
  std::vector<OpenedTab> opened_tabs_;
  std::vector<tabs::TabHandle> grouped_tabs_;
  std::optional<tab_groups::TabGroupId> created_group_id_;
  std::optional<tab_groups::TabGroupId> visual_data_group_id_;
  std::optional<tab_groups::TabGroupVisualData> visual_data_;
};

}  // namespace bookmarks

#endif  // CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_ANDROID_TEST_HELPERS_H_
