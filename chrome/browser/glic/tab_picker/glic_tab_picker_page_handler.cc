// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/tab_picker/glic_tab_picker_page_handler.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/tab_picker/glic_tab_picker_ui.h"
#include "chrome/browser/glic/tab_picker/glic_tab_preview_provider.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/grit/generated_resources.h"
#include "components/strings/grit/components_strings.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace glic {
namespace {

GURL GetDisplayUrl(tabs::TabInterface* tab) {
  content::WebContents* contents = tab->GetContents();
  if (!contents) {
    return GURL();
  }
  const GURL& committed_url = contents->GetLastCommittedURL();
  if (committed_url.is_valid() && !committed_url.is_empty()) {
    return committed_url;
  }
  return GURL(url::kAboutBlankURL);
}

std::string FormatDomain(const GURL& url) {
  std::string domain =
      base::UTF16ToUTF8(url_formatter::FormatUrlForSecurityDisplay(
          url, url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS));
  if (domain.empty()) {
    domain = url.spec();
  }
  return domain;
}

std::string GetTabDisplayTitle(tabs::TabInterface* tab,
                               const std::string& fallback_domain) {
  std::string utf8_title = base::UTF16ToUTF8(tab->GetTitle());
  if (!utf8_title.empty()) {
    return utf8_title;
  }
  return !fallback_domain.empty() ? fallback_domain
                                  : l10n_util::GetStringUTF8(IDS_NEW_TAB_TITLE);
}

std::string FormatShareButtonLabel(uint32_t count) {
  return base::UTF16ToUTF8(l10n_util::GetPluralStringFUTF16(
      IDS_GLIC_TAB_PICKER_SHARE_WITH_COUNT_BUTTON,
      base::saturated_cast<int>(count)));
}

}  // namespace

GlicTabPickerPageHandler::GlicTabPickerPageHandler(
    Profile* profile,
    base::WeakPtr<GlicTabPickerDelegate> delegate,
    mojo::PendingRemote<tab_picker::mojom::Page> page,
    mojo::PendingReceiver<tab_picker::mojom::PageHandler> receiver)
    : profile_(profile),
      delegate_(std::move(delegate)),
      page_(std::move(page)),
      receiver_(this, std::move(receiver)),
      preview_provider_(GlicTabPreviewProvider::Create()) {
  receiver_.set_disconnect_handler(base::BindOnce(
      &GlicTabPickerPageHandler::OnDisconnected, base::Unretained(this)));
  StartObserving();
}

GlicTabPickerPageHandler::~GlicTabPickerPageHandler() {
  StopObserving();
}

void GlicTabPickerPageHandler::SetDelegate(
    base::WeakPtr<GlicTabPickerDelegate> delegate) {
  StopObserving();
  delegate_ = std::move(delegate);
  StartObserving();
  PushWindowsUpdate();
}

void GlicTabPickerPageHandler::StartObserving() {
  if (!profile_ || !delegate_ || is_closing_) {
    return;
  }

  tab_observer_ = GlicTabObserver::Create(
      profile_, base::BindRepeating(&GlicTabPickerPageHandler::OnTabEvent,
                                    base::Unretained(this)));

  if (ProfileBrowserCollection* collection =
          ProfileBrowserCollection::GetForProfile(profile_)) {
    browser_collection_observation_.Observe(collection);
  }

  selection_changed_subscription_ = delegate_->AddSelectionChangedCallback(
      base::BindRepeating(&GlicTabPickerPageHandler::OnSelectedTabsChanged,
                          base::Unretained(this)));
}

void GlicTabPickerPageHandler::StopObserving() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (preview_provider_) {
    preview_provider_->Cancel();
  }
  selection_changed_subscription_ = {};
  tab_observer_.reset();
  browser_collection_observation_.Reset();
}

void GlicTabPickerPageHandler::OnDisconnected() {
  is_closing_ = true;
  StopObserving();
}

void GlicTabPickerPageHandler::GetInitialState(
    GetInitialStateCallback callback) {
  auto state = tab_picker::mojom::PickerInitState::New();
  if (delegate_) {
    state->heading = base::UTF16ToUTF8(delegate_->GetHeadingText());
    state->privacy_note = base::UTF16ToUTF8(delegate_->GetPrivacyNoteText());
  } else {
    state->heading =
        l10n_util::GetStringUTF8(IDS_GLIC_TAB_PICKER_TITLE_DEFAULT);
    state->privacy_note =
        l10n_util::GetStringUTF8(IDS_GLIC_TAB_PICKER_PRIVACY_NOTE_DEFAULT);
  }
  state->windows = BuildWindowGroups();
  state->max_selectable_tabs = ComputeMaxSelectableTabs();

  uint32_t initial_selected_count = 0;
  for (const auto& group : state->windows) {
    for (const auto& tab : group->tabs) {
      if (tab->initially_shared &&
          initial_selected_count < state->max_selectable_tabs) {
        ++initial_selected_count;
      }
    }
  }
  state->share_button_label = FormatShareButtonLabel(initial_selected_count);
  initial_state_sent_ = true;
  std::move(callback).Run(std::move(state));
}

void GlicTabPickerPageHandler::GetShareButtonLabel(
    uint32_t count,
    GetShareButtonLabelCallback callback) {
  std::move(callback).Run(FormatShareButtonLabel(count));
}

void GlicTabPickerPageHandler::SetPreviewTab(std::optional<int32_t> tab_id) {
  if (preview_provider_) {
    preview_provider_->Cancel();
  }
  const uint64_t request_id = ++preview_request_id_;
  preview_tab_id_ = tab_id;

  if (is_closing_ || !tab_id.has_value()) {
    return;
  }

  tabs::TabInterface* tab = ResolveEligibleTab(*tab_id);
  if (!tab || !page_ ||
      IsScreenshotBlockedByEnterprisePolicy(tab->GetContents())) {
    if (page_) {
      page_->OnTabThumbnailUpdated(*tab_id, std::nullopt);
    }
    return;
  }

  if (preview_provider_) {
    preview_provider_->RequestPreview(
        tab, base::BindRepeating(&GlicTabPickerPageHandler::OnPreviewUpdated,
                                 weak_ptr_factory_.GetWeakPtr(), request_id,
                                 *tab_id));
  }
}

void GlicTabPickerPageHandler::ConfirmSelection(
    const std::vector<int32_t>& selected_tab_ids) {
  if (is_closing_) {
    return;
  }
  is_closing_ = true;

  if (!delegate_) {
    return;
  }

  base::WeakPtr<GlicTabPickerPageHandler> weak_self =
      weak_ptr_factory_.GetWeakPtr();

  base::flat_set<tabs::TabHandle> currently_selected;
  for (const tabs::TabHandle& handle : delegate_->GetSelectedTabs()) {
    if (tabs::TabInterface* tab = handle.Get();
        tab && IsEligiblePickerTab(tab)) {
      currently_selected.insert(handle);
    }
  }

  const uint32_t max_selectable = ComputeMaxSelectableTabs();
  base::flat_set<tabs::TabHandle> desired_set;
  std::vector<tabs::TabHandle> desired_ordered;
  for (int32_t tab_id : selected_tab_ids) {
    if (desired_ordered.size() >= max_selectable) {
      break;
    }
    tabs::TabInterface* tab = ResolveEligibleTab(tab_id);
    if (!tab) {
      continue;
    }
    tabs::TabHandle handle = tab->GetHandle();
    if (desired_set.insert(handle).second) {
      desired_ordered.push_back(handle);
    }
  }

  std::vector<tabs::TabHandle> tabs_to_deselect;
  for (const tabs::TabHandle& handle : currently_selected) {
    if (!desired_set.contains(handle)) {
      tabs_to_deselect.push_back(handle);
    }
  }

  std::vector<tabs::TabHandle> tabs_to_select;
  for (const tabs::TabHandle& handle : desired_ordered) {
    if (!currently_selected.contains(handle)) {
      tabs_to_select.push_back(handle);
    }
  }

  if (!tabs_to_deselect.empty() || !tabs_to_select.empty()) {
    delegate_->ApplySelectionChanges(tabs_to_deselect, tabs_to_select);
    if (!weak_self) {
      return;
    }
  }

  if (delegate_) {
    delegate_->CloseModal();
  }
}

void GlicTabPickerPageHandler::Cancel() {
  if (is_closing_) {
    return;
  }
  is_closing_ = true;
  if (delegate_) {
    delegate_->CloseModal();
  }
}

void GlicTabPickerPageHandler::OnBrowserCreated(
    BrowserWindowInterface* browser) {
  if (!browser || browser->GetProfile() != profile_ ||
      browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
    return;
  }
  PushWindowsUpdate();
}

void GlicTabPickerPageHandler::OnBrowserClosed(
    BrowserWindowInterface* browser) {
  if (!browser || browser->GetProfile() != profile_ ||
      browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
    return;
  }
  PushWindowsUpdate();
}

void GlicTabPickerPageHandler::OnTabEvent(const GlicTabEvent& event) {
  if (std::holds_alternative<TabActivationEvent>(event)) {
    return;
  }
  PushWindowsUpdate();
}

void GlicTabPickerPageHandler::OnSelectedTabsChanged() {
  if (is_closing_ || !initial_state_sent_ || !page_) {
    return;
  }
  page_->OnSharedTabsUpdated(BuildSharedTabIds(), ComputeMaxSelectableTabs());
}

void GlicTabPickerPageHandler::PushWindowsUpdate() {
  if (is_closing_ || !initial_state_sent_ || !page_) {
    return;
  }
  page_->OnWindowsUpdated(BuildWindowGroups(), ComputeMaxSelectableTabs());
}

void GlicTabPickerPageHandler::OnPreviewUpdated(
    uint64_t request_id,
    int32_t tab_id,
    std::optional<mojo_base::BigBuffer> jpeg_data) {
  if (is_closing_ || !page_ || request_id != preview_request_id_ ||
      preview_tab_id_ != tab_id) {
    return;
  }
  tabs::TabInterface* tab = ResolveEligibleTab(tab_id);
  if (!tab || IsScreenshotBlockedByEnterprisePolicy(tab->GetContents())) {
    page_->OnTabThumbnailUpdated(tab_id, std::nullopt);
    return;
  }
  page_->OnTabThumbnailUpdated(tab_id, std::move(jpeg_data));
}

bool GlicTabPickerPageHandler::IsEligiblePickerTab(
    tabs::TabInterface* tab) const {
  if (!delegate_ || !IsTabValidForPinningInProfile(tab, profile_)) {
    return false;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (!browser ||
      browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
      browser->IsDeleteScheduled()) {
    return false;
  }
  content::WebContents* contents = tab->GetContents();
  if (!contents || contents->IsBeingDestroyed()) {
    return false;
  }
  if (delegate_->GetExcludedTabs().contains(tab->GetHandle())) {
    return false;
  }
  return IsTabValidForSharing(tab);
}

tabs::TabInterface* GlicTabPickerPageHandler::ResolveEligibleTab(
    int32_t tab_id) const {
  tabs::TabInterface* tab = tabs::TabHandle(tab_id).Get();
  return IsEligiblePickerTab(tab) ? tab : nullptr;
}

uint32_t GlicTabPickerPageHandler::ComputeMaxSelectableTabs() const {
  if (!delegate_) {
    return 0;
  }
  const uint32_t max_selected = delegate_->GetMaxSelectedTabs();
  uint32_t non_picker_selected_count = 0;
  for (const tabs::TabHandle& handle : delegate_->GetSelectedTabs()) {
    if (tabs::TabInterface* tab = handle.Get();
        tab && !IsEligiblePickerTab(tab)) {
      ++non_picker_selected_count;
    }
  }
  return max_selected > non_picker_selected_count
             ? max_selected - non_picker_selected_count
             : 0;
}

std::vector<tab_picker::mojom::WindowGroupPtr>
GlicTabPickerPageHandler::BuildWindowGroups() const {
  std::vector<tab_picker::mojom::WindowGroupPtr> groups;
  if (!profile_ || !delegate_) {
    return groups;
  }

  ProfileBrowserCollection* collection =
      ProfileBrowserCollection::GetForProfile(profile_);
  if (!collection) {
    return groups;
  }

  base::flat_set<tabs::TabHandle> shared_handles;
  for (const tabs::TabHandle& handle : delegate_->GetSelectedTabs()) {
    if (tabs::TabInterface* tab = handle.Get();
        tab && IsEligiblePickerTab(tab)) {
      shared_handles.insert(handle);
    }
  }

  BrowserWindowInterface* current_browser = nullptr;
  if (tabs::TabInterface* host_tab = delegate_->GetHostTabHandle().Get()) {
    current_browser = host_tab->GetBrowserWindowInterface();
  }

  std::vector<BrowserWindowInterface*> ordered_browsers;
  collection->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
            browser->IsDeleteScheduled()) {
          return true;
        }
        ordered_browsers.push_back(browser);
        return true;
      },
      BrowserCollection::Order::kActivation);

  if (!current_browser && !ordered_browsers.empty()) {
    current_browser = ordered_browsers.front();
  }

  if (current_browser) {
    auto it = std::ranges::find(ordered_browsers, current_browser);
    if (it != ordered_browsers.end() && it != ordered_browsers.begin()) {
      std::rotate(ordered_browsers.begin(), it, it + 1);
    }
  }

  for (BrowserWindowInterface* browser : ordered_browsers) {
    TabListInterface* tab_list = TabListInterface::From(browser);
    if (!tab_list) {
      continue;
    }

    auto group = tab_picker::mojom::WindowGroup::New();
    group->is_current_window = (browser == current_browser);

    for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
      if (!IsEligiblePickerTab(tab)) {
        continue;
      }

      const tabs::TabHandle handle = tab->GetHandle();
      GURL url = GetDisplayUrl(tab);
      const std::string domain = FormatDomain(url);
      auto item = tab_picker::mojom::TabItem::New();
      item->tab_id = handle.raw_value();
      item->title = GetTabDisplayTitle(tab, domain);
      item->url = std::move(url);
      item->domain = domain;
      item->initially_shared = shared_handles.contains(handle);

      if (std::optional<tab_groups::TabGroupId> group_id = tab->GetGroup();
          group_id.has_value()) {
        if (std::optional<tab_groups::TabGroupVisualData> visual_data =
                tab_list->GetTabGroupVisualData(*group_id);
            visual_data.has_value()) {
          auto group_info = tab_picker::mojom::TabGroupInfo::New();
          group_info->title = base::UTF16ToUTF8(visual_data->title());
          group_info->color = visual_data->color();
          item->group = std::move(group_info);
        }
      }

      group->tabs.push_back(std::move(item));
    }

    if (!group->tabs.empty()) {
      groups.push_back(std::move(group));
    }
  }

  return groups;
}

std::vector<int32_t> GlicTabPickerPageHandler::BuildSharedTabIds() const {
  std::vector<int32_t> shared_ids;
  if (!delegate_) {
    return shared_ids;
  }
  for (const tabs::TabHandle& handle : delegate_->GetSelectedTabs()) {
    if (tabs::TabInterface* tab = handle.Get();
        tab && IsEligiblePickerTab(tab)) {
      shared_ids.push_back(handle.raw_value());
    }
  }
  return shared_ids;
}

}  // namespace glic
