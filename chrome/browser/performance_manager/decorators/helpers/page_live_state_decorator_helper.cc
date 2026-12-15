// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/decorators/helpers/page_live_state_decorator_helper.h"

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/glic/public/glic_perf_traits_tracker.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/performance_manager/public/features.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/permissions/permissions_client.h"
#include "content/public/browser/web_contents_observer.h"

#if BUILDFLAG(IS_ANDROID)
#include <memory>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/sequence_checker.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list_observer.h"
#include "chrome/browser/ui/android/tab_model/tab_model_observer.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#else
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/tabs/public/tab_interface.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace performance_manager {
namespace {

#if BUILDFLAG(IS_ANDROID)
class ActiveTabTracker : public TabModelObserver {
 public:
  ActiveTabTracker() = default;
  ActiveTabTracker(const ActiveTabTracker&) = delete;
  ActiveTabTracker& operator=(const ActiveTabTracker&) = delete;
  ~ActiveTabTracker() override = default;

  void DidSelectTab(TabAndroid* tab, TabModel::TabSelectionType type) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (tab == active_tab_) {
      return;
    }
    if (active_tab_ && active_tab_->web_contents()) {
      PageLiveStateDecorator::SetIsActiveTab(active_tab_->web_contents(),
                                             false);
    }
    if (tab && tab->web_contents()) {
      PageLiveStateDecorator::SetIsActiveTab(tab->web_contents(), true);
    }
    active_tab_ = tab;
  }

  // OnFinishingTabClosure is not triggered when the tab model goes away. But it
  // does not cause holding a dead tab in active_tab_ because `ActiveTabTracker`
  // itself is removed anyway at `ActiveTabObserver::OnTabModelRemoved()`.
  void OnFinishingTabClosure(TabAndroid* tab,
                             TabModel::TabClosingSource source) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (tab == active_tab_) {
      active_tab_ = nullptr;
    }
  }

  // This is triggered when a tab is removed from a tab model (e.g. tab is moved
  // to another window).
  void TabRemoved(TabAndroid* tab) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (tab == active_tab_) {
      if (tab && tab->web_contents()) {
        PageLiveStateDecorator::SetIsActiveTab(tab->web_contents(), false);
      }
      active_tab_ = nullptr;
    }
  }

 private:
  // The cached TabAndroid* is cleared on OnFinishingTabClosure() or
  // TabRemoved() so that no obsolete pointer is left.
  raw_ptr<TabAndroid> active_tab_ GUARDED_BY_CONTEXT(sequence_checker_) =
      nullptr;

  SEQUENCE_CHECKER(sequence_checker_);
};

// Encapsulates all of the "Active tab" tracking logic, which uses
// `ActiveTabTracker` with `TabModelObserver` on Android.
class ActiveTabObserver : public TabModelListObserver {
 public:
  ActiveTabObserver() { TabModelList::AddGlobalObserver(this); }
  ~ActiveTabObserver() override { TabModelList::RemoveGlobalObserver(this); }

 private:
  void OnTabModelAdded(TabModel* tab_model) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    std::unique_ptr<ActiveTabTracker> tracker =
        std::make_unique<ActiveTabTracker>();
    tab_model->AddObserver(tracker.get());
    tracker_map_[tab_model] = std::move(tracker);
  }

  void OnTabModelRemoved(TabModel* tab_model) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    auto tracker_iter = tracker_map_.find(tab_model);
    CHECK(tracker_iter != tracker_map_.end())
        << "Untracked TabModel by ActiveTabObserver is removed";
    if (tracker_iter == tracker_map_.end()) {
      return;
    }
    tab_model->RemoveObserver(tracker_iter->second.get());
    tracker_map_.erase(tab_model);
  }

  absl::flat_hash_map<const TabModel*, std::unique_ptr<ActiveTabTracker>>
      tracker_map_ GUARDED_BY_CONTEXT(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);
};

#else

// Encapsulates all of the "Active tab" tracking logic. This class keeps track
// of existing Browsers and their tab strips, and updates PageLiveState data
// with whether each tab is currently active or not.
class ActiveTabObserver : public TabStripModelObserver,
                          public BrowserCollectionObserver {
 public:
  ActiveTabObserver() {
    browser_collection_observation_.Observe(
        GlobalBrowserCollection::GetInstance());
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [this](BrowserWindowInterface* browser) {
          AddBrowserTabStripObservation(browser);
          return true;
        });
  }

  ~ActiveTabObserver() override = default;

 private:
  void AddBrowserTabStripObservation(BrowserWindowInterface* browser) {
    // TODO(crbug.com/452120900): TabStripModel auto-unregistered by dtor
    browser->GetTabStripModel()->AddObserver(this);
  }

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (selection.active_tab_changed() && !tab_strip_model->empty()) {
      content::WebContents* const old_contents =
          change.type() == TabStripModelChange::kReplaced
              ? change.GetReplace()->old_contents.get()
              : (selection.old_state.active_tab()
                     ? selection.old_state.active_tab()->GetContents()
                     : nullptr);
      content::WebContents* const new_contents =
          selection.new_state.active_tab()
              ? selection.new_state.active_tab()->GetContents()
              : nullptr;
      if (old_contents) {
        PageLiveStateDecorator::SetIsActiveTab(old_contents, false);
      }
      if (new_contents) {
        PageLiveStateDecorator::SetIsActiveTab(new_contents, true);
      }
    }

    if (change.type() == TabStripModelChange::kInserted) {
      for (const TabStripModelChange::ContentsWithIndex& tab :
           change.GetInsert()->contents) {
        // Pinned tabs can be restored from previous session in pinned state
        // and hence won't trigger a pinned state changed event
        PageLiveStateDecorator::SetIsPinnedTab(tab.contents,
                                               tab.tab->IsPinned());
      }
    } else if (change.type() == TabStripModelChange::kReplaced) {
      auto* replace = change.GetReplace();
      if (replace->new_contents) {
        PageLiveStateDecorator::SetIsPinnedTab(
            replace->new_contents,
            tab_strip_model->IsTabPinned(replace->index));
      }
    }
  }

  void OnTabPinnedStateChanged(tabs::TabHandle tab) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (tabs::TabInterface* tab_interface = tab.Get()) {
      PageLiveStateDecorator::SetIsPinnedTab(tab_interface->GetContents(),
                                             tab_interface->IsPinned());
    }
  }

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override {
    AddBrowserTabStripObservation(browser);
  }

  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
  SEQUENCE_CHECKER(sequence_checker_);
};
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
// Listens to content::WebContentsObserver notifications for a given WebContents
// and updates the PageLiveStateDecorator accordingly. Destroys itself when the
// WebContents it observes is destroyed.
class PageLiveStateDecoratorHelper::WebContentsObserver
    : public content::WebContentsObserver {
 public:
  explicit WebContentsObserver(content::WebContents* web_contents,
                               PageLiveStateDecoratorHelper* outer)
      : content::WebContentsObserver(web_contents),
        outer_(outer),
        prev_(nullptr),
        next_(outer->first_web_contents_observer_) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (next_) {
      CHECK(!next_->prev_, base::NotFatalUntil::M163);
      next_->prev_ = this;
    }
    outer_->first_web_contents_observer_ = this;
  }

  WebContentsObserver(const WebContentsObserver&) = delete;
  WebContentsObserver& operator=(const WebContentsObserver&) = delete;

  ~WebContentsObserver() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  }

  // content::WebContentsObserver:
  void OnCapabilityTypesChanged(
      content::WebContentsCapabilityType capability_type,
      bool used) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    PageLiveStateDecorator::OnCapabilityTypesChanged(web_contents(),
                                                     capability_type, used);
  }

#if BUILDFLAG(IS_ANDROID)
  // On desktop, this is updated by TabLifecycleUnit.
  // TODO(crbug.com/394889323): Unify the desktop and Android implementations.
  void WasDiscarded() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    PageLiveStateDecorator::SetIsDiscarded(web_contents(), true);
  }

  void PrimaryPageChanged(content::Page& page) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    PageLiveStateDecorator::SetIsDiscarded(web_contents(), false);
  }
#endif  // BUILDFLAG(IS_ANDROID)

  void WebContentsDestroyed() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    DetachAndDestroy();
  }

  // Removes the WebContentsObserver from the linked list and deletes it.
  void DetachAndDestroy() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (prev_) {
      CHECK_EQ(prev_->next_, this, base::NotFatalUntil::M163);
      prev_->next_ = next_;
    } else {
      CHECK_EQ(outer_->first_web_contents_observer_, this,
               base::NotFatalUntil::M163);
      outer_->first_web_contents_observer_ = next_;
    }
    if (next_) {
      CHECK_EQ(next_->prev_, this, base::NotFatalUntil::M163);
      next_->prev_ = prev_;
    }

    delete this;
  }

 private:
  const raw_ptr<PageLiveStateDecoratorHelper> outer_;
  raw_ptr<WebContentsObserver> prev_;
  raw_ptr<WebContentsObserver> next_;

  SEQUENCE_CHECKER(sequence_checker_);
};

PageLiveStateDecoratorHelper::PageLiveStateDecoratorHelper() {
  PerformanceManager::AddObserver(this);

  MediaCaptureDevicesDispatcher::GetInstance()
      ->GetMediaStreamCaptureIndicator()
      ->AddObserver(this);

  active_tab_observer_ = std::make_unique<ActiveTabObserver>();

  content::DevToolsAgentHost::AddObserver(this);

  glic_perf_traits_observation_.Observe(
      glic::GlicPerfTraitsTracker::GetInstance());
}

PageLiveStateDecoratorHelper::~PageLiveStateDecoratorHelper() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  content::DevToolsAgentHost::RemoveObserver(this);

  MediaCaptureDevicesDispatcher::GetInstance()
      ->GetMediaStreamCaptureIndicator()
      ->RemoveObserver(this);

  // Destroy all WebContentsObserver to ensure that PageLiveStateDecorators are
  // no longer maintained.
  while (first_web_contents_observer_) {
    first_web_contents_observer_->DetachAndDestroy();
  }

  PerformanceManager::RemoveObserver(this);
}

void PageLiveStateDecoratorHelper::OnIsCapturingVideoChanged(
    content::WebContents* contents,
    bool is_capturing_video) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PageLiveStateDecorator::OnIsCapturingVideoChanged(contents,
                                                    is_capturing_video);
}

void PageLiveStateDecoratorHelper::OnIsCapturingAudioChanged(
    content::WebContents* contents,
    bool is_capturing_audio) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PageLiveStateDecorator::OnIsCapturingAudioChanged(contents,
                                                    is_capturing_audio);
}

void PageLiveStateDecoratorHelper::OnIsBeingMirroredChanged(
    content::WebContents* contents,
    bool is_being_mirrored) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PageLiveStateDecorator::OnIsBeingMirroredChanged(contents, is_being_mirrored);
}

void PageLiveStateDecoratorHelper::OnIsCapturingTabChanged(
    content::WebContents* contents,
    bool is_capturing_tab) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Treat tab capturing the same as window capturing here.
  PageLiveStateDecorator::OnIsCapturingWindowChanged(contents,
                                                     is_capturing_tab);
}

void PageLiveStateDecoratorHelper::OnIsCapturingWindowChanged(
    content::WebContents* contents,
    bool is_capturing_window) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PageLiveStateDecorator::OnIsCapturingWindowChanged(contents,
                                                     is_capturing_window);
}

void PageLiveStateDecoratorHelper::OnIsCapturingDisplayChanged(
    content::WebContents* contents,
    bool is_capturing_display) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PageLiveStateDecorator::OnIsCapturingDisplayChanged(contents,
                                                      is_capturing_display);
}

void PageLiveStateDecoratorHelper::DevToolsAgentHostAttached(
    content::DevToolsAgentHost* agent_host) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (agent_host->GetType() == content::DevToolsAgentHost::kTypePage &&
      agent_host->GetWebContents() != nullptr) {
    PageLiveStateDecorator::SetIsDevToolsOpen(agent_host->GetWebContents(),
                                              true);
  }
}

void PageLiveStateDecoratorHelper::DevToolsAgentHostDetached(
    content::DevToolsAgentHost* agent_host) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (agent_host->GetType() == content::DevToolsAgentHost::kTypePage &&
      agent_host->GetWebContents() != nullptr) {
    PageLiveStateDecorator::SetIsDevToolsOpen(agent_host->GetWebContents(),
                                              false);
  }
}

void PageLiveStateDecoratorHelper::OnPageNodeCreatedForWebContents(
    content::WebContents* web_contents) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(web_contents, base::NotFatalUntil::M163);
  // Start observing the WebContents. See comment on
  // |first_web_contents_observer_| for lifetime management details.
  new WebContentsObserver(web_contents, this);
}

void PageLiveStateDecoratorHelper::OnGlicActuationStateChanged(
    content::WebContents* web_contents,
    GlicActuationState state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (base::FeatureList::IsEnabled(features::kGlicActuationPriorityVoter)) {
    PageLiveStateDecorator::SetGlicActuationState(web_contents, state);
  }
}

void PageLiveStateDecoratorHelper::OnIsGlicPinnedToVisibleInstanceChanged(
    content::WebContents* web_contents,
    bool is_pinned_to_visible) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PageLiveStateDecorator::SetIsGlicPinnedToVisibleInstance(
      web_contents, is_pinned_to_visible);
}

}  // namespace performance_manager
