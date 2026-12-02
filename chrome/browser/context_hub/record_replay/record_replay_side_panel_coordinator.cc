// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_scope.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/controls/webview/web_contents_delegate_views.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"
#include "ui/views/view_hierarchy_changed_details.h"
#include "url/gurl.h"

namespace context_hub {
namespace {

// Minimal `views::WebView` wrapper for `ContextHubUI` (which inherits
// `ui::MojoWebUIController` rather than `TopChromeWebUIController`) that
// mirrors `SidePanelWebUIView`'s `WasShown()` / `WasHidden()` lifecycle hooks
// when the entry view is swapped out and cached across side panel switches.
class RecordReplaySidePanelWebView : public views::WebView {
  METADATA_HEADER(RecordReplaySidePanelWebView, views::WebView)

 public:
  explicit RecordReplaySidePanelWebView(content::BrowserContext* context)
      : views::WebView(context) {}
  RecordReplaySidePanelWebView(const RecordReplaySidePanelWebView&) = delete;
  RecordReplaySidePanelWebView& operator=(const RecordReplaySidePanelWebView&) =
      delete;
  ~RecordReplaySidePanelWebView() override = default;

 private:
  // views::WebView:
  void ViewHierarchyChanged(
      const views::ViewHierarchyChangedDetails& details) override {
    views::WebView::ViewHierarchyChanged(details);
    if (details.child != this || !web_contents()) {
      return;
    }
    if (details.is_add) {
      web_contents()->WasShown();
    } else if (!details.move_view) {
      web_contents()->WasHidden();
    }
  }
};

BEGIN_METADATA(RecordReplaySidePanelWebView)
END_METADATA

SidePanelEntryKey GetRecordReplaySidePanelKey() {
  return SidePanelEntryKey(SidePanelEntryId::kRecordReplay);
}

bool IsEligibleBrowser(Profile& profile, BrowserWindowInterface* browser) {
  return browser && !browser->IsDeleteScheduled() &&
         browser->GetProfile() == &profile &&
         browser->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL;
}

BrowserWindowInterface* FindMostRecentlyActiveEligibleBrowser(
    Profile& profile) {
  ProfileBrowserCollection* collection =
      ProfileBrowserCollection::GetForProfile(&profile);
  if (!collection) {
    return nullptr;
  }
  BrowserWindowInterface* active_browser = nullptr;
  collection->ForEach(
      [&profile, &active_browser](BrowserWindowInterface* browser) {
        if (IsEligibleBrowser(profile, browser)) {
          active_browser = browser;
          return false;
        }
        return true;
      },
      BrowserCollection::Order::kActivation);
  return active_browser;
}

std::unique_ptr<views::View> CreateSidePanelWebView(
    SidePanelEntryScope& scope) {
  constexpr std::string_view kSidePanelQueryAndHash =
      "?side_panel=1#record-replay";
  const GURL url(
      base::StrCat({chrome::kChromeUIContextHubURL, kSidePanelQueryAndHash}));
  auto web_view = std::make_unique<RecordReplaySidePanelWebView>(
      scope.GetBrowserWindowInterface().GetProfile());
  web_view->SetAcceleratorHandling(
      views::WebContentsAcceleratorHandling::kEnabled);
  // Set embedding context before `LoadInitialURL()` so synchronous WebUI setup
  // during navigation can already resolve the embedding browser.
  content::WebContents* web_contents = web_view->GetWebContents(url);
  webui::SetBrowserWindowInterface(web_contents,
                                   &scope.GetBrowserWindowInterface());
  web_view->LoadInitialURL(url);
  return web_view;
}

}  // namespace

RecordReplaySidePanelCoordinator::ObservedEntry::ObservedEntry(
    base::WeakPtr<SidePanelEntry> entry,
    base::CallbackListSubscription browser_close_subscription)
    : entry(std::move(entry)),
      browser_close_subscription(std::move(browser_close_subscription)) {}
RecordReplaySidePanelCoordinator::ObservedEntry::ObservedEntry(
    ObservedEntry&&) = default;
RecordReplaySidePanelCoordinator::ObservedEntry&
RecordReplaySidePanelCoordinator::ObservedEntry::operator=(ObservedEntry&&) =
    default;
RecordReplaySidePanelCoordinator::ObservedEntry::~ObservedEntry() = default;

RecordReplaySidePanelCoordinator::RecordReplaySidePanelCoordinator(
    Profile* profile,
    SkillRecordingService* skill_recording_service)
    : profile_(CHECK_DEREF(profile)),
      skill_recording_service_(&CHECK_DEREF(skill_recording_service)) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  service_observation_.Observe(skill_recording_service_.get());
  if (ProfileBrowserCollection* collection =
          ProfileBrowserCollection::GetForProfile(&profile_.get())) {
    browser_collection_observation_.Observe(collection);
  }
}

RecordReplaySidePanelCoordinator::~RecordReplaySidePanelCoordinator() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Shutdown();
}

void RecordReplaySidePanelCoordinator::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_) {
    return;
  }
  is_shut_down_ = true;
  is_dismissed_for_current_session_ = false;
  service_observation_.Reset();
  browser_collection_observation_.Reset();
  skill_recording_service_ = nullptr;
  ClearObservedEntries();
}

void RecordReplaySidePanelCoordinator::ShowForBrowser(
    BrowserWindowInterface* browser) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || !IsEligibleBrowser(profile_.get(), browser)) {
    return;
  }
  is_dismissed_for_current_session_ = false;
  EnsureRegisteredAndShow(browser, /*force_show=*/true);
}

void RecordReplaySidePanelCoordinator::CloseForBrowser(
    BrowserWindowInterface* browser,
    bool suppress_animations) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || !browser || browser->GetProfile() != &profile_.get()) {
    return;
  }
  const SidePanelEntryKey key = GetRecordReplaySidePanelKey();
  if (SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
      side_panel_ui &&
      side_panel_ui->IsSidePanelEntryShowing(key, /*for_tab=*/false)) {
    MarkDismissedForCurrentSession();
    side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                         suppress_animations);
  }
}

void RecordReplaySidePanelCoordinator::OnRecordingStarted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_) {
    return;
  }
  is_dismissed_for_current_session_ = false;
  if (BrowserWindowInterface* active_browser =
          FindMostRecentlyActiveEligibleBrowser(profile_.get())) {
    EnsureRegisteredAndShow(active_browser, /*force_show=*/true);
  }
}

void RecordReplaySidePanelCoordinator::OnRecordingStopped(
    const RecordingArtifacts& artifacts) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_dismissed_for_current_session_ = false;
}

void RecordReplaySidePanelCoordinator::OnSkillRecordingServiceShuttingDown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Shutdown();
}

void RecordReplaySidePanelCoordinator::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_shut_down_ && ShouldAutoShow()) {
    EnsureRegisteredAndShow(browser, /*force_show=*/false);
  }
}

void RecordReplaySidePanelCoordinator::OnTrackedBrowserClosed(
    BrowserWindowInterface* browser) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(browser);
  auto it = observed_entries_.find(browser);
  if (it == observed_entries_.end()) {
    return;
  }
  ObservedEntry observed = std::move(it->second);
  observed_entries_.erase(it);
  if (observed.entry) {
    observed.entry->RemoveObserver(this);
  }
}

void RecordReplaySidePanelCoordinator::OnEntryWillHide(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || reason != SidePanelEntryHideReason::kSidePanelClosed) {
    return;
  }
  for (const auto& [browser, observed] : observed_entries_) {
    if (observed.entry.get() == entry) {
      TabStripModel* tab_strip_model = browser->GetTabStripModel();
      // Ignore `kSidePanelClosed` fired during browser window teardown after
      // all tabs have been closed.
      if (browser->IsDeleteScheduled() ||
          (tab_strip_model &&
           (tab_strip_model->closing_all() || tab_strip_model->empty()))) {
        return;
      }
      break;
    }
  }
  MarkDismissedForCurrentSession();
}

void RecordReplaySidePanelCoordinator::EnsureRegisteredAndShow(
    BrowserWindowInterface* browser,
    bool force_show) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || !IsEligibleBrowser(profile_.get(), browser)) {
    return;
  }
  SidePanelRegistry* registry = SidePanelRegistry::From(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  if (!registry || !side_panel_ui) {
    return;
  }

  const SidePanelEntryKey key = GetRecordReplaySidePanelKey();
  SidePanelEntry* entry = registry->GetEntryForKey(key);
  if (!entry) {
    constexpr int kRecordReplaySidePanelDefaultWidth = 380;
    auto new_entry = std::make_unique<SidePanelEntry>(
        SidePanelType::kToolbar, key,
        base::BindRepeating(&CreateSidePanelWebView), base::BindRepeating([]() {
          return kRecordReplaySidePanelDefaultWidth;
        }));
    new_entry->set_should_show_header(false);
    new_entry->set_should_show_ephemerally_in_toolbar(false);
    entry = new_entry.get();
    CHECK(registry->Register(std::move(new_entry)));
  }

  auto it = observed_entries_.find(browser);
  if (it == observed_entries_.end()) {
    entry->AddObserver(this);
    observed_entries_.emplace(
        browser,
        ObservedEntry(
            entry->GetWeakPtr(),
            browser->RegisterBrowserDidClose(base::BindRepeating(
                &RecordReplaySidePanelCoordinator::OnTrackedBrowserClosed,
                base::Unretained(this)))));
  } else if (it->second.entry.get() != entry) {
    if (it->second.entry) {
      it->second.entry->RemoveObserver(this);
    }
    entry->AddObserver(this);
    it->second.entry = entry->GetWeakPtr();
  }

  if (force_show ||
      !side_panel_ui->IsSidePanelEntryShowing(key, /*for_tab=*/false)) {
    side_panel_ui->Show(key);
  }
}

void RecordReplaySidePanelCoordinator::ClearObservedEntries() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto entries = std::exchange(observed_entries_, {});
  for (auto& [browser, observed] : entries) {
    if (observed.entry) {
      observed.entry->RemoveObserver(this);
    }
  }
}

bool RecordReplaySidePanelCoordinator::ShouldAutoShow() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || !skill_recording_service_) {
    return false;
  }
  return skill_recording_service_->is_recording() &&
         !is_dismissed_for_current_session_;
}

void RecordReplaySidePanelCoordinator::MarkDismissedForCurrentSession() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || !skill_recording_service_) {
    return;
  }
  if (skill_recording_service_->is_recording()) {
    is_dismissed_for_current_session_ = true;
  }
}

}  // namespace context_hub
