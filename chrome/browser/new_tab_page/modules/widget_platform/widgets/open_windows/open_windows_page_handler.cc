// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows_page_handler.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/grit/generated_resources.h"
#include "components/sessions/core/session_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model_observer.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"  // nogncheck
#else
#include "base/containers/flat_set.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#endif

namespace {

bool IsEligibleWindow(const BrowserWindowInterface* browser) {
  return browser &&
         browser->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL &&
         !browser->IsDeleteScheduled();
}

// Returns the display title for `browser`. Always returns "This window" for the
// hosting window; otherwise a user-defined window title takes precedence over
// the active tab's title via `WindowMetadataController` (not available on
// Android Desktop), falling back to the active tab's title.
std::string GetWindowTitle(BrowserWindowInterface* browser,
                           TabListInterface* tab_list,
                           bool is_current) {
  if (is_current) {
    return l10n_util::GetStringUTF8(
        IDS_NTP_WIDGET_OPEN_WINDOWS_CURRENT_WINDOW_TITLE);
  }
#if !BUILDFLAG(IS_ANDROID)
  if (const auto* metadata = WindowMetadataController::From(browser)) {
    return base::UTF16ToUTF8(
        metadata->GetWindowTitleForCurrentTab(/*include_app_name=*/false));
  }
#endif
  if (tabs::TabInterface* active_tab = tab_list->GetActiveTab();
      active_tab && active_tab->GetContents()) {
    return base::UTF16ToUTF8(active_tab->GetContents()->GetTitle());
  }
  return std::string();
}

int NumTabGroups(TabListInterface* tab_list,
                 std::optional<tab_groups::TabGroupId> closing_group_id) {
  int count = 0;
  for (const tab_groups::TabGroupId& group_id : tab_list->ListTabGroups()) {
    if (group_id != closing_group_id) {
      ++count;
    }
  }
  return count;
}

std::string FormatWindowSubtitle(int tab_count, int group_count) {
  const std::u16string tabs_text = l10n_util::GetPluralStringFUTF16(
      IDS_NTP_WIDGET_OPEN_WINDOWS_TAB_COUNT, tab_count);
  if (group_count <= 0) {
    return base::UTF16ToUTF8(tabs_text);
  }
  const std::u16string groups_text = l10n_util::GetPluralStringFUTF16(
      IDS_NTP_WIDGET_OPEN_WINDOWS_GROUP_COUNT, group_count);
  return l10n_util::GetStringFUTF8(IDS_NTP_WIDGET_OPEN_WINDOWS_TABS_AND_GROUPS,
                                   tabs_text, groups_text);
}

std::string FormatFooterSummary(size_t window_count, int total_tab_count) {
  if (window_count == 0) {
    return std::string();
  }
  const std::u16string windows_text =
      l10n_util::GetPluralStringFUTF16(IDS_NTP_WIDGET_OPEN_WINDOWS_WINDOW_COUNT,
                                       base::checked_cast<int>(window_count));
  const std::u16string tabs_text = l10n_util::GetPluralStringFUTF16(
      IDS_NTP_WIDGET_OPEN_WINDOWS_TAB_COUNT, total_tab_count);
  return l10n_util::GetStringFUTF8(IDS_NTP_WIDGET_OPEN_WINDOWS_FOOTER_SUMMARY,
                                   windows_text, tabs_text);
}
}  // namespace

// Observes title changes on a single window's active `WebContents`.
class OpenWindowPageHandler::ActiveTabTitleObserver
    : public content::WebContentsObserver {
 public:
  ActiveTabTitleObserver(content::WebContents* web_contents,
                         base::RepeatingClosure on_title_changed)
      : content::WebContentsObserver(web_contents),
        on_title_changed_(std::move(on_title_changed)) {}

  void SetWebContents(content::WebContents* web_contents) {
    if (this->web_contents() != web_contents) {
      Observe(web_contents);
    }
  }

  // content::WebContentsObserver:
  void TitleWasSet(content::NavigationEntry* entry) override {
    on_title_changed_.Run();
  }

 private:
  base::RepeatingClosure on_title_changed_;
};

#if BUILDFLAG(IS_ANDROID)
class OpenWindowPageHandler::TabGroupObserver : public TabModelObserver {
 public:
  using GroupChangedCallback =
      base::RepeatingCallback<void(std::optional<tab_groups::TabGroupId>)>;

  explicit TabGroupObserver(GroupChangedCallback on_group_changed)
      : on_group_changed_(std::move(on_group_changed)) {}
  ~TabGroupObserver() override = default;

  void Observe(BrowserWindowInterface* browser) {
    if (!browser->GetSessionID().is_valid()) {
      return;
    }
    if (TabModel* tab_model = TabModelList::FindTabModelWithWindowSessionId(
            browser->GetSessionID());
        tab_model && !tab_model_observations_.IsObservingSource(tab_model)) {
      tab_model_observations_.AddObservation(tab_model);
      tab_models_[browser] = tab_model;
    }
  }

  bool Unobserve(BrowserWindowInterface* browser) {
    if (auto it = tab_models_.find(browser); it != tab_models_.end()) {
      if (tab_model_observations_.IsObservingSource(it->second)) {
        tab_model_observations_.RemoveObservation(it->second);
      }
      tab_models_.erase(it);
      return true;
    }
    return false;
  }

 private:
  // TabModelObserver:
  void OnTabGroupCreated(tab_groups::TabGroupId group_id) override {
    on_group_changed_.Run(std::nullopt);
  }

  void OnTabGroupRemoving(tab_groups::TabGroupId group_id) override {
    // `TabModel` notifies `OnTabGroupRemoving` before removing the group, so
    // pass `group_id` to exclude it from the count.
    on_group_changed_.Run(group_id);
  }

  void OnTabModelDestroyed(TabModel& tab_model) override {
    if (tab_model_observations_.IsObservingSource(&tab_model)) {
      tab_model_observations_.RemoveObservation(&tab_model);
    }
    base::EraseIf(tab_models_, [&tab_model](const auto& entry) {
      return entry.second == &tab_model;
    });
  }

  GroupChangedCallback on_group_changed_;
  base::ScopedMultiSourceObservation<TabModel, TabModelObserver>
      tab_model_observations_{this};
  base::flat_map<raw_ptr<BrowserWindowInterface>, raw_ptr<TabModel>>
      tab_models_;
};
#else
class OpenWindowPageHandler::TabGroupObserver : public TabStripModelObserver {
 public:
  using GroupChangedCallback =
      base::RepeatingCallback<void(std::optional<tab_groups::TabGroupId>)>;

  explicit TabGroupObserver(GroupChangedCallback on_group_changed)
      : on_group_changed_(std::move(on_group_changed)) {}
  ~TabGroupObserver() override = default;

  void Observe(BrowserWindowInterface* browser) {
    if (TabStripModel* tab_strip_model = browser->GetTabStripModel();
        tab_strip_model && observed_models_.insert(tab_strip_model).second) {
      tab_strip_model->AddObserver(this);
    }
  }

  bool Unobserve(BrowserWindowInterface* browser) {
    if (TabStripModel* tab_strip_model = browser->GetTabStripModel();
        tab_strip_model && observed_models_.erase(tab_strip_model) > 0) {
      tab_strip_model->RemoveObserver(this);
      return true;
    }
    return false;
  }

 private:
  // TabStripModelObserver:
  void OnTabGroupChanged(const TabGroupChange& change) override {
    if (change.type == TabGroupChange::kCreated) {
      on_group_changed_.Run(std::nullopt);
    } else if (change.type == TabGroupChange::kClosed) {
      // `TabStripModel` notifies `kClosed` immediately before removing the
      // group from `TabGroupModel`, so pass `change.group` to exclude it from
      // the count.
      on_group_changed_.Run(change.group);
    }
  }

  void OnTabStripModelDestroyed(TabStripModel* tab_strip_model) override {
    observed_models_.erase(tab_strip_model);
  }

  GroupChangedCallback on_group_changed_;
  base::flat_set<raw_ptr<TabStripModel>> observed_models_;
};
#endif  // BUILDFLAG(IS_ANDROID)

OpenWindowPageHandler::OpenWindowPageHandler(
    mojo::PendingReceiver<ntp::open_windows::mojom::PageHandler>
        pending_page_handler,
    mojo::PendingRemote<ntp::open_windows::mojom::Page> pending_page,
    BrowserCollection* browser_collection,
    BrowserWindowGetter current_browser_getter,
    Profile* profile,
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      browser_collection_(browser_collection),
      current_browser_getter_(std::move(current_browser_getter)),
      profile_(profile),
      page_(std::move(pending_page)),
      page_handler_(this, std::move(pending_page_handler)),
      tab_group_observer_(std::make_unique<TabGroupObserver>(
          base::BindRepeating(&OpenWindowPageHandler::NotifyWindowsChanged,
                              base::Unretained(this)))) {
  CHECK(profile_);
  if (browser_collection_) {
    browser_collection_observation_.Observe(browser_collection_);
    browser_collection_->ForEach(
        [this](BrowserWindowInterface* browser) {
          if (IsEligibleWindow(browser)) {
            ObserveBrowser(browser);
          }
          return true;
        },
        BrowserCollection::Order::kCreation);
  }
}

OpenWindowPageHandler::~OpenWindowPageHandler() = default;

void OpenWindowPageHandler::ActivateWindow(int32_t session_id) {
  const SessionID id = SessionID::FromSerializedValue(session_id);
  if (!browser_collection_ || !id.is_valid()) {
    return;
  }

  BrowserWindowInterface* browser = browser_collection_->FindBrowserWithID(id);
  if (!IsEligibleWindow(browser)) {
    return;
  }

  if (ui::BaseWindow* window = browser->GetWindow()) {
    window->Activate();
  }
}

void OpenWindowPageHandler::OpenNewWindow() {
#if BUILDFLAG(IS_ANDROID)
  BrowserWindowCreateParams params(BrowserWindowInterface::TYPE_NORMAL,
                                   profile_, /*from_user_gesture=*/true);
  CreateBrowserWindow(std::move(params), base::DoNothing());
#else
  chrome::NewEmptyWindow(profile_);
#endif
}

void OpenWindowPageHandler::UpdateOpenWindows() {
  NotifyWindowsChanged();
}

ntp::open_windows::mojom::OpenWindowsDetailsPtr
OpenWindowPageHandler::BuildWindows(
    std::optional<tab_groups::TabGroupId> closing_group_id) const {
  auto details = ntp::open_windows::mojom::OpenWindowsDetails::New();
  if (!browser_collection_) {
    return details;
  }

  BrowserWindowInterface* current_browser =
      current_browser_getter_ ? current_browser_getter_.Run() : nullptr;

  ntp::open_windows::mojom::OpenWindowPtr current_window;
  std::vector<ntp::open_windows::mojom::OpenWindowPtr> other_windows;
  int total_tab_count = 0;

  browser_collection_->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (!IsEligibleWindow(browser)) {
          return true;
        }
        TabListInterface* tab_list = TabListInterface::From(browser);
        if (!tab_list) {
          return true;
        }
        const int tab_count = tab_list->GetTabCount();
        if (tab_count == 0) {
          return true;
        }

        total_tab_count += tab_count;

        const bool is_current = (browser == current_browser);
        auto item = ntp::open_windows::mojom::OpenWindow::New();
        item->session_id = browser->GetSessionID().id();
        item->title = GetWindowTitle(browser, tab_list, is_current);
        item->subtitle = FormatWindowSubtitle(
            tab_count, NumTabGroups(tab_list, closing_group_id));
        item->is_current = is_current;

        if (is_current) {
          current_window = std::move(item);
        } else {
          other_windows.push_back(std::move(item));
        }
        return true;
      },
      BrowserCollection::Order::kActivation);

  details->windows.reserve((current_window ? 1 : 0) + other_windows.size());
  if (current_window) {
    details->windows.push_back(std::move(current_window));
  }
  for (auto& window : other_windows) {
    details->windows.push_back(std::move(window));
  }
  details->summary =
      FormatFooterSummary(details->windows.size(), total_tab_count);
  return details;
}

void OpenWindowPageHandler::NotifyWindowsChanged(
    std::optional<tab_groups::TabGroupId> closing_group_id) {
  if (web_contents() &&
      web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
    has_pending_update_ = true;
    return;
  }
  has_pending_update_ = false;
  page_->SetOpenWindows(BuildWindows(closing_group_id));
}

void OpenWindowPageHandler::ObserveBrowser(BrowserWindowInterface* browser) {
  TabListInterface* tab_list = TabListInterface::From(browser);
  if (tab_list) {
    if (!tab_list_observations_.IsObservingSource(tab_list)) {
      tab_list_observations_.AddObservation(tab_list);
    }
    UpdateActiveTabObserver(tab_list);
  }
  tab_group_observer_->Observe(browser);
}

bool OpenWindowPageHandler::UnobserveBrowser(BrowserWindowInterface* browser) {
  bool was_observing = false;
  TabListInterface* tab_list = TabListInterface::From(browser);
  if (tab_list) {
    if (tab_list_observations_.IsObservingSource(tab_list)) {
      tab_list_observations_.RemoveObservation(tab_list);
      was_observing = true;
    }
    was_observing |= active_tab_observers_.erase(tab_list) > 0;
  }
  was_observing |= tab_group_observer_->Unobserve(browser);
  return was_observing;
}

void OpenWindowPageHandler::UpdateActiveTabObserver(
    TabListInterface* tab_list) {
  tabs::TabInterface* active_tab = tab_list->GetActiveTab();
  content::WebContents* active_contents =
      active_tab ? active_tab->GetContents() : nullptr;
  auto& observer = active_tab_observers_[tab_list];
  if (!observer) {
    observer = std::make_unique<ActiveTabTitleObserver>(
        active_contents,
        base::BindRepeating(&OpenWindowPageHandler::OnActiveTabTitleChanged,
                            base::Unretained(this)));
  } else {
    observer->SetWebContents(active_contents);
  }
}

void OpenWindowPageHandler::OnActiveTabTitleChanged() {
  NotifyWindowsChanged();
}

void OpenWindowPageHandler::OnBrowserCreated(BrowserWindowInterface* browser) {
  if (!IsEligibleWindow(browser)) {
    return;
  }
  ObserveBrowser(browser);
  NotifyWindowsChanged();
}

void OpenWindowPageHandler::OnBrowserClosed(BrowserWindowInterface* browser) {
  if (UnobserveBrowser(browser)) {
    NotifyWindowsChanged();
  }
}

void OpenWindowPageHandler::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  if (!IsEligibleWindow(browser)) {
    return;
  }
  NotifyWindowsChanged();
}

void OpenWindowPageHandler::OnTabAdded(TabListInterface& tab_list,
                                       tabs::TabInterface* tab,
                                       int index) {
  UpdateActiveTabObserver(&tab_list);
  NotifyWindowsChanged();
}

void OpenWindowPageHandler::OnActiveTabChanged(TabListInterface& tab_list,
                                               tabs::TabInterface* tab) {
  if (tab_list.IsClosingAllTabs()) {
    return;
  }
  UpdateActiveTabObserver(&tab_list);
  NotifyWindowsChanged();
}

void OpenWindowPageHandler::OnTabRemoved(TabListInterface& tab_list,
                                         tabs::TabInterface* tab,
                                         TabRemovedReason removed_reason) {
  if (tab_list.IsClosingAllTabs()) {
    return;
  }
  UpdateActiveTabObserver(&tab_list);
  NotifyWindowsChanged();
}

void OpenWindowPageHandler::OnWebContentsReplaced(
    TabListInterface& tab_list,
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  if (tab != tab_list.GetActiveTab()) {
    return;
  }
  UpdateActiveTabObserver(&tab_list);
  NotifyWindowsChanged();
}

void OpenWindowPageHandler::OnTabListDestroyed(TabListInterface& tab_list) {
  if (tab_list_observations_.IsObservingSource(&tab_list)) {
    tab_list_observations_.RemoveObservation(&tab_list);
  }
  active_tab_observers_.erase(&tab_list);
  NotifyWindowsChanged();
}

void OpenWindowPageHandler::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility == content::Visibility::VISIBLE && has_pending_update_) {
    NotifyWindowsChanged();
  }
}
