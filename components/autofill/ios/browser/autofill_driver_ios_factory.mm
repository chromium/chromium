// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"

#import <algorithm>
#import <memory>
#import <optional>
#import <ranges>
#import <vector>

#import "base/check.h"
#import "base/check_deref.h"
#import "base/feature_list.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/notreached.h"
#import "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/common/features.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_type.h"
#import "ios/web/public/web_state.h"

namespace autofill {

namespace {

// Maximum number of levels below an unloading frame in which to look for a last
// interacted form. Card field iframes are usually at most one level below the
// iframe that a checkout page removes, so this leaves room for deeper nesting.
// The limit also bounds the walk up the frame tree in case the parent links
// form a cycle.
constexpr int kMaxNestedFrameDepth = 4;

// Returns whether the frame of `driver` is nested in the frame of `ancestor`,
// at most `kMaxNestedFrameDepth` levels below it. A frame isn't nested in
// itself, even if the parent links form a cycle.
bool IsNestedIn(AutofillDriverIOS& driver, const AutofillDriverIOS& ancestor) {
  if (&driver == &ancestor) {
    return false;
  }
  AutofillDriverIOS* parent = driver.GetParent();
  for (int depth = 1; parent && depth <= kMaxNestedFrameDepth; ++depth) {
    if (parent == &ancestor) {
      return true;
    }
    parent = parent->GetParent();
  }
  return false;
}

// Returns whether a script on the page started the cross-document navigation
// `navigation_context`, e.g. by setting `window.location` after sending the
// form data with XHR, as opposed to a link click, a form submission, a reload,
// a back/forward navigation or a load that the browser started. Desktop records
// `PROBABLY_FORM_SUBMITTED` for the same navigations.
bool IsScriptStartedNavigation(
    const web::NavigationContext& navigation_context) {
  // WebKit gives the loads that the browser starts, like omnibox loads, the
  // same type as the navigations that scripts start, so the type alone can't
  // tell them apart.
  if (!navigation_context.IsRendererInitiated()) {
    return false;
  }
  // Like desktop, ignore the navigations whose type isn't known, such as the
  // navigations that the browser starts through `NavigationManager`, even if
  // they are marked as renderer-initiated.
  std::optional<web::NavigationType> navigation_type =
      navigation_context.GetNavigationType();
  if (!navigation_type) {
    return false;
  }
  switch (*navigation_type) {
    case web::NavigationType::kOther:
      return true;
    // A link click rarely submits a form.
    case web::NavigationType::kLinkActivated:
    // The submit event or `HTMLFormElement.submit()` already records the
    // submission.
    case web::NavigationType::kFormSubmitted:
    // These navigations show a page again rather than send the user's edits.
    case web::NavigationType::kBackForward:
    case web::NavigationType::kReload:
    case web::NavigationType::kFormResubmitted:
      return false;
  }
  NOTREACHED();
}

}  // namespace

void AutofillDriverIOSFactory::Observer::OnAutofillDriverFactoryDestroyed(
    AutofillDriverFactory& factory) {
  OnAutofillDriverIOSFactoryDestroyed(
      static_cast<AutofillDriverIOSFactory&>(factory));
}

void AutofillDriverIOSFactory::Observer::OnAutofillDriverCreated(
    AutofillDriverFactory& factory,
    AutofillDriver& driver) {
  OnAutofillDriverIOSCreated(static_cast<AutofillDriverIOSFactory&>(factory),
                             static_cast<AutofillDriverIOS&>(driver));
}

void AutofillDriverIOSFactory::Observer::OnAutofillDriverStateChanged(
    AutofillDriverFactory& factory,
    AutofillDriver& driver,
    LifecycleState old_state,
    LifecycleState new_state) {
  OnAutofillDriverIOSStateChanged(
      static_cast<AutofillDriverIOSFactory&>(factory),
      static_cast<AutofillDriverIOS&>(driver), old_state, new_state);
}

AutofillDriverIOSFactory::AutofillDriverIOSFactory(
    AutofillClientIOS* client,
    id<AutofillDriverIOSBridge> bridge)
    : client_(CHECK_DEREF(client)), bridge_(bridge) {
  web_state()->AddObserver(this);
  GetWebFramesManager().AddObserver(this);
}

AutofillDriverIOSFactory::~AutofillDriverIOSFactory() {
  CHECK(web_state_destroyed_);
  for (auto& observer : AutofillDriverFactory::observers()) {
    observer.OnAutofillDriverFactoryDestroyed(*this);
  }
  CHECK(driver_map_.empty(), base::NotFatalUntil::M164);
  if (web_state() && web_state()->IsRealized()) {
    // Only count the max number of drivers for realized web states because
    // unrealized web states do not have loaded frames which can heavily skew
    // the data towards 0 frames.
    base::UmaHistogramCounts1000("Autofill.NumberOfDriversPerFactory",
                                max_drivers_);
  }
}

void AutofillDriverIOSFactory::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  // Same-document navigations keep all frames.
  if (navigation_context->IsSameDocument()) {
    return;
  }
  pending_cross_document_navigation_id_ = navigation_context->GetNavigationId();
  // Checks the navigation and the last interacted forms first, so that only the
  // navigations that submit a form activate the field trial of the feature.
  if (IsScriptStartedNavigation(*navigation_context) &&
      HasAnyLastInteractedForm() &&
      base::FeatureList::IsEnabled(kAutofillSubmissionDetectionNavigationIos)) {
    // Submit now: when the new document commits, iOS deletes the frames in an
    // arbitrary order, after which the form of an iframe may lack the fields of
    // its parent frames.
    SubmitLastInteractedFormsOnNavigation();
  }
}

void AutofillDriverIOSFactory::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (navigation_context->HasCommitted() &&
      !navigation_context->IsSameDocument()) {
    blocked_frame_ids_.clear();
  }
  // `WebStateObserver` reports only the navigations of the main frame, so only
  // the main frame's submissions get the label, like on desktop where only the
  // navigating frame labels its submissions. Only an existing driver can have a
  // last interacted form, so none is created.
  if (navigation_context->HasCommitted() &&
      navigation_context->IsSameDocument()) {
    for (const auto& [frame_id, driver] : driver_map_) {
      if (driver && driver->IsMain()) {
        driver->DidFinishSameDocumentNavigation();
      }
    }
  }
  // A replaced navigation may finish after its replacement has started, which
  // must not end the tracking of the replacement.
  if (pending_cross_document_navigation_id_ !=
      navigation_context->GetNavigationId()) {
    return;
  }
  pending_cross_document_navigation_id_.reset();
}

// The AutofillClientIOS contract guarantees that WebStateDestroyed() is called
// and that `client_` is still alive.
void AutofillDriverIOSFactory::WebStateDestroyed(
    web::WebState* destroyed_web_state) {
  CHECK(web_state());
  for (const auto& [frame_id, driver] : driver_map_) {
    if (driver) {
      SetLifecycleStateAndNotifyObservers(*driver,
                                          LifecycleState::kPendingDeletion);
    }
  }
  driver_map_.clear();
  blocked_frame_ids_.clear();
  GetWebFramesManager().RemoveObserver(this);
  web_state()->RemoveObserver(this);
  web_state_destroyed_ = true;
}

web::WebState* AutofillDriverIOSFactory::web_state() {
  return client_->web_state();
}

web::WebFramesManager& AutofillDriverIOSFactory::GetWebFramesManager() {
  CHECK(web_state());
  auto* web_frames_manager =
      AutofillJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state());
  CHECK(web_frames_manager) << "Tests must set the WebFramesManager before "
                               "instantiating AutofillDriverIOSFactory";
  return *web_frames_manager;
}

bool AutofillDriverIOSFactory::IsCrossDocumentNavigationInProgress() const {
  return pending_cross_document_navigation_id_.has_value();
}

bool AutofillDriverIOSFactory::HasAnyLastInteractedForm() const {
  return std::ranges::any_of(driver_map_, [](const auto& entry) {
    const std::unique_ptr<AutofillDriverIOS>& driver = entry.second;
    return driver && driver->HasLastInteractedForm();
  });
}

void AutofillDriverIOSFactory::SubmitLastInteractedFormsOnNavigation() {
  // Collect the drivers first, because a submission can run code that creates
  // or deletes drivers. The main frame goes first, followed by the other frames
  // without a known parent: a submission clears the last interacted form of the
  // frame that hosts the root of the submitted form, even if that's another
  // form of that frame.
  std::vector<base::WeakPtr<AutofillDriverIOS>> drivers;
  for (const auto& [frame_id, driver] : driver_map_) {
    if (driver) {
      drivers.push_back(driver->GetWeakPtr());
    }
  }
  // TODO(b/596377963): Drop the partitions once a submission only clears the
  // last interacted forms in the submitted form. A missing or stale parent link
  // can still put an iframe before the iframe that hosts the root of its form.
  std::ranges::stable_partition(
      drivers, [](const base::WeakPtr<AutofillDriverIOS>& driver) {
        return !driver->GetParent();
      });
  std::ranges::stable_partition(
      drivers, [](const base::WeakPtr<AutofillDriverIOS>& driver) {
        return driver->IsMain();
      });
  // A submission can also clear the last interacted forms of other frames of
  // the submitted form, in which case these frames don't submit the form
  // again.
  for (const base::WeakPtr<AutofillDriverIOS>& driver : drivers) {
    if (driver) {
      driver->SubmitLastInteractedForm(
          mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED);
    }
  }
}

void AutofillDriverIOSFactory::WebFrameBecameAvailable(
    web::WebFramesManager* web_frames_manager,
    web::WebFrame* web_frame) {
  // Remove the null driver for `web_frame` to unblock DriverForFrame() from
  // creating a driver for the available frame.
  // Also clean up the null drivers for deleted WebFrames.
  std::erase_if(driver_map_, [&](const auto& p) {
    const std::string& frame_id = p.first;
    const AutofillDriverIOS* driver = p.second.get();
    return driver == nullptr &&
           (web_frames_manager->GetFrameWithId(frame_id) == nullptr ||
            frame_id == web_frame->GetFrameId());
  });
}

void AutofillDriverIOSFactory::WebFrameBecameUnavailable(
    web::WebFramesManager* web_frames_manager,
    const std::string& frame_id,
    bool removing_all_frames) {
  // Keep a null driver for `frame_id` in the map to block DriverForFrame() from
  // creating a driver for the frame.
  std::unique_ptr<AutofillDriverIOS>& driver = driver_map_[frame_id];
  if (driver) {
    if (driver->GetLifecycleState() == LifecycleState::kPendingDeletion) {
      return;
    }
    // Submit while the frame's forms still exist. Relies on
    // `ChildFrameRegistrar` erasing the frame's token mapping after this.
    base::WeakPtr<AutofillDriverIOS> weak_driver = driver->GetWeakPtr();
    SubmitLastInteractedFormsOnUnload(*driver, removing_all_frames);
    if (!weak_driver ||
        driver->GetLifecycleState() == LifecycleState::kPendingDeletion) {
      return;
    }
    SetLifecycleStateAndNotifyObservers(*driver,
                                        LifecycleState::kPendingDeletion);
  }
  driver = nullptr;
  DCHECK_EQ(&driver_map_[frame_id], &driver);
}

void AutofillDriverIOSFactory::DeleteDriver(const std::string& frame_id) {
  if (web_state_destroyed_) {
    return;
  }
  blocked_frame_ids_.insert(frame_id);
  auto it = driver_map_.find(frame_id);
  if (it == driver_map_.end() || !it->second ||
      it->second->GetLifecycleState() == LifecycleState::kPendingDeletion) {
    return;
  }
  SetLifecycleStateAndNotifyObservers(*it->second,
                                      LifecycleState::kPendingDeletion);
  driver_map_.erase(frame_id);
}

void AutofillDriverIOSFactory::SubmitLastInteractedFormsOnUnload(
    AutofillDriverIOS& driver,
    bool removing_all_frames) {
  // `FRAME_DETACHED` only applies to subframes. The main frame unloads on a
  // cross-document navigation (a separate submission signal, e.g.
  // `PROBABLY_FORM_SUBMITTED`, rather than `FRAME_DETACHED`) or teardown.
  web::WebFrame* frame = driver.web_frame();
  if (!frame || frame->IsMainFrame()) {
    return;
  }
  // All frames also unload when the WebState is destroyed or its web content
  // process crashes, which aren't submissions.
  if (web_state()->IsBeingDestroyed() || web_state()->IsCrashed()) {
    return;
  }
  // While the main frame loads a new document, all frames unload in an
  // arbitrary order, so the form of an unloading iframe may already lack the
  // fields of its parent frames.
  if (IsCrossDocumentNavigationInProgress()) {
    return;
  }
  // All frames are also removed at once when a navigation fails, web usage is
  // disabled (e.g. to clear browsing data) or the session is restored, which
  // aren't submissions either. Unlike this check, the navigation check above
  // also covers frames that unload one at a time while the main frame loads a
  // new document.
  if (removing_all_frames) {
    return;
  }
  // Collect the drivers first, because a submission can create drivers.
  std::vector<base::WeakPtr<AutofillDriverIOS>> drivers_to_submit;
  if (driver.HasLastInteractedForm()) {
    drivers_to_submit.push_back(driver.GetWeakPtr());
  }
  for (const auto& [frame_id, nested_driver] : driver_map_) {
    if (nested_driver && nested_driver->HasLastInteractedForm() &&
        IsNestedIn(*nested_driver, driver)) {
      drivers_to_submit.push_back(nested_driver->GetWeakPtr());
    }
  }
  if (drivers_to_submit.empty()) {
    return;
  }
  // Checking the feature activates its field trial, so check it only when the
  // unload submits a form, not for unrelated unloads like page loads.
  if (!base::FeatureList::IsEnabled(kAutofillSubmissionDetectionIframesIos)) {
    return;
  }
  // If the frame of `driver` is in a form across frames, the frames nested in
  // it are in the same form. The first submission then clears the last
  // interacted forms of all these frames, so the form is submitted only once.
  for (const base::WeakPtr<AutofillDriverIOS>& driver_to_submit :
       drivers_to_submit) {
    if (driver_to_submit) {
      driver_to_submit->SubmitLastInteractedForm(
          mojom::SubmissionSource::FRAME_DETACHED);
    }
  }
}

AutofillDriverIOS* AutofillDriverIOSFactory::DriverForFrame(
    web::WebFrame* web_frame) {
  if (web_state_destroyed_) {
    return nullptr;
  }
  std::string web_frame_id = web_frame->GetFrameId();
  if (blocked_frame_ids_.contains(web_frame_id)) {
    return nullptr;
  }
  auto [iter, insertion_happened] = driver_map_.emplace(web_frame_id, nullptr);
  std::unique_ptr<AutofillDriverIOS>& driver = iter->second;
  if (insertion_happened) {
    driver = std::make_unique<AutofillDriverIOS>(
        web_state(), web_frame, &*client_, &router_, bridge_,
        base::PassKey<AutofillDriverIOSFactory>());
    for (auto& observer : observers()) {
      observer.OnAutofillDriverCreated(*this, *driver);
    }
    DCHECK(driver->IsActive());
    SetLifecycleStateAndNotifyObservers(*driver, LifecycleState::kActive);
    DCHECK_EQ(&driver_map_[web_frame_id], &driver);
  }
  max_drivers_ = std::max(max_drivers_, driver_map_.size());
  // `driver` may be null if WebFrameBecameUnavailable() has been called for its
  // `web_frame` already.
  return driver.get();
}

AutofillDriverIOS* AutofillDriverIOSFactory::DriverForMainFrame() {
  if (web_state_destroyed_) {
    return nullptr;
  }
  web::WebFrame* main_frame = GetWebFramesManager().GetMainWebFrame();
  return main_frame ? DriverForFrame(main_frame) : nullptr;
}

std::vector<AutofillDriver*> AutofillDriverIOSFactory::GetExistingDrivers() {
  std::vector<AutofillDriver*> drivers;
  drivers.reserve(driver_map_.size());
  for (const auto& [frame_id, driver] : driver_map_) {
    if (driver) {
      drivers.push_back(driver.get());
    }
  }
  return drivers;
}

}  //  namespace autofill
