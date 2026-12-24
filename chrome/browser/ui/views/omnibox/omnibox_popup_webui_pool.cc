// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool.h"

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/multi_memory_consumer.h"
#include "base/memory_coordinator/traits.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/process/kill.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_webui_creation.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_client.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_host.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

constexpr char kIdlePopupMemoryConsumerName[] = "OmniboxPopupWebUIPool";
constexpr char kSparePopupMemoryConsumerName[] = "OmniboxPopupWebUIPoolSpare";

bool IsSameKind(const OmniboxPopupWebUIPoolHost& a,
                const OmniboxPopupWebUIPoolHost& b) {
  return a.GetSharedPopupKind() == b.GetSharedPopupKind();
}

std::string_view GetMetricPrefixForKind(OmniboxPopupState kind) {
  switch (kind) {
    case OmniboxPopupState::kClassic:
      return OmniboxPopupWebUIPoolHost::kWebUIPopupMetricPrefix;
    case OmniboxPopupState::kFull:
      return OmniboxPopupWebUIPoolHost::kFullWebUIPopupMetricPrefix;
    case OmniboxPopupState::kAim:
      return OmniboxPopupWebUIPoolHost::kAimPopupMetricPrefix;
    case OmniboxPopupState::kNone:
      NOTREACHED();
  }
}

GURL GetPopupUrlForKind(OmniboxPopupState kind) {
  switch (kind) {
    case OmniboxPopupState::kClassic:
    case OmniboxPopupState::kFull:
      return GURL(chrome::kChromeUIOmniboxPopupURL);
    case OmniboxPopupState::kAim:
      return GURL(chrome::kChromeUIOmniboxPopupAimURL);
    case OmniboxPopupState::kNone:
      NOTREACHED();
  }
}

// Returns whether the idle popup of `host` was hidden long enough ago
// for memory pressure to drop it from the active window.
bool HiddenPastActiveWindowTimeout(OmniboxPopupWebUIPoolHost& host) {
  const base::TimeDelta timeout =
      omnibox::kOmniboxWebUIPopupShareActiveWindowPopupIdleTimeout.Get();
  if (timeout.is_max()) {
    return false;
  }
  OmniboxPopupWebUIBaseContent* content = host.GetWebUIContent();
  OmniboxPopupUI* popup_ui =
      content && content->contents_wrapper()
          ? content->contents_wrapper()->GetWebUIController()
          : nullptr;
  if (!popup_ui) {
    return false;
  }
  // A popup that was never shown has been idle since it loaded.
  const base::TimeTicks hidden = popup_ui->last_hidden_time();
  return hidden.is_null() || base::TimeTicks::Now() - hidden >= timeout;
}

}  // namespace

// Owns a detached popup parked in the pool and drops it if its renderer
// process exits.
class OmniboxPopupWebUIPool::ParkedPopup : public content::WebContentsObserver {
 public:
  ParkedPopup(OmniboxPopupWebUIPool& pool,
              OmniboxPopupState kind,
              std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents,
              bool is_spare)
      : content::WebContentsObserver(contents->web_contents()),
        pool_(pool),
        kind_(kind),
        is_spare_(is_spare),
        contents_(std::move(contents)) {}
  ParkedPopup(const ParkedPopup&) = delete;
  ParkedPopup& operator=(const ParkedPopup&) = delete;
  ~ParkedPopup() override { Observe(nullptr); }

  bool is_spare() const { return is_spare_; }

  content::WebContents* parked_web_contents() {
    return contents_ ? contents_->web_contents() : nullptr;
  }

  // Preloaded spare popups can be parked before their initial load finishes,
  // and a parked page can also navigate on its own.
  bool IsLoading() const {
    return IsUsable() && contents_->web_contents()->IsLoading();
  }

  bool IsUsable() const {
    if (render_process_gone_) {
      return false;
    }
    content::WebContents* wc = contents_ ? contents_->web_contents() : nullptr;
    return wc && !wc->IsCrashed();
  }

  void RecordOutcome(ParkedPopupOutcome outcome) {
    if (outcome_recorded_) {
      return;
    }
    outcome_recorded_ = true;
    base::UmaHistogramEnumeration(
        base::StrCat(
            {GetMetricPrefixForKind(kind_),
             is_spare_ ? ".Shared.SpareOutcome" : ".Shared.ParkedOutcome"}),
        outcome);
  }

  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> TakeContents() {
    Observe(nullptr);
    return std::move(contents_);
  }

  // content::WebContentsObserver:
  void DidStopLoading() override { pool_->PostRunWaitingClient(); }

  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    render_process_gone_ = true;
    RecordOutcome(ParkedPopupOutcome::kDroppedOnProcessExit);
    Observe(nullptr);
    // Defer destruction so the observed `WebContents` is not deleted while
    // `PrimaryMainFrameRenderProcessGone()` is dispatching observers.
    // `render_process_gone_` makes `IsUsable()` and `IsLoading()` return false
    // immediately even for normal renderer exits where `IsCrashed()` is false.
    pool_->PostDropExitedParkedPopup(kind_);
  }

 private:
  const raw_ref<OmniboxPopupWebUIPool> pool_;
  const OmniboxPopupState kind_;
  const bool is_spare_;
  bool render_process_gone_ = false;
  bool outcome_recorded_ = false;
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents_;
};

OmniboxPopupWebUIPool::TakenWebUIContents::TakenWebUIContents() = default;

OmniboxPopupWebUIPool::TakenWebUIContents::TakenWebUIContents(
    std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents,
    TakenFrom taken_from)
    : contents(std::move(contents)), taken_from(taken_from) {}

OmniboxPopupWebUIPool::TakenWebUIContents::TakenWebUIContents(
    TakenWebUIContents&&) noexcept = default;

OmniboxPopupWebUIPool::TakenWebUIContents&
OmniboxPopupWebUIPool::TakenWebUIContents::operator=(
    TakenWebUIContents&&) noexcept = default;

OmniboxPopupWebUIPool::TakenWebUIContents::~TakenWebUIContents() = default;

OmniboxPopupWebUIPool::OmniboxPopupWebUIPool(Profile* profile)
    : profile_(profile) {
  if (!profile_) {
    CHECK_IS_TEST();
  }
  if (base::FeatureList::IsEnabled(
          omnibox::kOmniboxWebUIPopupShareAcrossWindows)) {
    std::vector<base::MultiMemoryConsumerRegistration::Intervention>
        interventions;
    if (omnibox::kOmniboxWebUIPopupShareDropIdleOnMemoryPressure.Get()) {
      static constexpr base::MemoryConsumerTraits
          kIdlePopupMemoryConsumerTraits(
              // Each popup page takes a few MB, and the popup renderer process
              // more once no popup is left in it.
              base::MemoryConsumerTraits::EstimatedMemoryUsage::kMedium,
              // The memory is the renderer's, freed when the `WebContents` goes
              // away.
              base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kNone,
              // Idle popups hold no state for any window.
              base::MemoryConsumerTraits::InformationRetention::kLossless,
              base::MemoryConsumerTraits::ExecutionType::kSynchronous,
              // The next popup loads a new page.
              base::MemoryConsumerTraits::RecreateMemoryCost::kExpensive,
              // Popup pages live in a renderer process.
              base::MemoryConsumerTraits::InProcess::kNo,
              // Each release drops the idle popups once, with no lasting limit.
              base::MemoryConsumerTraits::IsStateful::kNo);
      interventions.push_back(
          {kIdlePopupMemoryConsumerName, kIdlePopupMemoryConsumerTraits});
    }
    if (omnibox::kOmniboxWebUIPopupShareSparePopup.Get()) {
      static constexpr base::MemoryConsumerTraits
          kSparePopupMemoryConsumerTraits(
              // One detached spare popup page takes a few MB.
              base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
              // The memory is the renderer's, freed when the `WebContents` goes
              // away.
              base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kNone,
              // Detached spares hold no state for any window.
              base::MemoryConsumerTraits::InformationRetention::kLossless,
              base::MemoryConsumerTraits::ExecutionType::kSynchronous,
              // Dropping a speculative spare falls back to normal sharing or
              // on-demand loading instead of forcing an immediate reload.
              base::MemoryConsumerTraits::RecreateMemoryCost::kCheap,
              // Popup pages live in a renderer process.
              base::MemoryConsumerTraits::InProcess::kNo,
              // Suppresses preloading new spares while the memory limit stays
              // at or below moderate pressure.
              base::MemoryConsumerTraits::IsStateful::kYes);
      interventions.push_back(
          {kSparePopupMemoryConsumerName, kSparePopupMemoryConsumerTraits});
    }
    if (!interventions.empty()) {
      memory_consumer_registration_.emplace(interventions, this);
    }
  }
}

OmniboxPopupWebUIPool::~OmniboxPopupWebUIPool() {
  is_shutting_down_ = true;
  DropAllParkedPopups(ParkedPopupOutcome::kDroppedOnShutdown);
}

void OmniboxPopupWebUIPool::Shutdown() {
  is_shutting_down_ = true;
  weak_factory_.InvalidateWeakPtrs();
  hosts_.clear();
  clients_.clear();
  holder_closed_kinds_.clear();
  spare_creation_pending_.clear();
  last_active_browser_widget_.reset();
  memory_consumer_registration_.reset();
  DropAllParkedPopups(ParkedPopupOutcome::kDroppedOnShutdown);
  profile_ = nullptr;
}

base::WeakPtr<OmniboxPopupWebUIPool> OmniboxPopupWebUIPool::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void OmniboxPopupWebUIPool::AddHost(OmniboxPopupWebUIPoolHost* host) {
  const OmniboxPopupState kind = host->GetSharedPopupKind();
  CHECK_NE(kind, OmniboxPopupState::kNone);
  CHECK(!std::ranges::contains(hosts_, host));
  hosts_.push_back(host);
  // Only schedule a spare once a popup of `kind` already exists, so startup
  // deferral strategies (`OmniboxWebUIPopupDeferCreation`,
  // `OmniboxAimPopupDeferCreation`) still control when the first popup loads.
  if (HasWebUIContent(*host)) {
    ScheduleMaybeCreateSparePopup(kind);
  }
}

void OmniboxPopupWebUIPool::RemoveHost(OmniboxPopupWebUIPoolHost* host,
                                       OmniboxPopupState kind) {
  // `host` may be inside its base destructor, so its kind is passed in and
  // `CanReleaseWebUIContents()` / `ReleaseWebUIContentsForClose()` below
  // dispatch to teardown-safe implementations without delegate callbacks.
  std::erase(hosts_, host);
  const bool shutting_down = is_shutting_down_ ||
                             browser_shutdown::HasShutdownStarted() ||
                             browser_shutdown::IsTryingToQuit();
  const bool has_remaining_host_of_kind = std::ranges::any_of(
      hosts_,
      [&](const auto& other) { return other->GetSharedPopupKind() == kind; });
  if (!has_remaining_host_of_kind) {
    // Parked popups are destroyed with the profile's last window of this kind.
    const bool dropped_parked = DropParkedPopup(
        kind, shutting_down ? ParkedPopupOutcome::kDroppedOnShutdown
                            : ParkedPopupOutcome::kDroppedOnLastWindowClose);
    if (dropped_parked || host->GetWebUIContent()) {
      holder_closed_kinds_.insert(kind);
    }
    return;
  }
  if (!host->GetWebUIContent() || HasUsableParkedPopup(kind)) {
    // Drop a preloaded spare if every remaining host of `kind` already holds a
    // popup (e.g. closing down to a single populated window), since nothing can
    // adopt it.
    if (auto it = parked_popups_.find(kind);
        it != parked_popups_.end() && it->second->is_spare()) {
      const bool has_remaining_empty_host =
          std::ranges::any_of(hosts_, [&](const auto& other) {
            return other->GetSharedPopupKind() == kind &&
                   !other->GetWebUIContent();
          });
      if (!has_remaining_empty_host) {
        DropParkedPopup(kind,
                        shutting_down
                            ? ParkedPopupOutcome::kDroppedOnShutdown
                            : ParkedPopupOutcome::kDroppedOnLastWindowClose);
      }
    }
    return;
  }
  const bool can_park_or_spare =
      !shutting_down && (!profile_ || !profile_->ShutdownStarted()) &&
      (omnibox::kOmniboxWebUIPopupShareParkOnClose.Get() ||
       omnibox::kOmniboxWebUIPopupShareSparePopup.Get());
  const bool other_host_has_idle_or_loading =
      can_park_or_spare && HasIdleOrLoadingAttachedPopup(kind);
  if (can_park_or_spare && !other_host_has_idle_or_loading &&
      omnibox::kOmniboxWebUIPopupShareParkOnClose.Get() &&
      host->CanReleaseWebUIContents()) {
    if (std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents =
            host->ReleaseWebUIContentsForClose()) {
      ParkWebUIContents(kind, std::move(contents));
      return;
    }
  }
  if (std::ranges::none_of(hosts_, [&](const auto& other) {
        return other->GetSharedPopupKind() == kind && other->GetWebUIContent();
      })) {
    holder_closed_kinds_.insert(kind);
  } else if (can_park_or_spare && !other_host_has_idle_or_loading) {
    ScheduleMaybeCreateSparePopup(kind);
  }
}

void OmniboxPopupWebUIPool::AddClient(OmniboxPopupWebUIPoolClient* client) {
  CHECK(!std::ranges::contains(clients_, client));
  clients_.push_back(client);
}

void OmniboxPopupWebUIPool::RemoveClient(OmniboxPopupWebUIPoolClient* client) {
  std::erase(clients_, client);
  // The removed client's popup may have been the one others waited for.
  PostRunWaitingClient();
}

bool OmniboxPopupWebUIPool::HasWebUIContent(
    const OmniboxPopupWebUIPoolHost& host) const {
  if (HasUsableParkedPopup(host.GetSharedPopupKind())) {
    return true;
  }
  return std::ranges::any_of(hosts_, [&](const auto& other) {
    return other != &host && IsSameKind(*other, host) &&
           other->GetWebUIContent();
  });
}

bool OmniboxPopupWebUIPool::HasLoadingWebUIContent(
    const OmniboxPopupWebUIPoolHost& host) const {
  if (auto it = parked_popups_.find(host.GetSharedPopupKind());
      it != parked_popups_.end() && it->second->IsLoading()) {
    return true;
  }
  return std::ranges::any_of(hosts_, [&](const auto& other) {
    if (other == &host || !IsSameKind(*other, host)) {
      return false;
    }
    OmniboxPopupWebUIBaseContent* content = other->GetWebUIContent();
    content::WebContents* web_contents =
        content ? content->GetWrappedWebContents() : nullptr;
    return web_contents && web_contents->IsLoading();
  });
}

OmniboxPopupWebUIPool::TakenWebUIContents
OmniboxPopupWebUIPool::TakeIdleWebUIContents(
    const OmniboxPopupWebUIPoolHost& host) {
  const OmniboxPopupState kind = host.GetSharedPopupKind();
  // Prefer a park-on-close popup over stealing from another window. When the
  // parked slot holds a preloaded spare, prefer an idle attached popup first so
  // switching between windows moves the existing popup instead of destroying it
  // on hide and reloading a new spare.
  if (auto it = parked_popups_.find(kind);
      it != parked_popups_.end() && !it->second->is_spare()) {
    if (TakenWebUIContents taken = TakeParkedWebUIContents(kind);
        taken.contents) {
      return taken;
    }
  }
  for (OmniboxPopupWebUIPoolHost* other : hosts_) {
    if (other != &host && IsSameKind(*other, host) &&
        other->CanReleaseWebUIContents()) {
      return {other->ReleaseWebUIContents(), TakenFrom::kOtherWindow};
    }
  }
  return TakeParkedWebUIContents(kind);
}

size_t OmniboxPopupWebUIPool::DropOtherIdleWebUIContents(
    const OmniboxPopupWebUIPoolHost& host) {
  size_t dropped = 0;
  for (OmniboxPopupWebUIPoolHost* other : hosts_) {
    if (other != &host && IsSameKind(*other, host) &&
        other->CanReleaseWebUIContents()) {
      // Destroys the released WebContents.
      other->ReleaseWebUIContents();
      ++dropped;
    }
  }
  const OmniboxPopupState kind = host.GetSharedPopupKind();
  // Keep a preloaded spare popup across hide cycles when `spare_popup` is
  // enabled and another host of `kind` has no popup to adopt it; still drop
  // park-on-close popups and spares with no empty host remaining.
  const bool keep_spare =
      ShouldCreateSparePopup() &&
      std::ranges::any_of(hosts_, [&](const auto& other) {
        return other->GetSharedPopupKind() == kind && !other->GetWebUIContent();
      });
  if (auto it = parked_popups_.find(kind);
      it != parked_popups_.end() && (!keep_spare || !it->second->is_spare()) &&
      DropParkedPopup(kind, ParkedPopupOutcome::kDroppedOnHide)) {
    ++dropped;
  }
  return dropped;
}

bool OmniboxPopupWebUIPool::ConsumeHolderClosed(OmniboxPopupState kind) {
  return holder_closed_kinds_.erase(kind) > 0;
}

void OmniboxPopupWebUIPool::PostRunWaitingClient() {
  // Posted so that a popup does not move inside its own page's load
  // notification or its window's teardown.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&OmniboxPopupWebUIPool::RunWaitingClient,
                                weak_factory_.GetWeakPtr()));
}

void OmniboxPopupWebUIPool::OnBrowserWindowActivated(
    views::Widget* browser_widget) {
  last_active_browser_widget_ = browser_widget->GetWeakPtr();
}

void OmniboxPopupWebUIPool::OnPopupPresented(OmniboxPopupState kind) {
  ScheduleMaybeCreateSparePopup(kind);
}

void OmniboxPopupWebUIPool::OnWebUIContentsLoaded(OmniboxPopupState kind,
                                                  bool can_schedule_spare) {
  PostRunWaitingClient();
  if (can_schedule_spare) {
    ScheduleMaybeCreateSparePopup(kind);
  }
}

size_t OmniboxPopupWebUIPool::DropIdleWebUIContents() {
  spare_creation_pending_.clear();
  views::Widget* last_active_browser_widget = last_active_browser_widget_.get();
  size_t dropped =
      DropAllParkedPopups(ParkedPopupOutcome::kDroppedOnMemoryPressure);
  for (OmniboxPopupWebUIPoolHost* host : hosts_) {
    if (host->GetSharedPopupKind() != OmniboxPopupState::kAim &&
        last_active_browser_widget &&
        host->GetBrowserWidget() == last_active_browser_widget &&
        !HiddenPastActiveWindowTimeout(*host)) {
      continue;
    }
    if (host->CanReleaseWebUIContents()) {
      // Destroys the released WebContents.
      host->ReleaseWebUIContents();
      ++dropped;
    }
  }
  return dropped;
}

// static
bool OmniboxPopupWebUIPool::ShouldDropIdleWebUIContents(
    base::MemoryLimit limit) {
  return limit <=
         (omnibox::kOmniboxWebUIPopupShareDropIdleOnModeratePressure.Get()
              ? base::MemoryLimit::ModeratePressureThreshold()
              : base::MemoryLimit::CriticalPressureThreshold());
}

// static
bool OmniboxPopupWebUIPool::ShouldSuppressSparePopup(base::MemoryLimit limit) {
  return limit <= base::MemoryLimit::ModeratePressureThreshold();
}

void OmniboxPopupWebUIPool::OnReleaseMemory(std::string_view name) {
  if (!memory_consumer_registration_) {
    return;
  }
  const base::MemoryLimit limit =
      memory_consumer_registration_->GetMemoryLimit(name);
  if (name == kIdlePopupMemoryConsumerName) {
    if (ShouldDropIdleWebUIContents(limit)) {
      base::UmaHistogramExactLinear(
          "Omnibox.Popup.Shared.IdlePopupsDroppedOnMemoryPressure",
          DropIdleWebUIContents(), 10);
    }
    return;
  }
  if (name == kSparePopupMemoryConsumerName &&
      ShouldSuppressSparePopup(limit)) {
    spare_creation_pending_.clear();
    DropAllParkedPopups(ParkedPopupOutcome::kDroppedOnMemoryPressure,
                        /*spares_only=*/true);
  }
}

void OmniboxPopupWebUIPool::OnUpdateMemoryLimit(
    std::string_view name,
    base::MemoryLimit memory_limit) {
  if (name == kSparePopupMemoryConsumerName &&
      ShouldSuppressSparePopup(memory_limit)) {
    spare_creation_pending_.clear();
  }
}

bool OmniboxPopupWebUIPool::HasParkedWebUIContentForTesting(
    OmniboxPopupState kind) const {
  CHECK_IS_TEST();
  return HasUsableParkedPopup(kind);
}

content::WebContents* OmniboxPopupWebUIPool::GetParkedWebContentsForTesting(
    OmniboxPopupState kind) {
  CHECK_IS_TEST();
  auto it = parked_popups_.find(kind);
  return it != parked_popups_.end() ? it->second->parked_web_contents()
                                    : nullptr;
}

void OmniboxPopupWebUIPool::ParkWebUIContentsForTesting(
    OmniboxPopupState kind,
    std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents) {
  CHECK_IS_TEST();
  ParkWebUIContents(kind, std::move(contents));
}

size_t OmniboxPopupWebUIPool::HostCountForTesting() const {
  CHECK_IS_TEST();
  return hosts_.size();
}

size_t OmniboxPopupWebUIPool::ClientCountForTesting() const {
  CHECK_IS_TEST();
  return clients_.size();
}

bool OmniboxPopupWebUIPool::ShouldCreateSparePopup() const {
  if (is_shutting_down_ || browser_shutdown::HasShutdownStarted() ||
      browser_shutdown::IsTryingToQuit() || !profile_ ||
      profile_->ShutdownStarted() ||
      !base::FeatureList::IsEnabled(
          omnibox::kOmniboxWebUIPopupShareAcrossWindows) ||
      !omnibox::kOmniboxWebUIPopupShareSparePopup.Get() ||
      omnibox::ShouldCreatePopupWebUIOnDemand()) {
    return false;
  }
  if (memory_consumer_registration_ &&
      ShouldSuppressSparePopup(memory_consumer_registration_->GetMemoryLimit(
          kSparePopupMemoryConsumerName))) {
    return false;
  }
  return true;
}

bool OmniboxPopupWebUIPool::HasUsableParkedPopup(OmniboxPopupState kind) const {
  auto it = parked_popups_.find(kind);
  return it != parked_popups_.end() && it->second->IsUsable();
}

bool OmniboxPopupWebUIPool::HasIdleOrLoadingAttachedPopup(
    OmniboxPopupState kind,
    bool include_shown_loading) const {
  return std::ranges::any_of(hosts_, [&](OmniboxPopupWebUIPoolHost* host) {
    if (host->GetSharedPopupKind() != kind) {
      return false;
    }
    if (host->CanReleaseWebUIContents()) {
      return true;
    }
    if (!include_shown_loading && host->IsShown()) {
      return false;
    }
    OmniboxPopupWebUIBaseContent* content = host->GetWebUIContent();
    content::WebContents* web_contents =
        content ? content->GetWrappedWebContents() : nullptr;
    return web_contents && !web_contents->IsCrashed() &&
           web_contents->IsLoading();
  });
}

void OmniboxPopupWebUIPool::ScheduleMaybeCreateSparePopup(
    OmniboxPopupState kind) {
  if (!ShouldCreateSparePopup() || kind == OmniboxPopupState::kNone ||
      !spare_creation_pending_.insert(kind).second) {
    return;
  }
  // Post so spare creation never runs re-entrantly inside host registration,
  // presentation, or window teardown.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&OmniboxPopupWebUIPool::MaybeCreateSparePopup,
                                weak_factory_.GetWeakPtr(), kind));
}

void OmniboxPopupWebUIPool::MaybeCreateSparePopup(OmniboxPopupState kind) {
  if (spare_creation_pending_.erase(kind) == 0) {
    return;
  }
  if (!ShouldCreateSparePopup() || HasUsableParkedPopup(kind)) {
    return;
  }
  // Only preload a spare when any host of `kind` holds a popup and another host
  // of `kind` has none (so single-window and already-populated profiles do not
  // retain an unadoptable `WebContents`), and wait until any visible or hidden
  // popup of `kind` finishes loading so the spare does not contend on the
  // shared renderer.
  OmniboxPopupWebUIPoolHost* content_host = nullptr;
  bool has_empty_host = false;
  for (OmniboxPopupWebUIPoolHost* host : hosts_) {
    if (host->GetSharedPopupKind() != kind) {
      continue;
    }
    if (host->GetWebUIContent()) {
      content_host = host;
    } else {
      has_empty_host = true;
    }
  }
  if (!content_host || !has_empty_host ||
      HasIdleOrLoadingAttachedPopup(kind, /*include_shown_loading=*/true)) {
    return;
  }
  auto contents = std::make_unique<WebUIContentsWrapperT<OmniboxPopupUI>>(
      GetPopupUrlForKind(kind), profile_, IDS_TASK_MANAGER_OMNIBOX,
      content_host->GetWebUIContent()->EscClosesUI());
  // Keep the detached spare hidden until a window adopts and shows it.
  contents->web_contents()->WasHidden();
  ParkWebUIContents(kind, std::move(contents), /*is_spare=*/true);
}

void OmniboxPopupWebUIPool::ParkWebUIContents(
    OmniboxPopupState kind,
    std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents,
    bool is_spare) {
  CHECK_NE(kind, OmniboxPopupState::kNone);
  if (is_shutting_down_ || !contents || !contents->web_contents() ||
      contents->web_contents()->IsCrashed()) {
    return;
  }
  // Drop any stale parked popup for `kind` (e.g. awaiting deferred process-exit
  // cleanup) cleanly before replacing it.
  DropParkedPopup(kind, ParkedPopupOutcome::kDroppedOnProcessExit);
  holder_closed_kinds_.erase(kind);
  parked_popups_.emplace(kind, std::make_unique<ParkedPopup>(
                                   *this, kind, std::move(contents), is_spare));
}

OmniboxPopupWebUIPool::TakenWebUIContents
OmniboxPopupWebUIPool::TakeParkedWebUIContents(OmniboxPopupState kind) {
  auto it = parked_popups_.find(kind);
  if (it == parked_popups_.end()) {
    return {};
  }
  if (!it->second->IsUsable()) {
    DropParkedPopup(kind, ParkedPopupOutcome::kDroppedOnProcessExit);
    return {};
  }
  if (it->second->IsLoading()) {
    return {};
  }
  std::unique_ptr<ParkedPopup> parked = std::move(it->second);
  parked_popups_.erase(it);
  const TakenFrom taken_from =
      parked->is_spare() ? TakenFrom::kSpare : TakenFrom::kParked;
  parked->RecordOutcome(ParkedPopupOutcome::kAdopted);
  return {parked->TakeContents(), taken_from};
}

bool OmniboxPopupWebUIPool::DropParkedPopup(OmniboxPopupState kind,
                                            ParkedPopupOutcome outcome) {
  auto it = parked_popups_.find(kind);
  if (it == parked_popups_.end()) {
    return false;
  }
  const bool was_usable = it->second->IsUsable();
  const bool was_loading = it->second->IsLoading();
  it->second->RecordOutcome(outcome);
  // Move out before destroying so teardown never sees the entry in the map.
  std::unique_ptr<ParkedPopup> parked = std::move(it->second);
  parked_popups_.erase(it);
  parked.reset();
  if (was_loading && !is_shutting_down_) {
    PostRunWaitingClient();
  }
  return was_usable;
}

size_t OmniboxPopupWebUIPool::DropAllParkedPopups(ParkedPopupOutcome outcome,
                                                  bool spares_only) {
  if (parked_popups_.empty()) {
    return 0;
  }
  base::flat_map<OmniboxPopupState, std::unique_ptr<ParkedPopup>> dropped_map;
  if (!spares_only) {
    dropped_map.swap(parked_popups_);
  } else {
    for (auto it = parked_popups_.begin(); it != parked_popups_.end();) {
      if (it->second->is_spare()) {
        dropped_map.emplace(it->first, std::move(it->second));
        it = parked_popups_.erase(it);
      } else {
        ++it;
      }
    }
  }
  size_t dropped = 0;
  bool dropped_loading = false;
  for (const auto& [kind, entry] : dropped_map) {
    if (entry->IsUsable()) {
      ++dropped;
    }
    if (entry->IsLoading()) {
      dropped_loading = true;
    }
    entry->RecordOutcome(outcome);
  }
  dropped_map.clear();
  if (dropped_loading && !is_shutting_down_) {
    PostRunWaitingClient();
  }
  return dropped;
}

void OmniboxPopupWebUIPool::PostDropExitedParkedPopup(OmniboxPopupState kind) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&OmniboxPopupWebUIPool::DropExitedParkedPopup,
                                weak_factory_.GetWeakPtr(), kind));
}

void OmniboxPopupWebUIPool::DropExitedParkedPopup(OmniboxPopupState kind) {
  auto it = parked_popups_.find(kind);
  if (it != parked_popups_.end() && !it->second->IsUsable()) {
    DropParkedPopup(kind, ParkedPopupOutcome::kDroppedOnProcessExit);
  }
  // Wake any client that waited while the exited parked popup was loading;
  // `IsLoading()` flipped to false when `render_process_gone_` became true.
  if (!is_shutting_down_) {
    PostRunWaitingClient();
  }
}

void OmniboxPopupWebUIPool::RunWaitingClient() {
  views::Widget* active_widget = last_active_browser_widget_.get();
  for (OmniboxPopupWebUIPoolClient* client : clients_) {
    if ((!active_widget || client->browser_widget() == active_widget) &&
        client->RunPendingRequestIfReady()) {
      return;
    }
  }
}
