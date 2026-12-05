// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"

#include "base/functional/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace tabs {

DEFINE_USER_DATA(PageContextEligibilityHelper);

PageContextEligibilityHelper::PageContextEligibilityHelper(
    tabs::TabInterface& tab)
    : tabs::ContentsObservingTabFeature(tab),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  will_detach_subscription_ = tab.RegisterWillDetach(
      base::BindRepeating(&PageContextEligibilityHelper::OnWillDetach,
                          weak_ptr_factory_.GetWeakPtr()));
  CreateObserver(tab.GetContents());
}

PageContextEligibilityHelper::~PageContextEligibilityHelper() = default;

// static
PageContextEligibilityHelper* PageContextEligibilityHelper::From(
    tabs::TabInterface* tab) {
  if (!tab) {
    return nullptr;
  }
  return Get(tab->GetUnownedUserDataHost());
}

optimization_guide::PageContextEligibilityStatus
PageContextEligibilityHelper::IsPageContextEligible() const {
  return last_eligibility_;
}

optimization_guide::PageContextEligibilityStatus
PageContextEligibilityHelper::GetLastKnownPageContextEligibility() const {
  return last_known_eligibility_;
}

base::CallbackListSubscription
PageContextEligibilityHelper::RegisterEligibilityChangeCallback(
    EligibilityChangeCallback callback) {
  return callbacks_.Add(std::move(callback));
}

void PageContextEligibilityHelper::PrimaryPageChanged(content::Page& page) {
  if (!observer_) {
    CreateObserver(web_contents());
  }
}

void PageContextEligibilityHelper::WasDiscarded() {
  ResetObserverAndNotifyUnknown();
}

void PageContextEligibilityHelper::OnDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  tabs::ContentsObservingTabFeature::OnDiscardContents(tab, old_contents,
                                                       new_contents);
  ResetObserverAndNotifyUnknown();
}

void PageContextEligibilityHelper::OnWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  if (reason == tabs::TabInterface::DetachReason::kDelete) {
    Observe(nullptr);
    ResetObserverAndNotifyUnknown();
  }
}

void PageContextEligibilityHelper::OnEligibilityChanged(
    optimization_guide::PageContextEligibilityStatus status) {
  NotifyEligibilityChanged(status);
}

std::string PageContextEligibilityHelper::GetAccountEmail() {
  Profile* profile = tab().GetProfile();
  if (!profile) {
    return std::string();
  }
  auto* identity_manager = IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return std::string();
  }
  return identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
      .email;
}

void PageContextEligibilityHelper::CreateObserver(
    content::WebContents* contents) {
  if (!contents || contents->WasDiscarded()) {
    return;
  }
  observer_ = optimization_guide::PageContextEligibilityObserver::Create(
      contents, GetAccountEmail(),
      base::BindRepeating(&PageContextEligibilityHelper::OnEligibilityChanged,
                          weak_ptr_factory_.GetWeakPtr()));
}

void PageContextEligibilityHelper::ResetObserverAndNotifyUnknown() {
  observer_.reset();
  NotifyEligibilityChanged(
      optimization_guide::PageContextEligibilityStatus::kUnknown);
}

void PageContextEligibilityHelper::NotifyEligibilityChanged(
    optimization_guide::PageContextEligibilityStatus status) {
  if (last_eligibility_ == status) {
    return;
  }
  last_eligibility_ = status;
  if (status != optimization_guide::PageContextEligibilityStatus::kUnknown) {
    last_known_eligibility_ = status;
  }
  callbacks_.Notify(status);
}

}  // namespace tabs
