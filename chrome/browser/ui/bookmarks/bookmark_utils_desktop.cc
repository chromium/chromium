// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/string_number_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/url_and_id.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/bookmarks/bookmark_editor.h"
#include "chrome/browser/ui/bookmarks/bookmark_stats.h"
#include "chrome/browser/ui/bookmarks/bookmark_stats_tab_helper.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/incognito_allowed_url.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/simple_message_box.h"
#include "chrome/browser/ui/tabs/pick_up_cuj_controller.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_menu_utils.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/bookmark_utils.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

using bookmarks::BookmarkModel;
using bookmarks::BookmarkNode;

namespace bookmarks {

size_t kNumBookmarkUrlsBeforePrompting = 15;

static BookmarkNavigationWrapper* g_nav_wrapper_test_instance = nullptr;

base::WeakPtr<content::NavigationHandle> BookmarkNavigationWrapper::NavigateTo(
    NavigateParams* params) {
  return (g_nav_wrapper_test_instance && g_nav_wrapper_test_instance != this)
             ? g_nav_wrapper_test_instance->NavigateTo(params)
             : Navigate(params);
}

void BookmarkNavigationWrapper::PromptForOpenAll(
    BrowserWindowInterface* browser,
    size_t child_count,
    base::OnceCallback<void(bool)> callback) {
  if (g_nav_wrapper_test_instance && g_nav_wrapper_test_instance != this) {
    g_nav_wrapper_test_instance->PromptForOpenAll(browser, child_count,
                                                  std::move(callback));
    return;
  }
  chrome::ShowQuestionMessageBoxAsync(
      browser->GetWindow()->GetNativeWindow(),
      l10n_util::GetStringUTF16(IDS_PRODUCT_NAME),
      l10n_util::GetStringFUTF16(IDS_BOOKMARK_BAR_SHOULD_OPEN_ALL,
                                 base::NumberToString16(child_count)),
      base::BindOnce(
          [](base::OnceCallback<void(bool)> callback,
             chrome::MessageBoxResult result) {
            std::move(callback).Run(result == chrome::MESSAGE_BOX_RESULT_YES);
          },
          std::move(callback)));
}

// static
void BookmarkNavigationWrapper::SetInstanceForTesting(
    BookmarkNavigationWrapper* instance) {
  g_nav_wrapper_test_instance = instance;
}

namespace {
// Represents weak references to the web contents opened by OpenAllHelper() so
// that surviving web contents and the browsers they are located in can be
// determined safely even if re-entrant operations close a tab.
using OpenedWebContentsList = std::vector<base::WeakPtr<content::WebContents>>;

// Opens all of the URLs in `bookmark_urls` using `navigator` and
// `initial_disposition` as a starting point. Returns weak pointers to the
// WebContents created; see OpenedWebContentsList.
OpenedWebContentsList OpenAllHelper(
    BrowserWindowInterface* browser,
    std::vector<UrlAndId> bookmark_urls,
    ui::mojom::WindowOpenDisposition initial_disposition,
    std::optional<page_load_metrics::NavigationInitiator> navigation_initiator,
    std::optional<BookmarkLaunchAction> launch_action,
    base::OnceClosure on_bookmarks_opened) {
  OpenedWebContentsList opened_tabs;
  ui::mojom::WindowOpenDisposition disposition = initial_disposition;
  // We keep track of (potentially) two browsers in addition to the original
  // browser. This allows us to open the URLs in the correct
  // browser depending on the URL type and `initial_disposition`.
  BrowserWindowInterface* regular_browser = nullptr;
  BrowserWindowInterface* incognito_browser = nullptr;
  bookmarks::BookmarkNavigationWrapper nav_wrapper;
  Profile* profile = nullptr;
  if (browser) {
    profile = browser->GetProfile();
  }
  bool opening_urls_in_incognito = false;
  if (profile) {
    opening_urls_in_incognito =
        profile->IsPrimaryOTRProfileWithRegularParent() ||
        initial_disposition == ui::mojom::WindowOpenDisposition::kOffTheRecord;
  } else {
    opening_urls_in_incognito =
        initial_disposition == ui::mojom::WindowOpenDisposition::kOffTheRecord;
  }

  for (const auto& bookmark_url : bookmark_urls) {
    // Javascript URLs should not open in a new tab. See crbug.com/528757894.
    if (disposition != ui::mojom::WindowOpenDisposition::kCurrentTab &&
        bookmark_url.url.SchemeIs(url::kJavaScriptScheme)) {
      continue;
    }

    const bool url_allowed_in_incognito =
        IsURLAllowedInIncognito(bookmark_url.url);

    // Set the browser from which the URL will be opened. If neither
    // `incognito_browser` nor `regular_browser` is set we use the original
    // browser, but `NavigateTo` can create a new browser
    // depending on the disposition and URL type.
    BrowserWindowInterface* browser_to_use = browser;
    if (opening_urls_in_incognito && url_allowed_in_incognito) {
      if (incognito_browser) {
        browser_to_use = incognito_browser;
      }
    } else {
      if (regular_browser) {
        browser_to_use = regular_browser;
      }
    }
    if (browser_to_use) {
      profile = browser_to_use->GetProfile();
    }
    NavigateParams params(profile, bookmark_url.url,
                          ui::PAGE_TRANSITION_AUTO_BOOKMARK);
    params.disposition = disposition;
    params.browser = browser_to_use;
    if (on_bookmarks_opened) {
      std::move(on_bookmarks_opened).Run();
    }
    base::WeakPtr<content::NavigationHandle> handle =
        nav_wrapper.NavigateTo(&params);
    if (handle && navigation_initiator.has_value()) {
      page_load_metrics::NavigationInitiatorHolder::CreateForNavigationHandle(
          *handle, *navigation_initiator);
    }
    content::WebContents* opened_tab =
        handle ? handle->GetWebContents() : nullptr;
    if (!opened_tab) {
      continue;
    }

    if (launch_action.has_value()) {
      BookmarkStatsTabHelper::CreateForWebContents(opened_tab);
      BookmarkStatsTabHelper::FromWebContents(opened_tab)
          ->SetLaunchAction(launch_action.value(), disposition);
    }

    if (bookmark_url.id != -1) {
      ChromeNavigationUIData* ui_data =
          static_cast<ChromeNavigationUIData*>(handle->GetNavigationUIData());
      if (ui_data) {
        ui_data->set_bookmark_id(bookmark_url.id);
      }
    }

    bool opening_in_new_window =
        disposition == ui::mojom::WindowOpenDisposition::kNewWindow ||
        disposition == ui::mojom::WindowOpenDisposition::kOffTheRecord;
    // If we are opening URLs in a new window we set the disposition to
    // `NEW_BACKGROUND_TAB` so that the rest of the URLs open in a new tab
    // instead of a new window.
    // Exception is when we are opening URLs in new incognito window
    // there is a URL that is not allowed in incognito mode.
    // In this case we don't set the disposition to `NEW_BACKGROUND_TAB`
    // until we have opened the first URL that can be opened in incognito.
    // See crbug.com/40855833.
    if (opening_in_new_window) {
      if (!opening_urls_in_incognito || url_allowed_in_incognito) {
        disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
      }
    }

    // After we open a URL there can be a new browser created, depending on
    // the disposition and the URL type.
    Profile* new_tab_profile =
        Profile::FromBrowserContext(opened_tab->GetBrowserContext());
    if (new_tab_profile->IsPrimaryOTRProfileWithRegularParent()) {
      if (!incognito_browser) {
        incognito_browser =
            ProfileBrowserCollection::GetForProfile(new_tab_profile)
                ->FindBrowserWithTab(opened_tab);
      }
    } else {
      if (!regular_browser) {
        regular_browser =
            ProfileBrowserCollection::GetForProfile(new_tab_profile)
                ->FindBrowserWithTab(opened_tab);
      }
    }

    opened_tabs.push_back(opened_tab->GetWeakPtr());
  }

  return opened_tabs;
}

// Returns a vector of all URLs in |nodes| and their immediate children.  Only
// recurses one level deep, not infinitely.  TODO(pkasting): It's not clear why
// this shouldn't just recurse infinitely.
std::vector<UrlAndId> GetURLsToOpen(
    const std::vector<raw_ptr<const BookmarkNode, DanglingUntriaged>>& nodes,
    bool incognito_urls_only = false) {
  std::vector<UrlAndId> url_and_ids;
  const auto AddUrlIfLegal = [&](const GURL url, int64_t id) {
    if (!incognito_urls_only || IsURLAllowedInIncognito(url)) {
      UrlAndId url_and_id;
      url_and_id.url = url;
      url_and_id.id = id;
      url_and_ids.push_back(url_and_id);
    }
  };
  for (const BookmarkNode* node : nodes) {
    if (node->is_url()) {
      AddUrlIfLegal(node->url(), node->id());
    } else {
      // If the node is not a URL, it is a folder. We want to add those of its
      // children which are URLs.
      for (const BookmarkNode* child : node->children()) {
        if (child->is_url()) {
          AddUrlIfLegal(child->url(), child->id());
        }
      }
    }
  }
  return url_and_ids;
}

// Returns the total number of descendants nodes.
int ChildURLCountTotal(const BookmarkNode* node) {
  const auto count_children = [](int total, const BookmarkNode* child) {
    if (child->is_folder()) {
      total += ChildURLCountTotal(child);
    }
    return total + 1;
  };
  return std::accumulate(node->children().cbegin(), node->children().cend(), 0,
                         count_children);
}

// Returns in |urls|, the url and title pairs for each open tab in browser.
void GetURLsAndFoldersForOpenTabs(
    BrowserWindowInterface* browser,
    std::vector<BookmarkEditor::EditDetails::BookmarkData>* folder_data) {
  std::vector<std::pair<GURL, std::u16string>> tab_entries;
  base::flat_map<int, TabGroupData> groups_by_index;
  for (int i = 0; i < browser->GetTabStripModel()->count(); ++i) {
    std::pair<GURL, std::u16string> entry;
    auto* contents = browser->GetTabStripModel()->GetWebContentsAt(i);
    chrome::GetURLAndTitleToBookmark(contents, &(entry.first), &(entry.second));
    tab_entries.push_back(entry);
    auto tab_group_id = browser->GetTabStripModel()->GetTabGroupForTab(i);
    std::u16string title;
    if (tab_group_id.has_value()) {
      title = browser->GetTabStripModel()
                  ->group_model()
                  ->GetTabGroup(tab_group_id.value())
                  ->visual_data()
                  ->title();
    }
    groups_by_index.emplace(i, std::make_pair(tab_group_id, title));
  }
  GetURLsAndFoldersForTabEntries(folder_data, tab_entries, groups_by_index);
}


// Open a folder of bookmarks as tabs.
void DoOpen(
    BrowserWindowInterface* browser,
    std::vector<UrlAndId> url_and_ids_to_open,
    ui::mojom::WindowOpenDisposition initial_disposition,
    std::optional<base::Uuid> bookmark_folder_node_id,
    std::optional<std::u16string> folder_title,
    bool add_to_split,
    std::optional<page_load_metrics::NavigationInitiator> navigation_initiator,
    std::optional<BookmarkLaunchAction> launch_action,
    base::OnceClosure on_bookmarks_opened) {
  const auto opened_web_contents =
      OpenAllHelper(browser, std::move(url_and_ids_to_open),
                    initial_disposition, navigation_initiator,
                    std::move(launch_action), std::move(on_bookmarks_opened));
  if (add_to_split && opened_web_contents.size() == 1) {
    TabStripModel* model = browser->tab_strip_model();
    content::WebContents* const single_web_contents =
        opened_web_contents.front().get();
    const int opened_web_contents_index =
        single_web_contents ? model->GetIndexOfWebContents(single_web_contents)
                            : TabStripModel::kNoTab;
    // Handle the situation where the bookmark is opened in a different window
    // (happens when opening certain internal pages in incognito mode).
    if (opened_web_contents_index != TabStripModel::kNoTab) {
      model->AddToNewSplit(
          {opened_web_contents_index}, split_tabs::SplitTabVisualData(),
          split_tabs::SplitTabCreatedSource::kBookmarkContextMenu);
    }
  } else if (folder_title.has_value()) {
    TabStripModel* model = browser->tab_strip_model();

    // Figure out which tabs we actually opened in this browser that
    // aren't already in groups.
    std::vector<int> tab_indices;
    for (int i = 0; i < model->count(); ++i) {
      content::WebContents* const contents = model->GetWebContentsAt(i);
      const bool was_opened = std::ranges::any_of(
          opened_web_contents,
          [contents](const base::WeakPtr<content::WebContents>& opened) {
            return opened.get() == contents;
          });
      if (was_opened && !model->GetTabGroupForTab(i).has_value()) {
        tab_indices.push_back(i);
      }
    }

    if (!tab_indices.empty()) {
      tab_groups::TabGroupSyncService* tab_group_sync_service =
          tab_groups::TabGroupSyncServiceFactory::GetForProfile(
              browser->GetProfile());

      // Create a new group and add the tabs.
      tab_groups::TabGroupId new_group_id = model->AddToNewGroup(tab_indices);

      // Use the bookmark folder's title as the group's title.
      // TODO(http://crbug.com/436846784): Suggest a new name for the new tab
      // group if there is already a tab group with the same name.
      TabGroup* group = model->group_model()->GetTabGroup(new_group_id);
      const tab_groups::TabGroupVisualData* current_visual_data =
          group->visual_data();
      tab_groups::TabGroupVisualData new_visual_data(
          SuggestUniqueTabGroupName(folder_title.value(),
                                    tab_group_sync_service),
          current_visual_data->color(), current_visual_data->is_collapsed());
      model->ChangeTabGroupVisuals(group->id(), new_visual_data);

      model->OpenTabGroupEditor(new_group_id);
    }
  }

  for (const base::WeakPtr<content::WebContents>& contents :
       opened_web_contents) {
    PickUpCujController::NotifyRevisit(
        PickUpCujController::EntryPoint::kBookmark, contents.get());
  }
}

void DoOpenPromptConfirm(
    BrowserWindowInterface* browser,
    std::vector<UrlAndId> url_and_ids_to_open,
    ui::mojom::WindowOpenDisposition initial_disposition,
    std::optional<base::Uuid> bookmark_folder_node_id,
    std::optional<std::u16string> folder_title,
    bool add_to_split,
    std::optional<page_load_metrics::NavigationInitiator> navigation_initiator,
    std::optional<BookmarkLaunchAction> launch_action,
    base::OnceClosure on_bookmarks_opened,
    bool confirmed) {
  if (!confirmed) {
    return;
  }

  DoOpen(browser, std::move(url_and_ids_to_open), initial_disposition,
         bookmark_folder_node_id, folder_title, add_to_split,
         navigation_initiator, std::move(launch_action),
         std::move(on_bookmarks_opened));
}
}  // namespace

void OpenAllIfAllowed(
    BrowserWindowInterface* browser,
    const std::vector<
        raw_ptr<const bookmarks::BookmarkNode, DanglingUntriaged>>& nodes,
    ui::mojom::WindowOpenDisposition initial_disposition,
    bookmarks::OpenAllBookmarksContext context,
    std::optional<page_load_metrics::NavigationInitiator> navigation_initiator,
    std::optional<BookmarkLaunchAction> launch_action,
    base::OnceClosure on_bookmarks_opened) {
  std::vector<UrlAndId> url_and_ids =
      GetURLsToOpen(nodes, initial_disposition ==
                               ui::mojom::WindowOpenDisposition::kOffTheRecord);
  if (url_and_ids.empty()) {
    return;
  }

  std::optional<base::Uuid> bookmark_folder_node_id;
  if (nodes.size() == 1 && nodes[0]->is_folder()) {
    bookmark_folder_node_id = nodes[0]->uuid();
  }

  // Skip the prompt if there are few bookmarks.
  size_t child_count = url_and_ids.size();
  if (child_count < bookmarks::kNumBookmarkUrlsBeforePrompting) {
    DoOpen(
        browser, std::move(url_and_ids), initial_disposition,
        bookmark_folder_node_id,
        context == bookmarks::OpenAllBookmarksContext::kInGroup
            ? std::optional<std::u16string>(nodes[0]->GetTitledUrlNodeTitle())
            : std::nullopt,
        context == bookmarks::OpenAllBookmarksContext::kInSplit,
        navigation_initiator, std::move(launch_action),
        std::move(on_bookmarks_opened));
    return;
  }

  // The callback passed contains the pointer |browser|. This is safe
  // since if |browser| is closed, the message box will be destroyed
  // before the user can answer "Yes".
  bookmarks::BookmarkNavigationWrapper nav_wrapper;
  nav_wrapper.PromptForOpenAll(
      browser, child_count,
      base::BindOnce(
          &DoOpenPromptConfirm, browser, std::move(url_and_ids),
          initial_disposition, bookmark_folder_node_id,
          context == bookmarks::OpenAllBookmarksContext::kInGroup
              ? std::optional<std::u16string>(nodes[0]->GetTitledUrlNodeTitle())
              : std::nullopt,
          context == bookmarks::OpenAllBookmarksContext::kInSplit,
          navigation_initiator, /*launch_action=*/std::nullopt,
          std::move(on_bookmarks_opened)));
}

int OpenCount(const std::vector<raw_ptr<const bookmarks::BookmarkNode,
                                        DanglingUntriaged>>& nodes,
              content::BrowserContext* incognito_context) {
  return GetURLsToOpen(nodes, incognito_context != nullptr).size();
}

int OpenCount(const BookmarkNode* node,
              content::BrowserContext* incognito_context) {
  std::vector<const BookmarkNode*> nodes;
  nodes.push_back(node);
  return OpenCount(
      std::vector<raw_ptr<const bookmarks::BookmarkNode, DanglingUntriaged>>{
          node},
      incognito_context);
}

bool ConfirmDeleteBookmarkNode(gfx::NativeWindow window,
                               const BookmarkNode* node) {
  CHECK(node && node->is_folder() && !node->children().empty(),
        base::NotFatalUntil::M162);
  return chrome::ShowQuestionMessageBoxSync(
             window, l10n_util::GetStringUTF16(IDS_PRODUCT_NAME),
             l10n_util::GetPluralStringFUTF16(
                 IDS_BOOKMARK_EDITOR_CONFIRM_DELETE,
                 ChildURLCountTotal(node))) == chrome::MESSAGE_BOX_RESULT_YES;
}

void ShowBookmarkAllTabsDialog(BrowserWindowInterface* browser) {
  Profile* profile = browser->GetProfile();
  BookmarkModel* model = BookmarkModelFactory::GetForBrowserContext(profile);
  CHECK(model && model->loaded(), base::NotFatalUntil::M162);

  const BookmarkNode* parent = GetParentForNewNodes(model);
  BookmarkEditor::EditDetails details =
      BookmarkEditor::EditDetails::AddFolder(parent, parent->children().size());

  GetURLsAndFoldersForOpenTabs(browser, &(details.bookmark_data.children));
  // TODO(crbug.com/589588953): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!details.bookmark_data.children.empty());
  BookmarkEditor::Show(browser->GetWindow()->GetNativeWindow(), profile,
                       details, BookmarkEditor::SHOW_TREE,
                       base::BindOnce(
                           [](const Profile* profile) {
                             // We record the profile that invoked this option.
                             RecordBookmarksAdded(profile);
                           },
                           base::Unretained(profile)));
}

bool HasBookmarkURLs(
    const std::vector<raw_ptr<const BookmarkNode, DanglingUntriaged>>&
        selection) {
  return !GetURLsToOpen(selection).empty();
}

bool HasBookmarkURLsAllowedInIncognitoMode(
    const std::vector<raw_ptr<const BookmarkNode, DanglingUntriaged>>&
        selection) {
  return !GetURLsToOpen(selection, true).empty();
}

bool IsOpenInIncognitoAllowed(
    const std::vector<
        raw_ptr<const bookmarks::BookmarkNode, DanglingUntriaged>>& selection,
    Profile* profile) {
  policy::IncognitoModeAvailability incognito_avail =
      IncognitoModePrefs::GetAvailability(profile);
  return HasBookmarkURLsAllowedInIncognitoMode(selection) &&
         !profile->IsOffTheRecord() &&
         incognito_avail != policy::IncognitoModeAvailability::kDisabled;
}

void GetURLsAndFoldersForTabEntries(
    std::vector<BookmarkEditor::EditDetails::BookmarkData>* folder_data,
    std::vector<std::pair<GURL, std::u16string>> tab_entries,
    base::flat_map<int, TabGroupData> groups_by_index) {
  std::optional<tab_groups::TabGroupId> current_group_id;
  for (size_t i = 0; i < tab_entries.size(); ++i) {
    std::pair<GURL, std::u16string> entry = tab_entries.at(i);
    if (entry.first.is_empty()) {
      continue;
    }
    BookmarkEditor::EditDetails::BookmarkData child;
    child.url = entry.first;
    child.title = entry.second;
    if (groups_by_index.at(i).first.has_value()) {
      if (current_group_id != groups_by_index.at(i).first.value()) {
        BookmarkEditor::EditDetails::BookmarkData tab_group;
        tab_group.title = groups_by_index.at(i).second;
        folder_data->push_back(tab_group);
        current_group_id = groups_by_index.at(i).first;
      }
      folder_data->back().children.push_back(child);
    } else {
      folder_data->push_back(child);
    }
  }
}


std::u16string SuggestUniqueTabGroupName(
    std::u16string folder_title,
    const tab_groups::TabGroupSyncService* tab_group_sync_service) {
  if (!tab_group_sync_service) {
    return folder_title;
  }

  std::vector<tab_groups::SavedTabGroup> saved_groups =
      tab_group_sync_service->GetAllGroups();
  auto existing_titles = base::MakeFlatSet<std::u16string>(
      saved_groups, /*comp=*/{},
      [&](const auto& group) { return group.title(); });

  if (!existing_titles.contains(folder_title)) {
    return folder_title;
  }

  constexpr int kMaxAttempts = 100;
  for (int i = 1; i < kMaxAttempts; ++i) {
    std::u16string new_title =
        folder_title + u" (" + base::NumberToString16(i) + u")";
    if (!existing_titles.contains(new_title)) {
      return new_title;
    }
  }

  return folder_title + u" (" + base::NumberToString16(kMaxAttempts) + u")";
}

}  // namespace bookmarks
