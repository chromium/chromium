// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui_helper_android.h"

#include <iterator>
#include <optional>
#include <utility>

#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/combined_bookmarks_view.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/incognito_allowed_url.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/browser_apis/bookmarks/bookmarks_service_impl.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace bookmarks {

namespace {

CreateBrowserWindowCallbackForTesting&
GetCreateBrowserWindowCallbackOverride() {
  static base::NoDestructor<CreateBrowserWindowCallbackForTesting> callback;
  return *callback;
}

// Opens `remaining_urls` as background tabs inside `new_window` once
// asynchronous window creation completes on Android (the first URL was already
// attached via `BrowserWindowCreateParams::web_contents`).
void OpenRemainingUrlsInNewWindow(const std::vector<GURL>& remaining_urls,
                                  BrowserWindowInterface* new_window) {
  if (!new_window) {
    // Window creation failed (e.g., Android multi-window instance limit).
    // Do not fall back to the source window to avoid surprising cross-window
    // or cross-profile tab opens (especially for `kOffTheRecord`).
    DLOG(WARNING) << "CreateBrowserWindow() returned null; dropping "
                  << remaining_urls.size() << " remaining bookmark URL(s).";
    return;
  }
  if (remaining_urls.empty()) {
    return;
  }
  TabListInterface* tab_list = TabListInterface::From(new_window);
  if (!tab_list) {
    DLOG(WARNING) << "New browser window has no TabListInterface; dropping "
                  << remaining_urls.size() << " remaining bookmark URL(s).";
    return;
  }
  for (const GURL& url : remaining_urls) {
    tab_list->OpenTab(url, /*index=*/-1, /*foreground=*/false);
  }
}

// Reuses an existing Incognito tabbed window to open `urls` (first foreground,
// remaining background) and activates it. Returns true if an existing window
// was found and used.
bool TryOpenUrlsInExistingIncognitoWindow(Profile* profile,
                                          const std::vector<GURL>& urls) {
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/false);
  if (!otr_profile) {
    return false;
  }
  ProfileBrowserCollection* collection =
      ProfileBrowserCollection::GetForProfile(otr_profile);
  BrowserWindowInterface* existing_window =
      collection ? collection->FindTabbedBrowser() : nullptr;
  TabListInterface* tab_list =
      existing_window ? TabListInterface::From(existing_window) : nullptr;
  if (!tab_list) {
    return false;
  }
  tab_list->OpenTab(urls[0], /*index=*/-1, /*foreground=*/true);
  for (size_t i = 1; i < urls.size(); ++i) {
    tab_list->OpenTab(urls[i], /*index=*/-1, /*foreground=*/false);
  }
  if (ui::BaseWindow* window = existing_window->GetWindow()) {
    window->Activate();
  }
  return true;
}

// Opens `urls` in a new Android browser window via `CreateBrowserWindow()` by
// attaching a `WebContents` for `urls[0]` and opening any remaining URLs as
// background tabs once window creation completes.
void OpenUrlsInNewWindow(Profile* profile,
                         bool is_incognito_request,
                         std::vector<GURL> urls) {
  if (profile->ShutdownStarted()) {
    return;
  }
  // Leave OTR profile teardown to Android's `IncognitoTabHostUtils`-based
  // lifecycle (matching `browser_navigator_android.cc`) rather than calling
  // `ProfileDestroyer::DestroyOTRProfileWhenAppropriate()` directly from C++.
  Profile* target_profile =
      is_incognito_request
          ? profile->GetPrimaryOTRProfile(/*create_if_needed=*/true)
          : profile;
  if (!target_profile ||
      GetBrowserWindowCreationStatusForProfile(*target_profile) !=
          BrowserWindowInterface::CreationStatus::kOk) {
    return;
  }

  // Attach a `WebContents` for `urls[0]` so Android takes the
  // `createNewWindowFromWebContents()` path (enforcing the multi-window
  // instance limit and avoiding a blank/NTP flash), matching
  // `CreateBrowserWindowAndNavigate()`.
  BrowserWindowCreateParams create_params(BrowserWindowInterface::TYPE_NORMAL,
                                          *target_profile,
                                          /*from_user_gesture=*/true);
  create_params.web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(target_profile));
  // Capture before `std::move(create_params)` below.
  base::WeakPtr<content::WebContents> initial_web_contents =
      create_params.web_contents->GetWeakPtr();

  GURL first_url = std::move(urls[0]);
  std::vector<GURL> remaining_urls(std::make_move_iterator(urls.begin() + 1),
                                   std::make_move_iterator(urls.end()));
  auto callback =
      base::BindOnce(&OpenRemainingUrlsInNewWindow, std::move(remaining_urls));
  if (auto& test_creator = GetCreateBrowserWindowCallbackOverride()) {
    CHECK_IS_TEST();
    test_creator.Run(std::move(create_params), std::move(callback));
  } else {
    CreateBrowserWindow(std::move(create_params), std::move(callback));
  }

  // Before returning, `CreateBrowserWindow()` has either wrapped
  // `initial_web_contents` in a tab (so tab helpers observe the navigation)
  // or destroyed it because window creation failed immediately.
  if (content::WebContents* raw_web_contents = initial_web_contents.get()) {
    content::NavigationController::LoadURLParams load_params(first_url);
    load_params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    load_params.has_user_gesture = true;
    raw_web_contents->GetController().LoadURLWithParams(load_params);
  }
}

}  // namespace

/******** Bookmark Opening Helpers ********/

void OpenBookmarksAndroid(content::WebContents* web_contents,
                          const std::vector<raw_ptr<const BookmarkNode>>& nodes,
                          ui::mojom::WindowOpenDisposition disposition,
                          bool open_in_group) {
  if (!web_contents) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return;
  }

  // Allow only dispositions supported on Android; ignore others (e.g.,
  // `kSaveToDisk` and `kNewSplitView`, as split view is unsupported on Android,
  // matching `android_bookmark_bar_action_adapter.cc`).
  switch (disposition) {
    case ui::mojom::WindowOpenDisposition::kCurrentTab:
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
    case ui::mojom::WindowOpenDisposition::kNewWindow:
    case ui::mojom::WindowOpenDisposition::kOffTheRecord:
      break;
    default:
      return;
  }

  // Already in an Incognito profile: normalize `kOffTheRecord` to
  // `kNewForegroundTab` so tabs (and tab groups) open in the current Incognito
  // window instead of creating a redundant second one.
  if (disposition == ui::mojom::WindowOpenDisposition::kOffTheRecord &&
      profile->IsOffTheRecord()) {
    disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }

  const bool opening_in_incognito =
      profile->IsOffTheRecord() ||
      disposition == ui::mojom::WindowOpenDisposition::kOffTheRecord;
  if (opening_in_incognito &&
      IncognitoModePrefs::GetAvailability(profile) ==
          policy::IncognitoModeAvailability::kDisabled) {
    return;
  }

  // Restrict tab-group opening to same-profile, in-window dispositions so
  // `kOffTheRecord` never opens in a regular `TabModel` and `kNewWindow` still
  // creates a new window.
  const bool is_in_group =
      open_in_group &&
      disposition != ui::mojom::WindowOpenDisposition::kOffTheRecord &&
      disposition != ui::mojom::WindowOpenDisposition::kNewWindow;

  // Collect URLs from `nodes` and immediate children of folder nodes (matching
  // `GetURLsToOpen()` and `OpenAllHelper()` in `bookmark_utils_desktop.cc`):
  // - Exclude URLs disallowed in Incognito when opening in Incognito.
  // - Exclude `javascript:` bookmarklets unless opening the first URL in
  //   `kCurrentTab` (outside a tab group), since bookmarklets require an active
  //   page context (see crbug.com/528757894).
  const bool allow_javascript_for_first_url =
      disposition == ui::mojom::WindowOpenDisposition::kCurrentTab &&
      !is_in_group;
  std::vector<GURL> urls_to_open;
  auto add_url_if_allowed = [&](const GURL& url) {
    const bool allow_javascript =
        allow_javascript_for_first_url && urls_to_open.empty();
    if (!allow_javascript && url.SchemeIs(url::kJavaScriptScheme)) {
      return;
    }
    if (opening_in_incognito && !IsURLAllowedInIncognito(url)) {
      return;
    }
    urls_to_open.push_back(url);
  };
  for (const BookmarkNode* node : nodes) {
    if (!node) {
      continue;
    }
    if (node->is_url()) {
      add_url_if_allowed(node->url());
    } else {
      for (const auto& child : node->children()) {
        if (child->is_url()) {
          add_url_if_allowed(child->url());
        }
      }
    }
  }
  if (urls_to_open.empty()) {
    return;
  }

  if (is_in_group) {
    TabModel* tab_model = TabModelList::GetTabModelForWebContents(web_contents);
    if (!tab_model) {
      return;
    }
    std::vector<tabs::TabHandle> tab_handles;
    tab_handles.reserve(urls_to_open.size());
    for (const GURL& url : urls_to_open) {
      if (tabs::TabInterface* tab =
              tab_model->OpenTab(url, /*index=*/-1, /*foreground=*/false)) {
        tab_handles.push_back(tab->GetHandle());
      }
    }
    if (!tab_handles.empty()) {
      std::optional<tab_groups::TabGroupId> group_id =
          tab_model->CreateTabGroup(tab_handles);
      if (group_id.has_value() && nodes.size() == 1 && nodes[0] &&
          nodes[0]->is_folder()) {
        std::optional<tab_groups::TabGroupVisualData> current_visual_data =
            tab_model->GetTabGroupVisualData(*group_id);
        tab_groups::TabGroupColorId color =
            current_visual_data.has_value()
                ? current_visual_data->color()
                : tab_groups::TabGroupColorId::kGrey;
        bool is_collapsed = current_visual_data.has_value()
                                ? current_visual_data->is_collapsed()
                                : false;
        tab_model->SetTabGroupVisualData(
            *group_id, tab_groups::TabGroupVisualData(nodes[0]->GetTitle(),
                                                      color, is_collapsed));
      }
    }
    return;
  }

  // For multi-URL `kOffTheRecord` (only from a regular profile, since
  // `kOffTheRecord` in an Incognito profile was normalized above), reuse an
  // existing Incognito tabbed window if one is already open rather than
  // creating a duplicate Incognito window.
  const bool is_multi_url_new_incognito =
      disposition == ui::mojom::WindowOpenDisposition::kOffTheRecord &&
      urls_to_open.size() > 1;
  if (is_multi_url_new_incognito &&
      TryOpenUrlsInExistingIncognitoWindow(profile, urls_to_open)) {
    return;
  }

  // Create a new Android browser window via `CreateBrowserWindow()` for
  // `kNewWindow` (regular or Incognito) and multi-URL `kOffTheRecord` from a
  // regular profile when no Incognito window exists (so all Incognito URLs open
  // in a single Incognito window without foreground-spamming).
  if (disposition == ui::mojom::WindowOpenDisposition::kNewWindow ||
      is_multi_url_new_incognito) {
    OpenUrlsInNewWindow(profile, is_multi_url_new_incognito,
                        std::move(urls_to_open));
    return;
  }

  for (const GURL& url : urls_to_open) {
    content::OpenURLParams params(url, content::Referrer(), disposition,
                                  ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                                  /*is_renderer_initiated=*/false);
    params.user_gesture = true;
    web_contents->OpenURL(params, /*navigation_handle_callback=*/{});
    if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab ||
        disposition == ui::mojom::WindowOpenDisposition::kNewForegroundTab) {
      disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    }
  }
}

base::AutoReset<CreateBrowserWindowCallbackForTesting>
SetCreateBrowserWindowForTesting(
    CreateBrowserWindowCallbackForTesting callback) {
  CHECK_IS_TEST();
  return base::AutoReset<CreateBrowserWindowCallbackForTesting>(
      &GetCreateBrowserWindowCallbackOverride(), std::move(callback));
}

/******** BookmarksServiceHolder ********/

BookmarksServiceHolder::BookmarksServiceHolder(Profile* profile) {
  if (!profile) {
    return;
  }
  model_ = BookmarkModelFactory::GetForBrowserContext(profile);
  if (!model_) {
    return;
  }
  managed_bookmark_service_ =
      ManagedBookmarkServiceFactory::GetForProfile(profile);
  observation_.Observe(model_);
  if (model_->loaded()) {
    InitializeService();
  }
}

BookmarksServiceHolder::~BookmarksServiceHolder() = default;

void BookmarksServiceHolder::Accept(
    mojo::PendingReceiver<bookmarks_api::mojom::BookmarksService> receiver) {
  if (bookmarks_service_) {
    bookmarks_service_->Accept(std::move(receiver));
  } else if (model_) {
    queued_receivers_.push_back(std::move(receiver));
  }
}

void BookmarksServiceHolder::BookmarkModelChanged() {}

void BookmarksServiceHolder::BookmarkModelLoaded(bool ids_reassigned) {
  InitializeService();
}

void BookmarksServiceHolder::BookmarkModelBeingDeleted() {
  observation_.Reset();
  bookmarks_service_.reset();
  queued_receivers_.clear();
  model_ = nullptr;
  managed_bookmark_service_ = nullptr;
}

void BookmarksServiceHolder::InitializeService() {
  if (bookmarks_service_ || !model_) {
    return;
  }
  bookmarks_service_ = std::make_unique<bookmarks_api::BookmarksServiceImpl>(
      std::make_unique<CombinedBookmarksView>(model_,
                                              managed_bookmark_service_));
  // Drain via a local to guard against re-entrancy.
  auto queued_receivers = std::exchange(queued_receivers_, {});
  for (auto& receiver : queued_receivers) {
    bookmarks_service_->Accept(std::move(receiver));
  }
}

}  // namespace bookmarks
