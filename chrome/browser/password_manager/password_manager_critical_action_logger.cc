// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_manager_critical_action_logger.h"

#include "base/check.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/actor/actor_critical_action_logger.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/actor/core/task_source_info.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace password_manager {

namespace {

std::string GetConversationId(const actor::TaskSourceInfo& source_info) {
  if (source_info.conversation) {
    switch (source_info.conversation->provider) {
      case actor::TaskSourceInfo::Conversation::Provider::kGemini:
        return source_info.conversation->id;
    }
    NOTREACHED();
  }
  return source_info.id.value_or("");
}

}  // namespace

PasswordManagerCriticalActionLogger::PasswordManagerCriticalActionLogger(
    content::WebContents* web_contents,
    Profile* profile)
    : content::WebContentsObserver(web_contents), profile_(profile) {}

PasswordManagerCriticalActionLogger::~PasswordManagerCriticalActionLogger() =
    default;

void PasswordManagerCriticalActionLogger::MaybeLogCriticalAction(
    critical_actions::ActionType action_type,
    PasswordManagerDriver* driver) {
  CHECK(action_type == critical_actions::ActionType::kGooglePasswordManager ||
        action_type == critical_actions::ActionType::kFederatedLogin);

  if (!base::FeatureList::IsEnabled(
          critical_actions::features::kCriticalActionHistory)) {
    return;
  }

  critical_actions::CriticalActionService* service =
      critical_actions::CriticalActionFactory::GetForProfile(profile_);
  if (!service) {
    return;
  }

  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(profile_);
  if (!actor_service || !web_contents()) {
    return;
  }

  const actor::ActorTask* task =
      actor_service->GetActingActorTaskForWebContents(web_contents());
  if (!task || !actor::ActorCriticalActionLogger::ShouldLogForTask(*task)) {
    return;
  }

  critical_actions::CriticalActionEntry entry =
      critical_actions::CriticalActionEntry::Builder()
          .SetActionType(action_type)
          .SetActionSource(critical_actions::ActionSource::kPasswordManager)
          .SetConversationId(GetConversationId(task->source_info()))
          .SetActorTaskId(task->id().is_null()
                              ? ""
                              : base::NumberToString(task->id().value()))
          .Build();

  service->AddCriticalActionWithNavigationId(entry,
                                             GetNavigationIdForDriver(driver));
}

void PasswordManagerCriticalActionLogger::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted()) {
    if (auto* service =
            critical_actions::CriticalActionFactory::GetForProfile(profile_)) {
      service->OnNavigationDiscarded(navigation_handle->GetNavigationId());
    }
  }
}

void PasswordManagerCriticalActionLogger::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  if (render_frame_host->IsInPrimaryMainFrame()) {
    if (int64_t nav_id = render_frame_host->GetNavigationId()) {
      if (auto* service =
              critical_actions::CriticalActionFactory::GetForProfile(
                  profile_)) {
        service->OnNavigationDiscarded(nav_id);
      }
    }
  }
}

int64_t PasswordManagerCriticalActionLogger::GetNavigationIdForDriver(
    PasswordManagerDriver* driver) const {
  content::RenderFrameHost* rfh = nullptr;
  if (driver) {
    rfh =
        static_cast<ContentPasswordManagerDriver*>(driver)->render_frame_host();
  } else if (web_contents()) {
    rfh = web_contents()->GetPrimaryMainFrame();
  }

  // Verify the frame is active (i.e. not prerendered, not in bfcache, and not
  // detached) before returning the navigation ID of its outermost main
  // frame.
  if (rfh && rfh->IsActive()) {
    return rfh->GetOutermostMainFrame()->GetNavigationId();
  }
  return 0;
}

}  // namespace password_manager
