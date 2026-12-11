// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_pin_candidate_provider_impl.h"

#include <algorithm>
#include <functional>
#include <utility>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_comparator.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_search.h"
#include "chrome/browser/glic/host/context/glic_pinned_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/context/glic_web_tab_delegate.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

// A helper class to throttle updates using exponential backoff. It coalesces
// multiple requests into a single callback execution. The delay increases
// exponentially when updates are frequent and resets to an initial value after
// a quiet period (i.e. when a timer fires without any new requests having
// been queued).
class GlicPinCandidateProviderImpl::UpdateThrottler {
 public:
  explicit UpdateThrottler(base::RepeatingClosure callback)
      : callback_(std::move(callback)) {}
  ~UpdateThrottler() = default;

  void RequestUpdate() {
    if (timer_.IsRunning()) {
      pending_update_ = true;
      return;
    }

    timer_.Start(FROM_HERE, current_delay_, this,
                 &UpdateThrottler::OnTimerFired);
  }

  void Stop() {
    timer_.Stop();
    pending_update_ = false;
    current_delay_ = kInitialDelay;
  }

  bool IsRunning() const { return timer_.IsRunning(); }

 private:
  static constexpr base::TimeDelta kInitialDelay = base::Milliseconds(50);
  static constexpr base::TimeDelta kMaxDelay = base::Milliseconds(250);
  static constexpr double kMultiplier = 2.0;

  void OnTimerFired() {
    if (pending_update_) {
      pending_update_ = false;
      current_delay_ = std::min(current_delay_ * kMultiplier, kMaxDelay);
      timer_.Start(FROM_HERE, current_delay_, this,
                   &UpdateThrottler::OnTimerFired);
    } else {
      current_delay_ = kInitialDelay;
    }

    // Run the callback last so re-entrant `RequestUpdate()`, `Stop()`, or
    // destruction of `this` cannot corrupt timer state or touch freed memory.
    callback_.Run();
  }

  base::RepeatingClosure callback_;
  base::OneShotTimer timer_;
  bool pending_update_ = false;
  base::TimeDelta current_delay_ = kInitialDelay;
};

GlicPinCandidateProviderImpl::GlicPinCandidateProviderImpl(
    Profile* profile,
    GlicPinnedTabManager* pinned_tab_manager,
    GlicWebTabDelegate* web_tab_delegate)
    : profile_(profile),
      pinned_tab_manager_(pinned_tab_manager),
      web_tab_delegate_(web_tab_delegate) {
  CHECK(pinned_tab_manager_);
  pin_candidate_updater_ =
      std::make_unique<UpdateThrottler>(base::BindRepeating(
          &GlicPinCandidateProviderImpl::SendPinCandidatesUpdate,
          weak_ptr_factory_.GetWeakPtr()));
  pin_candidates_changed_callbacks_.set_removal_callback(
      base::BindRepeating(&GlicPinCandidateProviderImpl::MaybeStopObserving,
                          base::Unretained(this)));
}

GlicPinCandidateProviderImpl::~GlicPinCandidateProviderImpl() = default;

std::vector<raw_ptr<tabs::TabInterface>>
GlicPinCandidateProviderImpl::GetPinCandidates(
    const mojom::GetPinCandidatesOptions& options) {
  if (options.max_candidates == 0) {
    return {};
  }
  std::vector<raw_ptr<tabs::TabInterface>> candidates =
      GetUnsortedPinCandidates();
  const size_t max_candidates = static_cast<size_t>(options.max_candidates);
  if (base::FeatureList::IsEnabled(kGlicPinCandidateRankedSearch)) {
    RankPinCandidates(candidates, options.query, max_candidates);
    return candidates;
  }

  GlicPinCandidateComparator comparator(options.query);
  const size_t limit = std::min(max_candidates, candidates.size());
  std::partial_sort(candidates.begin(), candidates.begin() + limit,
                    candidates.end(), std::ref(comparator));
  candidates.resize(limit);
  return candidates;
}

void GlicPinCandidateProviderImpl::SubscribeToPinCandidates(
    mojom::GetPinCandidatesOptionsPtr options,
    mojo::PendingRemote<mojom::PinCandidatesObserver> observer) {
  pin_candidates_observer_.reset();
  pin_candidates_observer_.Bind(std::move(observer));
  pin_candidates_observer_.set_disconnect_handler(base::BindOnce(
      &GlicPinCandidateProviderImpl::OnPinCandidatesObserverDisconnected,
      base::Unretained(this)));
  pin_candidates_options_ = std::move(options);
  pin_candidate_updater_->RequestUpdate();
  EnsureObserving();
}

base::CallbackListSubscription
GlicPinCandidateProviderImpl::AddPinCandidatesChangedCallback(
    base::RepeatingClosure callback) {
  base::CallbackListSubscription subscription =
      pin_candidates_changed_callbacks_.Add(std::move(callback));
  EnsureObserving();
  return subscription;
}

bool GlicPinCandidateProviderImpl::IsValidForSharing(tabs::TabInterface* tab) {
  return glic::IsTabValidForSharing(tab);
}

bool GlicPinCandidateProviderImpl::IsUpdateTimerRunningForTesting() const {
  return pin_candidate_updater_->IsRunning();
}

void GlicPinCandidateProviderImpl::SendPinCandidatesUpdate() {
  const bool notify_callbacks = std::exchange(has_pending_tab_event_, false);
  if (pin_candidates_observer_.is_bound()) {
    std::vector<mojom::PinCandidatePtr> results;
    for (tabs::TabInterface* tab : GetPinCandidates(*pin_candidates_options_)) {
      results.push_back(mojom::PinCandidate::New(CreateTabData(tab)));
    }
    pin_candidates_observer_->OnPinCandidatesChanged(std::move(results));
  }
  if (notify_callbacks) {
    pin_candidates_changed_callbacks_.Notify();
  }
}

std::vector<raw_ptr<tabs::TabInterface>>
GlicPinCandidateProviderImpl::GetUnsortedPinCandidates() {
  std::vector<raw_ptr<tabs::TabInterface>> candidates;
  const std::vector<tabs::TabHandle> web_tab_handles =
      web_tab_delegate_ ? web_tab_delegate_->GetWebTabHandles()
                        : std::vector<tabs::TabHandle>();
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [this, &candidates,
       &web_tab_handles](BrowserWindowInterface* browser_window_interface) {
        if (browser_window_interface->GetProfile() != profile_ ||
            browser_window_interface->GetType() !=
                BrowserWindowInterface::Type::TYPE_NORMAL) {
          return true;
        }
        auto all_tabs =
            TabListInterface::From(browser_window_interface)->GetAllTabs();
        for (tabs::TabInterface* tab : all_tabs) {
          if (pinned_tab_manager_->IsTabPinned(tab->GetHandle())) {
            continue;
          }
          // Never offer a Gemini Web tab attached to this instance as shared
          // context for its own conversation.
          if (std::ranges::contains(web_tab_handles, tab->GetHandle())) {
            continue;
          }
          if (!IsTabValidForPinningInProfile(tab, profile_)) {
            continue;
          }
          if (!IsValidForSharing(tab)) {
            continue;
          }
          candidates.push_back(tab);
        }
        return true;
      });
  return candidates;
}

bool GlicPinCandidateProviderImpl::HasActiveObservers() const {
  return pin_candidates_observer_.is_bound() ||
         !pin_candidates_changed_callbacks_.empty();
}

void GlicPinCandidateProviderImpl::EnsureObserving() {
  if (!tab_observer_) {
    tab_observer_ = GlicTabObserver::Create(
        profile_, base::BindRepeating(&GlicPinCandidateProviderImpl::OnTabEvent,
                                      weak_ptr_factory_.GetWeakPtr()));
  }
}

void GlicPinCandidateProviderImpl::MaybeStopObserving() {
  if (pin_candidates_changed_callbacks_.empty()) {
    has_pending_tab_event_ = false;
  }
  if (!HasActiveObservers()) {
    tab_observer_.reset();
    pin_candidate_updater_->Stop();
  }
}

void GlicPinCandidateProviderImpl::OnTabEvent(const GlicTabEvent& event) {
  if (!HasActiveObservers()) {
    return;
  }
  // All events signal a need to update candidates.
  if (!pin_candidates_changed_callbacks_.empty()) {
    has_pending_tab_event_ = true;
  }
  pin_candidate_updater_->RequestUpdate();
}

void GlicPinCandidateProviderImpl::OnPinCandidatesObserverDisconnected() {
  pin_candidates_observer_.reset();
  pin_candidates_options_.reset();
  MaybeStopObserving();
}

}  // namespace glic
