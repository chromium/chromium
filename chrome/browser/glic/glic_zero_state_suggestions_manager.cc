// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_zero_state_suggestions_manager.h"

#include <algorithm>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/types/id_type.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_api_metrics.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/suggestions/caching_zero_state_suggestions_manager.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_features.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/base/page_transition_types.h"

namespace glic {
namespace {

mojom::ZeroStateSuggestionsV2Ptr MakeEmptySuggestionsPtr(
    std::optional<mojom::InvocationSource> invocation_source) {
  auto suggestions_ptr = mojom::ZeroStateSuggestionsV2::New();
  std::vector<mojom::SuggestionContentPtr> empty_suggestions;
  suggestions_ptr->suggestions = std::move(empty_suggestions);
  suggestions_ptr->invocation_source =
      invocation_source.value_or(mojom::InvocationSource::kUnsupported);
  return suggestions_ptr;
}

}  // namespace

namespace {

BASE_FEATURE(kDisableNewTabZeroStateSuggestions,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCacheZeroStateSuggestions, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kRefreshZeroStateSuggestionsOnFocusedTabChange,
             base::FEATURE_DISABLED_BY_DEFAULT);

std::vector<std::string> EmptySuggestions() {
  return {};
}

mojom::ZeroStateSuggestionsV2Ptr MakePendingSuggestionsPtr(
    std::optional<mojom::InvocationSource> invocation_source) {
  auto pending_suggestions = MakeEmptySuggestionsPtr(invocation_source);
  pending_suggestions->is_pending = true;
  return pending_suggestions;
}

std::vector<raw_ptr<content::WebContents>> GetWebContentsFromTabs(
    const std::vector<raw_ptr<tabs::TabInterface>>& tabs) {
  std::vector<raw_ptr<content::WebContents>> web_contents;
  web_contents.reserve(tabs.size());
  for (tabs::TabInterface* tab : tabs) {
    if (tab->GetContents()) {
      web_contents.push_back(tab->GetContents());
    }
  }
  return web_contents;
}

bool HasUserNavigationBeyondInitial(content::WebContents& web_contents) {
  content::NavigationController& controller = web_contents.GetController();
  int index = controller.GetCurrentEntryIndex();
  // Ignore the initial navigation entry. We're using this function on only
  // new-tab tabs, which have an initial navigation to the new tab page or the
  // user selected default page.
  while (index > 0) {
    content::NavigationEntry* entry = controller.GetEntryAtIndex(index);
    auto transition = std::to_underlying(entry->GetTransitionType());
    bool automatic = 0 != (transition & (ui::PAGE_TRANSITION_FORWARD_BACK |
                                         ui::PAGE_TRANSITION_HOME_PAGE |
                                         ui::PAGE_TRANSITION_FROM_API |
                                         ui::PAGE_TRANSITION_IS_REDIRECT_MASK));
    if (!automatic) {
      return true;
    }
    --index;
  }
  return false;
}

}  // namespace

GlicZeroStateSuggestionsManager::GlicZeroStateSuggestionsManager(
    GlicSharingManagerInternal* sharing_manager,
    GlicInstanceImpl* glic_instance,
    ContextualCueingService* contextual_cueing_service)
    : sharing_manager_(sharing_manager),
      glic_instance_(glic_instance),
      contextual_cueing_service_(contextual_cueing_service) {
  if (contextual_cueing_service &&
      base::FeatureList::IsEnabled(kCacheZeroStateSuggestions)) {
    caching_zero_state_manager_ =
        CreateCachingZeroStateSuggestionsManager(contextual_cueing_service);
  }
}

GlicZeroStateSuggestionsManager::~GlicZeroStateSuggestionsManager() = default;

Host& GlicZeroStateSuggestionsManager::host() {
  // TODO(refactor): Eventually GlicInstance should own a
  // GlicZeroStateSuggestionsManager, and that GlicInstance's host should be
  // used.
  return glic_instance_->host();
}

void GlicZeroStateSuggestionsManager::
    NotifyZeroStateSuggestionsOnFocusedTabDataChanged(
        bool is_first_run,
        const std::vector<std::string>& supported_tools,
        const mojom::TabData* focused_tab_data) {
  if (!glic_instance_->HasActiveEmbedder()) {
    return;
  }

  // Pinned tabs are a more intentional sharing choice than focused tab, so
  // don't refresh the suggestions on focus change if there are pinned tabs.
  if (sharing_manager_->GetNumPinnedTabs()) {
    return;
  }

  content::WebContents* active_web_contents =
      sharing_manager_->GetFocusedTabData().focus()
          ? sharing_manager_->GetFocusedTabData().focus()->GetContents()
          : nullptr;

  if (contextual_cueing_service_ && active_web_contents) {
    SuggestionsRequestContext request_context =
        BeginSuggestionsRequest({active_web_contents});
    if (client_remote_.is_bound()) {
      client_remote_->NotifyZeroStateSuggestionsChanged(
          MakePendingSuggestionsPtr(host().invocation_source()),
          mojom::ZeroStateSuggestionsOptions::New(is_first_run,
                                                  supported_tools));
    }

    if (caching_zero_state_manager_) {
      caching_zero_state_manager_
          ->GetContextualGlicZeroStateSuggestionsForFocusedTab(
              active_web_contents, is_first_run, supported_tools,
              base::BindOnce(&GlicZeroStateSuggestionsManager::
                                 OnZeroStateSuggestionsNotify,
                             GetWeakPtr(), std::move(request_context),
                             is_first_run, supported_tools));
    } else {
      contextual_cueing_service_
          ->GetContextualGlicZeroStateSuggestionsForFocusedTab(
              active_web_contents, is_first_run, supported_tools,
              mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                  base::BindOnce(&GlicZeroStateSuggestionsManager::
                                     OnZeroStateSuggestionsNotify,
                                 GetWeakPtr(), std::move(request_context),
                                 is_first_run, supported_tools),
                  EmptySuggestions()));
    }
  }
}

void GlicZeroStateSuggestionsManager::
    NotifyZeroStateSuggestionsOnPinnedTabChanged(
        bool is_first_run,
        const std::vector<std::string>& supported_tools,
        const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs) {
  if (!glic_instance_->HasActiveEmbedder()) {
    return;
  }
  if (pinned_tabs.size() >
      static_cast<size_t>(kMaxPinnedPagesForTriggeringSuggestions.Get())) {
    if (pause_pinned_subscription_updates_) {
      return;
    }
    pause_pinned_subscription_updates_ = true;
  } else {
    pause_pinned_subscription_updates_ = false;
  }

  // Also include the focused tab if there is one.
  FocusedTabData focused_tab_data = sharing_manager_->GetFocusedTabData();
  content::WebContents* active_web_contents =
      focused_tab_data.focus() ? focused_tab_data.focus()->GetContents()
                               : nullptr;
  std::vector<raw_ptr<content::WebContents>> contents_for_request =
      GetWebContentsFromTabs(pinned_tabs);
  if (active_web_contents &&
      !std::ranges::contains(contents_for_request, active_web_contents)) {
    contents_for_request.push_back(active_web_contents);
  }
  FilterTabs(contents_for_request);

  if (contextual_cueing_service_) {
    if (!caching_zero_state_manager_) {
      // Debounce if we already have an outstanding request for the same set.
      std::optional<std::vector<raw_ptr<content::WebContents>>>
          outstanding_pinned_tabs_contents =
              contextual_cueing_service_->GetOutstandingPinnedTabsContents();
      if (outstanding_pinned_tabs_contents &&
          outstanding_pinned_tabs_contents->size() ==
              contents_for_request.size() &&
          std::equal(outstanding_pinned_tabs_contents->begin(),
                     outstanding_pinned_tabs_contents->end(),
                     contents_for_request.begin())) {
        return;
      }
    }

    SuggestionsRequestContext request_context =
        BeginSuggestionsRequest(contents_for_request);
    bool suggestions_pending = false;
    if (caching_zero_state_manager_) {
      suggestions_pending =
          caching_zero_state_manager_
              ->GetContextualGlicZeroStateSuggestionsForPinnedTabs(
                  contents_for_request, is_first_run, supported_tools,
                  base::FeatureList::IsEnabled(
                      kRefreshZeroStateSuggestionsOnFocusedTabChange)
                      ? active_web_contents
                      : nullptr,
                  base::BindOnce(&GlicZeroStateSuggestionsManager::
                                     OnZeroStateSuggestionsNotify,
                                 GetWeakPtr(), std::move(request_context),
                                 is_first_run, supported_tools));
    } else {
      suggestions_pending =
          contextual_cueing_service_
              ->GetContextualGlicZeroStateSuggestionsForPinnedTabs(
                  contents_for_request, is_first_run, supported_tools,
                  base::FeatureList::IsEnabled(
                      kRefreshZeroStateSuggestionsOnFocusedTabChange)
                      ? active_web_contents
                      : nullptr,
                  mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                      base::BindOnce(&GlicZeroStateSuggestionsManager::
                                         OnZeroStateSuggestionsNotify,
                                     GetWeakPtr(), std::move(request_context),
                                     is_first_run, supported_tools),
                      EmptySuggestions()));
    }

    if (suggestions_pending) {
      if (client_remote_.is_bound()) {
        client_remote_->NotifyZeroStateSuggestionsChanged(
            MakePendingSuggestionsPtr(host().invocation_source()),
            mojom::ZeroStateSuggestionsOptions::New(is_first_run,
                                                    supported_tools));
      }
    }
  }
}

void GlicZeroStateSuggestionsManager::Bind(
    mojo::PendingReceiver<mojom::ZeroStateSuggestionsHandler> receiver) {
  receiver_.reset();
  receiver_.Bind(std::move(receiver));
}

void GlicZeroStateSuggestionsManager::
    NotifyZeroStateSuggestionsOnPinnedTabDataChanged(
        bool is_first_run,
        const std::vector<std::string>& supported_tools,
        const TabDataChange& tab_data_change) {
  TabDataChangeCauseSet eligible_causes = {
      TabDataChangeCause::kSameDocNavigation,
      TabDataChangeCause::kCrossDocNavigation, TabDataChangeCause::kTabChanged};
  if (base::FeatureList::IsEnabled(
          kRefreshZeroStateSuggestionsOnFocusedTabChange)) {
    // Allow for visibility to be a change to refresh suggestions on if focused
    // tab change suggestion refresh is enabled.
    eligible_causes.Put(TabDataChangeCause::kVisibility);
  }
  if (!tab_data_change.causes.HasAny(eligible_causes)) {
    // Not an eligible change cause, do not refresh suggestions.
    return;
  }

  NotifyZeroStateSuggestionsOnPinnedTabChanged(
      is_first_run, supported_tools, sharing_manager_->GetPinnedTabs());
}

void GlicZeroStateSuggestionsManager::GetZeroStateSuggestionsAndSubscribe(
    mojo::PendingRemote<mojom::ZeroStateSuggestionsClient> client,
    mojom::ZeroStateSuggestionsOptionsPtr options,
    GetZeroStateSuggestionsAndSubscribeCallback callback) {
  LogApiRequestCount(
      GlicHostApiRequestId::kGetZeroStateSuggestionsAndSubscribe);
  client_remote_.reset();
  if (client.is_valid()) {
    client_remote_.Bind(std::move(client));
    // Subscribe to changes in sharing.
    // Skip ZSS generation for unconsented users.
    if (!GlicEnabling::HasConsentedForProfile(host().profile())) {
      std::move(callback).Run(
          MakeEmptySuggestionsPtr(host().invocation_source()));
      return;
    }
    // If there were previous subscriptions they will be unsubscribed when the
    // old values are destructed on assignment.
    // TODO: b/433738020 - Investigate whether we should listen to a different
    // callback.
    current_zero_state_suggestions_focus_change_subscription_ =
        sharing_manager_->AddFocusedTabDataChangedCallback(base::BindRepeating(
            &GlicZeroStateSuggestionsManager::
                NotifyZeroStateSuggestionsOnFocusedTabDataChanged,
            GetWeakPtr(), options->is_first_run, options->supported_tools));
    current_zero_state_suggestions_pinned_tab_change_subscription_ =
        sharing_manager_->AddPinnedTabsChangedCallback(base::BindRepeating(
            &GlicZeroStateSuggestionsManager::
                NotifyZeroStateSuggestionsOnPinnedTabChanged,
            GetWeakPtr(), options->is_first_run, options->supported_tools));
    current_zero_state_suggestions_pinned_tab_data_change_subscription_ =
        sharing_manager_->AddPinnedTabDataChangedCallback(base::BindRepeating(
            &GlicZeroStateSuggestionsManager::
                NotifyZeroStateSuggestionsOnPinnedTabDataChanged,
            GetWeakPtr(), options->is_first_run, options->supported_tools));

    if (!contextual_cueing_service_) {
      // Do nothing
    } else if (auto pinned_tabs = sharing_manager_->GetPinnedTabs();
               !pinned_tabs.empty()) {
      std::vector<raw_ptr<content::WebContents>> pinned_contents =
          GetWebContentsFromTabs(pinned_tabs);
      FilterTabs(pinned_contents);
      SuggestionsRequestContext request_context =
          BeginSuggestionsRequest(pinned_contents);
      if (pinned_contents.empty()) {
        RecordSuggestionsShown(request_context, {});
        std::move(callback).Run(
            MakeEmptySuggestionsPtr(host().invocation_source()));
        return;
      } else if (caching_zero_state_manager_) {
        caching_zero_state_manager_
            ->GetContextualGlicZeroStateSuggestionsForPinnedTabs(
                pinned_contents, options->is_first_run,
                options->supported_tools,
                /* focused_tab=*/nullptr,
                base::BindOnce(&GlicZeroStateSuggestionsManager::
                                   OnZeroStateSuggestionsFetched,
                               GetWeakPtr(), std::move(request_context),
                               std::move(callback)));
        return;
      } else {
        contextual_cueing_service_
            ->GetContextualGlicZeroStateSuggestionsForPinnedTabs(
                pinned_contents, options->is_first_run,
                options->supported_tools,
                /* focused_tab=*/nullptr,
                mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                    base::BindOnce(&GlicZeroStateSuggestionsManager::
                                       OnZeroStateSuggestionsFetched,
                                   GetWeakPtr(), std::move(request_context),
                                   std::move(callback)),
                    EmptySuggestions()));
        return;
      }
    } else {
      auto* active_web_contents =
          sharing_manager_->GetFocusedTabData().focus()
              ? sharing_manager_->GetFocusedTabData().focus()->GetContents()
              : nullptr;
      if (active_web_contents) {
        SuggestionsRequestContext request_context =
            BeginSuggestionsRequest({active_web_contents});
        if (caching_zero_state_manager_) {
          caching_zero_state_manager_
              ->GetContextualGlicZeroStateSuggestionsForFocusedTab(
                  active_web_contents, options->is_first_run,
                  options->supported_tools,
                  base::BindOnce(&GlicZeroStateSuggestionsManager::
                                     OnZeroStateSuggestionsFetched,
                                 GetWeakPtr(), std::move(request_context),
                                 std::move(callback)));
          return;
        } else {
          contextual_cueing_service_
              ->GetContextualGlicZeroStateSuggestionsForFocusedTab(
                  active_web_contents, options->is_first_run,
                  options->supported_tools,
                  mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                      base::BindOnce(&GlicZeroStateSuggestionsManager::
                                         OnZeroStateSuggestionsFetched,
                                     GetWeakPtr(), std::move(request_context),
                                     std::move(callback)),
                      EmptySuggestions()));
          return;
        }
      }
    }
  } else {
    Reset();
  }

  std::move(callback).Run(nullptr);
}

void GlicZeroStateSuggestionsManager::OnZeroStateSuggestionsFetched(
    const SuggestionsRequestContext& request_context,
    GetZeroStateSuggestionsAndSubscribeCallback callback,
    std::vector<std::string> returned_suggestions) {
  if (request_context.request_id == current_request_id_) {
    RecordSuggestionsShown(request_context, returned_suggestions);
  }
  auto suggestions = mojom::ZeroStateSuggestionsV2::New();
  std::vector<mojom::SuggestionContentPtr> output_suggestions;
  for (const std::string& suggestion_string : returned_suggestions) {
    output_suggestions.push_back(
        mojom::SuggestionContent::New(suggestion_string));
  }
  suggestions->suggestions = std::move(output_suggestions);
  suggestions->is_pending = false;

  std::move(callback).Run(std::move(suggestions));
}
void GlicZeroStateSuggestionsManager::OnZeroStateSuggestionsNotify(
    const SuggestionsRequestContext& request_context,
    bool is_first_run,
    const std::vector<std::string>& supported_tools,
    std::vector<std::string> returned_suggestions) {
  if (client_remote_.is_bound()) {
    if (request_context.request_id == current_request_id_) {
      RecordSuggestionsShown(request_context, returned_suggestions);
    }
    auto suggestions_v2 = mojom::ZeroStateSuggestionsV2::New();
    std::vector<mojom::SuggestionContentPtr> output_suggestions;
    for (const std::string& suggestion_string : returned_suggestions) {
      output_suggestions.push_back(
          mojom::SuggestionContent::New(suggestion_string));
    }
    suggestions_v2->suggestions = std::move(output_suggestions);
    suggestions_v2->is_pending = false;
    client_remote_->NotifyZeroStateSuggestionsChanged(
        std::move(suggestions_v2),
        mojom::ZeroStateSuggestionsOptions::New(is_first_run, supported_tools));
  }
}

void GlicZeroStateSuggestionsManager::Reset() {
  ++current_request_id_;
  current_zero_state_suggestions_focus_change_subscription_ = {};
  current_zero_state_suggestions_pinned_tab_change_subscription_ = {};
  current_zero_state_suggestions_pinned_tab_data_change_subscription_ = {};
  client_remote_.reset();
}
base::WeakPtr<GlicZeroStateSuggestionsManager>
GlicZeroStateSuggestionsManager::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void GlicZeroStateSuggestionsManager::FilterTabs(
    std::vector<raw_ptr<content::WebContents>>& tabs) {
  if (!base::FeatureList::IsEnabled(kDisableNewTabZeroStateSuggestions)) {
    return;
  }

  // We should not use new tabs which have not been explicitly navigated by the
  // user. Remove them here.
  tabs.erase(
      std::remove_if(
          tabs.begin(), tabs.end(),
          [&](content::WebContents* tab_contents) {
            tabs::TabInterface* tab =
                tabs::TabInterface::GetFromContents(tab_contents);
            auto usage = sharing_manager_->GetPinnedTabUsage(tab->GetHandle());
            if (!usage) {
              return false;
            }
            if (usage->pin_event.trigger == GlicPinTrigger::kNewTabDaisyChain) {
              // New Tab Pages get suggestions from recently visited pages when
              // active, so keep them even without a user navigation.
              if (tab->IsActivated() &&
                  IsNewTabPage(tab_contents->GetLastCommittedURL()) &&
                  base::FeatureList::IsEnabled(
                      kGlicBrowsingHistoryZeroStateSuggestions)) {
                return false;
              }
              return !HasUserNavigationBeyondInitial(*tab_contents);
            }
            return false;
          }),
      tabs.end());
}

GlicZeroStateSuggestionsManager::SuggestionsRequestContext
GlicZeroStateSuggestionsManager::BeginSuggestionsRequest(
    const std::vector<raw_ptr<content::WebContents>>& shared_tabs) {
  FocusedTabData focused_tab_data = sharing_manager_->GetFocusedTabData();
  const tabs::TabInterface* active_tab = focused_tab_data.focus()
                                             ? focused_tab_data.focus()
                                             : focused_tab_data.unfocused_tab();
  const GURL focused_url =
      active_tab && active_tab->GetContents()
          ? active_tab->GetContents()->GetLastCommittedURL()
          : GURL();
  const bool focused_is_new_tab_page =
      !focused_url.is_empty() && IsNewTabPage(focused_url);
  const bool has_active_new_tab_page =
      std::ranges::any_of(shared_tabs, [](content::WebContents* web_contents) {
        if (!IsNewTabPage(web_contents->GetLastCommittedURL())) {
          return false;
        }
        tabs::TabInterface* tab =
            tabs::TabInterface::MaybeGetFromContents(web_contents);
        return tab && tab->IsActivated();
      });
  // Same routing as ContextualCueingService: recent pages are used when an
  // active New Tab Page is shared and no shared tab is eligible for page
  // context, whichever tab is focused.
  const bool is_recent_pages_candidate =
      contextual_cueing_service_ &&
      base::FeatureList::IsEnabled(kGlicBrowsingHistoryZeroStateSuggestions) &&
      has_active_new_tab_page &&
      (sharing_manager_->GetNumPinnedTabs() == 0 ||
       std::ranges::none_of(shared_tabs,
                            [this](content::WebContents* web_contents) {
                              return contextual_cueing_service_
                                  ->IsPageTypeEligibleForContextualSuggestions(
                                      web_contents->GetLastCommittedURL());
                            }));
  SuggestionsRequestContext request_context{
      .request_id = ++current_request_id_,
      .focused_url = focused_url,
      .is_new_tab_page = focused_is_new_tab_page,
      .is_recent_pages_candidate = is_recent_pages_candidate,
  };
  glic_instance_->instance_metrics().OnZeroStateSuggestionsPending(
      request_context.focused_url, request_context.is_new_tab_page);
  return request_context;
}

void GlicZeroStateSuggestionsManager::RecordSuggestionsShown(
    const SuggestionsRequestContext& request_context,
    const std::vector<std::string>& suggestions) {
  using Source = GlicInstanceMetrics::ZeroStateSuggestionsSource;
  Source source = Source::kStatic;
  if (!suggestions.empty()) {
    source = request_context.is_recent_pages_candidate ? Source::kRecentPages
                                                       : Source::kPageContext;
  }
  glic_instance_->instance_metrics().OnZeroStateSuggestionsShown(
      request_context.focused_url, request_context.is_new_tab_page, source);
}
}  // namespace glic
