// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/tab_groups/tab_groups_api.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "components/data_sharing/public/features.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/sync/base/collaboration_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/test_event_router_observer.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension_builder.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/extensions/api/tab_groups/tab_groups_event_router.h"
#include "chrome/browser/extensions/api/tab_groups/tab_groups_event_router_factory.h"
#include "chrome/browser/extensions/api/tabs/tabs_api.h"
#include "chrome/browser/extensions/api/tabs/tabs_constants.h"
#include "chrome/browser/extensions/api/tabs/tabs_windows_api.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/extensions/api/tabs.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/event_dispatcher.mojom-forward.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

// NOTE: While the tests in this file appear like they could be unit tests, they
// use browser windows and tabs. As such they need to be browser tests. See
// docs/chrome_browser_design_principles.md. This also makes them easier to port
// to desktop Android.

namespace extensions {
namespace {

using tab_groups::TabGroupId;

base::ListValue RunTabGroupsQueryFunction(
    content::BrowserContext* browser_context,
    const Extension* extension,
    const std::string& query_info) {
  auto function = base::MakeRefCounted<TabGroupsQueryFunction>();
  function->set_extension(extension);
  std::optional<base::Value> value =
      api_test_utils::RunFunctionAndReturnSingleResult(
          function.get(), query_info, browser_context,
          api_test_utils::FunctionMode::kNone);
  return std::move(*value).TakeList();
}

base::DictValue RunTabGroupsGetFunction(
    content::BrowserContext* browser_context,
    const Extension* extension,
    const std::string& args) {
  auto function = base::MakeRefCounted<TabGroupsGetFunction>();
  function->set_extension(extension);
  std::optional<base::Value> value =
      api_test_utils::RunFunctionAndReturnSingleResult(
          function.get(), args, browser_context,
          api_test_utils::FunctionMode::kNone);
  return std::move(*value).TakeDict();
}

// Creates an extension with "tabGroups" permission.
scoped_refptr<const Extension> CreateTabGroupsExtension() {
  return ExtensionBuilder("Extension with tabGroups permission")
      .AddAPIPermission("tabGroups")
      .Build();
}

tab_groups::SavedTabGroup CreateSavedTabGroupFromLocalId(
    TabGroupId group_id,
    TabListInterface* tab_list) {
  std::optional<tab_groups::TabGroupVisualData> visual_data =
      tab_list->GetTabGroupVisualData(group_id);
  CHECK(visual_data);

#if BUILDFLAG(IS_ANDROID)
  tab_groups::LocalTabGroupID local_id = group_id.token();
#else
  tab_groups::LocalTabGroupID local_id = group_id;
#endif

  tab_groups::SavedTabGroup saved_group(visual_data->title(),
                                        visual_data->color(), {}, std::nullopt,
                                        std::nullopt, local_id);

  gfx::Range tabs_range = tab_list->GetTabGroupTabIndices(group_id);
  for (size_t i = tabs_range.start(); i < tabs_range.end(); ++i) {
    tabs::TabInterface* tab = tab_list->GetTab(i);
    content::WebContents* contents = tab->GetContents();
    tab_groups::SavedTabGroupTab saved_tab(
        contents->GetVisibleURL(), contents->GetTitle(),
        saved_group.saved_guid(), std::nullopt);
    saved_tab.SetLocalTabID(ExtensionTabUtil::GetTabId(contents));
    saved_group.AddTabLocally(std::move(saved_tab));
  }

  return saved_group;
}

// Closes all tabs in `tab_list`.
void CloseAllTabs(TabListInterface* tab_list) {
  for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
    tab->Close();
  }
}

class TabGroupsApiBrowserTest : public ExtensionBrowserTest {
 public:
  TabGroupsApiBrowserTest() = default;
  TabGroupsApiBrowserTest(const TabGroupsApiBrowserTest&) = delete;
  TabGroupsApiBrowserTest& operator=(const TabGroupsApiBrowserTest&) = delete;
  ~TabGroupsApiBrowserTest() override = default;

  // ExtensionBrowserTest:
  void SetUpOnMainThread() override {
    ExtensionBrowserTest::SetUpOnMainThread();

    // Browser tests start with one tab open.
    auto* tab_list = TabListInterface::From(browser_window_interface());
    tabs::TabInterface* initial_tab = tab_list->GetTab(0);
    ASSERT_TRUE(initial_tab);
    web_contents_.push_back(initial_tab->GetContents()->GetWeakPtr());

    // Add several tabs to the browser and get their web contents.
    constexpr int kNumTabs = 5;
    for (int i = 0; i < kNumTabs; ++i) {
      content::RenderFrameHost* render_frame_host =
          NavigateToURLInNewTab(GURL("about:blank"));
      content::WebContents* contents =
          content::WebContents::FromRenderFrameHost(render_frame_host);
      web_contents_.push_back(contents->GetWeakPtr());
    }

    // Wait for the TabGroupSyncService to properly initialize before making any
    // changes to tab groups. This is not used on Android.
#if !BUILDFLAG(IS_ANDROID)
    auto observer =
        std::make_unique<tab_groups::TabGroupSyncServiceInitializedObserver>(
            tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile()));
    ASSERT_TRUE(observer->Wait());
#endif
  }
  void TearDownOnMainThread() override {
    web_contents_.clear();

    // Close all tabs.
    auto* tab_list = TabListInterface::From(browser_window_interface());
    for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
      tab->Close();
    }
    ExtensionBrowserTest::TearDownOnMainThread();
  }

  content::WebContents* web_contents(int index) {
    return web_contents_[index].get();
  }

  // Returns whether tab groups are supported by the test's main window.
  // Used as a utility function to reduce line wrapping.
  bool SupportsTabGroups() {
    return ExtensionTabUtil::SupportsTabGroups(browser_window_interface());
  }

  // Creates a tab group out of existing tabs at `tab_indices`. CHECKs that the
  // group ID exists so that callers don't have to do it.
  TabGroupId CreateTabGroup(const std::vector<int>& tab_indices) {
    auto* tab_list = TabListInterface::From(browser_window_interface());
    std::vector<tabs::TabHandle> tabs;
    for (int index : tab_indices) {
      tabs.push_back(tab_list->GetTab(index)->GetHandle());
    }
    std::optional<TabGroupId> group = tab_list->CreateTabGroup(tabs);
    CHECK(group);
    return *group;
  }

 private:
  // The original web contentses in order.
  std::vector<base::WeakPtr<content::WebContents>> web_contents_;
};

// TODO(crbug.com/405219902): Port to desktop Android.
#if BUILDFLAG(ENABLE_EXTENSIONS)
// Tests querying on a TabStripModel that doesn't support tab groups.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest,
                       TabStripModelWithNoTabGroupFails) {
  // Create a new window that doesn't support groups. App windows don't allow
  // tab groups.
  BrowserWindowInterface* browser2 = CreateBrowserForApp("some app", profile());
  ui_test_utils::DeprecatedFakeActivateBrowser(browser2);

  ASSERT_FALSE(browser2->GetTabStripModel()->SupportsTabGroups());

  // Add a few tabs.
  TabStripModel* tab_strip_model2 = browser2->GetTabStripModel();
  constexpr int kNumTabs2 = 3;
  for (int i = 0; i < kNumTabs2; ++i) {
    ASSERT_TRUE(AddTabAtIndexToBrowser(browser2, 0, GURL("about:blank"),
                                       ui::PAGE_TRANSITION_LINK));
  }

  // Create an extension and test that the tab group query method skips the
  // unsupported tab strip without throwing an error.
  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  const char* kTitleQueryInfo = R"([{"title": "Sample title"}])";
  base::ListValue groups_list =
      RunTabGroupsQueryFunction(profile(), extension.get(), kTitleQueryInfo);

  ASSERT_EQ(0u, groups_list.size());

  tab_strip_model2->CloseAllTabs();
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// Test that querying groups by title returns the correct groups.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsQueryTitle) {
  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  ASSERT_TRUE(SupportsTabGroups());

  TabListInterface* tab_list =
      TabListInterface::From(browser_window_interface());
  ASSERT_TRUE(tab_list);

  // Create 3 groups with different titles.
  const tab_groups::TabGroupColorId color = tab_groups::TabGroupColorId::kGrey;

  TabGroupId group1 = CreateTabGroup({0});
  tab_groups::TabGroupVisualData visual_data1(u"Sample title", color);
  tab_list->SetTabGroupVisualData(group1, visual_data1);

  TabGroupId group2 = CreateTabGroup({1});
  tab_groups::TabGroupVisualData visual_data2(u"Sample title suffixed", color);
  tab_list->SetTabGroupVisualData(group2, visual_data2);

  TabGroupId group3 = CreateTabGroup({2});
  tab_groups::TabGroupVisualData visual_data3(u"Prefixed Sample title", color);
  tab_list->SetTabGroupVisualData(group3, visual_data3);

  // Query by title and verify results.
  const char* kTitleQueryInfo = R"([{"title": "Sample title"}])";
  base::ListValue groups_list =
      RunTabGroupsQueryFunction(profile(), extension.get(), kTitleQueryInfo);
  ASSERT_EQ(1u, groups_list.size());

  const base::Value& group_info = groups_list[0];
  ASSERT_TRUE(group_info.is_dict());
  EXPECT_EQ(ExtensionTabUtil::GetGroupId(group1),
            *group_info.GetDict().FindInt("id"));
}

// Test that querying groups by color returns the correct groups.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsQueryColor) {
  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  ASSERT_TRUE(SupportsTabGroups());

  TabListInterface* tab_list =
      TabListInterface::From(browser_window_interface());
  ASSERT_TRUE(tab_list);

  // Create 3 groups with different colors.
  TabGroupId group1 = CreateTabGroup({0});
  tab_groups::TabGroupVisualData visual_data1(
      std::u16string(), tab_groups::TabGroupColorId::kGrey);
  tab_list->SetTabGroupVisualData(group1, visual_data1);

  TabGroupId group2 = CreateTabGroup({1});
  tab_groups::TabGroupVisualData visual_data2(
      std::u16string(), tab_groups::TabGroupColorId::kRed);
  tab_list->SetTabGroupVisualData(group2, visual_data2);

  TabGroupId group3 = CreateTabGroup({2});
  tab_groups::TabGroupVisualData visual_data3(
      std::u16string(), tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(group3, visual_data3);

  // Query by color and verify results.
  const char* kColorQueryInfo = R"([{"color": "blue"}])";
  base::ListValue groups_list =
      RunTabGroupsQueryFunction(profile(), extension.get(), kColorQueryInfo);
  ASSERT_EQ(1u, groups_list.size());

  const base::Value& group_info = groups_list[0];
  ASSERT_EQ(base::Value::Type::DICT, group_info.type());
  EXPECT_EQ(ExtensionTabUtil::GetGroupId(group3),
            *group_info.GetDict().FindInt("id"));
}

class SharedTabGroupExtensionsBrowserTest : public TabGroupsApiBrowserTest {
 public:
  SharedTabGroupExtensionsBrowserTest() {
    feature_list_.InitAndEnableFeature(
        data_sharing::features::kDataSharingFeature);
  }

  void ShareTabGroup(const TabGroupId& group_id,
                     const syncer::CollaborationId& collaboration_id) {
    tab_groups::TabGroupSyncService* service =
        static_cast<tab_groups::TabGroupSyncService*>(
            tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile()));
#if BUILDFLAG(IS_ANDROID)
    // TabGroupSyncService uses a different type on Android.
    const base::Token local_id = group_id.token();
#else
    const TabGroupId local_id = group_id;
#endif
    service->MakeTabGroupSharedForTesting(local_id, collaboration_id);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Test that querying groups by color returns the correct groups.
IN_PROC_BROWSER_TEST_F(SharedTabGroupExtensionsBrowserTest,
                       TabGroupsQueryShared) {
  ASSERT_TRUE(SupportsTabGroups());

  // Create a group that is unshared.
  TabGroupId group1 = CreateTabGroup({0});
  tab_groups::TabGroupVisualData visual_data1(
      std::u16string(), tab_groups::TabGroupColorId::kGrey);
  GetTabListInterface()->SetTabGroupVisualData(group1, visual_data1);

  const char* not_shared_query = R"([{"shared": false}])";
  const char* shared_query = R"([{"shared": true}])";

  {  // Query unshared groups.
    scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

    base::ListValue groups_list =
        RunTabGroupsQueryFunction(profile(), extension.get(), not_shared_query);
    ASSERT_EQ(1u, groups_list.size());

    const base::Value& group_info = groups_list[0];
    ASSERT_EQ(base::Value::Type::DICT, group_info.type());
    EXPECT_EQ(ExtensionTabUtil::GetGroupId(group1),
              *group_info.GetDict().FindInt("id"));
  }

  {  // Query shared groups.
    scoped_refptr<const Extension> extension = CreateTabGroupsExtension();
    base::ListValue groups_list =
        RunTabGroupsQueryFunction(profile(), extension.get(), shared_query);
    ASSERT_EQ(0u, groups_list.size());
  }

  ShareTabGroup(group1, syncer::CollaborationId("collaboration_id_1"));

  {  // Query unshared groups.
    scoped_refptr<const Extension> extension = CreateTabGroupsExtension();
    base::ListValue groups_list =
        RunTabGroupsQueryFunction(profile(), extension.get(), not_shared_query);
    ASSERT_EQ(0u, groups_list.size());
  }

  {  // Query shared groups.
    scoped_refptr<const Extension> extension = CreateTabGroupsExtension();
    base::ListValue groups_list =
        RunTabGroupsQueryFunction(profile(), extension.get(), shared_query);
    ASSERT_EQ(1u, groups_list.size());

    const base::Value& group_info = groups_list[0];
    ASSERT_EQ(base::Value::Type::DICT, group_info.type());
    EXPECT_EQ(ExtensionTabUtil::GetGroupId(group1),
              *group_info.GetDict().FindInt("id"));
  }
}

// Test that getting a group returns the correct metadata.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsGetSuccess) {
  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  ASSERT_TRUE(SupportsTabGroups());

  // Create a group.
  TabGroupId group = CreateTabGroup({0, 1});

  // Set the visual data.
  auto* tab_list = TabListInterface::From(browser_window_interface());
  tab_groups::TabGroupVisualData visual_data(
      u"Title", tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(group, visual_data);
  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Use the TabGroupsGetFunction to get the group object.
  constexpr char kFormatArgs[] = R"([%d])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  base::DictValue group_info =
      RunTabGroupsGetFunction(profile(), extension.get(), args);

  EXPECT_EQ(group_id, *group_info.FindInt("id"));
  EXPECT_EQ("Title", *group_info.FindString("title"));
}

// Test that tabGroups.get() fails on a nonexistent group.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsGetError) {
  ASSERT_TRUE(SupportsTabGroups());
  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Try to get a non-existent group and expect an error.
  auto function = base::MakeRefCounted<TabGroupsGetFunction>();
  function->set_extension(extension);
  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), "[0]", profile(), api_test_utils::FunctionMode::kNone);
  EXPECT_EQ("No group with id: 0.", error);
}

// Test that updating group metadata works as expected.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsUpdateSuccess) {
  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  ASSERT_TRUE(SupportsTabGroups());

  // Create a group.
  TabGroupId group = CreateTabGroup({0, 1});

  // Set the visual data.
  auto* tab_list = TabListInterface::From(browser_window_interface());
  tab_groups::TabGroupVisualData visual_data(
      u"Initial title", tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(group, visual_data);
  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Use the TabGroupsUpdateFunction to update the title and color.
  auto function = base::MakeRefCounted<TabGroupsUpdateFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] =
      R"([%d, {"title": "New title", "color": "red"}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  ASSERT_TRUE(api_test_utils::RunFunction(function.get(), args, profile(),
                                          api_test_utils::FunctionMode::kNone));

  // Verify the new group metadata.
  std::optional<tab_groups::TabGroupVisualData> new_visual_data =
      tab_list->GetTabGroupVisualData(group);
  ASSERT_TRUE(new_visual_data);
  EXPECT_EQ(new_visual_data->title(), u"New title");
  EXPECT_EQ(new_visual_data->color(), tab_groups::TabGroupColorId::kRed);
}

// Test that tabGroups.update() fails on a nonexistent group.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsUpdateError) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Try to update a non-existent group and expect an error.
  auto function = base::MakeRefCounted<TabGroupsUpdateFunction>();
  function->set_extension(extension);
  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), "[0, {}]", profile(),
      api_test_utils::FunctionMode::kNone);
  EXPECT_EQ("No group with id: 0.", error);
}

// Test that tabGroups.update() passes on a saved group.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsUpdateSavedTab) {
  ASSERT_TRUE(SupportsTabGroups());

  // Create a group.
  TabGroupId group = CreateTabGroup({0, 1, 2});
  tab_groups::TabGroupVisualData visual_data(
      u"Initial title", tab_groups::TabGroupColorId::kBlue);
  TabListInterface* tab_list = GetTabListInterface();
  tab_list->SetTabGroupVisualData(group, visual_data);

  tab_groups::TabGroupSyncService* saved_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(saved_service);
  saved_service->AddGroup(CreateSavedTabGroupFromLocalId(group, tab_list));

  int group_id = ExtensionTabUtil::GetGroupId(group);
#if BUILDFLAG(IS_ANDROID)
  ASSERT_TRUE(saved_service->GetGroup(group.token()));
#else
  ASSERT_TRUE(saved_service->GetGroup(group));
#endif

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Update the group, visual metadata, it should pass.
  auto function = base::MakeRefCounted<TabGroupsUpdateFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] =
      R"([%d, {"title": "another title", "color": "red"}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  EXPECT_TRUE(api_test_utils::RunFunction(function.get(), args, profile(),
                                          api_test_utils::FunctionMode::kNone));

  // Check that values were updated.
  std::optional<tab_groups::TabGroupVisualData> new_visual_data =
      tab_list->GetTabGroupVisualData(group);
  ASSERT_TRUE(new_visual_data);
  EXPECT_EQ(u"another title", new_visual_data->title());
  EXPECT_EQ(tab_groups::TabGroupColorId::kRed, new_visual_data->color());
}

// Test that moving a group to the right results in the correct tab order.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsMoveRight) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Create a group with multiple tabs.
  TabGroupId group = CreateTabGroup({1, 2, 3});
  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Use the TabGroupsMoveFunction to move the group to index 2.
  auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d, {"index": 2}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  ASSERT_TRUE(api_test_utils::RunFunction(function.get(), args, profile(),
                                          api_test_utils::FunctionMode::kNone));

  TabListInterface* tab_list = GetTabListInterface();
  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contents(0));
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contents(4));
  EXPECT_EQ(tab_list->GetTab(2)->GetContents(), web_contents(1));
  EXPECT_EQ(tab_list->GetTab(3)->GetContents(), web_contents(2));
  EXPECT_EQ(tab_list->GetTab(4)->GetContents(), web_contents(3));
  EXPECT_EQ(tab_list->GetTab(5)->GetContents(), web_contents(5));

  EXPECT_EQ(group, tab_list->GetTab(2)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(3)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(4)->GetGroup().value());
}

// Test that moving a group to the right of another group results in the
// correct tab order.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest,
                       TabGroupsMoveAdjacentGroupRight) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Create a group with multiple tabs.
  TabGroupId group = CreateTabGroup({1, 2, 3});
  TabGroupId group_2 = CreateTabGroup({4, 5});

  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Use the TabGroupsMoveFunction to move the group to index 3.
  auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d, {"index": 3}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  ASSERT_TRUE(api_test_utils::RunFunction(function.get(), args, profile(),
                                          api_test_utils::FunctionMode::kNone));

  TabListInterface* tab_list = GetTabListInterface();
  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contents(0));
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contents(4));
  EXPECT_EQ(tab_list->GetTab(2)->GetContents(), web_contents(5));
  EXPECT_EQ(tab_list->GetTab(3)->GetContents(), web_contents(1));
  EXPECT_EQ(tab_list->GetTab(4)->GetContents(), web_contents(2));
  EXPECT_EQ(tab_list->GetTab(5)->GetContents(), web_contents(3));

  EXPECT_EQ(group_2, tab_list->GetTab(1)->GetGroup().value());
  EXPECT_EQ(group_2, tab_list->GetTab(2)->GetGroup().value());

  EXPECT_EQ(group, tab_list->GetTab(3)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(4)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(5)->GetGroup().value());
}

// Test that moving a group to the middle of another group fails.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest,
                       TabGroupsMoveGroupCannotMoveToTheMiddleOfAGroup) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Create a group with multiple tabs.
  TabGroupId group = CreateTabGroup({1, 2});
  TabGroupId group_2 = CreateTabGroup({4, 5});

  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Use the TabGroupsMoveFunction to move the group to index 3.
  auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d, {"index": 3}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  EXPECT_FALSE(api_test_utils::RunFunction(
      function.get(), args, profile(), api_test_utils::FunctionMode::kNone));

  TabListInterface* tab_list = GetTabListInterface();
  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contents(0));
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contents(1));
  EXPECT_EQ(tab_list->GetTab(2)->GetContents(), web_contents(2));
  EXPECT_EQ(tab_list->GetTab(3)->GetContents(), web_contents(3));
  EXPECT_EQ(tab_list->GetTab(4)->GetContents(), web_contents(4));
  EXPECT_EQ(tab_list->GetTab(5)->GetContents(), web_contents(5));

  EXPECT_EQ(group, tab_list->GetTab(1)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(2)->GetGroup().value());
  EXPECT_EQ(group_2, tab_list->GetTab(4)->GetGroup().value());
  EXPECT_EQ(group_2, tab_list->GetTab(5)->GetGroup().value());
}

// Test that moving a group to the left results in the correct tab order.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsMoveLeft) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Create a group with multiple tabs.
  TabGroupId group = CreateTabGroup({2, 3, 4});
  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Use the TabGroupsMoveFunction to move the group to index 0.
  auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d, {"index": 0}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  ASSERT_TRUE(api_test_utils::RunFunction(function.get(), args, profile(),
                                          api_test_utils::FunctionMode::kNone));

  TabListInterface* tab_list = GetTabListInterface();
  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contents(2));
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contents(3));
  EXPECT_EQ(tab_list->GetTab(2)->GetContents(), web_contents(4));
  EXPECT_EQ(tab_list->GetTab(3)->GetContents(), web_contents(0));
  EXPECT_EQ(tab_list->GetTab(4)->GetContents(), web_contents(1));
  EXPECT_EQ(tab_list->GetTab(5)->GetContents(), web_contents(5));

  EXPECT_EQ(group, tab_list->GetTab(0)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(1)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(2)->GetGroup().value());
}

// Test that moving a group to another window works as expected.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsMoveAcrossWindows) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Create a group with multiple tabs.
  TabGroupId group = CreateTabGroup({2, 3, 4});
  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Create a new window and add a few tabs.
  BrowserWindowInterface* browser2 =
      CreateBrowserWindowWithType(BrowserWindowInterface::TYPE_NORMAL);
  ASSERT_TRUE(ExtensionTabUtil::SupportsTabGroups(browser2));
  browser2->GetWindow()->Activate();
  int window_id2 = ExtensionTabUtil::GetWindowId(browser2);

  TabListInterface* tab_list2 = TabListInterface::From(browser2);
  ASSERT_TRUE(tab_list2);

  // CreateBrowserWindowWithType() creates zero tabs on Win/Mac/Linux, but
  // creates one tab on Android.
  // TODO(crbug.com/477611601): Reconcile this difference.
#if BUILDFLAG(IS_ANDROID)
  constexpr int kInitialTabs = 1;
#else
  constexpr int kInitialTabs = 0;
#endif
  // The target number of tabs in window 2.
  constexpr int kNumTabs2 = 3;
  for (int i = 0; i < kNumTabs2 - kInitialTabs; ++i) {
    tab_list2->OpenTab(GURL("about:blank"), /*index=*/-1);
  }
  ASSERT_EQ(kNumTabs2, tab_list2->GetTabCount());

  TabListInterface* tab_list = GetTabListInterface();
  const int initial_tab_count = tab_list->GetTabCount();

  // Use the TabGroupsMoveFunction to move the group to index 1 in the other
  // window.
  constexpr int kNumTabsMovedAcrossWindows = 3;
  auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d, {"windowId": %d, "index": 1}])";
  const std::string args =
      base::StringPrintf(kFormatArgs, group_id, window_id2);
  ASSERT_TRUE(api_test_utils::RunFunction(function.get(), args, profile(),
                                          api_test_utils::FunctionMode::kNone));

  // On some platforms (e.g. Android) tab move between windows is async, so
  // wait for the tab count and group presence to reflect the completed move
  // across windows.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return tab_list->GetTabCount() ==
               initial_tab_count - kNumTabsMovedAcrossWindows &&
           tab_list2->GetTabCount() == kNumTabs2 + kNumTabsMovedAcrossWindows &&
           tab_list2->ContainsTabGroup(group);
  }));

  ASSERT_EQ(kNumTabs2 + kNumTabsMovedAcrossWindows, tab_list2->GetTabCount());
  EXPECT_EQ(tab_list2->GetTab(1)->GetContents(), web_contents(2));
  EXPECT_EQ(tab_list2->GetTab(2)->GetContents(), web_contents(3));
  EXPECT_EQ(tab_list2->GetTab(3)->GetContents(), web_contents(4));

  EXPECT_EQ(group, tab_list2->GetTab(1)->GetGroup().value());
  EXPECT_EQ(group, tab_list2->GetTab(2)->GetGroup().value());
  EXPECT_EQ(group, tab_list2->GetTab(3)->GetGroup().value());

  // Close tabs in the second window.
  CloseAllTabs(tab_list2);

  // Close tabs in the original window.
  CloseAllTabs(tab_list);
}

// Test that a group is cannot be moved into the pinned tabs region.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsMoveToPinnedError) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  TabListInterface* tab_list = GetTabListInterface();

  // Pin the first 3 tabs.
  tab_list->PinTab(tab_list->GetTab(0)->GetHandle());
  tab_list->PinTab(tab_list->GetTab(1)->GetHandle());
  tab_list->PinTab(tab_list->GetTab(2)->GetHandle());

  // Create a group with an unpinned tab.
  TabGroupId group = CreateTabGroup({4});
  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Try to move the group to index 1 and expect an error.
  auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d, {"index": 1}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), args, profile(), api_test_utils::FunctionMode::kNone);
  EXPECT_EQ(
      "Cannot move the group to an index that is in the middle of pinned tabs.",
      error);
}

// Test that a group cannot be moved into the middle of another group.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest,
                       TabGroupsMoveToOtherGroupError) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Create two tab groups, one with multiple tabs and the other to move.
  CreateTabGroup({0, 1, 2});
  TabGroupId group = CreateTabGroup({4});
  int group_id = ExtensionTabUtil::GetGroupId(group);

  // Try to move the second group to index 1 and expect an error.
  auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d, {"index": 1}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id);
  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), args, profile(), api_test_utils::FunctionMode::kNone);
  EXPECT_EQ(
      "Cannot move the group to an index that is in the middle of another "
      "group.",
      error);
}

// Test that tab groups aren't edited while dragging.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, IsTabStripEditable) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();
  int group_id = ExtensionTabUtil::GetGroupId(CreateTabGroup({0}));
  const std::string args =
      base::StringPrintf(R"([%d, {"index": %d}])", group_id, 1);

  EXPECT_TRUE(ExtensionTabUtil::IsTabStripEditable(*profile()));

  // Succeed moving group when tab strip is editable.
  {
    auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
    function->set_extension(extension);
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));
  }

  // Make tab strip uneditable.
  base::AutoReset<bool> disable_tab_list_editing =
      ExtensionTabUtil::DisableTabListEditingForTesting();

  // Succeed querying group when tab strip is not editable.
  {
    const char* query_args = R"([{"title": "Sample title"}])";
    auto function = base::MakeRefCounted<TabGroupsQueryFunction>();
    function->set_extension(extension);
    EXPECT_TRUE(
        api_test_utils::RunFunction(function.get(), query_args, profile(),
                                    api_test_utils::FunctionMode::kNone));
  }

  // Gracefully cancel group tab drag if tab strip isn't editable.
  {
    auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
    function->set_extension(extension);
    std::string error = api_test_utils::RunFunctionAndReturnError(
        function.get(), args, profile());
    EXPECT_EQ(ExtensionTabUtil::kTabStripNotEditableError, error);
  }
}

// Test that moving a group within the same window but specifying the window id
// does not cause unexpected behavior.
IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest,
                       TabGroupsMoveGroupWithinSameWindowWithWindowId) {
  ASSERT_TRUE(SupportsTabGroups());

  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();

  // Create a group with multiple tabs.
  TabGroupId group = CreateTabGroup({1, 2, 3});
  int group_id = ExtensionTabUtil::GetGroupId(group);
  int window_id = ExtensionTabUtil::GetWindowId(browser_window_interface());

  // Move the group to index 1, specifying the current window id.
  auto function = base::MakeRefCounted<TabGroupsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d, {"windowId": %d, "index": 1}])";
  const std::string args = base::StringPrintf(kFormatArgs, group_id, window_id);
  ASSERT_TRUE(api_test_utils::RunFunction(function.get(), args, profile(),
                                          api_test_utils::FunctionMode::kNone));

  // Verify the tabs are in the correct order.The group should now be at
  // index 1.
  TabListInterface* tab_list = GetTabListInterface();
  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contents(0));
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contents(1));
  EXPECT_EQ(tab_list->GetTab(2)->GetContents(), web_contents(2));
  EXPECT_EQ(tab_list->GetTab(3)->GetContents(), web_contents(3));
  EXPECT_EQ(tab_list->GetTab(4)->GetContents(), web_contents(4));
  EXPECT_EQ(tab_list->GetTab(5)->GetContents(), web_contents(5));

  // Verify that the group is still associated with the correct tabs.
  EXPECT_EQ(group, tab_list->GetTab(1)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(2)->GetGroup().value());
  EXPECT_EQ(group, tab_list->GetTab(3)->GetGroup().value());

  CloseAllTabs(tab_list);
}

IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsOnCreated) {
  ASSERT_TRUE(SupportsTabGroups());

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));

  CreateTabGroup({1, 2, 3});

  EXPECT_EQ(2u, event_observer.events().size());
  EXPECT_TRUE(
      event_observer.events().contains(api::tab_groups::OnCreated::kEventName));
  EXPECT_TRUE(
      event_observer.events().contains(api::tab_groups::OnUpdated::kEventName));
}

IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsOnUpdated) {
  ASSERT_TRUE(SupportsTabGroups());

  TabGroupId group = CreateTabGroup({1, 2, 3});

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));

  tab_groups::TabGroupVisualData visual_data(u"Title",
                                             tab_groups::TabGroupColorId::kRed);
  GetTabListInterface()->SetTabGroupVisualData(group, visual_data);

  EXPECT_EQ(1u, event_observer.events().size());
  EXPECT_TRUE(
      event_observer.events().contains(api::tab_groups::OnUpdated::kEventName));
}

IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsOnRemoved) {
  ASSERT_TRUE(SupportsTabGroups());

  CreateTabGroup({1});

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));

  tabs::TabInterface* tab = GetTabListInterface()->GetTab(1);
  ASSERT_TRUE(tab);

  // Close the tab, which will also close the group.
  tab->Close();

  EXPECT_EQ(1u, event_observer.events().size());
  EXPECT_TRUE(
      event_observer.events().contains(api::tab_groups::OnRemoved::kEventName));
}

IN_PROC_BROWSER_TEST_F(TabGroupsApiBrowserTest, TabGroupsOnMoved) {
  ASSERT_TRUE(SupportsTabGroups());

  tab_groups::TabGroupId group = CreateTabGroup({1, 2, 3});

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));

  GetTabListInterface()->MoveGroupTo(group, 0);

  EXPECT_EQ(1u, event_observer.events().size());
  EXPECT_TRUE(
      event_observer.events().contains(api::tab_groups::OnMoved::kEventName));
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
class RemovalLockObserver : public TabStripModelObserver {
 public:
  explicit RemovalLockObserver(TabStripModel* model) : model_(model) {
    model_->AddObserver(this);
  }

  base::ScopedClosureRunner& lock() { return lock_; }

  // TabStripModelObserver:
  void OnTabGroupFocusChanged(
      std::optional<TabGroupId> new_focused_group_id,
      std::optional<TabGroupId> old_focused_group_id) override {
    if (!new_focused_group_id && old_focused_group_id) {
      lock_ = model_->TakeEphemeralGroupRemovalLock(*old_focused_group_id);
    }
  }

 private:
  raw_ptr<TabStripModel> model_;
  base::ScopedClosureRunner lock_;
};

using api_test_utils::FunctionMode;
using testing::ElementsAre;
using testing::IsEmpty;
using testing::UnorderedElementsAre;

// Records tabGroups.*, tabs.onDetached/onAttached, and tabs.onUpdated groupId
// events at dispatch time so callbacks never read destroyed WebContents.
class GroupEventRecorder : public EventRouter::TestObserver {
 public:
  GroupEventRecorder(content::BrowserContext& context,
                     const Extension& extension)
      : context_(context), extension_(extension) {
    TabsWindowsAPI::Get(
        Profile::FromBrowserContext(&context)->GetOriginalProfile())
        ->InitTabsEventRouter();
    observation_.Observe(EventRouter::Get(&context));
  }

  void Clear() {
    group_events_.clear();
    tab_events_.clear();
  }
  const std::vector<std::string>& group_events() const { return group_events_; }
  const std::vector<std::string>& tab_events() const { return tab_events_; }

  // EventRouter::TestObserver:
  void OnWillDispatchEvent(const Event& event) override {
    if (event.event_name.starts_with("tabGroups.")) {
      EXPECT_EQ(&context_.get(), event.restrict_to_browser_context);
      const base::DictValue& d = event.args()[0].GetDict();
      const auto* title = d.FindString("title");
      const auto* color = d.FindString("color");
      group_events_.push_back(base::StringPrintf(
          "%s:%d:%s:%s", event.event_name.substr(10).c_str(),
          d.FindInt("id").value_or(-1), title ? title->c_str() : "",
          color ? color->c_str() : ""));
    } else if (event.event_name == api::tabs::OnDetached::kEventName ||
               event.event_name == api::tabs::OnAttached::kEventName) {
      EXPECT_EQ(&context_.get(), event.restrict_to_browser_context);
      const bool detached =
          event.event_name == api::tabs::OnDetached::kEventName;
      const char* key = detached ? "oldWindowId" : "newWindowId";
      tab_events_.push_back(base::StringPrintf(
          "%s:%d:%d", detached ? "detached" : "attached",
          event.args()[0].GetInt(),
          event.args()[1].GetDict().FindInt(key).value_or(-2)));
    } else if (event.event_name == api::tabs::OnUpdated::kEventName &&
               event.will_dispatch_callback) {
      std::optional<base::ListValue> args;
      mojom::EventFilteringInfoPtr info;
      if (!event.will_dispatch_callback.Run(
              &context_.get(), mojom::ContextType::kUnprivilegedExtension,
              &extension_.get(), nullptr, args, info, nullptr) ||
          !args || args->size() < 3u) {
        return;
      }
      if (std::optional<int> group = (*args)[1].GetDict().FindInt("groupId")) {
        EXPECT_EQ(&context_.get(), event.restrict_to_browser_context);
        tab_events_.push_back(base::StringPrintf(
            "updated:%d:%d:%d", (*args)[0].GetInt(), *group,
            (*args)[2].GetDict().FindInt("windowId").value_or(-2)));
      }
    }
  }
  void OnDidDispatchEventToProcess(const Event& /*event*/,
                                   int /*process_id*/) override {}

 private:
  const raw_ref<content::BrowserContext> context_;
  const raw_ref<const Extension> extension_;
  std::vector<std::string> group_events_;
  std::vector<std::string> tab_events_;
  base::ScopedObservation<EventRouter, EventRouter::TestObserver> observation_{
      this};
};

class TabGroupsApiFocusModeBrowserTest : public TabGroupsApiBrowserTest {
 public:
  TabGroupsApiFocusModeBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});
  }

  // TabGroupsApiBrowserTest:
  void SetUpOnMainThread() override {
    TabGroupsApiBrowserTest::SetUpOnMainThread();
    // Disable rich animations so the UI does not hold a removal lock.
    animations_disabled_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    extension_ = ExtensionBuilder("FocusModeExtension")
                     .AddAPIPermissions({"tabGroups", "tabs"})
                     .Build();
  }

 protected:
  TabStripModel* model() {
    return browser_window_interface()->GetTabStripModel();
  }
  int TabIdAt(int index) {
    return ExtensionTabUtil::GetTabId(
        GetTabListInterface()->GetTab(index)->GetContents());
  }
  std::string NotFound(int id) {
    return base::StringPrintf("No group with id: %d.", id);
  }
  std::string Updated(int tab, int group, int win) {
    return base::StringPrintf("updated:%d:%d:%d", tab, group, win);
  }

  template <typename Fn>
  scoped_refptr<Fn> MakeFn(const Extension* ext = nullptr) {
    auto fn = base::MakeRefCounted<Fn>();
    fn->set_extension(ext ? ext : extension_.get());
    return fn;
  }

  template <typename Fn>
  std::string RunError(const std::string& args,
                       const Extension* ext = nullptr) {
    return api_test_utils::RunFunctionAndReturnError(
        MakeFn<Fn>(ext).get(), args, profile(), FunctionMode::kNone);
  }

  std::string RunMoveAndReturnError(const Extension* extension,
                                    const std::string& args) {
    return RunError<TabGroupsMoveFunction>(args, extension);
  }

  template <typename Fn, typename Matcher>
  void ExpectIds(const std::string& args,
                 const Matcher& matcher,
                 content::BrowserContext* ctx = nullptr,
                 FunctionMode mode = FunctionMode::kNone) {
    std::optional<base::Value> value =
        api_test_utils::RunFunctionAndReturnSingleResult(
            MakeFn<Fn>().get(), args, ctx ? ctx : profile(), mode);
    ASSERT_TRUE(value && value->is_list());
    std::vector<int> ids;
    for (const base::Value& item : value->GetList()) {
      ids.push_back(item.GetDict().FindInt("id").value_or(-2));
    }
    EXPECT_THAT(ids, matcher);
  }

  TabListInterface* AddTabs(BrowserWindowInterface* browser, int count) {
    TabListInterface* list = TabListInterface::From(browser);
    for (int i = 0; i < count; ++i) {
      list->OpenTab(GURL("about:blank"), /*index=*/-1, /*foreground=*/i == 0);
    }
    return list;
  }

  void ExpectPromotion(const GroupEventRecorder& r,
                       int id,
                       const char* title,
                       const char* color,
                       int tab_a,
                       int tab_b,
                       int win) {
    EXPECT_THAT(
        r.group_events(),
        ElementsAre(
            base::StringPrintf("onCreated:%d:%s:%s", id, title, color),
            base::StringPrintf("onUpdated:%d:%s:%s", id, title, color)));
    EXPECT_THAT(r.tab_events(), UnorderedElementsAre(Updated(tab_a, id, win),
                                                     Updated(tab_b, id, win)));
  }

  scoped_refptr<const Extension> extension_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  gfx::AnimationTestApi::RenderModeResetter animations_disabled_;
};

// Verifies that chrome.tabGroups.move treats ephemeral focus-selection groups
// as not found, rejects promoted groups still holding a removal lock (including
// same-index no-ops), and succeeds once the lock is released.
// https://crbug.com/599112975
IN_PROC_BROWSER_TEST_F(TabGroupsApiFocusModeBrowserTest,
                       EphemeralAndLockedGroupMovesRejected) {
  scoped_refptr<const Extension> extension = CreateTabGroupsExtension();
  TabStripModel* model = browser_window_interface()->GetTabStripModel();
  const TabGroupId group = model->EnterFocusMode({1, 2});
  ASSERT_TRUE(model->IsEphemeralTabGroup(group));
  const int group_id = ExtensionTabUtil::GetGroupId(group);

  BrowserWindowInterface* browser2 =
      CreateBrowserWindowWithType(BrowserWindowInterface::TYPE_NORMAL);
  TabListInterface::From(browser2)->OpenTab(GURL("about:blank"), /*index=*/-1,
                                            /*foreground=*/false);
  const std::string same_window_args =
      base::StringPrintf(R"([%d, {"index": 0}])", group_id);
  const std::string same_index_args =
      base::StringPrintf(R"([%d, {"index": 1}])", group_id);
  const std::string cross_window_args =
      base::StringPrintf(R"([%d, {"windowId": %d, "index": -1}])", group_id,
                         ExtensionTabUtil::GetWindowId(browser2));
  const std::string not_found = NotFound(group_id);

  EXPECT_EQ(not_found,
            RunMoveAndReturnError(extension.get(), cross_window_args));
  EXPECT_EQ(not_found,
            RunMoveAndReturnError(extension.get(), same_window_args));
  EXPECT_EQ(not_found, RunMoveAndReturnError(extension.get(), same_index_args));
  ASSERT_EQ(group, model->GetFocusedGroup());
  ASSERT_TRUE(model->group_model()->ContainsTabGroup(group));
  EXPECT_EQ(gfx::Range(1, 3),
            model->group_model()->GetTabGroup(group)->ListTabs());
  EXPECT_EQ(1, TabListInterface::From(browser2)->GetTabCount());

  // Promoting clears `is_ephemeral`, while the removal lock stays held until
  // its runner finishes; moves must remain rejected until release.
  RemovalLockObserver observer(model);
  model->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  ASSERT_TRUE(observer.lock());
  ASSERT_FALSE(model->GetFocusedGroup().has_value());
  ASSERT_TRUE(model->group_model()->ContainsTabGroup(group));
  model->PromoteEphemeralTabGroup(group);
  ASSERT_FALSE(model->IsEphemeralTabGroup(group));

  EXPECT_EQ("Failed to move group.",
            RunMoveAndReturnError(extension.get(), same_window_args));
  EXPECT_EQ("Failed to move group.",
            RunMoveAndReturnError(extension.get(), same_index_args));
  EXPECT_EQ("Failed to move group.",
            RunMoveAndReturnError(extension.get(), cross_window_args));
  ASSERT_TRUE(model->group_model()->ContainsTabGroup(group));
  EXPECT_EQ(gfx::Range(1, 3),
            model->group_model()->GetTabGroup(group)->ListTabs());
  EXPECT_EQ(1, TabListInterface::From(browser2)->GetTabCount());

  observer.lock().RunAndReset();
  auto fn = base::MakeRefCounted<TabGroupsMoveFunction>();
  fn->set_extension(extension);
  EXPECT_TRUE(api_test_utils::RunFunction(fn.get(), same_window_args, profile(),
                                          api_test_utils::FunctionMode::kNone));
  EXPECT_EQ(gfx::Range(0, 2),
            model->group_model()->GetTabGroup(group)->ListTabs());
  CloseAllTabs(TabListInterface::From(browser2));
}

// Verifies that ephemeral groups stay hidden from tab and tab-group APIs
// (including while removal-locked), ungrouping them is a no-op, and raw-group
// checks block moving tabs or groups into or splitting across their edges.
IN_PROC_BROWSER_TEST_F(TabGroupsApiFocusModeBrowserTest,
                       EphemeralGroupHiddenFromApis) {
  const TabGroupId regular = CreateTabGroup({1, 2});
  const TabGroupId ephemeral = model()->EnterFocusMode({3, 4});
  const int regular_id = ExtensionTabUtil::GetGroupId(regular);
  const int ephemeral_id = ExtensionTabUtil::GetGroupId(ephemeral);
  const int t0 = TabIdAt(0);
  const int t3 = TabIdAt(3);

  EXPECT_TRUE(ExtensionTabUtil::CreateTabGroupObject(regular).has_value());
  EXPECT_FALSE(ExtensionTabUtil::CreateTabGroupObject(ephemeral).has_value());
  ExpectIds<TabGroupsQueryFunction>("[{}]", ElementsAre(regular_id));
  EXPECT_EQ(
      NotFound(ephemeral_id),
      RunError<TabGroupsGetFunction>(base::StringPrintf("[%d]", ephemeral_id)));
  std::optional<base::Value> tab =
      api_test_utils::RunFunctionAndReturnSingleResult(
          MakeFn<TabsGetFunction>().get(), base::StringPrintf("[%d]", t3),
          profile(), FunctionMode::kNone);
  ASSERT_TRUE(tab && tab->is_dict());
  EXPECT_EQ(-1, tab->GetDict().FindInt("groupId"));
  ExpectIds<TabsQueryFunction>(R"([{"groupId": -1}])",
                               ElementsAre(t0, t3, TabIdAt(4), TabIdAt(5)));
  ExpectIds<TabsQueryFunction>(
      base::StringPrintf(R"([{"groupId": %d}])", ephemeral_id), IsEmpty());
  ExpectIds<TabsQueryFunction>(
      base::StringPrintf(R"([{"groupId": %d}])", regular_id),
      ElementsAre(TabIdAt(1), TabIdAt(2)));

  EXPECT_EQ(
      NotFound(ephemeral_id),
      RunError<TabGroupsUpdateFunction>(base::StringPrintf(
          R"([%d, {"title": "Edited", "collapsed": true}])", ephemeral_id)));
  EXPECT_EQ(NotFound(ephemeral_id),
            RunError<TabsGroupFunction>(base::StringPrintf(
                R"([{"tabIds": [%d], "groupId": %d}])", t0, ephemeral_id)));
  EXPECT_TRUE(api_test_utils::RunFunction(MakeFn<TabsUngroupFunction>().get(),
                                          base::StringPrintf("[%d]", t3),
                                          profile(), FunctionMode::kNone));
  ASSERT_EQ(ephemeral, model()->GetFocusedGroup());
  EXPECT_TRUE(model()->IsEphemeralTabGroup(ephemeral));
  ASSERT_TRUE(model()->group_model()->ContainsTabGroup(ephemeral));
  EXPECT_EQ(gfx::Range(3, 5),
            model()->group_model()->GetTabGroup(ephemeral)->ListTabs());

  // Same-window moves, cross-window moves, and group moves cannot land inside
  // the hidden group, while reordering inside it still succeeds.
  const int t4 = TabIdAt(4);
  const int t5 = TabIdAt(5);
  const int win = ExtensionTabUtil::GetWindowId(browser_window_interface());
  EXPECT_EQ(tabs_constants::kInvalidTabIndexBreaksGroupContiguity,
            RunError<TabsMoveFunction>(
                base::StringPrintf(R"([%d, {"index": 4}])", t5)));
  EXPECT_EQ(tabs_constants::kInvalidTabIndexBreaksGroupContiguity,
            RunError<TabsMoveFunction>(
                base::StringPrintf(R"([%d, {"index": 3}])", t0)));
  EXPECT_EQ(
      "Cannot move the group to an index that is in the middle of another "
      "group.",
      RunError<TabGroupsMoveFunction>(
          base::StringPrintf(R"([%d, {"index": 2}])", regular_id)));
  BrowserWindowInterface* other =
      CreateBrowserWindowWithType(BrowserWindowInterface::TYPE_NORMAL);
  TabListInterface* other_list = AddTabs(other, 1);
  const int other_tab =
      ExtensionTabUtil::GetTabId(other_list->GetTab(0)->GetContents());
  EXPECT_EQ(tabs_constants::kInvalidTabIndexBreaksGroupContiguity,
            RunError<TabsMoveFunction>(base::StringPrintf(
                R"([%d, {"windowId": %d, "index": 4}])", other_tab, win)));
  EXPECT_EQ(1, other_list->GetTabCount());
  CloseAllTabs(other_list);
  // Splitting across a hidden-group edge fails generically when both tabs look
  // ungrouped, and keeps the groupId-mismatch error against a visible group.
  EXPECT_EQ(tabs_constants::kSplitViewCreationFailedError,
            RunError<TabsCreateSplitFunction>(
                base::StringPrintf("[[%d, %d]]", t4, t5)));
  EXPECT_EQ(ErrorUtils::FormatErrorMessage(
                tabs_constants::kSplitWithTabsMatchingStateError,
                tabs_constants::kGroupIdKey),
            RunError<TabsCreateSplitFunction>(
                base::StringPrintf("[[%d, %d]]", TabIdAt(2), t3)));
  EXPECT_TRUE(api_test_utils::RunFunction(
      MakeFn<TabsMoveFunction>().get(),
      base::StringPrintf(R"([%d, {"index": 4}])", t3), profile(),
      FunctionMode::kNone));
  EXPECT_EQ(gfx::Range(3, 5),
            model()->group_model()->GetTabGroup(ephemeral)->ListTabs());

  // Remains hidden while kept alive by a removal lock after exiting focus.
  RemovalLockObserver observer(model());
  model()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  ASSERT_TRUE(observer.lock());
  EXPECT_FALSE(ExtensionTabUtil::CreateTabGroupObject(ephemeral).has_value());
  observer.lock().RunAndReset();
}

// Verifies that hidden ephemeral groups stay silent across router startup,
// edits, and exit, emit visible groupId updates on transitions with regular
// groups, and emit normal creation and update events upon promotion.
IN_PROC_BROWSER_TEST_F(TabGroupsApiFocusModeBrowserTest,
                       EphemeralGroupEventsAndPromotion) {
  // Start TabsEventRouter while a hidden group already exists so TabEntry
  // initializes its cached visible group as ungrouped.
  TabGroupId ephemeral = model()->EnterFocusMode({1, 2});
  GroupEventRecorder recorder(*profile(), *extension_);
  const int win = ExtensionTabUtil::GetWindowId(browser_window_interface());
  const int t0 = TabIdAt(0);
  const int t2 = TabIdAt(2);
  model()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  EXPECT_THAT(recorder.group_events(), IsEmpty());
  EXPECT_THAT(recorder.tab_events(), IsEmpty());

  // Enter, edit visuals, and exit without promotion: no group events.
  ephemeral = model()->EnterFocusMode({1, 2});
  model()->ChangeTabGroupVisuals(
      ephemeral, tab_groups::TabGroupVisualData(
                     u"Hidden", tab_groups::TabGroupColorId::kBlue));
  model()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  EXPECT_THAT(recorder.group_events(), IsEmpty());
  EXPECT_THAT(recorder.tab_events(), IsEmpty());

  // Transitions between regular and ephemeral emit the visible groupId change.
  const TabGroupId regular = CreateTabGroup({0});
  const int regular_id = ExtensionTabUtil::GetGroupId(regular);
  model()->EnterFocusMode({1, 2});
  recorder.Clear();
  model()->AddToExistingGroup({2}, regular);
  EXPECT_THAT(recorder.group_events(), IsEmpty());
  EXPECT_THAT(recorder.tab_events(), ElementsAre(Updated(t2, regular_id, win)));

  recorder.Clear();
  model()->EnterFocusMode({0});
  EXPECT_THAT(recorder.group_events(), IsEmpty());
  EXPECT_THAT(recorder.tab_events(), ElementsAre(Updated(t0, -1, win)));
  model()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  model()->RemoveFromGroup(
      model()->group_model()->GetTabGroup(regular)->ListTabs().ToIntVector());

  // Promotion synthesizes onCreated + onUpdated with final visuals and tab
  // updates; later ungrouping emits normal removal events.
  const int p1 = TabIdAt(1);
  const int p2 = TabIdAt(2);
  ephemeral = model()->EnterFocusMode({1, 2});
  const int id = ExtensionTabUtil::GetGroupId(ephemeral);
  model()->ChangeTabGroupVisuals(
      ephemeral, tab_groups::TabGroupVisualData(
                     u"Saved", tab_groups::TabGroupColorId::kRed));
  recorder.Clear();
  model()->PromoteEphemeralTabGroup(ephemeral);
  ExpectPromotion(recorder, id, "Saved", "red", p1, p2, win);

  recorder.Clear();
  model()->RemoveFromGroup({1, 2});
  EXPECT_THAT(recorder.group_events(),
              ElementsAre(base::StringPrintf("onRemoved:%d:Saved:red", id)));
  EXPECT_THAT(recorder.tab_events(),
              UnorderedElementsAre(Updated(p1, -1, win), Updated(p2, -1, win)));
}

// Verifies that cross-window moves between regular, ungrouped, and hidden
// ephemeral groups emit a single groupId update at the right window boundary.
IN_PROC_BROWSER_TEST_F(TabGroupsApiFocusModeBrowserTest,
                       CrossWindowMoveReconcilesVisibleGroup) {
  GroupEventRecorder recorder(*profile(), *extension_);
  BrowserWindowInterface* browser_a = browser_window_interface();
  BrowserWindowInterface* browser_b =
      CreateBrowserWindowWithType(BrowserWindowInterface::TYPE_NORMAL);
  TabListInterface* list_b = AddTabs(browser_b, 2);
  TabStripModel* model_b = browser_b->GetTabStripModel();
  const int win_a = ExtensionTabUtil::GetWindowId(browser_a);
  const int win_b = ExtensionTabUtil::GetWindowId(browser_b);
  const TabGroupId regular = model_b->AddToNewGroup({0});
  const int regular_id = ExtensionTabUtil::GetGroupId(regular);

  // Moving from an ephemeral group directly into a regular group stays silent
  // on detach and emits one groupId update after onAttached with `win_b`.
  model()->EnterFocusMode({3, 4});
  const int t4 = TabIdAt(4);
  recorder.Clear();
  chrome::MoveTabsToExistingWindow(browser_a, browser_b, {4}, regular);
  EXPECT_THAT(recorder.group_events(), IsEmpty());
  EXPECT_THAT(recorder.tab_events(),
              ElementsAre(base::StringPrintf("detached:%d:%d", t4, win_a),
                          base::StringPrintf("attached:%d:%d", t4, win_b),
                          Updated(t4, regular_id, win_b)));
  model()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);

  // Moving directly into a hidden ephemeral group emits no groupId update.
  const TabGroupId target_ephemeral = model_b->EnterFocusMode({2});
  const int t3 = TabIdAt(3);
  recorder.Clear();
  chrome::MoveTabsToExistingWindow(browser_a, browser_b, {3}, target_ephemeral);
  EXPECT_THAT(recorder.group_events(), IsEmpty());
  EXPECT_THAT(recorder.tab_events(),
              ElementsAre(base::StringPrintf("detached:%d:%d", t3, win_a),
                          base::StringPrintf("attached:%d:%d", t3, win_b)));

  // Moving from a regular group into a hidden group emits groupId: -1 before
  // detach and stays silent after attach.
  model()->AddToNewGroup({1, 2});
  const int t2 = TabIdAt(2);
  recorder.Clear();
  chrome::MoveTabsToExistingWindow(browser_a, browser_b, {2}, target_ephemeral);
  EXPECT_THAT(recorder.group_events(), IsEmpty());
  EXPECT_THAT(recorder.tab_events(),
              ElementsAre(Updated(t2, -1, win_a),
                          base::StringPrintf("detached:%d:%d", t2, win_a),
                          base::StringPrintf("attached:%d:%d", t2, win_b)));
  model_b->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  CloseAllTabs(list_b);
}

// Verifies that converting a popup to a tabbed browser resubscribes the
// replacement TabModel so later whole-group moves emit groupId updates.
IN_PROC_BROWSER_TEST_F(TabGroupsApiFocusModeBrowserTest,
                       PopupConvertedToTabRebindsGroupSubscription) {
  GroupEventRecorder recorder(*profile(), *extension_);
  BrowserWindowInterface* popup =
      CreateBrowserWindowWithType(BrowserWindowInterface::TYPE_POPUP);
  content::WebContents* contents = AddTabs(popup, 1)->GetTab(0)->GetContents();
  const int tab_id = ExtensionTabUtil::GetTabId(contents);

  // Converting keeps the WebContents and tab ID while replacing the TabModel.
  chrome::ConvertPopupToTabbedBrowser(popup);
  BrowserWindowInterface* tabbed = tabs::TabInterface::GetFromContents(contents)
                                       ->GetBrowserWindowInterface();
  ASSERT_TRUE(tabbed);
  // Spare tab keeps `tabbed` open during the whole-group move.
  TabListInterface* tabbed_list = AddTabs(tabbed, 1);
  recorder.Clear();
  const TabGroupId group = tabbed->GetTabStripModel()->AddToNewGroup({0});
  const int group_id = ExtensionTabUtil::GetGroupId(group);
  const int win_tabbed = ExtensionTabUtil::GetWindowId(tabbed);
  const int win_dest =
      ExtensionTabUtil::GetWindowId(browser_window_interface());
  EXPECT_THAT(recorder.tab_events(),
              ElementsAre(Updated(tab_id, group_id, win_tabbed)));

  recorder.Clear();
  chrome::MoveGroupToExistingWindow(tabbed, browser_window_interface(), group);
  EXPECT_THAT(
      recorder.tab_events(),
      ElementsAre(Updated(tab_id, -1, win_tabbed),
                  base::StringPrintf("detached:%d:%d", tab_id, win_tabbed),
                  base::StringPrintf("attached:%d:%d", tab_id, win_dest),
                  Updated(tab_id, group_id, win_dest)));
  CloseAllTabs(tabbed_list);
}

// Verifies that incognito ephemeral groups remain hidden from queries and
// events until promoted.
IN_PROC_BROWSER_TEST_F(TabGroupsApiFocusModeBrowserTest,
                       EphemeralGroupHiddenAndPromotedInIncognito) {
  BrowserWindowInterface* incognito = CreateIncognitoBrowserWindow();
  TabListInterface* list = AddTabs(incognito, 2);
  Profile* otr = incognito->GetProfile();
  TabStripModel* otr_model = incognito->GetTabStripModel();
  GroupEventRecorder recorder(*otr, *extension_);

  const TabGroupId ephemeral = otr_model->EnterFocusMode({0, 1});
  const int id = ExtensionTabUtil::GetGroupId(ephemeral);
  otr_model->ChangeTabGroupVisuals(
      ephemeral, tab_groups::TabGroupVisualData(
                     u"Secret", tab_groups::TabGroupColorId::kPurple));
  ExpectIds<TabGroupsQueryFunction>("[{}]", IsEmpty(), otr,
                                    FunctionMode::kIncognito);
  EXPECT_THAT(recorder.group_events(), IsEmpty());
  EXPECT_THAT(recorder.tab_events(), IsEmpty());

  recorder.Clear();
  otr_model->PromoteEphemeralTabGroup(ephemeral);
  ExpectIds<TabGroupsQueryFunction>("[{}]", ElementsAre(id), otr,
                                    FunctionMode::kIncognito);
  ExpectPromotion(recorder, id, "Secret", "purple",
                  ExtensionTabUtil::GetTabId(list->GetTab(0)->GetContents()),
                  ExtensionTabUtil::GetTabId(list->GetTab(1)->GetContents()),
                  ExtensionTabUtil::GetWindowId(incognito));
  CloseAllTabs(list);
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

}  // namespace
}  // namespace extensions
