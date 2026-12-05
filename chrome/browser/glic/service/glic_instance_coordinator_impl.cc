// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory_coordinator/memory_coordinator_features.h"
#include "base/memory_coordinator/utils.h"
#include "base/numerics/safe_conversions.h"
#include "base/rand_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/common/future_browser_features.h"
#include "chrome/browser/glic/common/glic_locked_fullscreen.h"
#include "chrome/browser/glic/common/glic_tab_observer.h"
#include "chrome/browser/glic/common/instance_independent_hotkey_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/host/context/glic_active_instance_sharing_manager.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/service/glic_actuation_locality_tracker.h"
#include "chrome/browser/glic/service/glic_instance_helper.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_invoke_preparation.h"
#include "chrome/browser/glic/service/glic_web_host.h"
#include "chrome/browser/glic/service/metrics/glic_instance_coordinator_metrics.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "chrome/browser/glic/widget/browser_conditions.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/common/chrome_features.h"
#include "components/prefs/pref_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/base/base_window.h"

namespace glic {

namespace {
constexpr base::TimeDelta kFloatyMaxRecency = base::Hours(3);

BASE_FEATURE(kGlicMaxRecency, base::FEATURE_ENABLED_BY_DEFAULT);

constexpr base::FeatureParam<base::TimeDelta> kGlicMaxRecencyValue{
    &kGlicMaxRecency, "duration", base::Minutes(30)};

GlicTabRestoreData* GetTabRestoreData(const TabCreationEvent& creation_event) {
  if (!creation_event.new_tab) {
    return nullptr;
  }
  // TODO(b/448420873): Remove this once android guarantees non-null
  // `WebContents`.
  if (!creation_event.new_tab->GetContents()) {
    return nullptr;
  }
  return GlicTabRestoreData::FromWebContents(
      creation_event.new_tab->GetContents());
}

constexpr base::MemoryConsumerTraits kGlicInstanceCoordinatorTraits(
    // Each awake Glic instance can use up to a hundred megabytes.
    base::MemoryConsumerTraits::EstimatedMemoryUsage::kLarge,
    // The released memory isn't accessed directly: it's mostly the renderer's,
    // freed by the OS when the process exits. Only instance metadata is walked
    // to pick which ones to hibernate.
    base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kNone,
    // Hibernating a background Glic instance preserves session state.
    base::MemoryConsumerTraits::InformationRetention::kLossless,
    // Releases memory synchronously.
    base::MemoryConsumerTraits::ExecutionType::kSynchronous,
    // Awakening an instance requires spawning a new WebContents.
    base::MemoryConsumerTraits::RecreateMemoryCost::kExpensive);
}  // namespace

// static
GlicInstanceCoordinator* GlicInstanceCoordinator::Get(Profile* profile) {
  auto* glic_service = GlicKeyedService::Get(profile);
  return glic_service ? &glic_service->instance_coordinator() : nullptr;
}

GlicInstanceCoordinatorImpl::GlicInstanceCoordinatorImpl(
    Profile* profile,
    signin::IdentityManager* identity_manager,
    GlicKeyedService* service,
    GlicEnabling* enabling,
    ContextualCueingService* contextual_cueing_service)
    : coordinator_uid_(
          base::RandGenerator(std::numeric_limits<int64_t>::max())),
      profile_(profile),
      service_(service),
      contextual_cueing_service_(contextual_cueing_service),
      memory_consumer_registration_(
          std::in_place,
          kMemoryConsumerName,
          kGlicInstanceCoordinatorTraits,
          this,
          base::MemoryConsumerRegistration::CheckUnregister::kDisabled),
      current_max_awake_limit_(
          base::FeatureList::IsEnabled(kGlicMaxAwakeInstances)
              ? ComputeTargetMaxAwakeInstancesLimit()
              : 0),
      metrics_(this),
      web_contents_warming_pool_(
          std::make_unique<GlicWebContentsWarmingPool>(profile, enabling)),
      active_instance_sharing_manager_(
          std::make_unique<GlicActiveInstanceSharingManager>(profile,
                                                             enabling)) {
  OnUpdateMemoryLimit();
  if (identity_manager) {
    identity_manager_observation_.Observe(identity_manager);
    had_primary_account_ =
        identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
    // Register before any instance or warmed contents manager is created so
    // sign-out removes instances before they observe ProfileReadyStateChanged.
    profile_ready_state_subscription_ =
        enabling->RegisterProfileReadyStateChanged(base::BindRepeating(
            &GlicInstanceCoordinatorImpl::OnProfileReadyStateChanged,
            base::Unretained(this)));
  }
  tab_observer_ = GlicTabObserver::Create(
      profile_, base::BindRepeating(&GlicInstanceCoordinatorImpl::OnTabEvent,
                                    weak_ptr_factory_.GetWeakPtr()));
  hotkey_manager_ = std::make_unique<InstanceIndependentHotkeyManager>(
      this, profile_, enabling);
  onboarding_tracker_ =
      std::make_unique<GlicOnboardingTracker>(profile_, enabling);
  // Wayfinding is desktop only.
#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(features::kGlicAskGeminiWayfinding)) {
    wayfinding_controller_ = std::make_unique<GlicWayfindingController>(
        profile_->GetPrefs(),
        /*was_opened_before=*/!profile_->GetPrefs()
            ->GetTime(prefs::kGlicLastInvokedTime)
            .is_null());
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  metrics_.StartPeriodicMetricsRecording();
}

GlicInstanceCoordinatorImpl::~GlicInstanceCoordinatorImpl() {
  metrics_.OnShutdown();
  CHECK(active_instance_sharing_manager_);
  active_instance_sharing_manager_->SetActiveSharingManager(nullptr);

  for (auto& [id, instance] : instances_) {
    for (auto& handler : TakeInvokeHandlers(instance.get())) {
      if (handler) {
        std::exchange(handler, nullptr)
            ->CancelForInstanceRemoval(InstanceRemovalReason::kShutdown);
      }
    }
    instance->CloseInstanceAndShutdown();
  }

  // Delete all instances before destruction. Destroying web contents can result
  // in various calls to dependencies.
  active_instance_ = nullptr;
  last_active_instance_ = nullptr;
  last_active_floaty_instance_ = nullptr;
  auto instances = std::exchange(instances_, {});
  instances.clear();
}

GlicWebContentsWarmingPool&
GlicInstanceCoordinatorImpl::GetWebContentsWarmingPoolForTesting() {
  return *web_contents_warming_pool_;
}

void GlicInstanceCoordinatorImpl::OnInstanceActivationChanged(
    GlicInstanceImpl* instance,
    bool is_active) {
  if (is_active && instance->IsDetached()) {
    last_active_floaty_instance_ = instance;
  }
  if (is_active && active_instance_ != instance) {
    active_instance_ = instance;
    last_active_instance_ = active_instance_;
    MaybeStopListeningFloaty(instance);
  } else if (!is_active && active_instance_ == instance) {
    active_instance_ = nullptr;
  } else {
    return;
  }
  if (active_instance_) {
    active_instance_sharing_manager_->SetActiveSharingManager(
        &active_instance_->GetSharingManagerInternal());
  } else {
    active_instance_sharing_manager_->SetActiveSharingManager(nullptr);
  }
  NotifyActiveInstanceChanged();
  ComputeContentAccessIndicator();
}

void GlicInstanceCoordinatorImpl::OnInstanceVisibilityChanged(
    GlicInstanceImpl* instance,
    bool is_showing) {
  if (is_showing) {
    if (instance->IsDetached()) {
      last_active_floaty_instance_ = instance;
    } else if (last_active_floaty_instance_ == instance) {
      last_active_floaty_instance_ = nullptr;
    }
  }
  global_show_hide_callback_list_.Notify();
  if (instance == active_instance_) {
    ComputeContentAccessIndicator();
  }
  metrics_.OnInstanceVisibilityChanged();
}

bool GlicInstanceCoordinatorImpl::IsInvoking(
    const GlicInstanceImpl* instance) const {
  return FindClientInvokeHandler(const_cast<GlicInstanceImpl*>(instance)) !=
         nullptr;
}

void GlicInstanceCoordinatorImpl::CancelInvoke(GlicInstanceImpl* instance,
                                               GlicInvokeError error) {
  for (auto& handler : TakeInvokeHandlers(instance)) {
    if (handler) {
      std::exchange(handler, nullptr)->Cancel(error);
    }
  }
}

void GlicInstanceCoordinatorImpl::CancelInvokesOnPanelClose(
    GlicInstanceImpl* instance,
    GlicInvokeError error) {
  // Take the handlers out first: cancelling one re-enters
  // OnInvokeHandlerComplete(), which would otherwise mutate the map under us.
  const bool client_ready =
      instance->host().client_load_state() == ClientLoadState::kReady;
  std::vector<std::unique_ptr<GlicInvokeHandler>> to_cancel;
  auto [begin, end] = invoke_handlers_.equal_range(instance);
  for (auto it = begin; it != end;) {
    GlicInvokeHandler* handler = it->second.get();
    if (handler && ((!handler->requires_client_invoke() && !client_ready) ||
                    handler->NeedsFreCompletion())) {
      to_cancel.push_back(std::move(invoke_handlers_.extract(it++).mapped()));
    } else {
      ++it;
    }
  }
  for (auto& handler : to_cancel) {
    std::exchange(handler, nullptr)->Cancel(error);
  }
}

std::vector<std::unique_ptr<GlicInvokeHandler>>
GlicInstanceCoordinatorImpl::TakeInvokeHandlers(GlicInstance* instance) {
  auto [begin, end] = invoke_handlers_.equal_range(instance);
  std::vector<std::unique_ptr<GlicInvokeHandler>> handlers;
  for (auto it = begin; it != end; ++it) {
    handlers.push_back(std::move(it->second));
  }
  invoke_handlers_.erase(begin, end);
  return handlers;
}

void GlicInstanceCoordinatorImpl::OnInvoked(mojom::InvocationSource source,
                                            ukm::SourceId source_id) {
  if (wayfinding_controller_) {
    wayfinding_controller_->OnInvoke(source);
  }
  if (onboarding_tracker_) {
    onboarding_tracker_->OnInvoke(source, source_id);
  }
}

void GlicInstanceCoordinatorImpl::OnUserInputSubmitted(
    ukm::SourceId source_id) {
  if (onboarding_tracker_) {
    onboarding_tracker_->OnPrompt(source_id);
  }
}

void GlicInstanceCoordinatorImpl::OnFreOptInShown(ukm::SourceId source_id) {
  if (onboarding_tracker_) {
    onboarding_tracker_->OnFreOptInShown(source_id);
  }
}

void GlicInstanceCoordinatorImpl::OnUserLeftPanel(
    BrowserWindowInterface& window) {
  if (!wayfinding_controller_) {
    return;
  }
  // Glic may be reshown on the newly active tab, e.g. one it was already open
  // in or one opened from a link in the panel, so check after that happens.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&GlicInstanceCoordinatorImpl::MaybeReportUserLeftPanel,
                     weak_ptr_factory_.GetWeakPtr(), window.GetWeakPtr()));
}

void GlicInstanceCoordinatorImpl::MaybeReportUserLeftPanel(
    base::WeakPtr<BrowserWindowInterface> window) {
  // Only posted when the controller exists, which is for the whole lifetime of
  // `this`.
  CHECK(wayfinding_controller_);
  if (!window) {
    return;
  }
  TabListInterface* tab_list = TabListInterface::From(window.get());
  tabs::TabInterface* tab = tab_list ? tab_list->GetActiveTab() : nullptr;
  if (!tab || GlicSidePanelCoordinator::IsShowing(tab)) {
    return;
  }
  // Resolved now, not at construction, so the provider is known.
  wayfinding_controller_->OnUserLeftPanel(GlicMetricReporter(profile_),
                                          *window);
}

void GlicInstanceCoordinatorImpl::OnProfileReadyStateChanged() {
  auto* identity_manager = identity_manager_observation_.GetSource();
  if (!identity_manager) {
    return;
  }
  const bool has_primary_account =
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
  if (std::exchange(had_primary_account_, has_primary_account) &&
      !has_primary_account) {
    // Close all instances before any instance's
    // GlicNoWebviewContentsManager::OnProfileReadyStateChanged() runs. Because
    // this coordinator registers on GlicEnabling before any instance is
    // created, removing instances here covers both sign-out paths:
    // ClearPrimaryAccount() revoking tokens (firing
    // GlicEnabling::OnRefreshTokenRemovedForAccount() before
    // OnPrimaryAccountChanged()) and RemovePrimaryAccountButKeepTokens() (where
    // GlicEnabling precedes this coordinator in IdentityManager's observer
    // list).
    RemoveAllInstances(InstanceRemovalReason::kSignedOut);
  }
}

void GlicInstanceCoordinatorImpl::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  switch (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin)) {
    case signin::PrimaryAccountChangeEvent::Type::kCleared:
      had_primary_account_ = false;
      // Close all instances on sign-out (also covers providers where
      // GlicEnabling does not observe IdentityManager).
      RemoveAllInstances(InstanceRemovalReason::kSignedOut);
      break;
    case signin::PrimaryAccountChangeEvent::Type::kSet:
      had_primary_account_ = true;
      break;
    case signin::PrimaryAccountChangeEvent::Type::kNone:
      break;
  }
}

void GlicInstanceCoordinatorImpl::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observation_.Reset();
}

void GlicInstanceCoordinatorImpl::NotifyActiveInstanceChanged() {
  active_instance_changed_callback_list_.Notify(active_instance_);
}

void GlicInstanceCoordinatorImpl::ComputeContentAccessIndicator() {
  if (active_instance_) {
    service_->SetContextAccessIndicator(
        active_instance_->IsShowing() && active_instance_->IsLiveMode() &&
        active_instance_->host().IsContextAccessIndicatorEnabled());
  } else {
    service_->SetContextAccessIndicator(false);
  }
}

GlicInstanceImpl* GlicInstanceCoordinatorImpl::GetInstanceImplForTab(
    const tabs::TabInterface* tab) const {
  if (!tab) {
    return nullptr;
  }

  auto* helper = GlicInstanceHelper::From(const_cast<tabs::TabInterface*>(tab));
  if (!helper) {
    return nullptr;
  }

  auto instance_id = helper->GetInstanceId();
  if (instance_id.has_value()) {
    if (auto* instance = GetInstanceImplFor(instance_id.value())) {
      return instance;
    }
  }

  return nullptr;
}

GlicInstanceImpl* GlicInstanceCoordinatorImpl::GetInstanceImplForTabGroup(
    tab_groups::TabGroupId group_id) const {
  for (const auto& [id, instance] : instances_) {
    if (instance->GetTabGroup() == group_id) {
      return instance.get();
    }
  }
  return nullptr;
}

std::vector<GlicInstanceImpl*> GlicInstanceCoordinatorImpl::GetInstances() {
  std::vector<GlicInstanceImpl*> instances;
  for (auto& entry : instances_) {
    instances.push_back(entry.second.get());
  }
  return instances;
}

int GlicInstanceCoordinatorImpl::GetVisibleInstanceCount() const {
  int count = 0;
  for (const auto& entry : instances_) {
    if (entry.second && entry.second->IsShowing()) {
      count++;
    }
  }
  return count;
}

std::vector<GlicInstanceCoordinatorMetrics::DataProvider::InstanceWebContents>
GlicInstanceCoordinatorImpl::GetAllUnhibernatedWebContents() {
  std::vector<GlicInstanceCoordinatorMetrics::DataProvider::InstanceWebContents>
      result;
  for (const auto& entry : instances_) {
    if (entry.second && !entry.second->IsHibernated()) {
      auto* manager = entry.second->host().contents_manager();
      result.push_back({manager ? manager->webui_contents() : nullptr,
                        entry.second->host().web_client_contents()});
    }
  }
  if (web_contents_warming_pool_) {
    if (auto warmed_contents =
            web_contents_warming_pool_->GetWarmedWebContents()) {
      result.push_back({warmed_contents->webui_contents.get(),
                        warmed_contents->guest_contents.get()});
    }
  }
  return result;
}

bool GlicInstanceCoordinatorImpl::IsAnyPanelShowing() const {
  for (const auto& entry : instances_) {
    if (entry.second && entry.second->IsShowing()) {
      return true;
    }
  }
  return false;
}

bool GlicInstanceCoordinatorImpl::IsConversationPresent(
    const std::string& conversation_id) const {
  return !!GetInstanceImplForConversationId(conversation_id);
}

bool GlicInstanceCoordinatorImpl::HasActiveActuationTab(
    const std::string& conversation_id) const {
  return FindActiveGeminiActuationTab(profile_, conversation_id) != nullptr;
}

bool GlicInstanceCoordinatorImpl::IsConversationPanelShowingForTab(
    const std::string& conversation_id,
    const tabs::TabInterface* tab) const {
  if (const GlicInstanceImpl* instance =
          GetInstanceImplForConversationId(conversation_id)) {
    return instance->IsActiveEmbedder(FloatingEmbedderKey{}) ||
           (tab && instance->IsShowingInSidePanel(*tab));
  }
  return false;
}

GlicInstanceCoordinator::ActivateTabResult
GlicInstanceCoordinatorImpl::ActivateTabWithConversation(
    const std::string& conversation_id) {
  if (IsAnyBrowserLockedFullscreen()) {
    return GlicInstanceCoordinator::ActivateTabResult::kLockedFullscreen;
  }

  if (conversation_id.empty()) {
    return GlicInstanceCoordinator::ActivateTabResult::kConversationNotFound;
  }

  auto activate_tab_in_window = [](tabs::TabInterface* tab) {
    BrowserWindowInterface* target_browser = tab->GetBrowserWindowInterface();
    if (!target_browser) {
      return GlicInstanceCoordinator::ActivateTabResult::kTabNotInWindow;
    }
    auto* tab_list = TabListInterface::From(target_browser);
    if (!tab_list || !target_browser->GetWindow()) {
      return GlicInstanceCoordinator::ActivateTabResult::kTabNotInWindow;
    }
    tab_list->ActivateTab(tab->GetHandle());
    target_browser->GetWindow()->Activate();
    return GlicInstanceCoordinator::ActivateTabResult::kSuccess;
  };

  // Resolve the live target tab of an active Gemini `ActorTask` directly first
  // so tab activation succeeds even when Glic is closed and no
  // `GlicInstanceImpl` exists for `conversation_id`.
  if (tabs::TabInterface* actor_tab =
          FindActiveGeminiActuationTab(profile_, conversation_id)) {
    metrics_.RecordActivateTabCandidateTabCount(1);
    return activate_tab_in_window(actor_tab);
  }

  GlicInstanceImpl* instance =
      GetInstanceImplForConversationId(conversation_id);
  if (!instance) {
    return GlicInstanceCoordinator::ActivateTabResult::kConversationNotFound;
  }

  std::vector<raw_ptr<tabs::TabInterface>> target_tabs;

  // Try to get tabs from the actor task manager first.
  GlicActorTaskManager* task_manager = instance->GetActorTaskManager();
  if (task_manager) {
    target_tabs = task_manager->GetLastActedTabs();
  }

  // If no tabs from actor, fallback to bound tabs.
  if (target_tabs.empty()) {
    target_tabs = instance->GetBoundTabs();
  }

  metrics_.RecordActivateTabCandidateTabCount(target_tabs.size());
  if (target_tabs.empty()) {
    return GlicInstanceCoordinator::ActivateTabResult::kNoBoundTabs;
  }

  tabs::TabInterface* target_tab = GetMostRecentlyActiveTab(target_tabs);
  return activate_tab_in_window(target_tab);
}

GlicInstance* GlicInstanceCoordinatorImpl::GetInstanceForConversationId(
    const std::string& conversation_id) const {
  return GetInstanceImplForConversationId(conversation_id);
}

GlicInstance* GlicInstanceCoordinatorImpl::GetInstanceForTaskId(
    int task_id) const {
  for (const auto& [id, instance] : instances_) {
    if (instance->task_id() == task_id) {
      return instance.get();
    }
  }
  return nullptr;
}

GlicInstance* GlicInstanceCoordinatorImpl::GetInstanceForTab(
    const tabs::TabInterface* tab) const {
  return GetInstanceImplForTab(tab);
}

GlicInstance* GlicInstanceCoordinatorImpl::ShowInstanceForTabGroup(
    tab_groups::TabGroupId group_id) {
  // TODO(b/585281380): Route tab group invocations through Invoke() and remove
  // ShowInstanceForTabGroup() from GlicInstanceCoordinator.
  if (IsAnyBrowserLockedFullscreen()) {
    return nullptr;
  }

  GlicInstanceImpl* existing_instance = GetInstanceImplForTabGroup(group_id);

  if (existing_instance) {
    existing_instance->ShowForTabGroup(group_id, /*options=*/std::nullopt);
    return existing_instance;
  }

  GlicInstanceImpl* instance = CreateGlicInstance();
  instance->ShowForTabGroup(group_id, /*options=*/std::nullopt);
  return instance;
}

GlicInstance* GlicInstanceCoordinatorImpl::GetInstanceWithGlicWebContents(
    content::WebContents* glic_web_contents) const {
  if (!glic_web_contents) {
    return nullptr;
  }
  for (const auto& [id, instance] : instances_) {
    if (instance->host().IsWebContentPresentAndMatches(
            glic_web_contents->GetPrimaryMainFrame())) {
      return instance.get();
    }
  }
  return nullptr;
}

bool GlicInstanceCoordinatorImpl::MaybeInvoke(BrowserWindowInterface* bwi,
                                              mojom::InvocationSource source) {
  if (!bwi && GlicEnabling::IsLiveAndFloatyEnabledForProfile(profile_)) {
    return false;
  }
  BrowserWindowInterface* target_bwi =
      bwi ? bwi : GetActiveGlicEligibleBrowser(profile_);
  if (!target_bwi) {
    return false;
  }

  bool panel_closed = !IsPanelShowingForBrowser(*target_bwi);

  if (panel_closed && ShouldUseTrustFirstInlineFre(profile_)) {
    GlicInvokeOptions options(source);
    if (auto* active_tab = TabListInterface::From(target_bwi)->GetActiveTab()) {
      options.target = Target(*active_tab);
    }
    options.fre_override = mojom::FreOverride::kTrustFirstInline;
    Invoke(std::move(options));
    return true;
  }

  return false;
}

void GlicInstanceCoordinatorImpl::Show(BrowserWindowInterface* browser,
                                       mojom::InvocationSource source) {
  if (!GlicEnabling::ShouldShowGlicButton(profile_)) {
    return;
  }

  if (IsAnyBrowserLockedFullscreen()) {
    return;
  }

  // TODO(b/542727532): Follow up on whether MaybeInvoke is still needed and
  // remove if possible.
  if (MaybeInvoke(browser, source)) {
    return;
  }

  service()->enabling().MaybeRecordRecoveryOnInteraction();

  if (!browser) {
    if (!GlicEnabling::IsLiveAndFloatyEnabledForProfile(profile_)) {
#if !BUILDFLAG(IS_ANDROID)
      browser = chrome::OpenEmptyWindow(profile_);
#endif
      if (!browser) {
        LOG(ERROR)
            << "Could not find or create a browser window for Glic side panel.";
        return;
      }
    } else {
      EmbedderKey key = FloatingEmbedderKey();
      if (GlicInstanceImpl* instance = GetInstanceWithFloaty()) {
        instance->UpdateDaisyChainingSuppressionState(source);
        instance->instance_metrics().OnToggle(source, key, /*is_showing=*/true);
        return;
      }

      InvokeAndLogToggle(source, glic::Floating(), key,
                         std::make_unique<glic::GlicWindowInvocationTracker>());
      return;
    }
  }

  auto* tab = TabListInterface::From(browser)->GetActiveTab();
  if (!tab) {
    LOG(ERROR) << "Active tab is null";
    return;
  }
  if (!GlicInstanceHelper::From(tab)) {
    LOG(ERROR) << "Tab doesn't have an instance helper in its UnownedUserData";
    return;
  }

  EmbedderKey key = SidePanelEmbedderKey(tab);
  if (GlicInstanceImpl* instance = GetInstanceImplForTab(tab);
      instance && instance->IsActiveEmbedder(key)) {
    instance->UpdateDaisyChainingSuppressionState(source);
    instance->instance_metrics().OnToggle(source, key, /*is_showing=*/true);
    return;
  }

  InvokeAndLogToggle(source, tab->GetHandle(), key,
                     std::make_unique<glic::GlicWindowInvocationTracker>());
}

std::optional<GlicInstanceCoordinatorImpl::ToggleCloseTarget>
GlicInstanceCoordinatorImpl::FindCloseTargetForToggle(
    BrowserWindowInterface* browser) const {
  if (!browser) {
    if (!GlicEnabling::IsLiveAndFloatyEnabledForProfile(profile_)) {
      return std::nullopt;
    }
    GlicInstanceImpl* instance = GetInstanceWithFloaty();
    if (!instance) {
      return std::nullopt;
    }
    return ToggleCloseTarget{instance, FloatingEmbedderKey()};
  }

  if (!IsPanelShowingForBrowser(*browser)) {
    return std::nullopt;
  }
  auto* tab = TabListInterface::From(browser)->GetActiveTab();
  if (!tab) {
    return std::nullopt;
  }
  GlicInstanceImpl* instance = GetInstanceImplForTab(tab);
  if (!instance) {
    return std::nullopt;
  }
  EmbedderKey key = SidePanelEmbedderKey(tab);
  if (!instance->IsActiveEmbedder(key)) {
    return std::nullopt;
  }
  return ToggleCloseTarget{instance, std::move(key)};
}

bool GlicInstanceCoordinatorImpl::MaybeCloseForToggle(
    BrowserWindowInterface* browser,
    mojom::InvocationSource source) {
  std::optional<ToggleCloseTarget> target = FindCloseTargetForToggle(browser);
  if (!target) {
    return false;
  }
  target->instance->instance_metrics().OnToggle(source, target->key,
                                                /*is_showing=*/true);
  target->instance->Close(target->key);
  return true;
}

bool GlicInstanceCoordinatorImpl::WouldToggleClose(
    BrowserWindowInterface* browser) const {
  return FindCloseTargetForToggle(browser).has_value();
}

void GlicInstanceCoordinatorImpl::Toggle(BrowserWindowInterface* browser,
                                         bool prevent_close,
                                         mojom::InvocationSource source) {
  if (!GlicEnabling::ShouldShowGlicButton(profile_)) {
    return;
  }

  if (MaybeInvoke(browser, source)) {
    return;
  }

  service()->enabling().MaybeRecordRecoveryOnInteraction();

  if (!prevent_close && MaybeCloseForToggle(browser, source)) {
    return;
  }

  Show(browser, source);
}

bool GlicInstanceCoordinatorImpl::MaybeStartWarming(
    GlicWarmingTrigger trigger) {
  return web_contents_warming_pool_->MaybeStartWarming(trigger);
}

void GlicInstanceCoordinatorImpl::Shutdown() {
  profile_ready_state_subscription_ = {};
  identity_manager_observation_.Reset();
  memory_consumer_registration_.reset();
  metrics_.OnShutdown();

  // Take ownership of the handlers to avoid iterator invalidation when
  // Cancel() removes them from invoke_handlers_.
  std::multimap<GlicInstance*, std::unique_ptr<GlicInvokeHandler>> handlers(
      std::move(invoke_handlers_));
  invoke_handlers_.clear();

  for (auto& [instance, handler] : handlers) {
    if (handler) {
      std::exchange(handler, nullptr)
          ->CancelForInstanceRemoval(InstanceRemovalReason::kShutdown);
    }
  }
  handlers.clear();

  for (auto& [instance_id, instance] : instances_) {
    instance->Shutdown();
  }
  web_contents_warming_pool_->Shutdown();
  hotkey_manager_.reset();
}

void GlicInstanceCoordinatorImpl::CloseAllForLockedFullscreen() {
  std::vector<base::WeakPtr<GlicInstanceImpl>> instances;
  instances.reserve(instances_.size());
  for (auto& [id, instance] : instances_) {
    instances.push_back(instance->GetWeakPtr());
  }
  for (const auto& instance : instances) {
    if (!instance) {
      continue;
    }
    CancelInvoke(instance.get(), GlicInvokeError::kCancelled);
    instance->CancelTask();
    instance->CloseAllEmbedders({.suppress_animations = true});
    instance->Hibernate();
  }
}

void GlicInstanceCoordinatorImpl::RemoveAllInstances(
    InstanceRemovalReason reason) {
  while (!instances_.empty()) {
    RemoveInstance(instances_.begin()->first, reason);
  }
}

GlicInvocationHandle GlicInstanceCoordinatorImpl::Invoke(
    GlicInvokeOptions options) {
  return InvokeInternal(std::nullopt, std::move(options),
                        GlicInvokeWithAutoSubmitOptions(),
                        GlicInvokeEntryPath::kInvoke);
}

GlicInvocationHandle GlicInstanceCoordinatorImpl::InvokeWithAutoSubmit(
    InvokeWithAutoSubmitPasskey auto_submit_passkey,
    GlicInvokeOptions options) {
  return InvokeInternal(auto_submit_passkey, std::move(options),
                        GlicInvokeWithAutoSubmitOptions(),
                        GlicInvokeEntryPath::kInvokeWithAutoSubmit);
}

GlicInvocationHandle GlicInstanceCoordinatorImpl::InvokeWithAutoSubmit(
    InvokeWithAutoSubmitPasskey auto_submit_passkey,
    GlicInvokeOptions options,
    GlicInvokeWithAutoSubmitOptions auto_submit_options) {
  return InvokeInternal(auto_submit_passkey, std::move(options),
                        std::move(auto_submit_options),
                        GlicInvokeEntryPath::kInvokeWithAutoSubmit);
}

GlicInvocationHandle GlicInstanceCoordinatorImpl::InvokeInternal(
    std::optional<InvokeWithAutoSubmitPasskey> auto_submit_passkey,
    GlicInvokeOptions options,
    GlicInvokeWithAutoSubmitOptions auto_submit_options,
    GlicInvokeEntryPath entry_path,
    std::unique_ptr<GlicCuiTracker> cui_tracker) {
  auto metrics =
      std::make_unique<GlicInvokeMetrics>(options.GetInvocationSource());
  metrics->SetEntryPath(entry_path);
  metrics->SetCuiTracker(std::move(cui_tracker));
  metrics->SetFeatureMode(
      options.feature_mode.value_or(mojom::FeatureMode::kUnspecified));

  auto notify_error = [&](GlicInvokeError error) {
    if (options.on_error) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(options.on_error), error));
    }
    if (options.on_error_with_diagnostics_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(std::move(options.on_error_with_diagnostics_), error,
                         std::string()));
    }
  };

  if (!GlicEnabling::IsEnabledForProfile(profile_)) {
    // A window entry point is still shown to a user whose profile is not (or
    // is no longer) eligible, so a toggle from it opens the panel and lets the
    // WebUI render the ProfileReadyState error screen. The WebUI reports that
    // as a client load failure, so the invocation ends in
    // WaitForClientReadyTask with kClientLoadError and a ClientLoadError reason
    // saying why. Other entry points fail fast without showing UI.
    const bool show_error_panel = entry_path == GlicInvokeEntryPath::kToggle &&
                                  GlicEnabling::ShouldShowGlicButton(profile_);
    if (!show_error_panel) {
      metrics->RecordError(GlicInvokeError::kProfileNotEnabled);
      notify_error(GlicInvokeError::kProfileNotEnabled);
      return nullptr;
    }
  }

  if (IsAnyBrowserLockedFullscreen()) {
    metrics->RecordError(GlicInvokeError::kLockedFullscreen);
    notify_error(GlicInvokeError::kLockedFullscreen);
    return nullptr;
  }

  // Validate against the requested surface, before it gets resolved and
  // rewritten below: a behavior that could never take effect is a caller
  // configuration error, whether or not an instance happens to be live.
  // TODO(b/559214349): Expose a way for callers to ask up front whether an
  // invocation would be rejected here or by the `kFail` check below, so that
  // UI entry points can be disabled or hidden instead of failing on click.
  if (std::optional<GlicInvokeError> validation_error =
          ValidateInvokeOptions(options)) {
    metrics->RecordError(*validation_error);
    notify_error(*validation_error);
    return nullptr;
  }

  GlicInvokeHandler::ResolvedTarget resolved_target;
  tabs::TabInterface* tab = nullptr;

  auto resolve_surface = [&]() -> bool {
    resolved_target =
        GlicInvokeHandler::ResolveTargetSurface(profile_, options.target);
    metrics->SetEmbedderType(
        GlicInvokeHandler::GetEmbedderType(resolved_target));
    if (const auto* tab_surface =
            std::get_if<GlicInvokeHandler::TabSurface>(&resolved_target)) {
      tab = tab_surface->tab;
      if (!tab || !GlicInstanceHelper::From(tab)) {
        GlicInvokeError error = GlicInvokeError::kTabClosed;
        if (const auto* tab_handle =
                std::get_if<tabs::TabHandle>(&options.target.surface)) {
          if (tab_handle->Get()) {
            error = GlicInvokeError::kInvalidTab;
          }
        }
        metrics->RecordError(error);
        notify_error(error);
        // TODO(crbug.com/483387751): Show default toast here once implemented.
        return false;
      }
      options.target.surface = tab->GetHandle();
    }
    return true;
  };

  // We generally want to resolve the target surface before the conversation.
  // The primary reason is that resolving the `DefaultConversation` might depend
  // on which surface the conversation is being invoked from (e.g. which tab it
  // is attached to, or whether it's floating).
  //
  // However, the `LastActiveOrNew` surface is a special case. It cannot be
  // resolved until we know the target `GlicInstance` and its last active
  // surface. Because of this Catch-22, we skip initial surface resolution for
  // `LastActiveOrNew` and defer it until after the instance is found. (Note
  // that a `LastActiveOrNew` surface will never result in finding a surface-
  // dependent `DefaultConversation` because the conversation must already have
  // an explicit instance to query its last active surface).
  if (!std::holds_alternative<LastActiveOrNew>(options.target.surface)) {
    if (!resolve_surface()) {
      return nullptr;
    }
  }

  GlicInstanceImpl* instance = nullptr;

  instance = std::visit(
      absl::Overload{
          [&](const ConversationId& conv_id) {
            if (conv_id.conversation_id.empty()) {
              metrics->RecordError(GlicInvokeError::kInvalidConversationId);
              notify_error(GlicInvokeError::kInvalidConversationId);
              // TODO(crbug.com/483387751): Show default toast here
              // once implemented.
              return static_cast<GlicInstanceImpl*>(nullptr);
            }
            return GetOrCreateInstanceImplForConversationId(
                conv_id.conversation_id, conv_id.turn_id);
          },
          [&](NewConversation) { return CreateGlicInstance(); },
          [&](const InstanceId& id) {
            GlicInstanceImpl* target_instance = GetInstanceImplFor(id);
            if (!target_instance) {
              metrics->RecordError(GlicInvokeError::kInstanceNotFound);
              notify_error(GlicInvokeError::kInstanceNotFound);
            }
            return target_instance;
          },
          [&](DefaultConversation) {
            if (std::holds_alternative<Floating>(resolved_target)) {
              return GetOrCreateInstanceImplForFloaty();
            }
            return GetOrCreateGlicInstanceImplForTab(tab);
          }},
      options.target.conversation);

  if (!instance) {
    return nullptr;
  }

  // `options.target.live_mode_behavior` decides what happens when this
  // invocation lands on an instance that is already in live (audio) mode,
  // superseding `options.preserve_active_surface`. A newly created instance is
  // never in live mode, so this only affects invocations that joined an
  // existing conversation. The interaction mode is sticky once reported by the
  // client, so a hidden instance doesn't count as being in live mode.
  const base::expected<bool, GlicInvokeError> keep_in_floaty =
      ResolveFloatyPreservation(
          /*is_showing_live_mode=*/instance->IsShowing() &&
              instance->IsLiveMode(),
          /*is_floating=*/instance->IsActiveEmbedder(FloatingEmbedderKey{}),
          options);
  if (!keep_in_floaty.has_value()) {
    metrics->RecordError(keep_in_floaty.error());
    notify_error(keep_in_floaty.error());
    return nullptr;
  }

  const GlicInvokeHandler::ResolvedTarget initial_resolved_target =
      resolved_target;

  // Leave the conversation in the floaty instead of pulling it into the
  // targeted tab's side panel.
  if (*keep_in_floaty && tab &&
      GlicEnabling::IsLiveAndFloatyEnabledForProfile(profile_)) {
    // A `DefaultConversation` only resolves to a floating instance when the tab
    // is already bound to it. An explicitly targeted one may still need to
    // adopt the tab.
    if (GetInstanceImplForTab(tab) != instance) {
      // Bind first: rewriting the surface below discards the tab.
      // TODO(b/562983414): Infer a more specific pin trigger from the
      // invocation source.
      instance->BindTabWithoutShowing(tab, GlicPinTrigger::kInstanceCreation,
                                      options.pin_on_bind);
    }
    options.target.surface = Floating();
    if (!resolve_surface()) {
      return nullptr;
    }
  }

  // Now that the instance is fully resolved, we can safely resolve the
  // `LastActiveOrNew` surface and mutate `options.target.surface` to point to
  // the appropriate final target, before running the surface resolver.
  const bool had_last_active_or_new =
      std::holds_alternative<LastActiveOrNew>(options.target.surface);
  if (auto* last_active_or_new =
          std::get_if<LastActiveOrNew>(&options.target.surface)) {
    std::optional<Target::Surface> last_active =
        instance->GetLastActiveSurface();
    if (last_active) {
      options.target.surface = *last_active;
    } else {
      options.target.surface = NewTab{last_active_or_new->window,
                                      last_active_or_new->open_in_foreground};
    }

    if (!resolve_surface()) {
      return nullptr;
    }
  }

  const GlicInvokeHandler::ResolvedTarget& target_for_pinning =
      had_last_active_or_new ? resolved_target : initial_resolved_target;
  MaybePopulateSelectedTabsToPin(
      profile_, instance->GetSharingManagerInternal(), target_for_pinning,
      auto_submit_passkey.has_value(), options);

  // Only invocations that send an invoke message to the web client conflict
  // with each other. Invocations that merely show the UI can safely run
  // simultaneously with any other invocation on the same instance. The toggle
  // path never sends one, so it skips the check altogether.
  if (entry_path != GlicInvokeEntryPath::kToggle &&
      GlicInvokeHandler::RequiresClientInvoke(
          options, auto_submit_passkey.has_value())) {
    if (GlicInvokeHandler* in_progress = FindClientInvokeHandler(instance)) {
      if (options.supersede_if_in_progress) {
        // If requested by `options.supersede_if_in_progress` (e.g. for a
        // continuation prompt from the server during actuation), cancel the
        // previous handler so this invocation can proceed without being
        // rejected with kInvokeInProgress.
        std::unique_ptr<GlicInvokeHandler> old_handler =
            RemoveInvokeHandler(instance, in_progress);
        old_handler->Cancel(GlicInvokeError::kSuperseded);
      } else {
        metrics->RecordInvokeInProgressError(in_progress->invocation_id());
        notify_error(GlicInvokeError::kInvokeInProgress);
        // TODO(crbug.com/483387751): Show default toast here once implemented.
        return nullptr;
      }
    }
  }

  // Route eligible profiles to Android native FRE. Keep after the rejections
  // above: this logs, and can activate the Finch study.
  const NativeFreSelectionOutcome fre_selection =
      GetNativeFreSelectionOutcome(options, profile_);
  metrics_.RecordNativeFreSelectionOutcome(fre_selection);
  if (fre_selection == NativeFreSelectionOutcome::kNative) {
    options.fre_override = mojom::FreOverride::kNativeFre;
  }

  auto handler = std::make_unique<GlicInvokeHandler>(
      *instance, resolved_target, std::move(options),
      std::move(auto_submit_options), auto_submit_passkey, std::move(metrics),
      base::BindOnce(&GlicInstanceCoordinatorImpl::OnInvokeHandlerComplete,
                     base::Unretained(this)));
  GlicInvokeHandler* handler_ptr = handler.get();
  base::WeakPtr<GlicInstance> weak_instance = instance->GetWeakPtr();
  base::RepeatingClosure cancel_closure =
      base::BindRepeating(&GlicInvokeHandler::Cancel, handler_ptr->GetWeakPtr(),
                          GlicInvokeError::kCancelled);
  invoke_handlers_.emplace(instance, std::move(handler));
  handler_ptr->Invoke();

  return GlicInvocationHandle(std::move(weak_instance),
                              std::move(cancel_closure));
}

GlicInvokeHandler* GlicInstanceCoordinatorImpl::FindClientInvokeHandler(
    GlicInstance* instance) const {
  auto [begin, end] = invoke_handlers_.equal_range(instance);
  for (auto it = begin; it != end; ++it) {
    if (it->second && it->second->requires_client_invoke()) {
      return it->second.get();
    }
  }
  return nullptr;
}

std::unique_ptr<GlicInvokeHandler>
GlicInstanceCoordinatorImpl::RemoveInvokeHandler(GlicInstance* instance,
                                                 GlicInvokeHandler* handler) {
  auto [begin, end] = invoke_handlers_.equal_range(instance);
  auto it = std::ranges::find(begin, end, handler, [](const auto& entry) {
    return entry.second.get();
  });
  if (it == end) {
    return nullptr;
  }
  return std::move(invoke_handlers_.extract(it).mapped());
}

void GlicInstanceCoordinatorImpl::OnInvokeHandlerComplete(
    GlicInstance* instance,
    GlicInvokeHandler* handler) {
  // This destroys `handler`, which is what the completion callback contract
  // requires.
  RemoveInvokeHandler(instance, handler);
  invoke_finished_callback_list_.Notify();
}

void GlicInstanceCoordinatorImpl::CloseAndShutdownInstanceWithFrame(
    content::RenderFrameHost* render_frame_host) {
  for (auto& [id, instance] : instances_) {
    if (instance &&
        instance->host().IsWebContentPresentAndMatches(render_frame_host)) {
      // Shutdown() destroys the WebContents that owns `render_frame_host`, so
      // it must not be used after this point.
      instance->Shutdown();
      return;
    }
  }
}

void GlicInstanceCoordinatorImpl::ArchiveInstanceWithFrame(
    content::RenderFrameHost* render_frame_host) {
  for (auto& [id, instance] : instances_) {
    if (instance->host().IsWebContentPresentAndMatches(render_frame_host)) {
      RemoveInstance(id, InstanceRemovalReason::kArchived);
      return;
    }
  }
}

void GlicInstanceCoordinatorImpl::CloseFloatingPanel() {
  if (auto* floaty_instance = GetInstanceWithFloaty()) {
    floaty_instance->Close(FloatingEmbedderKey{});
  }
}

bool GlicInstanceCoordinatorImpl::IsPanelShowingForBrowser(
    const BrowserWindowInterface& bwi) const {
  auto* tab_list =
      TabListInterface::From(const_cast<BrowserWindowInterface*>(&bwi));
  if (!tab_list) {
    return false;
  }
  if (const auto* instance = GetInstanceForTab(tab_list->GetActiveTab())) {
    return instance->IsShowing();
  }
  return false;
}

base::CallbackListSubscription
GlicInstanceCoordinatorImpl::AddGlobalShowHideCallback(
    base::RepeatingClosure callback) {
  return global_show_hide_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription
GlicInstanceCoordinatorImpl::AddInvokeFinishedCallback(
    base::RepeatingClosure callback) {
  return invoke_finished_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription
GlicInstanceCoordinatorImpl::AddInstanceCreatedCallback(
    InstanceCreatedCallback callback) {
  return instance_created_callback_list_.Add(std::move(callback));
}

void GlicInstanceCoordinatorImpl::Reload(
    content::RenderFrameHost* render_frame_host) {
  for (auto& [id, instance] : instances_) {
    if (instance->host().IsWebContentPresentAndMatches(render_frame_host)) {
      instance->host().Reload();
      return;
    }
  }
}

base::WeakPtr<GlicInstanceCoordinatorImpl>
GlicInstanceCoordinatorImpl::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

base::CallbackListSubscription GlicInstanceCoordinatorImpl::
    AddActiveInstanceChangedCallbackAndNotifyImmediately(
        ActiveInstanceChangedCallback callback) {
  // Fire immediately to give subscribers an initial value.
  callback.Run(active_instance_);
  auto subscription =
      active_instance_changed_callback_list_.Add(std::move(callback));
  return subscription;
}

GlicInstance* GlicInstanceCoordinatorImpl::GetActiveInstance() {
  return active_instance_;
}

GlicSharingManagerInternal&
GlicInstanceCoordinatorImpl::active_instance_sharing_manager() {
  CHECK(active_instance_sharing_manager_);
  return *active_instance_sharing_manager_;
}

GlicInstanceImpl* GlicInstanceCoordinatorImpl::GetInstanceImplForConversationId(
    const std::string& conversation_id) const {
  for (const auto& [id, instance] : instances_) {
    if (instance->conversation_id() == conversation_id) {
      return instance.get();
    }
  }
  return nullptr;
}

GlicInstanceImpl*
GlicInstanceCoordinatorImpl::GetOrCreateInstanceImplForConversationId(
    const std::string& conversation_id,
    const std::optional<std::string>& turn_id) {
  GlicInstanceImpl* instance =
      GetInstanceImplForConversationId(conversation_id);
  if (!instance) {
    instance = CreateGlicInstance();
    auto info = mojom::ConversationInfo::New();
    info->conversation_id = conversation_id;
    if (turn_id.has_value()) {
      info->turn_id = turn_id.value();
    }
    instance->RegisterConversation(std::move(info), base::DoNothing());
  } else if (turn_id.has_value()) {
    // Instance exists, update turn_id if provided.
    auto info = instance->GetConversationInfo();
    if (info && info->turn_id != turn_id.value()) {
      info->turn_id = turn_id.value();
      instance->RegisterConversation(std::move(info), base::DoNothing());
    }
  }
  return instance;
}

GlicInstanceImpl*
GlicInstanceCoordinatorImpl::GetOrCreateGlicInstanceImplForTab(
    tabs::TabInterface* tab) {
  if (GlicInstanceImpl* instance = GetInstanceImplForTab(tab)) {
    return instance;
  }

  // If the user explicitly opens Side Panel on a Gemini Web tab, reuse the
  // tab's existing web-host instance rather than creating a duplicate. Keep
  // this lookup out of `GetInstanceImplForTab()` since its callers (e.g.,
  // `IsPanelShowingForBrowser()`, daisy-chaining, selection/cueing helpers)
  // assume a non-null result means the tab has a bound Glic embedder.
  if (tab) {
    const tabs::TabHandle tab_handle = tab->GetHandle();
    for (const auto& [id, instance] : instances_) {
      if (std::ranges::contains(instance->GetWebTabHandles(), tab_handle)) {
        return instance.get();
      }
    }
  }

  if (last_active_instance_) {
    // Resolved per call: this coordinator is built during GlicKeyedService
    // construction, when GetGlicProviderSpec() still returns the Consumer
    // fallback (b/574535435).
    GlicMetricReporter metric_reporter(profile_);
    metric_reporter.RecordCustomTimes(
        "Instance.TimeSinceLastInstanceActiveOnOpen",
        last_active_instance_->GetTimeSinceLastActive(), base::Seconds(1),
        base::Hours(24), 50);
  }

  // Create a new conversation and instance.
  return CreateGlicInstance();
}

namespace {

bool MaybeUpdateConversationInfo(GlicInstanceImpl* instance,
                                 const std::string& conversation_id,
                                 const std::optional<std::string>& title,
                                 const std::optional<std::string>& turn_id) {
  mojom::ConversationInfoPtr current_info = instance->GetConversationInfo();
  mojom::ConversationInfoPtr updated_info = current_info.Clone();
  updated_info->conversation_id = conversation_id;

  if (title.has_value() && !title->empty()) {
    updated_info->conversation_title = *title;
  }

  if (turn_id.has_value()) {
    updated_info->turn_id = *turn_id;
  }

  if (updated_info == current_info) {
    return true;
  }

  bool succeeded = false;
  instance->RegisterConversation(
      std::move(updated_info),
      base::BindOnce(
          [](bool* out,
             std::optional<mojom::RegisterConversationErrorReason> err) {
            *out = !err.has_value();
          },
          &succeeded));
  return succeeded;
}

}  // namespace

void GlicInstanceCoordinatorImpl::RegisterWebHost(
    GlicWebHost& web_host,
    const std::optional<std::string>& conversation_id,
    const std::optional<InstanceId>& preferred_instance_id) {
  if (!web_host.CanAttach()) {
    return;
  }
  GlicInstanceImpl* instance = nullptr;
  bool created_instance = false;
  if (conversation_id.has_value() && !conversation_id->empty()) {
    instance = GetInstanceImplForConversationId(*conversation_id);
    if (!instance) {
      instance = GetOrCreateInstanceImplForConversationId(*conversation_id,
                                                          std::nullopt);
      created_instance = true;
    }
  } else {
    if (preferred_instance_id.has_value()) {
      GlicInstanceImpl* candidate = GetInstanceImplFor(*preferred_instance_id);
      if (candidate && candidate->IsBlankAndUncommitted()) {
        instance = candidate;
      }
    }
    if (!instance) {
      instance = CreateGlicInstance();
      created_instance = true;
    }
  }
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();
  web_host.SetInstance(instance);
  if (created_instance && weak_instance && !web_host.IsAttached() &&
      !weak_instance->HasEmbedders() && !weak_instance->HasAttachedWebTabs() &&
      weak_instance->GetSharingManagerInternal().GetNumPinnedTabs() == 0) {
    RemoveInstance(weak_instance->id(),
                   InstanceRemovalReason::kBlankInstanceClosed);
  }
}

void GlicInstanceCoordinatorImpl::ReleaseCachedBlankWebInstance(
    const InstanceId& instance_id) {
  if (GlicInstanceImpl* instance = GetInstanceImplFor(instance_id)) {
    instance->CleanupDetachedBlankWebInstance();
  }
}

bool GlicInstanceCoordinatorImpl::SwitchWebTabConversation(
    GlicInstanceImpl& source_instance,
    GlicWebHost& web_host,
    std::optional<std::string> conversation_id,
    std::optional<std::string> title,
    std::optional<std::string> turn_id) {
  if (!web_host.CanAttach()) {
    return false;
  }
  base::WeakPtr<GlicInstanceImpl> weak_source = source_instance.GetWeakPtr();
  const bool has_target_id =
      conversation_id.has_value() && !conversation_id->empty();

  GlicInstanceImpl* target_instance = nullptr;
  bool created_target = false;
  if (!has_target_id) {
    target_instance = CreateGlicInstance();
    created_target = true;
  } else {
    target_instance = GetInstanceImplForConversationId(*conversation_id);
    if (!target_instance) {
      if (source_instance.IsBlankAndUncommitted() &&
          source_instance.IsHibernated() &&
          source_instance.GetSharingManagerInternal().GetNumPinnedTabs() == 0 &&
          source_instance.web_tabs_count() == 1 &&
          !source_instance.HasEmbedders()) {
        target_instance = &source_instance;
      } else {
        target_instance = CreateGlicInstance();
        created_target = true;
      }
    }
  }
  CHECK(target_instance);
  base::WeakPtr<GlicInstanceImpl> weak_target = target_instance->GetWeakPtr();

  if (has_target_id) {
    MaybeUpdateConversationInfo(target_instance, *conversation_id, title,
                                turn_id);
  }

  if (weak_target && weak_target.get() != weak_source.get()) {
    web_host.SetInstance(weak_target.get());
    if (weak_target && !web_host.IsAttached()) {
      if (created_target && !weak_target->HasEmbedders() &&
          !weak_target->HasAttachedWebTabs() &&
          weak_target->GetSharingManagerInternal().GetNumPinnedTabs() == 0) {
        RemoveInstance(weak_target->id(),
                       InstanceRemovalReason::kBlankInstanceClosed);
      }
      return false;
    }
  }
  return static_cast<bool>(weak_target);
}

bool GlicInstanceCoordinatorImpl::RegisterWebTabConversation(
    GlicInstanceImpl& source_instance,
    GlicWebHost& web_host,
    std::string conversation_id,
    std::optional<std::string> title,
    std::optional<std::string> turn_id) {
  if (conversation_id.empty() || !web_host.CanAttach()) {
    return false;
  }

  GlicInstanceImpl* existing_instance =
      GetInstanceImplForConversationId(conversation_id);
  if (existing_instance && existing_instance != &source_instance) {
    if (source_instance.conversation_id().has_value()) {
      return false;
    }

    base::WeakPtr<GlicInstanceImpl> weak_existing =
        existing_instance->GetWeakPtr();
    web_host.SetInstance(weak_existing.get());
    if (!weak_existing || !web_host.IsAttached()) {
      return false;
    }

    MaybeUpdateConversationInfo(weak_existing.get(), conversation_id, title,
                                turn_id);
    return static_cast<bool>(weak_existing);
  }

  // TODO(b/592692919): If Side Panel can still open on a zero-state Gemini Web
  // tab (sharing `source_instance`), either rebind `web_host` onto
  // `GetOrCreateInstanceImplForConversationId(conversation_id)` when
  // `source_instance` already has embedders/an awake host/another conversation
  // ID, or disallow opening Side Panel on Gemini Web tabs altogether.
  if (source_instance.conversation_id().has_value() &&
      *source_instance.conversation_id() != conversation_id) {
    return false;
  }

  base::WeakPtr<GlicInstanceImpl> weak_source = source_instance.GetWeakPtr();
  const bool succeeded = MaybeUpdateConversationInfo(
      &source_instance, conversation_id, title, turn_id);
  return succeeded && static_cast<bool>(weak_source);
}

bool GlicInstanceCoordinatorImpl::IsActiveSidePanelShowingForTab(
    const tabs::TabInterface& tab) const {
  GlicInstanceImpl* sp_instance = GetInstanceImplForTab(&tab);
  return sp_instance && sp_instance->IsActiveEmbedder(SidePanelEmbedderKey(
                            const_cast<tabs::TabInterface&>(tab)));
}

GlicInstanceImpl* GlicInstanceCoordinatorImpl::GetInstanceImplFor(
    const InstanceId& id) const {
  auto it = instances_.find(id);
  if (it != instances_.end()) {
    return it->second.get();
  }
  return nullptr;
}

size_t GlicInstanceCoordinatorImpl::GetAwakeInstancesCount() const {
  size_t total_awake_count = 0;
  for (const auto& [id, instance] : instances_) {
    if (!instance->IsHibernated()) {
      total_awake_count++;
    }
  }
  return total_awake_count;
}

size_t GlicInstanceCoordinatorImpl::ComputeTargetMaxAwakeInstancesLimit()
    const {
  CHECK(base::FeatureList::IsEnabled(kGlicMaxAwakeInstances));
  const size_t baseline_limit =
      static_cast<size_t>(std::max(1, kGlicMaxAwakeInstancesLimit.Get()));
  if (!base::ShouldUseStatefulMemoryPressure(kMemoryConsumerName)) {
    return baseline_limit;
  }

  return CalculateAwakeInstancesLimit(baseline_limit, memory_limit());
}

size_t GlicInstanceCoordinatorImpl::GetCurrentMaxAwakeInstancesLimit() const {
  CHECK(base::FeatureList::IsEnabled(kGlicMaxAwakeInstances));
  return current_max_awake_limit_;
}

void GlicInstanceCoordinatorImpl::TrimAwakeInstancesTo(
    size_t target_total_awake_count) {
  size_t total_awake_count = 0;
  std::vector<GlicInstanceImpl*> hibernatable_instances;
  for (const auto& [id, instance] : instances_) {
    if (!instance->IsHibernated()) {
      total_awake_count++;
      if (instance->IsEligibleForHibernation()) {
        hibernatable_instances.push_back(instance.get());
      }
    }
  }

  // If we are already within our total awake budget, or if there are no
  // eligible background instances we can safely hibernate, do nothing.
  if (total_awake_count <= target_total_awake_count ||
      hibernatable_instances.empty()) {
    return;
  }

  const size_t excess_count =
      std::min(total_awake_count - target_total_awake_count,
               hibernatable_instances.size());

  // Partition candidates by time since last active (descending = oldest first)
  // so that the `excess_count` oldest instances are placed at the front of the
  // vector.
  if (excess_count < hibernatable_instances.size()) {
    std::nth_element(hibernatable_instances.begin(),
                     hibernatable_instances.begin() + excess_count,
                     hibernatable_instances.end(),
                     [](const GlicInstanceImpl* a, const GlicInstanceImpl* b) {
                       return a->GetTimeSinceLastActive() >
                              b->GetTimeSinceLastActive();
                     });
  }

  for (size_t i = 0; i < excess_count; ++i) {
    hibernatable_instances[i]->Hibernate();
  }
}

void GlicInstanceCoordinatorImpl::ApplyMaxAwakeInstancesLimit() {
  if (!base::FeatureList::IsEnabled(kGlicMaxAwakeInstances)) {
    return;
  }

  // Subtract 1 from the limit to make room for the instance that is about to
  // awaken. The limit must be at least 1 to avoid an underflow.
  const size_t limit = std::max<size_t>(1, GetCurrentMaxAwakeInstancesLimit());
  TrimAwakeInstancesTo(limit - 1);
}

GlicInstanceImpl* GlicInstanceCoordinatorImpl::CreateGlicInstance(
    std::optional<InstanceId> instance_id) {
  auto instance = CreateInstanceImpl(instance_id);
  instance->instance_metrics().OnInstanceCreatedWithoutWarming();
  auto* instance_ptr = instance.get();
  instances_[instance->id()] = std::move(instance);

  if (auto* task_manager = instance_ptr->GetActorTaskManager()) {
    actuating_changed_subscriptions_[instance_ptr->id()] =
        task_manager->AddActuatingChangedCallback(base::BindRepeating(
            &GlicInstanceCoordinatorImpl::OnInstanceActuatingChanged,
            base::Unretained(this)));
  }

  metrics_.RecordCountOnCreation();
  instance_created_callback_list_.Notify(instance_ptr);

  return instance_ptr;
}

std::unique_ptr<GlicInstanceImpl>
GlicInstanceCoordinatorImpl::CreateInstanceImpl(std::optional<InstanceId> id) {
  InstanceId instance_id =
      id ? *id : InstanceId::Create(coordinator_uid_, next_instance_index_++);
  return std::make_unique<GlicInstanceImpl>(profile_, instance_id,
                                            weak_ptr_factory_.GetWeakPtr(),
                                            contextual_cueing_service_);
}

GlicInstanceImpl*
GlicInstanceCoordinatorImpl::GetOrCreateInstanceImplForFloaty() {
  auto* floaty_instance = GetInstanceWithFloaty();
  if (!floaty_instance && last_active_instance_) {
    GlicMetricReporter metric_reporter(profile_);
    metric_reporter.RecordCustomTimes(
        "Instance.TimeSinceLastInstanceActiveOnOpen",
        last_active_instance_->GetTimeSinceLastActive(), base::Seconds(1),
        base::Hours(24), 50);
  }

  if (!floaty_instance && last_active_floaty_instance_ &&
      last_active_floaty_instance_->GetTimeSinceLastActive() <
          kFloatyMaxRecency) {
    floaty_instance = last_active_floaty_instance_;
  }

  // If there's not an open floaty, or a recent floaty instance, create a new
  // instance.
  if (!floaty_instance) {
    floaty_instance = CreateGlicInstance();
  }
  return floaty_instance;
}

// Helper method for toggling the UI open. This should ONLY be used by the
// toggle flow (ToggleSidePanel, ToggleFloaty) as it bypasses the in-progress
// invocation check and sets fre_completion_wait_mode to kNever.
void GlicInstanceCoordinatorImpl::InvokeAndLogToggle(
    glic::mojom::InvocationSource source,
    Target::Surface surface,
    const EmbedderKey& key,
    std::unique_ptr<GlicWindowInvocationTracker> invocation_tracker) {
  GlicInvokeOptions invoke_options(source);
  invoke_options.target.surface = std::move(surface);
  invoke_options.fre_completion_wait_mode = FreCompletionWaitMode::kNever;
  if (ShouldUseTrustFirstInlineFre(profile_)) {
    invoke_options.fre_override = mojom::FreOverride::kTrustFirstInline;
  }
  GlicInvocationHandle handle = InvokeInternal(
      std::nullopt, std::move(invoke_options),
      GlicInvokeWithAutoSubmitOptions(), GlicInvokeEntryPath::kToggle,
      std::move(invocation_tracker));
  if (auto* instance =
          static_cast<GlicInstanceImpl*>(handle.instance().get())) {
    instance->instance_metrics().OnToggle(source, key,
                                          /*is_showing=*/false);
  }
}

void GlicInstanceCoordinatorImpl::RemoveInstance(InstanceId id,
                                                 InstanceRemovalReason reason) {
  auto it = instances_.find(id);
  if (it == instances_.end()) {
    // This instance has already been removed, so there's no work to do.
    return;
  }
  GlicInstanceImpl* instance = it->second.get();
  OnInstanceActivationChanged(instance, false);
  actuating_changed_subscriptions_.erase(id);

  // Invocations hold a reference to `instance`, so end them first.
  for (auto& handler : TakeInvokeHandlers(instance)) {
    if (handler) {
      std::exchange(handler, nullptr)->CancelForInstanceRemoval(reason);
    }
  }

  // Remove the instance first, and then delete. This way,
  // instances_ will not include the instance being deleted while
  // it's being deleted.
  instance->CloseInstanceAndShutdown();
  if (instance == last_active_instance_) {
    last_active_instance_ = nullptr;
  }
  if (instance == last_active_floaty_instance_) {
    last_active_floaty_instance_ = nullptr;
  }
  auto instance_value = std::exchange(instances_[id], {});
  instances_.erase(id);
}

void GlicInstanceCoordinatorImpl::SwitchConversation(
    GlicInstanceImpl& source_instance,
    const ShowOptions& options,
    glic::mojom::ConversationInfoPtr info,
    mojom::WebClientHandler::SwitchConversationCallback callback) {
  ShowOptions mutable_options = options;
  mutable_options.focus_on_show = source_instance.HasFocus();
  mutable_options.reinitialize_if_already_active = true;
  mutable_options.invocation_source =
      mojom::InvocationSource::kConversationSwitch;

  GlicInstanceImpl* target_instance = nullptr;
  if (!info->conversation_id.empty()) {
    target_instance = GetInstanceImplForConversationId(info->conversation_id);
  }

  if (!target_instance) {
    // No instance exists for this conversation. If the current instance
    // already has a conversation, create a new instance. Otherwise, reuse
    // the current instance.
    target_instance = source_instance.conversation_id() ? CreateGlicInstance()
                                                        : &source_instance;
  }

  CHECK(target_instance);

  if (auto* side_panel_options = std::get_if<SidePanelShowOptions>(
          &mutable_options.embedder_options)) {
    // TODO(b/510405771): Remove animation suppression once bottom sheet hide is
    // cancelable.
    side_panel_options->suppress_opening_animation = true;
    side_panel_options->pin_trigger = GlicPinTrigger::kConversationChange;
    if (target_instance == &source_instance) {
      // If we are reusing the current instance in-place (as an optimization),
      // BindTab is not called again, so we must manually overwrite all
      // currently pinned tabs' pin triggers to kConversationChange to make the
      // pin trigger correct.
      for (tabs::TabInterface* tab :
           target_instance->GetSharingManagerInternal().GetPinnedTabs()) {
        target_instance->GetSharingManagerInternal().SetPinTrigger(
            tab->GetHandle(), GlicPinTrigger::kConversationChange);
      }
    }
  }

  metrics_.RecordSwitchConversationTarget(
      !info->conversation_id.empty()
          ? std::optional<std::string>(info->conversation_id)
          : std::nullopt,
      target_instance->conversation_id(), active_instance_);

  target_instance->RegisterConversation(std::move(info), base::DoNothing());
  TransferTabGroupBinding(source_instance, *target_instance);
  target_instance->Show(mutable_options);
  target_instance->instance_metrics().OnSwitchToConversation(mutable_options);
  std::move(callback).Run(std::nullopt);
}

void GlicInstanceCoordinatorImpl::TransferTabGroupBinding(
    GlicInstanceImpl& source_instance,
    GlicInstanceImpl& target_instance) {
  std::optional<tab_groups::TabGroupId> group_id =
      source_instance.GetTabGroup();
  if (group_id.has_value() && &target_instance != &source_instance) {
    target_instance.BindTabGroup(*group_id);
  }
}

std::vector<glic::mojom::ConversationInfoPtr>
GlicInstanceCoordinatorImpl::GetRecentlyActiveConversations(size_t limit) {
  base::TimeDelta limit_delta = base::TimeDelta::Max();
  if (base::FeatureList::IsEnabled(kGlicMaxRecency)) {
    limit_delta = kGlicMaxRecencyValue.Get();
  }
  std::vector<GlicInstanceImpl*> sorted_instances =
      GetSortedRecentInstances(limit, limit_delta);

  std::vector<glic::mojom::ConversationInfoPtr> result;
  for (auto* instance : sorted_instances) {
    auto info = instance->GetConversationInfo();
    CHECK(info);
    result.push_back(std::move(info));
  }
  return result;
}

std::vector<ConversationInfo>
GlicInstanceCoordinatorImpl::GetRecentlyActiveInstances(
    size_t limit,
    base::TimeDelta max_time_since_active) {
  std::vector<GlicInstanceImpl*> sorted_instances =
      GetSortedRecentInstances(limit, max_time_since_active);

  std::vector<ConversationInfo> result;
  for (auto* instance : sorted_instances) {
    auto info = instance->GetConversationInfo();
    CHECK(info);
    result.push_back({instance->id(), info->conversation_title});
  }
  return result;
}

bool GlicInstanceCoordinatorImpl::IsTabPinnedToAnyInstance(
    const tabs::TabHandle& tab_handle) const {
  return std::ranges::any_of(instances_, [&](const auto& entry) {
    return entry.second->GetSharingManagerInternal().IsTabPinned(tab_handle);
  });
}

void GlicInstanceCoordinatorImpl::UnpinTabsFromAllInstances(
    base::span<const tabs::TabHandle> tab_handles,
    GlicUnpinTrigger trigger) {
  for (auto& entry : instances_) {
    entry.second->GetSharingManagerInternal().UnpinTabs(tab_handles, trigger);
  }
}

std::vector<GlicInstanceImpl*>
GlicInstanceCoordinatorImpl::GetSortedRecentInstances(
    size_t limit,
    base::TimeDelta max_time_since_active) const {
  // This will only cover recently active conversations that still have living
  // instances. If an instance is torn down because the user closed all bound
  // tabs, it will not be included in the list.
  std::vector<GlicInstanceImpl*> sorted_instances;
  for (auto& [id, instance] : instances_) {
    if (!instance->conversation_id()) {
      continue;
    }
    if (instance->GetTimeSinceLastActive() > max_time_since_active) {
      continue;
    }
    sorted_instances.push_back(instance.get());
  }

  std::sort(sorted_instances.begin(), sorted_instances.end(),
            [](GlicInstanceImpl* a, GlicInstanceImpl* b) {
              return a->GetLastActivationTimestamp() >
                     b->GetLastActivationTimestamp();
            });

  if (sorted_instances.size() > limit) {
    sorted_instances.resize(limit);
  }
  return sorted_instances;
}

void GlicInstanceCoordinatorImpl::UnbindTabFromAnyInstance(
    tabs::TabInterface* tab) {
  if (auto* instance = GetInstanceImplForTab(tab)) {
    instance->UnbindTab(tab);
  }
}

void GlicInstanceCoordinatorImpl::UnbindTabGroupFromAnyInstance(
    tab_groups::TabGroupId group_id,
    GlicInstanceImpl* excluding_instance) {
  for (const auto& [id, instance] : instances_) {
    if (instance.get() != excluding_instance &&
        instance->GetTabGroup() == group_id) {
      instance->UnbindTabGroup();
    }
  }
}

void GlicInstanceCoordinatorImpl::ContextAccessIndicatorChanged(
    GlicInstanceImpl& source_instance,
    bool enabled) {
  ComputeContentAccessIndicator();
}

std::unique_ptr<GlicWebContentsManager>
GlicInstanceCoordinatorImpl::CreateWebContentsManager() {
  // Before an existing instance creates its WebUI container and awakens,
  // enforce the max awake limit so that older background instances are pruned
  // to make room for this one if we are already at capacity.
  ApplyMaxAwakeInstancesLimit();
  metrics_.RecordCountAwakeOnContentsCreated();
  return web_contents_warming_pool_->TakeContainer();
}

void GlicInstanceCoordinatorImpl::OnInstanceActuatingChanged(bool actuating) {
  if (!actuating) {
    return;
  }
  metrics_.RecordCountActuatingOnTaskCreation();
}

void GlicInstanceCoordinatorImpl::SetWarmingEnabledForTesting(
    bool warming_enabled) {
  warming_enabled_ = warming_enabled;
}

GlicInstanceImpl* GlicInstanceCoordinatorImpl::GetInstanceWithFloaty() const {
  for (const auto& [unused, instance] : instances_) {
    if (instance->GetPanelState()->kind == mojom::PanelStateKind::kDetached) {
      return instance.get();
    }
  }
  return nullptr;
}

void GlicInstanceCoordinatorImpl::OnWillCreateFloaty() {
  CloseFloatingPanel();
}

void GlicInstanceCoordinatorImpl::OnTabEvent(const GlicTabEvent& event) {
  if (auto* grouped_event = std::get_if<TabGroupingChangedEvent>(&event)) {
    if (grouped_event->is_added) {
      if (auto group_id = grouped_event->tab->GetGroup()) {
        if (auto* instance = GetInstanceImplForTabGroup(group_id.value())) {
          instance->OnTabGroupingChanged(grouped_event->tab, /*is_added=*/true);
        }
      }
    } else {
      for (const auto& [id, instance] : instances_) {
        instance->OnTabGroupingChanged(grouped_event->tab, /*is_added=*/false);
      }
    }
    return;
  }

  auto* creation_event = std::get_if<TabCreationEvent>(&event);
  if (!creation_event) {
    return;
  }

  if (auto* restore_data = GetTabRestoreData(*creation_event)) {
    RestoreTab(creation_event->new_tab->GetContents(), restore_data->state());
    return;
  }

  MaybeDaisyChainNewTab(*creation_event);

  MaybeDaisyChainFromLinkClick(*creation_event);

  MaybeDaisyChainFromBookmark(*creation_event);
}

void GlicInstanceCoordinatorImpl::MaybeDaisyChainFromLinkClick(
    const TabCreationEvent& event) {
  if (event.creation_type != TabCreationType::kFromLink || !event.opener ||
      !event.new_tab) {
    return;
  }

  auto* instance = GetInstanceImplForTab(event.opener);
  if (!instance) {
    return;
  }

  instance->MaybeDaisyChainToTab(event.opener, event.new_tab,
                                 DaisyChainSource::kTabContents);
}

void GlicInstanceCoordinatorImpl::MaybeDaisyChainFromBookmark(
    const TabCreationEvent& event) {
  if (event.creation_type != TabCreationType::kFromBookmark || !event.old_tab ||
      !event.new_tab) {
    return;
  }

  auto* instance = GetInstanceImplForTab(event.old_tab);
  if (!instance) {
    return;
  }

  instance->MaybeDaisyChainToTab(event.old_tab, event.new_tab,
                                 DaisyChainSource::kBookmark);
}

void GlicInstanceCoordinatorImpl::MaybeDaisyChainNewTab(

    const TabCreationEvent& creation_event) {
  if (!base::FeatureList::IsEnabled(features::kGlicDaisyChainNewTabs)) {
    return;
  }

  if (creation_event.creation_type != TabCreationType::kUserInitiated ||
      !creation_event.old_tab || !creation_event.new_tab) {
    return;
  }

  PrefService* pref_service = profile_->GetPrefs();
  if (!pref_service ||
      !pref_service->GetBoolean(
          glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled)) {
    return;
  }

  if (!GlicSidePanelCoordinator::IsGlicSidePanelActive(
          creation_event.old_tab)) {
    return;
  }

  if (auto* old_instance = GetInstanceImplForTab(creation_event.old_tab);
      old_instance && old_instance->ShouldSuppressDaisyChaining()) {
    return;
  }

  auto* instance = CreateGlicInstance();
  SidePanelShowOptions side_panel_options{*creation_event.new_tab};
  side_panel_options.suppress_opening_animation = true;
  side_panel_options.pin_trigger = GlicPinTrigger::kNewTabDaisyChain;
  auto show_options = ShowOptions{side_panel_options};
  show_options.invocation_source = mojom::InvocationSource::kDaisyChainOnNewTab;
  instance->Show(show_options);

  instance->instance_metrics().OnDaisyChain(
      DaisyChainSource::kNewTab,
      /*success=*/true, creation_event.new_tab, creation_event.old_tab);
}

void GlicInstanceCoordinatorImpl::OnUpdateMemoryLimit() {
  web_contents_warming_pool_->OnUpdateMemoryLimit(memory_limit());

  if (!base::FeatureList::IsEnabled(kGlicMaxAwakeInstances) ||
      !base::ShouldUseStatefulMemoryPressure(kMemoryConsumerName)) {
    return;
  }

  const size_t target_limit = ComputeTargetMaxAwakeInstancesLimit();
  current_max_awake_limit_ = std::max(GetAwakeInstancesCount(), target_limit);
}

void GlicInstanceCoordinatorImpl::OnReleaseMemory() {
  metrics_.OnReleaseMemory(memory_limit());
  web_contents_warming_pool_->OnReleaseMemory();

  if (!base::FeatureList::IsEnabled(kGlicMaxAwakeInstances) ||
      !base::ShouldUseStatefulMemoryPressure(kMemoryConsumerName)) {
    if (memory_limit() <= base::kCriticalMemoryPressureThreshold) {
      TrimAwakeInstancesTo(0u);
    }
    return;
  }

  // Both features are enabled; dynamically trim awake instances to the limit
  // configured for the current memory pressure level.
  current_max_awake_limit_ = ComputeTargetMaxAwakeInstancesLimit();
  TrimAwakeInstancesTo(GetCurrentMaxAwakeInstancesLimit());
}

GlicInstanceImpl* GlicInstanceCoordinatorImpl::GetOrRestoreInstanceImpl(
    const GlicRestoredState::InstanceInfo& instance_info) {
  InstanceId instance_id(instance_info.instance_id);
  if (!instance_id.IsValid()) {
    return nullptr;
  }

  GlicInstanceImpl* instance = nullptr;
  if (!instance_info.conversation_id.empty()) {
    instance = GetInstanceImplForConversationId(instance_info.conversation_id);
    if (!instance) {
      // If lookup by conversation ID failed, but an instance with this ID
      // already exists, it implies an attempt to associate an existing instance
      // with a different conversation ID. Once an instance is associated with a
      // conversation ID, it cannot change. This indicates corrupt persisted
      // data or a logic bug. Return nullptr to avoid dangerously overwriting
      // the instance.
      if (GetInstanceImplFor(instance_id)) {
        LOG(ERROR) << "Instance restoration failed for conversation "
                   << instance_info.conversation_id
                   << ": The requested InstanceId " << instance_info.instance_id
                   << " already exists but is associated with a different "
                      "conversation.";
        return nullptr;
      }
    }
  } else {
    instance = GetInstanceImplFor(instance_id);
  }

  if (instance) {
    return instance;
  }

  // No instance could be found for the instance and conversation
  // id, so create a new instance with the instance and conversation ids.
  auto* target_instance = CreateGlicInstance(instance_id);

  auto info = mojom::ConversationInfo::New();
  info->conversation_id = instance_info.conversation_id;
  target_instance->RegisterConversation(std::move(info), base::DoNothing());
  return target_instance;
}

void GlicInstanceCoordinatorImpl::RestoreTab(
    content::WebContents* web_contents,
    const glic::GlicRestoredState& state) {
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  if (!tab) {
    LOG(ERROR) << "Tab is null";
    return;
  }
  if (!GlicInstanceHelper::From(tab)) {
    LOG(ERROR) << "Tab doesn't have an instance helper in its UnownedUserData";
    return;
  }

  // `pin_on_bind` is set to `false` to prevent auto-pinning
  // during restoration, as explicit pinned state is handled separately.
  if (auto* bound_instance = GetOrRestoreInstanceImpl(state.bound_instance)) {
    if (state.side_panel_open) {
      auto side_panel_options = SidePanelShowOptions(*tab);
      side_panel_options.suppress_opening_animation = true;
      side_panel_options.pin_on_bind = false;
      side_panel_options.prefer_peek = true;
      auto show_options = ShowOptions{side_panel_options};
      show_options.invocation_source = mojom::InvocationSource::kTabRestore;
      bound_instance->Show(show_options);
    } else {
      bound_instance->BindTabWithoutShowing(tab, GlicPinTrigger::kUnknown,
                                            /*pin_on_bind=*/false);
    }
  }

  for (const auto& pinned_instance_info : state.pinned_instances) {
    if (auto* pinned_instance =
            GetOrRestoreInstanceImpl(pinned_instance_info)) {
      // `GlicPinTrigger::kRestore` is used to prevent auto-binding during this
      // pinning process.
      pinned_instance->GetSharingManagerInternal().PinTabs(
          {tab->GetHandle()}, GlicPinTrigger::kRestore);
    }
  }
}

void GlicInstanceCoordinatorImpl::MaybeStopListeningFloaty(
    GlicInstanceImpl* instance) {
  if (!instance) {
    return;
  }
  auto* floaty_instance = GetInstanceWithFloaty();
  if (!floaty_instance || instance == floaty_instance) {
    return;
  }

  // Another instance has become active, so stop the floaty instance
  // from listening to ensure a single active instance.
  if (floaty_instance->host().microphone_status() ==
      mojom::MicrophoneStatus::kListening) {
    floaty_instance->host().StopMicrophone(base::DoNothing());
  }
}

Profile* GlicInstanceCoordinatorImpl::GetProfile() const {
  return profile_;
}

}  // namespace glic
