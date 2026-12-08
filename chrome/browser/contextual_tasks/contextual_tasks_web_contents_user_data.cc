// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"

#include <algorithm>

#include "base/containers/map_util.h"
#include "base/metrics/field_trial_params.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/contextual_tasks/public/account_utils.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace contextual_tasks {

ContextualTasksWebContentsUserData::ContextualTasksWebContentsUserData(
    content::WebContents* contents)
    : content::WebContentsUserData<ContextualTasksWebContentsUserData>(
          *contents) {}

ContextualTasksWebContentsUserData::~ContextualTasksWebContentsUserData() =
    default;

WEB_CONTENTS_USER_DATA_KEY_IMPL(ContextualTasksWebContentsUserData);

void ContextualTasksWebContentsUserData::set_input_state_model(
    std::unique_ptr<contextual_search::InputStateModel> input_state_model) {
  if (!input_state_model) {
    return;
  }
  if (auto* handle = input_state_model->session_handle()) {
    last_active_model_ = input_state_model->AsWeakPtr();
    input_state_models_[handle->session_id()] = std::move(input_state_model);
  }
}

namespace {

struct IdentityState {
  bool is_signed_in = false;
  bool browser_identity_matches_aim_identity = false;
};

IdentityState GetIdentityState(content::WebContents* web_contents) {
  if (!web_contents) {
    return {};
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  auto* ui_service = profile
                         ? contextual_tasks::ContextualTasksUiServiceFactory::
                               GetForBrowserContext(profile)
                         : nullptr;
  GURL url = web_contents->GetLastCommittedURL();
  IdentityState state;
  if (ui_service) {
    state.is_signed_in = ui_service->IsSignedInToBrowserWithValidCredentials();
    state.browser_identity_matches_aim_identity =
        state.is_signed_in && ui_service->IsUrlForPrimaryAccount(url);
  } else if (profile && omnibox::kComposeboxDriveIdentityFallback.Get()) {
    if (auto* identity_manager =
            IdentityManagerFactory::GetForProfile(profile)) {
      if (contextual_tasks::IsSignedInToBrowserWithValidCredentials(
              identity_manager)) {
        state.is_signed_in = true;
        state.browser_identity_matches_aim_identity =
            contextual_tasks::IsUrlForPrimaryAccount(identity_manager, url);
      }
    }
  }
  return state;
}

}  // namespace

// static
void ContextualTasksWebContentsUserData::UpdateInputStateModelIdentity(
    content::WebContents* web_contents,
    contextual_search::InputStateModel* input_state_model) {
  if (!web_contents || !input_state_model) {
    return;
  }
  IdentityState identity_state = GetIdentityState(web_contents);
  input_state_model->SetIdentityState(
      identity_state.is_signed_in,
      identity_state.browser_identity_matches_aim_identity);
}

base::WeakPtr<contextual_search::InputStateModel>
ContextualTasksWebContentsUserData::GetOrCreateInputStateModel(
    contextual_search::ContextualSearchSessionHandle& session_handle) {
  // Garbage collect models whose session handles have been destroyed
  base::EraseIf(input_state_models_, [](const auto& pair) {
    return !pair.second->session_handle();
  });

  content::WebContents* web_contents = &GetWebContents();
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());

  auto* service = AimEligibilityServiceFactory::GetForProfile(profile);
  const omnibox::SearchboxConfig* config =
      service ? service->GetSearchboxConfig() : nullptr;

  IdentityState identity_state = GetIdentityState(web_contents);

  if (auto* cached_model = base::FindPtrOrNull(input_state_models_,
                                               session_handle.session_id())) {
    // `SetIdentityState()` and `UpdateConfig()` notify subscribers, which can
    // re-enter this function and mutate `input_state_models_`.
    auto model_weak = cached_model->AsWeakPtr();
    model_weak->SetIdentityState(
        identity_state.is_signed_in,
        identity_state.browser_identity_matches_aim_identity);
    if (config) {
      model_weak->UpdateConfig(*config);
    }
    last_active_model_ = model_weak;
    return last_active_model_;
  }

  GURL url = web_contents->GetLastCommittedURL();
  bool is_off_the_record = profile->IsOffTheRecord();

  auto model = std::make_unique<contextual_search::InputStateModel>(
      session_handle, config ? *config : omnibox::SearchboxConfig(), url,
      is_off_the_record, identity_state.is_signed_in,
      identity_state.browser_identity_matches_aim_identity);
  if (profile) {
    model->SetPrefService(profile->GetPrefs());
  }

  last_active_model_ = model->AsWeakPtr();
  input_state_models_[session_handle.session_id()] = std::move(model);
  return last_active_model_;
}

void ContextualTasksWebContentsUserData::RegisterExtensionFrame(
    const void* handler_id) {
  for (auto& frame : extension_frames_) {
    if (frame.handler_id == handler_id) {
      return;
    }
  }
  extension_frames_.push_back(ExtensionFrameInfo{
      .handler_id = handler_id,
      .is_page_bound = false,
  });
}

void ContextualTasksWebContentsUserData::UpdateExtensionFrameBound(
    const void* handler_id,
    bool is_page_bound) {
  for (auto& frame : extension_frames_) {
    if (frame.handler_id == handler_id) {
      frame.is_page_bound = is_page_bound;
      return;
    }
  }
}

void ContextualTasksWebContentsUserData::UnregisterExtensionFrame(
    const void* handler_id) {
  std::erase_if(extension_frames_, [&](const ExtensionFrameInfo& frame) {
    return frame.handler_id == handler_id;
  });
}

bool ContextualTasksWebContentsUserData::IsPrimarySearchMessageSender(
    const void* handler_id) const {
  if (!handler_id) {
    return false;
  }

  for (const auto& frame : extension_frames_) {
    if (frame.is_page_bound) {
      return frame.handler_id == handler_id;
    }
  }

  return false;
}

void ContextualTasksWebContentsUserData::RecordTabIdMapping(
    int32_t tab_handle_id,
    int32_t session_tab_id) {
  tab_handle_to_session_id_[tab_handle_id] = session_tab_id;
}

std::optional<int32_t>
ContextualTasksWebContentsUserData::GetSessionTabIdForTabHandle(
    int32_t tab_handle_id) const {
  auto it = tab_handle_to_session_id_.find(tab_handle_id);
  if (it != tab_handle_to_session_id_.end()) {
    return it->second;
  }
  return std::nullopt;
}

std::optional<int32_t>
ContextualTasksWebContentsUserData::GetTabHandleForSessionTabId(
    int32_t session_tab_id) const {
  for (const auto& [tab_handle_id, mapped_session_id] :
       tab_handle_to_session_id_) {
    if (mapped_session_id == session_tab_id) {
      return tab_handle_id;
    }
  }
  return std::nullopt;
}

}  // namespace contextual_tasks
