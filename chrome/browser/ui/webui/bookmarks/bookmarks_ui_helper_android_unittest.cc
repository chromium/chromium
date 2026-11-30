// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui_helper_android.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection_platform_delegate.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/browser_apis/bookmarks/bookmarks_api.mojom.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "url/gurl.h"

namespace bookmarks {
namespace {

using ::testing::NiceMock;
using ::testing::Return;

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

  // content::WebContentsDelegate:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    opened_urls_.push_back({params.url, params.disposition});
    return source;
  }

  const std::vector<OpenedUrl>& opened_urls() const { return opened_urls_; }
  void Clear() { opened_urls_.clear(); }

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

  explicit RecordingTabModel(Profile* profile) : TestTabModel(profile) {}
  ~RecordingTabModel() override = default;

  // TestTabModel:
  tabs::TabInterface* OpenTab(const GURL& url,
                              int index,
                              bool foreground) override {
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

  std::optional<tab_groups::TabGroupId> CreateTabGroup(
      const std::vector<tabs::TabHandle>& tabs) override {
    grouped_tabs_ = tabs;
    created_group_id_ = tab_groups::TabGroupId::GenerateNew();
    // Simulate Java auto-assigning a non-grey color on group creation.
    visual_data_ = tab_groups::TabGroupVisualData(
        u"", tab_groups::TabGroupColorId::kBlue, /*is_collapsed=*/false);
    return created_group_id_;
  }

  std::optional<tab_groups::TabGroupVisualData> GetTabGroupVisualData(
      tab_groups::TabGroupId group_id) override {
    if (created_group_id_.has_value() && group_id == *created_group_id_) {
      return visual_data_;
    }
    return std::nullopt;
  }

  void SetTabGroupVisualData(
      tab_groups::TabGroupId group_id,
      const tab_groups::TabGroupVisualData& visual_data) override {
    visual_data_group_id_ = group_id;
    visual_data_ = visual_data;
  }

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

class BookmarksUiAndroidTest : public ::testing::Test {
 protected:
  // Bundles a mock `BrowserWindowInterface` + `TabListInterface` and intercepts
  // `CreateBrowserWindow()` for the lifetime of this object.
  struct ScopedMockNewWindow {
    explicit ScopedMockNewWindow(bool return_window = true)
        : return_window(return_window),
          tab_list_registration(window.GetUnownedUserDataHost(), tab_list),
          reset_creator(
              SetCreateBrowserWindowForTesting(base::BindLambdaForTesting(
                  [this](BrowserWindowCreateParams params,
                         base::OnceCallback<void(BrowserWindowInterface*)>
                             callback) {
                    creator_called = true;
                    captured_type = params.type;
                    captured_from_user_gesture = params.from_user_gesture;
                    captured_is_off_the_record =
                        params.profile->IsOffTheRecord();
                    if (this->return_window) {
                      captured_profile = &params.profile.get();
                      captured_web_contents = std::move(params.web_contents);
                      std::move(callback).Run(&window);
                    } else {
                      // Mirror Java `BrowserWindowCreatorBridge`, which
                      // destroys `web_contents` before invoking the failure
                      // callback.
                      params.web_contents.reset();
                      std::move(callback).Run(nullptr);
                    }
                  }))) {}

    ScopedMockNewWindow(const ScopedMockNewWindow&) = delete;
    ScopedMockNewWindow& operator=(const ScopedMockNewWindow&) = delete;

    bool return_window;
    bool creator_called = false;
    BrowserWindowInterface::Type captured_type =
        BrowserWindowInterface::TYPE_NORMAL;
    bool captured_from_user_gesture = false;
    bool captured_is_off_the_record = false;
    raw_ptr<Profile> captured_profile = nullptr;
    std::unique_ptr<content::WebContents> captured_web_contents;
    NiceMock<MockBrowserWindowInterface> window;
    NiceMock<MockTabListInterface> tab_list;
    ui::ScopedUnownedUserData<TabListInterface> tab_list_registration;
    base::AutoReset<CreateBrowserWindowCallbackForTesting> reset_creator;
  };

  // ::testing::Test:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    web_contents_->SetDelegate(&delegate_);
    // Register `tab_model_` in `TabModelList` and associate `web_contents_`
    // with it so `TabModelList::GetTabModelForWebContents()` finds it.
    tab_model_ = std::make_unique<RecordingTabModel>(profile_.get());
    tab_model_->SetWebContentsList({web_contents_.get()});
    TabModelList::AddTabModel(tab_model_.get());
    bookmark_model_ = TestBookmarkClient::CreateModel();
  }

  void TearDown() override {
    if (tab_model_) {
      TabModelList::RemoveTabModel(tab_model_.get());
      tab_model_.reset();
    }
    web_contents_.reset();
    profile_.reset();
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  RecordingWebContentsDelegate delegate_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<RecordingTabModel> tab_model_;
  std::unique_ptr<BookmarkModel> bookmark_model_;
};

// Verifies that `javascript:` bookmarklets are permitted for the first URL in
// `kCurrentTab`, while subsequent URLs switch to `kNewBackgroundTab` instead of
// clobbering the current tab.
TEST_F(BookmarksUiAndroidTest,
       CurrentTab_AllowsJavascriptForFirstAndOpensRestInBackground) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* js_node =
      bookmark_model_->AddURL(bar, 0, u"JS", GURL("javascript:alert(1)"));
  const BookmarkNode* http_node =
      bookmark_model_->AddURL(bar, 1, u"Example", GURL("https://example.com/"));

  OpenBookmarksAndroid(web_contents_.get(), {js_node, http_node},
                       ui::mojom::WindowOpenDisposition::kCurrentTab,
                       /*open_in_group=*/false);

  ASSERT_EQ(2u, delegate_.opened_urls().size());
  EXPECT_EQ(GURL("javascript:alert(1)"), delegate_.opened_urls()[0].url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kCurrentTab,
            delegate_.opened_urls()[0].disposition);
  EXPECT_EQ(GURL("https://example.com/"), delegate_.opened_urls()[1].url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
            delegate_.opened_urls()[1].disposition);
}

// Verifies that `javascript:` URLs after the first URL in `kCurrentTab` are
// filtered out because subsequent URLs open in new background tabs.
TEST_F(BookmarksUiAndroidTest, CurrentTab_FiltersJavascriptAfterFirstUrl) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* http_node =
      bookmark_model_->AddURL(bar, 0, u"Example", GURL("https://example.com/"));
  const BookmarkNode* js_node =
      bookmark_model_->AddURL(bar, 1, u"JS", GURL("javascript:alert(1)"));

  OpenBookmarksAndroid(web_contents_.get(), {http_node, js_node},
                       ui::mojom::WindowOpenDisposition::kCurrentTab,
                       /*open_in_group=*/false);

  ASSERT_EQ(1u, delegate_.opened_urls().size());
  EXPECT_EQ(GURL("https://example.com/"), delegate_.opened_urls()[0].url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kCurrentTab,
            delegate_.opened_urls()[0].disposition);
}

// Verifies that opening in a new tab filters out `javascript:` URLs and expands
// only immediate URL children of folders (ignoring nested subfolders).
TEST_F(BookmarksUiAndroidTest,
       NewForegroundTab_FiltersJavascriptAndExpandsFolderChildren) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* js_node =
      bookmark_model_->AddURL(bar, 0, u"JS", GURL("javascript:alert(1)"));
  const BookmarkNode* folder = bookmark_model_->AddFolder(bar, 1, u"Folder");
  bookmark_model_->AddURL(folder, 0, u"Child1", GURL("https://one.test/"));
  bookmark_model_->AddURL(folder, 1, u"ChildJS", GURL("javascript:void(0)"));
  const BookmarkNode* subfolder =
      bookmark_model_->AddFolder(folder, 2, u"Subfolder");
  bookmark_model_->AddURL(subfolder, 0, u"Grandchild",
                          GURL("https://grandchild.test/"));

  OpenBookmarksAndroid(web_contents_.get(), {js_node, folder},
                       ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                       /*open_in_group=*/false);

  ASSERT_EQ(1u, delegate_.opened_urls().size());
  EXPECT_EQ(GURL("https://one.test/"), delegate_.opened_urls()[0].url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            delegate_.opened_urls()[0].disposition);
}

// Verifies that `kOffTheRecord` filters out URLs blocked in Incognito (such as
// `chrome://settings/`) via `IsURLAllowedInIncognito()`, and is a no-op when
// Incognito mode is disabled by policy.
TEST_F(BookmarksUiAndroidTest,
       Incognito_FiltersDisallowedUrlsAndRespectsPolicy) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* allowed_node =
      bookmark_model_->AddURL(bar, 0, u"Example", GURL("https://example.com/"));
  const BookmarkNode* blocked_node =
      bookmark_model_->AddURL(bar, 1, u"Settings", GURL("chrome://settings/"));

  OpenBookmarksAndroid(web_contents_.get(), {allowed_node, blocked_node},
                       ui::mojom::WindowOpenDisposition::kOffTheRecord,
                       /*open_in_group=*/false);

  ASSERT_EQ(1u, delegate_.opened_urls().size());
  EXPECT_EQ(GURL("https://example.com/"), delegate_.opened_urls()[0].url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kOffTheRecord,
            delegate_.opened_urls()[0].disposition);

  // Disabling Incognito via policy should block opening any URLs in Incognito.
  delegate_.Clear();
  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(policy::IncognitoModeAvailability::kDisabled)));

  OpenBookmarksAndroid(web_contents_.get(), {allowed_node},
                       ui::mojom::WindowOpenDisposition::kOffTheRecord,
                       /*open_in_group=*/false);
  EXPECT_TRUE(delegate_.opened_urls().empty());
}

// Verifies that `kOffTheRecord` with multiple URLs creates a single Incognito
// window via `CreateBrowserWindow()` (attaching a `WebContents` for the first
// URL and opening remaining URLs in the background) rather than
// foreground-spamming `OpenURL()` N times.
TEST_F(BookmarksUiAndroidTest, OffTheRecord_MultipleUrlsOpenInIncognitoWindow) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node1 =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));
  const BookmarkNode* node2 =
      bookmark_model_->AddURL(bar, 1, u"Two", GURL("https://two.test/"));

  ScopedMockNewWindow mock_new_window;
  EXPECT_CALL(mock_new_window.tab_list,
              OpenTab(GURL("https://two.test/"), -1, /*foreground=*/false));

  OpenBookmarksAndroid(web_contents_.get(), {node1, node2},
                       ui::mojom::WindowOpenDisposition::kOffTheRecord,
                       /*open_in_group=*/false);

  EXPECT_TRUE(mock_new_window.creator_called);
  EXPECT_TRUE(mock_new_window.captured_is_off_the_record);
  ASSERT_NE(nullptr, mock_new_window.captured_web_contents);
  ASSERT_NE(
      nullptr,
      mock_new_window.captured_web_contents->GetController().GetVisibleEntry());
  EXPECT_EQ(GURL("https://one.test/"),
            mock_new_window.captured_web_contents->GetController()
                .GetVisibleEntry()
                ->GetURL());
  EXPECT_TRUE(delegate_.opened_urls().empty());
}

// Verifies that multi-URL `kOffTheRecord` from a regular profile reuses an
// existing Incognito tabbed window instead of creating a duplicate one.
TEST_F(BookmarksUiAndroidTest,
       OffTheRecord_MultipleUrlsReuseExistingIncognitoWindow) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  NiceMock<ui::MockBaseWindow> mock_base_window;
  NiceMock<MockBrowserWindowInterface> existing_window;
  ON_CALL(existing_window, GetType())
      .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));
  ON_CALL(existing_window, GetProfile()).WillByDefault(Return(otr_profile));
  ON_CALL(existing_window, IsDeleteScheduled()).WillByDefault(Return(false));
  ON_CALL(existing_window, GetWindow())
      .WillByDefault(Return(&mock_base_window));

  NiceMock<MockTabListInterface> existing_tab_list;
  ui::ScopedUnownedUserData<TabListInterface> existing_tab_list_registration(
      existing_window.GetUnownedUserDataHost(), existing_tab_list);

  auto* platform_delegate =
      GlobalBrowserCollection::GetInstance()->GetPlatformDelegate();
  platform_delegate->OnBrowserCreated(
      nullptr, reinterpret_cast<int64_t>(&existing_window));
  base::ScopedClosureRunner unregister_browser(base::BindOnce(
      [](GlobalBrowserCollectionPlatformDelegate* delegate,
         BrowserWindowInterface* browser) {
        delegate->OnBrowserClosed(nullptr, reinterpret_cast<int64_t>(browser));
      },
      platform_delegate, &existing_window));

  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node1 =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));
  const BookmarkNode* node2 =
      bookmark_model_->AddURL(bar, 1, u"Two", GURL("https://two.test/"));

  ScopedMockNewWindow mock_new_window(/*return_window=*/false);
  EXPECT_CALL(existing_tab_list,
              OpenTab(GURL("https://one.test/"), -1, /*foreground=*/true));
  EXPECT_CALL(existing_tab_list,
              OpenTab(GURL("https://two.test/"), -1, /*foreground=*/false));
  EXPECT_CALL(mock_base_window, Activate());

  OpenBookmarksAndroid(web_contents_.get(), {node1, node2},
                       ui::mojom::WindowOpenDisposition::kOffTheRecord,
                       /*open_in_group=*/false);

  EXPECT_FALSE(mock_new_window.creator_called);
  EXPECT_TRUE(delegate_.opened_urls().empty());
}

// Verifies that when `CreateBrowserWindow()` fails for multi-URL
// `kOffTheRecord`, `OpenBookmarksAndroid()` drops the remaining URLs cleanly
// without falling back to the regular source window.
TEST_F(BookmarksUiAndroidTest,
       OffTheRecord_WindowCreationFailureDoesNotFallBackToSourceWindow) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node1 =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));
  const BookmarkNode* node2 =
      bookmark_model_->AddURL(bar, 1, u"Two", GURL("https://two.test/"));

  ScopedMockNewWindow mock_new_window(/*return_window=*/false);
  OpenBookmarksAndroid(web_contents_.get(), {node1, node2},
                       ui::mojom::WindowOpenDisposition::kOffTheRecord,
                       /*open_in_group=*/false);
  EXPECT_TRUE(mock_new_window.creator_called);
  EXPECT_TRUE(delegate_.opened_urls().empty());
}

// Verifies that multi-URL `kOffTheRecord` from an already-Incognito profile
// opens tabs (and tab groups) in the current Incognito window instead of
// creating a redundant second Incognito window.
TEST_F(BookmarksUiAndroidTest,
       OffTheRecord_MultipleUrlsFromIncognitoProfileOpenInCurrentWindow) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  RecordingWebContentsDelegate otr_delegate;
  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  otr_web_contents->SetDelegate(&otr_delegate);

  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node1 =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));
  const BookmarkNode* node2 =
      bookmark_model_->AddURL(bar, 1, u"Two", GURL("https://two.test/"));

  ScopedMockNewWindow mock_new_window(/*return_window=*/false);

  OpenBookmarksAndroid(otr_web_contents.get(), {node1, node2},
                       ui::mojom::WindowOpenDisposition::kOffTheRecord,
                       /*open_in_group=*/false);

  EXPECT_FALSE(mock_new_window.creator_called);
  ASSERT_EQ(2u, otr_delegate.opened_urls().size());
  EXPECT_EQ(GURL("https://one.test/"), otr_delegate.opened_urls()[0].url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            otr_delegate.opened_urls()[0].disposition);
  EXPECT_EQ(GURL("https://two.test/"), otr_delegate.opened_urls()[1].url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
            otr_delegate.opened_urls()[1].disposition);

  // `open_in_group` with `kOffTheRecord` from an Incognito profile groups tabs
  // in the current Incognito `TabModel`.
  RecordingTabModel otr_tab_model(otr_profile);
  otr_tab_model.SetWebContentsList({otr_web_contents.get()});
  TabModelList::AddTabModel(&otr_tab_model);
  base::ScopedClosureRunner unregister_otr_tab_model(base::BindOnce(
      [](TabModel* model) { TabModelList::RemoveTabModel(model); },
      &otr_tab_model));

  OpenBookmarksAndroid(otr_web_contents.get(), {node1, node2},
                       ui::mojom::WindowOpenDisposition::kOffTheRecord,
                       /*open_in_group=*/true);

  EXPECT_FALSE(mock_new_window.creator_called);
  ASSERT_EQ(2u, otr_tab_model.opened_tabs().size());
  EXPECT_EQ(2u, otr_tab_model.grouped_tabs().size());
  EXPECT_TRUE(otr_tab_model.created_group_id().has_value());
}

// Verifies that `open_in_group` opens all folder children as background tabs in
// `TabModel`, groups them via `CreateTabGroup()`, and applies the folder's
// title via `SetTabGroupVisualData()` while preserving the group's color.
TEST_F(BookmarksUiAndroidTest, TabGroup_OpensInBackgroundAndSetsFolderTitle) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* folder = bookmark_model_->AddFolder(bar, 0, u"Reading");
  bookmark_model_->AddURL(folder, 0, u"One", GURL("https://one.test/"));
  bookmark_model_->AddURL(folder, 1, u"Two", GURL("https://two.test/"));

  OpenBookmarksAndroid(web_contents_.get(), {folder},
                       ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                       /*open_in_group=*/true);

  ASSERT_EQ(2u, tab_model_->opened_tabs().size());
  EXPECT_EQ(GURL("https://one.test/"), tab_model_->opened_tabs()[0].url);
  EXPECT_EQ(-1, tab_model_->opened_tabs()[0].index);
  EXPECT_FALSE(tab_model_->opened_tabs()[0].foreground);
  EXPECT_EQ(GURL("https://two.test/"), tab_model_->opened_tabs()[1].url);
  EXPECT_EQ(-1, tab_model_->opened_tabs()[1].index);
  EXPECT_FALSE(tab_model_->opened_tabs()[1].foreground);

  EXPECT_EQ(2u, tab_model_->grouped_tabs().size());
  ASSERT_TRUE(tab_model_->created_group_id().has_value());
  EXPECT_EQ(tab_model_->created_group_id(), tab_model_->visual_data_group_id());
  ASSERT_TRUE(tab_model_->visual_data().has_value());
  EXPECT_EQ(u"Reading", tab_model_->visual_data()->title());
  EXPECT_EQ(tab_groups::TabGroupColorId::kBlue,
            tab_model_->visual_data()->color());
  EXPECT_FALSE(tab_model_->visual_data()->is_collapsed());
}

// Verifies that `open_in_group` never opens `kOffTheRecord` URLs in the regular
// `TabModel` and never swallows `kNewWindow`.
TEST_F(BookmarksUiAndroidTest,
       TabGroup_DoesNotLeakOffTheRecordOrSwallowNewWindow) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node1 =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));

  // `kOffTheRecord` + `open_in_group` must bypass the regular `TabModel`.
  OpenBookmarksAndroid(web_contents_.get(), {node1},
                       ui::mojom::WindowOpenDisposition::kOffTheRecord,
                       /*open_in_group=*/true);
  EXPECT_TRUE(tab_model_->opened_tabs().empty());
  ASSERT_EQ(1u, delegate_.opened_urls().size());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kOffTheRecord,
            delegate_.opened_urls()[0].disposition);

  // `kNewWindow` + `open_in_group` must invoke `CreateBrowserWindow()`.
  ScopedMockNewWindow mock_new_window(/*return_window=*/false);
  OpenBookmarksAndroid(web_contents_.get(), {node1},
                       ui::mojom::WindowOpenDisposition::kNewWindow,
                       /*open_in_group=*/true);
  EXPECT_TRUE(tab_model_->opened_tabs().empty());
  EXPECT_TRUE(mock_new_window.creator_called);
}

// Verifies that `kNewWindow` creates a new window via `CreateBrowserWindow()`
// with an attached `WebContents` navigated to the first URL, and opens all
// remaining URLs as background tabs in the new window's `TabListInterface`.
TEST_F(BookmarksUiAndroidTest,
       NewWindow_AttachesWebContentsAndOpensRemainingInBackground) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node1 =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));
  const BookmarkNode* node2 =
      bookmark_model_->AddURL(bar, 1, u"Two", GURL("https://two.test/"));
  const BookmarkNode* node3 =
      bookmark_model_->AddURL(bar, 2, u"Three", GURL("https://three.test/"));

  ScopedMockNewWindow mock_new_window;
  EXPECT_CALL(mock_new_window.tab_list,
              OpenTab(GURL("https://two.test/"), -1, /*foreground=*/false));
  EXPECT_CALL(mock_new_window.tab_list,
              OpenTab(GURL("https://three.test/"), -1, /*foreground=*/false));

  OpenBookmarksAndroid(web_contents_.get(), {node1, node2, node3},
                       ui::mojom::WindowOpenDisposition::kNewWindow,
                       /*open_in_group=*/false);

  EXPECT_TRUE(mock_new_window.creator_called);
  EXPECT_EQ(BrowserWindowInterface::TYPE_NORMAL, mock_new_window.captured_type);
  EXPECT_TRUE(mock_new_window.captured_from_user_gesture);
  EXPECT_EQ(profile_.get(), mock_new_window.captured_profile);
  ASSERT_NE(nullptr, mock_new_window.captured_web_contents);
  ASSERT_NE(
      nullptr,
      mock_new_window.captured_web_contents->GetController().GetVisibleEntry());
  EXPECT_EQ(GURL("https://one.test/"),
            mock_new_window.captured_web_contents->GetController()
                .GetVisibleEntry()
                ->GetURL());
  // Ensure no URLs were opened in the original window.
  EXPECT_TRUE(delegate_.opened_urls().empty());
}

// Verifies that `kNewWindow` from an Incognito profile creates a single new
// Incognito window via `CreateBrowserWindow()`.
TEST_F(BookmarksUiAndroidTest,
       NewWindow_FromIncognitoProfileUsesCreateBrowserWindow) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  RecordingWebContentsDelegate otr_delegate;
  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  otr_web_contents->SetDelegate(&otr_delegate);

  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node1 =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));
  const BookmarkNode* node2 =
      bookmark_model_->AddURL(bar, 1, u"Two", GURL("https://two.test/"));

  ScopedMockNewWindow mock_new_window;
  EXPECT_CALL(mock_new_window.tab_list,
              OpenTab(GURL("https://two.test/"), -1, /*foreground=*/false));

  OpenBookmarksAndroid(otr_web_contents.get(), {node1, node2},
                       ui::mojom::WindowOpenDisposition::kNewWindow,
                       /*open_in_group=*/false);

  EXPECT_TRUE(mock_new_window.creator_called);
  EXPECT_EQ(otr_profile, mock_new_window.captured_profile);
  ASSERT_NE(nullptr, mock_new_window.captured_web_contents);
  ASSERT_NE(
      nullptr,
      mock_new_window.captured_web_contents->GetController().GetVisibleEntry());
  EXPECT_EQ(GURL("https://one.test/"),
            mock_new_window.captured_web_contents->GetController()
                .GetVisibleEntry()
                ->GetURL());
  EXPECT_TRUE(otr_delegate.opened_urls().empty());
}

// Verifies that `OpenBookmarksAndroid()` checks
// `GetBrowserWindowCreationStatusForProfile()` before invoking
// `CreateBrowserWindow()`.
TEST_F(BookmarksUiAndroidTest, NewWindow_RespectsBrowserWindowCreationStatus) {
  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));

  // Forcing Incognito makes regular browser window creation unsuitable.
  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(policy::IncognitoModeAvailability::kForced)));

  ScopedMockNewWindow mock_new_window(/*return_window=*/false);

  OpenBookmarksAndroid(web_contents_.get(), {node},
                       ui::mojom::WindowOpenDisposition::kNewWindow,
                       /*open_in_group=*/false);
  EXPECT_FALSE(mock_new_window.creator_called);
  EXPECT_TRUE(delegate_.opened_urls().empty());
}

// Verifies that `OpenBookmarksAndroid()` does not require a `TabModel` outside
// `open_in_group`, skips null nodes safely, and ignores unsupported
// dispositions.
TEST_F(BookmarksUiAndroidTest,
       WorksWithoutTabModelSkipsNullNodesAndIgnoresUnsupportedDispositions) {
  TabModelList::RemoveTabModel(tab_model_.get());
  tab_model_.reset();

  const BookmarkNode* bar = bookmark_model_->bookmark_bar_node();
  const BookmarkNode* node =
      bookmark_model_->AddURL(bar, 0, u"One", GURL("https://one.test/"));

  // Unsupported dispositions (including `kNewSplitView` on Android) are ignored
  // safely.
  OpenBookmarksAndroid(web_contents_.get(), {node},
                       ui::mojom::WindowOpenDisposition::kUnknown,
                       /*open_in_group=*/false);
  OpenBookmarksAndroid(web_contents_.get(), {node},
                       ui::mojom::WindowOpenDisposition::kIgnoreAction,
                       /*open_in_group=*/false);
  OpenBookmarksAndroid(web_contents_.get(), {node},
                       ui::mojom::WindowOpenDisposition::kNewSplitView,
                       /*open_in_group=*/false);
  EXPECT_TRUE(delegate_.opened_urls().empty());

  // `open_in_group` without a `TabModel` is a safe no-op.
  OpenBookmarksAndroid(web_contents_.get(), {node},
                       ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                       /*open_in_group=*/true);
  EXPECT_TRUE(delegate_.opened_urls().empty());

  // `kCurrentTab` without a `TabModel` still works and skips null nodes.
  OpenBookmarksAndroid(web_contents_.get(), {nullptr, node},
                       ui::mojom::WindowOpenDisposition::kCurrentTab,
                       /*open_in_group=*/false);
  ASSERT_EQ(1u, delegate_.opened_urls().size());
  EXPECT_EQ(GURL("https://one.test/"), delegate_.opened_urls()[0].url);
}

class BookmarksServiceHolderTest : public ::testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(BookmarksServiceHolderTest, AlreadyLoadedModelBindsImmediately) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                            BookmarkModelFactory::GetDefaultFactory());
  std::unique_ptr<TestingProfile> profile = builder.Build();
  BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile.get());
  test::WaitForBookmarkModelToLoad(model);

  BookmarksServiceHolder holder(profile.get());
  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote;
  holder.Accept(remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<
      bookmarks_api::mojom::BookmarksService::GetBookmarksResult>
      future;
  remote->GetBookmarks(future.GetCallback());
  EXPECT_TRUE(future.Get().has_value());
}

TEST_F(BookmarksServiceHolderTest, UnloadedModelQueuesAndFlushesOnLoad) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      BookmarkModelFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<BookmarkModel>(
                std::make_unique<TestBookmarkClient>());
          }));
  std::unique_ptr<TestingProfile> profile = builder.Build();
  BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile.get());
  ASSERT_TRUE(model);
  ASSERT_FALSE(model->loaded());

  BookmarksServiceHolder holder(profile.get());
  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote1;
  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote2;
  holder.Accept(remote1.BindNewPipeAndPassReceiver());
  holder.Accept(remote2.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(remote1.is_connected());
  EXPECT_TRUE(remote2.is_connected());

  // Loading the model flushes both queued receivers.
  model->LoadEmptyForTest();

  base::test::TestFuture<
      bookmarks_api::mojom::BookmarksService::GetBookmarksResult>
      future1;
  base::test::TestFuture<
      bookmarks_api::mojom::BookmarksService::GetBookmarksResult>
      future2;
  remote1->GetBookmarks(future1.GetCallback());
  remote2->GetBookmarks(future2.GetCallback());
  EXPECT_TRUE(future1.Get().has_value());
  EXPECT_TRUE(future2.Get().has_value());
}

TEST_F(BookmarksServiceHolderTest,
       BookmarkModelBeingDeletedTearsDownAndRejectsSubsequentAccept) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                            BookmarkModelFactory::GetDefaultFactory());
  std::unique_ptr<TestingProfile> profile = builder.Build();
  BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile.get());
  test::WaitForBookmarkModelToLoad(model);

  auto holder = std::make_unique<BookmarksServiceHolder>(profile.get());
  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote1;
  holder->Accept(remote1.BindNewPipeAndPassReceiver());
  base::test::TestFuture<
      bookmarks_api::mojom::BookmarksService::GetBookmarksResult>
      future;
  remote1->GetBookmarks(future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());

  // Destroying the profile destroys `BookmarkModel` and triggers
  // `BookmarkModelBeingDeleted()` while `holder` is still alive.
  profile.reset();
  remote1.FlushForTesting();
  EXPECT_FALSE(remote1.is_connected());

  // Subsequent `Accept()` calls after model teardown drop receivers cleanly.
  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote2;
  holder->Accept(remote2.BindNewPipeAndPassReceiver());
  remote2.FlushForTesting();
  EXPECT_FALSE(remote2.is_connected());
}

TEST_F(BookmarksServiceHolderTest, NullModelAndNullProfileSafelyNoOp) {
  // Default `TestingProfile` has no `BookmarkModel` factory installed.
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();
  ASSERT_EQ(nullptr, BookmarkModelFactory::GetForBrowserContext(profile.get()));

  BookmarksServiceHolder holder(profile.get());
  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote;
  holder.Accept(remote.BindNewPipeAndPassReceiver());
  remote.FlushForTesting();
  EXPECT_FALSE(remote.is_connected());

  BookmarksServiceHolder null_profile_holder(nullptr);
  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote2;
  null_profile_holder.Accept(remote2.BindNewPipeAndPassReceiver());
  remote2.FlushForTesting();
  EXPECT_FALSE(remote2.is_connected());
}

}  // namespace
}  // namespace bookmarks
