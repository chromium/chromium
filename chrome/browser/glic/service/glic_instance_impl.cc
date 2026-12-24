// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_instance_impl.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/strings/string_split.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/named_trigger.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/common/future_browser_features.h"
#include "chrome/browser/glic/common/glic_instance_observer.h"
#include "chrome/browser/glic/common/glic_locked_fullscreen.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_manager.h"
#include "chrome/browser/glic/gemini_enterprise/glic_gemini_enterprise_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_zero_state_suggestions_manager.h"
#include "chrome/browser/glic/host/context/glic_active_pinned_focused_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_empty_focused_browser_manager.h"
#include "chrome/browser/glic/host/context/glic_empty_focused_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_provider.h"
#include "chrome/browser/glic/host/context/glic_pinned_tab_manager_impl.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_coordinator.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_impl.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_skills_manager_impl.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/service/legacy_glic_activity_manager.h"
#include "chrome/browser/glic/service/glic_actuation_locality_tracker.h"
#include "chrome/browser/glic/service/glic_instance_helper.h"
#include "chrome/browser/glic/service/glic_tab_group_utils.h"
#include "chrome/browser/glic/service/glic_ui_embedder.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_features.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service_factory.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "components/user_education/common/user_education_features.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_delegate.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/url_util.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/enterprise/reporting/saas_usage/saas_usage_reporting_controller_factory.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/host/context/glic_empty_pinned_tab_manager.h"
#include "chrome/browser/glic/widget/conversions.h"
#include "chrome/browser/glic/widget/glic_floating_ui_android.h"
#include "chrome/browser/glic/widget/glic_inactive_side_panel_ui_android.h"
#include "chrome/browser/glic/widget/glic_side_panel_ui_android.h"
#else
#include "chrome/browser/glic/host/context/glic_focused_tab_manager.h"
#include "chrome/browser/glic/widget/glic_floating_ui.h"
#include "chrome/browser/glic/widget/glic_inactive_side_panel_ui.h"
#include "chrome/browser/glic/widget/glic_side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#endif

namespace glic {

BASE_FEATURE(kGlicBindOnlyForDaisyChainingFromFloatingUi,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGlicActorDaisyChainingFromFloatingUiDoesntClose,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGlicBindOnPinFromFloatingUiDoesntShowSidePanel,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGlicRemoveBlankInstancesOnClose,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGlicAlwaysBindOnPin, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicUnpinOnUnbindIfUnused, base::FEATURE_ENABLED_BY_DEFAULT);

constexpr size_t kMaxRecentConversationsForPanel = 3;

const base::FeatureParam<base::TimeDelta> kRemoveBlankInstanceDelay{
    &kGlicRemoveBlankInstancesOnClose, "delay", base::Seconds(1)};
BASE_FEATURE(kGlicSuppressAnimationsOnDetach, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicRemoveDaisyChainingWhenFreShowing,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: all (killswitch for preventing hibernation of
// instances with submitted input that have not yet registered a conversation
// ID).
BASE_FEATURE(kGlicPreventHibernationBeforeConversationId,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: all (killswitch for hibernating awake instances
// that have no bound UI embedders after a grace period).
BASE_FEATURE(kGlicHibernateEmbedderlessInstances,
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta> kGlicHibernateEmbedderlessGracePeriod{
    &kGlicHibernateEmbedderlessInstances, "grace_period", base::Minutes(2)};

namespace {

// Safety cap on how long a hidden guest WebContents is held awake while
// awaiting a response (e.g. if the web client never sends OnResponseStopped).
constexpr base::TimeDelta kAwaitingResponseTimeout = base::Minutes(2);

// Invocation sources for which ZSS warming should be disabled.
constexpr auto kZssWarmingBlocklist = std::to_array<mojom::InvocationSource>({
    mojom::InvocationSource::kPromotionPage,
});

// Invocation sources that suppress daisy chaining until the user interacts
// with the panel, submits a prompt, or explicitly invokes Glic.
// TODO(b/593174017): Evaluate expanding this list to other automatic
// invocation sources (e.g. kAutoOpenedForPdf, kAutoOpenedByContextualCue).
constexpr auto kDaisyChainingSuppressedInvocationSources =
    std::to_array<mojom::InvocationSource>({
        mojom::InvocationSource::kPromotionPage,
    });

// Invocation sources that are not a user-triggered entry point and can mean
// the panel was reopened or reshown due to browser state changes, window
// management, or layout adjustments (e.g. restoring a tab or re-attaching
// the panel) rather than a direct, intentional action by the user to open the
// panel. Because they aren't explicitly user initiated, we preserve the current
// ZSS warming state.
constexpr auto kImplicitInvocationSources =
    std::to_array<mojom::InvocationSource>({
        mojom::InvocationSource::kTabRestore,
        mojom::InvocationSource::kReshowInactive,
        mojom::InvocationSource::kDetachAttachButton,
    });

enterprise_reporting::SaasUsageReportingController*
GetSaasUsageReportingController(Profile* profile) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  return enterprise_reporting::SaasUsageReportingControllerFactory::
      GetForProfile(profile);
#else
  return nullptr;
#endif
}

constexpr char kPromotionPagePath[] = "/chrome/ai-innovations/gemini-in-chrome";
constexpr char kSourceParam[] = "source";
constexpr char kZssSource[] = "zss";

bool ShouldPreferPeekOnTabActivation(tabs::TabInterface& tab) {
  auto* coordinator = GlicSidePanelCoordinator::GetForTab(&tab);
  return !coordinator ||
         coordinator->state() == GlicSidePanelCoordinator::State::kPeek;
}

// An automatic reshow must not take focus, unless the panel held focus when
// the user left this tab. Skip when peeking, in a Split View (where clicking
// into the inactive split page activates the tab), or in an inactive window,
// where focusing the panel would expand, steal click focus, or activate the
// window.
bool ShouldRestoreFocusOnTabActivation(tabs::TabInterface& tab,
                                       bool had_focus_on_tab_deactivation,
                                       bool prefer_peek) {
  if (!had_focus_on_tab_deactivation || prefer_peek || tab.IsSplit()) {
    return false;
  }
  BrowserWindowInterface* browser = tab.GetBrowserWindowInterface();
  ui::BaseWindow* window = browser ? browser->GetWindow() : nullptr;
  return window && window->IsActive();
}
}  // namespace

// static
bool GlicInstanceImpl::IsTutorialMarketingUrl(
    const GURL& url,
    const GlicProviderSpec& provider_spec) {
  if (!provider_spec.RequiresGeminiAccountEligibility() || !url.is_valid() ||
      !url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  std::string source;
  if (!net::GetValueForKeyInQuery(url, kSourceParam, &source) ||
      source != kZssSource) {
    return false;
  }
  std::string_view path = url.path();
  if (path.ends_with('/')) {
    path.remove_suffix(1);
  }
  if (url.SchemeIs(url::kHttpsScheme) && url.host() == "www.google.com" &&
      path == kPromotionPagePath) {
    return true;
  }
  std::string allowlist_str =
      provider_spec.GetMarketingAutoOpenFeatureParams().allowlisted_urls;
  for (std::string_view piece :
       base::SplitStringPiece(allowlist_str, ",", base::TRIM_WHITESPACE,
                              base::SPLIT_WANT_NONEMPTY)) {
    GURL allowed(piece);
    if (!allowed.is_valid() || !allowed.SchemeIsHTTPOrHTTPS()) {
      continue;
    }
    std::string_view allowed_path = allowed.path();
    if (allowed_path.ends_with('/')) {
      allowed_path.remove_suffix(1);
    }
    if (url.scheme() == allowed.scheme() && url.host() == allowed.host() &&
        url.EffectiveIntPort() == allowed.EffectiveIntPort() &&
        path == allowed_path) {
      return true;
    }
  }
  return false;
}

void GlicInstanceImpl::MaybeDaisyChainToTab(tabs::TabInterface* source_tab,
                                            tabs::TabInterface* target_tab,
                                            DaisyChainSource source) {
  // Ideally we would like to unify this daisy chaining logic with what is in
  // `CreateTab`, but doing so would require a more involved plumbing change in
  // order to play nicely with detached mode.
  if (is_creating_tab_from_glic_panel_link_click_) {
    return;
  }

  auto* glic_embedder = GetEmbedderForTab(source_tab);

  if (base::FeatureList::IsEnabled(kGlicRemoveDaisyChainingWhenFreShowing)) {
    if (!GlicEnabling::HasConsentedForProfile(profile())) {
      return;
    }
  }

  if (ShouldSuppressDaisyChaining()) {
    return;
  }

  // Only bind if the previous instance was showing or backgrounded.
  if (glic_embedder && glic_embedder->IsShowingOrBackgrounded()) {
    SidePanelShowOptions side_panel_options{*target_tab};
    side_panel_options.suppress_opening_animation = true;
    side_panel_options.pin_trigger = GlicPinTrigger::kDaisyChain;
    side_panel_options.prefer_peek = true;
    side_panel_options.pin_on_bind =
        service_->provider_spec().PinOnBindEnabled();

    auto show_options = ShowOptions{side_panel_options};
    switch (source) {
      case DaisyChainSource::kGlicContents:
      case DaisyChainSource::kTabContents:
      case DaisyChainSource::kBookmark:
        show_options.invocation_source =
            mojom::InvocationSource::kDaisyChainOnFollowLink;
        break;
      case DaisyChainSource::kUnknown:
      case DaisyChainSource::kActorAddTab:
      case DaisyChainSource::kNewTab:
      case DaisyChainSource::kWebHandoff:
      case DaisyChainSource::kLastActiveInstance:
        break;
    }

    instance_metrics().OnDaisyChain(source,
                                    /*success=*/true, target_tab, source_tab);
    Show(show_options);
  } else {
    // Record the failure.
    instance_metrics().OnDaisyChain(source,
                                    /*success=*/false, target_tab, source_tab);
  }
}

tabs::TabInterface* GlicInstanceImpl::GetTabFromEmbedderKey(
    const EmbedderKey& key) const {
  return std::visit(
      absl::Overload{[&](const SidePanelEmbedderKey& key)
                         -> tabs::TabInterface* { return &key.tab.get(); },
                     [&](const FloatingEmbedderKey&) -> tabs::TabInterface* {
                       return nullptr;
                     }},
      key);
}

void GlicInstanceImpl::NotifyVisibilityChange(bool notify_panel_newly_shown) {
  instance_metrics_.OnVisibilityChanged(HasActiveEmbedder());
  if (IsShowing()) {
    // OnAllEmbeddersInactive calls SetDebouncedVisibility(false).
    host_.SetDebouncedVisibility(true);
  }
  observers_.Notify(&GlicInstanceObserver::OnInstanceVisibilityChanged, *this);
  for (tabs::TabInterface* tab : GetSharingManagerInternal().GetPinnedTabs()) {
    if (auto* helper = GlicInstanceHelper::From(tab)) {
      helper->OnPinnedInstanceVisibilityChanged(this);
    }
  }
  if (coordinator_delegate_) {
    if (notify_panel_newly_shown) {
      coordinator_delegate_->OnPanelNewlyShown();
    }
    coordinator_delegate_->OnInstanceVisibilityChanged(this, IsShowing());
  }
}

void GlicInstanceImpl::NotifyInstanceChanged() {
#if BUILDFLAG(IS_ANDROID)
  // Notify bound helpers that the instance info changed.
  for (const auto& [key, entry] : embedders_) {
    tabs::TabInterface* tab = GetTabFromEmbedderKey(key);
    if (tab) {
      if (auto* helper = GlicInstanceHelper::From(tab)) {
        helper->OnInstanceChanged();
      }
    }
  }
#endif
}

GlicInstanceImpl::EmbedderEntry::EmbedderEntry() = default;
GlicInstanceImpl::EmbedderEntry::~EmbedderEntry() = default;
GlicInstanceImpl::EmbedderEntry::EmbedderEntry(EmbedderEntry&&) = default;
GlicInstanceImpl::EmbedderEntry& GlicInstanceImpl::EmbedderEntry::operator=(
    EmbedderEntry&&) = default;

GlicInstanceImpl::GlicInstanceImpl(
    Profile* profile,
    InstanceId instance_id,
    base::WeakPtr<InstanceCoordinatorDelegate> coordinator_delegate,
    ContextualCueingService* contextual_cueing_service)
    : profile_(profile),
      service_(GlicKeyedService::Get(profile)),
      coordinator_delegate_(coordinator_delegate),
      id_(instance_id),
      host_(profile_, this, this, this),
      sharing_manager_coordinator_(profile, this, this),
      instance_metrics_(ProfileMetricsServiceFactory::GetForProfile(profile),
                        &sharing_manager_coordinator_.GetActiveSharingManager(),
                        GetSaasUsageReportingController(profile),
                        profile),
      zero_state_suggestions_manager_(
          std::make_unique<GlicZeroStateSuggestionsManager>(
              &GetSharingManagerInternal(),
              this,
              contextual_cueing_service)),
      last_activation_timestamp_(base::Time::Now()),
      last_deactivation_timestamp_(base::TimeTicks::Now()),
      panel_state_(ComputePanelState()),
      native_fre_controller_(*profile_,
                             service_->enabling(),
                             instance_metrics_,
                             *this) {
  VLOG(1) << "Glic [InstanceImpl] Constructor, id=" << id_.value();
  base::trace_event::EmitNamedTrigger("glic-instance-created");
  TRACE_EVENT_INSTANT("glic", "GlicInstanceImpl::GlicInstanceImpl",
                      perfetto::Flow::FromPointer(this));
  instance_metrics_.SetOptInShownCallback(base::BindRepeating(
      &GlicKeyedService::OnFreOptInShown, service_->GetWeakPtr()));
  if (auto* actor_keyed_service =
          actor::ActorKeyedServiceFactory::GetActorKeyedService(profile_)) {
    actor_task_manager_ = std::make_unique<GlicActorTaskManager>(
        profile_, actor_keyed_service, service_->actor_policy_checker(),
        &instance_metrics_, &GetSharingManagerInternal(), this);
    actuating_changed_subscription_ =
        actor_task_manager_->AddActuatingChangedCallback(
            base::BindRepeating(&GlicInstanceImpl::OnActuatingChanged,
                                weak_ptr_factory_.GetWeakPtr()));
  }
  experimental_triggering_manager_ =
      std::make_unique<GlicExperimentalTriggeringManager>(
          this, &GetSharingManagerInternal(), &service_->provider_spec());
  experimental_triggering_session_subscription_ =
      experimental_triggering_manager_
          ->AddActiveActuationSessionChangedCallback(base::BindRepeating(
              &GlicInstanceImpl::OnExperimentalTriggeringSessionChanged,
              weak_ptr_factory_.GetWeakPtr()));
  actuation_locality_tracker_ = std::make_unique<GlicActuationLocalityTracker>(
      profile_, this,
      sharing_manager_coordinator_.GetDetachedFocusedBrowserManager());

  browser_collection_observation_.Observe(
      GlobalBrowserCollection::GetInstance());
  host_.SetDelegate(&empty_embedder_delegate_);
  host_observation_.Observe(&host_);
  pinned_tabs_change_subscription_ =
      GetSharingManagerInternal().AddTabPinningStatusEventCallback(
          base::BindRepeating(&GlicInstanceImpl::OnTabPinningStatusEvent,
                              weak_ptr_factory_.GetWeakPtr()));
}

GlicInstanceImpl::~GlicInstanceImpl() {
  VLOG(1) << "Glic [InstanceImpl] Destructor, id=" << id_.value();
  TRACE_EVENT_INSTANT("glic", "GlicInstanceImpl::~GlicInstanceImpl",
                      perfetto::TerminatingFlow::FromPointer(this));
  // Clear the delegate pointer first. This prevents any re-entrant callbacks
  // (e.g., during host or embedder shutdown) from posting new tasks back to
  // the coordinator while this instance is being destroyed.
  coordinator_delegate_ = nullptr;
  browser_collection_observation_.Reset();
  tab_group_binding_.reset();
  offscreen_rendering_controller_.Stop();
  experimental_triggering_session_subscription_ = {};
  native_fre_controller_.Reset();
  web_tabs_.clear();
  will_be_destroyed_callbacks_.Notify(this);
  // Destroying the web contents may result in calls back here, so do it first.
  host_.Hibernate();

  // Unbind from all embedders to close side panels and prevent dangling ptrs.
  std::vector<EmbedderKey> keys;
  for (const auto& [key, _] : embedders_) {
    keys.push_back(key);
  }
  for (const auto& key : keys) {
    UnbindEmbedder(key);
  }

  for (tabs::TabInterface* tab : GetSharingManagerInternal().GetPinnedTabs()) {
    if (auto* helper = GlicInstanceHelper::From(tab)) {
      helper->OnUnpinnedByInstance(this);
    }
  }

  observers_.Notify(&GlicInstanceObserver::OnInstanceDestroyed, this);
}

void GlicInstanceImpl::AddObserver(GlicInstanceObserver* observer) {
  observers_.AddObserver(observer);
}

void GlicInstanceImpl::RemoveObserver(GlicInstanceObserver* observer) {
  observers_.RemoveObserver(observer);
}

glic::GlicInstanceMetrics& GlicInstanceImpl::instance_metrics() {
  return instance_metrics_;
}

GlicSkillsManager& GlicInstanceImpl::skills_manager() {
  if (!skills_manager_) {
    // Safe because `instance_metrics_` is declared before `skills_manager_`
    // in the header and is guaranteed to outlive it.
    skills_manager_ = std::make_unique<GlicSkillsManagerImpl>(
        this, profile_, &instance_metrics_);
  }
  return *skills_manager_;
}

std::unique_ptr<GlicWebContentsManager>
GlicInstanceImpl::CreateWebContentsManager() {
  return coordinator_delegate_->CreateWebContentsManager();
}

GlicActuationLocalityTracker& GlicInstanceImpl::actuation_locality_tracker() {
  return *actuation_locality_tracker_;
}

bool GlicInstanceImpl::IsShowing() const {
  if (HasActiveEmbedder()) {
    return true;
  }
  for (const auto& [key, entry] : embedders_) {
    if (entry.embedder && entry.embedder->IsShowing()) {
      return true;
    }
  }
  return false;
}

bool GlicInstanceImpl::HasActiveEmbedder() const {
  return active_embedder_key_.has_value();
}

bool GlicInstanceImpl::IsShowingInSidePanel(
    const tabs::TabInterface& tab) const {
  EmbedderKey key = SidePanelEmbedderKey(const_cast<tabs::TabInterface&>(tab));
  if (IsActiveEmbedder(key)) {
    return true;
  }
  auto it = embedders_.find(key);
  return it != embedders_.end() && it->second.embedder &&
         it->second.embedder->IsShowing();
}

bool GlicInstanceImpl::IsDetached() {
  return GetPanelState()->kind == mojom::PanelStateKind::kDetached;
}

gfx::Size GlicInstanceImpl::GetPanelSize() {
  if (auto* embedder = GetActiveEmbedder()) {
    return embedder->GetPanelSize();
  }
  return gfx::Size();
}

Target GlicInstanceImpl::GetInvokeTarget(Target::Surface fallback_surface) {
  Target target;
  if (auto conv_id = conversation_id()) {
    target.conversation = ConversationId(*conv_id);
  } else {
    target.conversation = id();
  }

  if (!HasActiveEmbedder()) {
    target.surface = std::move(fallback_surface);
    return target;
  }

  target.surface =
      std::visit(absl::Overload{[](const SidePanelEmbedderKey& sp_key) {
                                  return Target::Surface(
                                      ExistingTab{sp_key.tab->GetHandle()});
                                },
                                [](const FloatingEmbedderKey&) {
                                  return Target::Surface(Floating());
                                }},
                 active_embedder_key_.value());

  return target;
}

bool GlicInstanceImpl::IsActuating() const {
  return actor_task_manager_ && actor_task_manager_->IsActuating();
}

bool GlicInstanceImpl::IsAwaitingResponse() const {
  return *awaiting_response_;
}

ObservableValueView<bool>& GlicInstanceImpl::awaiting_response() {
  return awaiting_response_;
}

bool GlicInstanceImpl::HasLiveSurface() const {
  return GetLastActiveSurface().has_value();
}

bool GlicInstanceImpl::HasActiveExperimentalTriggeringSession() const {
  return experimental_triggering_manager_ &&
         experimental_triggering_manager_->HasActiveActuationSession();
}

bool GlicInstanceImpl::IsLiveMode() const {
  return interaction_mode_ == mojom::WebClientMode::kAudio;
}

bool GlicInstanceImpl::ShouldShowInactiveSidePanel(
    const SidePanelShowOptions& options) const {
  EmbedderKey key = SidePanelEmbedderKey(options.tab);
  if (IsActiveEmbedder(key)) {
    return false;
  }

  if (!options.tab->IsActivated()) {
    return true;
  }

  if (!options.prefer_peek) {
    return false;
  }

  auto* coordinator = GlicSidePanelCoordinator::GetForTab(&options.tab.get());
  return coordinator && coordinator->SupportsPeek();
}

void GlicInstanceImpl::Show(ShowOptions options) {
  ShowWithResult(std::move(options));
}

GlicInstanceImpl::ShowResult GlicInstanceImpl::ShowWithResult(
    ShowOptions options) {
  VLOG(1) << "Glic [InstanceImpl] Show, id=" << id_.value();

  TRACE_EVENT("glic", "GlicInstanceImpl::Show",
              perfetto::Flow::FromPointer(this));

  instance_metrics().MaybeSetInitialInvocationSource(options.invocation_source);

  if (tab_group_binding_ && options.propagate_to_group) {
    return ShowForTabGroup(tab_group_binding_->id, options);
  }

  if (is_in_show_) {
    return {};
  }
  base::AutoReset<bool> in_show_reset(&is_in_show_, true);

  UpdateDaisyChainingSuppressionState(options.invocation_source);

  if (const auto* side_panel_options =
          std::get_if<SidePanelShowOptions>(&options.embedder_options);
      side_panel_options) {
    if (ShouldShowInactiveSidePanel(*side_panel_options)) {
      if (side_panel_options->tab->IsActivated()) {
        native_fre_controller_.OnShowInactiveSidePanel(options);
      }
      ShowInactiveSidePanelEmbedderFor(*side_panel_options);
      return {};
    }
  }

  EmbedderKey new_key = GetEmbedderKey(options);

  // Report an activation that was suppressed (see suppress_activation_report_),
  // now that a show which isn't suppressed reaches the embedder.
  // MaybeActivateForegroundEmbedder() or OnBrowserActivated() can activate a
  // tab just before the reshow for the user's switch to it arrives.
  if (IsActiveEmbedder(new_key) && !suppress_activation_report_ &&
      !active_embedder_activation_reported_) {
    active_embedder_activation_reported_ = true;
    if (coordinator_delegate_) {
      coordinator_delegate_->OnPanelNewlyShown();
    }
  }

  if (IsActiveEmbedder(new_key) && !options.reinitialize_if_already_active) {
    if (native_fre_controller_.OnShowAlreadyActive(options)) {
      return {};
    }
    bool turn_id_delivered = false;
    // The panel is already up, so there is nothing to re-show. Unless this
    // is an automatic reshow (such as OnBrowserActivated() when focusing a
    // window whose panel is already open), the page still gets told: a show
    // is also what makes it retry a client that failed to load, and someone
    // invoking Glic again at a failed panel should get that retry rather than
    // the stale failure. This is a no-op for a page whose client is up.
    if (options.invocation_source != mojom::InvocationSource::kReshowInactive) {
      host_.ReloadIfNeeded();
      if (options.turn_id && !options.turn_id->empty()) {
        turn_id_delivered = host_.TryCoalescePendingPanelOpenTurnId(
            options.invocation_source, *options.turn_id);
      }
    } else if (options.focus_on_show) {
      // An automatic reshow that asks for focus (returning to a tab whose
      // panel held focus) still gets it when the embedder was activated
      // before this call. Explicit invocations are left alone here so that
      // invoking Glic at an open panel does not take focus from the page.
      // TODO(b/594438480): Audit GlicInvokeOptions callers and honor
      // `focus_on_show` here for every invocation source.
      if (auto* active_embedder = GetActiveEmbedderForKey(new_key)) {
        active_embedder->Focus();
      }
    }
    return {.turn_id_delivered = turn_id_delivered};
  }

  const bool arm_waiting = native_fre_controller_.ResolveForShow(options);

  instance_metrics().OnWillShow(options, conversation_id().has_value());

  if (!IsActiveEmbedder(new_key)) {
    DeactivateCurrentEmbedder();
    // Ensure that there is a WebContents for the embedder to use.
    EnsureHostAwake();
    offscreen_rendering_controller_.Stop();
    GlicUiEmbedder* embedder = CreateActiveEmbedder(options);
    CHECK(embedder);
    host_.SetDelegate(embedder->GetHostEmbedderDelegate());
    SetActiveEmbedderAndNotifyVisibilityChange(new_key);
  }

  MaybeWarmZeroStateSuggestions(options.invocation_source);

  // Re-fetch the active embedder rather than caching a raw pointer across
  // synchronous notifications that may deactivate or destroy the embedder.
  GlicUiEmbedder* embedder_to_show = GetActiveEmbedderForKey(new_key);
  if (!embedder_to_show) {
    return {};
  }

  native_fre_controller_.OnShowingActive(options, arm_waiting);

  const bool turn_id_delivered = MaybeShowHostUi(
      *embedder_to_show, options.invocation_source, options.prompt_suggestion,
      options.fre_override, options.turn_id);

  if (instance_metrics().MarkShownAndCheckIfFirstTime(new_key)) {
    instance_metrics().OnOpen(options.invocation_source, options);
    tabs::TabInterface* tab = GetTabFromEmbedderKey(new_key);
    if (!tab) {
      tab = GetSharingManagerInternal().GetFocusedTabData().focus();
    }
    service_->OnInstanceInvoked(options.invocation_source,
                                GetUkmSourceIdForTab(tab));
    if (coordinator_delegate_ && !suppress_activation_report_) {
      coordinator_delegate_->OnInvoked(options.invocation_source);
    }
  } else {
    native_fre_controller_.OnReshownActive();
  }

  // MaybeShowHostUi() or OnInvoked() may also deactivate or destroy the
  // embedder, so re-fetch before calling Show().
  embedder_to_show = GetActiveEmbedderForKey(new_key);
  if (!embedder_to_show) {
    return {.turn_id_delivered = turn_id_delivered};
  }

  embedder_to_show->Show(options);
  host_.SetWebContentsVisibilityOverride(std::nullopt);
  // WARNING: Show() may result in deleting the embedder! Check if the embedder
  // is still active before calling Focus().
  if (options.focus_on_show) {
    if (auto* active_embedder = GetActiveEmbedderForKey(new_key)) {
      active_embedder->Focus();
    }
  }
  return {.turn_id_delivered = turn_id_delivered};
}

void GlicInstanceImpl::Detach(tabs::TabInterface& tab) {
  CHECK(GlicEnabling::IsLiveAndFloatyEnabledForProfile(profile_))
      << "Detach called when floaty is disabled by provider or flags.";
  instance_metrics_.OnDetach();
  auto show_options =
      ShowOptions::ForFloating(tab.GetHandle(), interaction_mode_);
  show_options.invocation_source = mojom::InvocationSource::kDetachAttachButton;
  show_options.focus_on_show = true;
  Show(show_options);
  Close(SidePanelEmbedderKey(tab),
        {.suppress_animations =
             base::FeatureList::IsEnabled(kGlicSuppressAnimationsOnDetach)});
}

void GlicInstanceImpl::Attach(tabs::TabHandle tab) {
  tabs::TabInterface* tab_to_attach_to = tab.Get();
  if (base::FeatureList::IsEnabled(features::kGlicOrphanedReattachment) &&
      !tab_to_attach_to) {
    // No source tab given. Activate the first side panel embedder.
    for (const auto& [key, entry] : embedders_) {
      if (auto* sp_key = std::get_if<SidePanelEmbedderKey>(&key)) {
        tab_to_attach_to = &sp_key->tab.get();
        break;
      }
    }
  }

  if (!tab_to_attach_to) {
    DLOG(ERROR) << "Attach called with no valid tab and no fallback available.";
    return;
  }

  if (auto* contents = tab_to_attach_to->GetContents()) {
    if (auto* delegate = contents->GetDelegate()) {
      delegate->ActivateContents(contents);
    }
  }
  auto show_options = ShowOptions::ForSidePanel(*tab_to_attach_to);
  show_options.invocation_source = mojom::InvocationSource::kDetachAttachButton;
  Show(show_options);
}

void GlicInstanceImpl::AcceptNativeFre() {
  daisy_chaining_suppression_state_ = DaisyChainingSuppressionState::kUnlocked;
  native_fre_controller_.OnNativeFreAccepted();
  instance_metrics_.OnNativeFreAccepted();
  // Before CompleteOnboarding(), so the FRE attempt is still unconsented and
  // ends as kAccepted rather than kAcceptedElsewhere on the next close.
  instance_metrics_.OnOnboardingCompleted();
  service_->provider_spec().GetFreStore().CompleteOnboarding(profile_);
  host_.ReloadIfNeeded();
}

void GlicInstanceImpl::Close(EmbedderKey key, const CloseOptions& options) {
  TRACE_EVENT("glic", "GlicInstanceImpl::Close");
  VLOG(1) << "Glic [InstanceImpl] Close, id=" << id_.value();
  auto* entry = GetEmbedderEntry(key);
  if (!entry || !entry->embedder) {
    return;
  }

  // May delete this.
  CloseInternal(key, *entry, options);
}

void GlicInstanceImpl::CloseInternal(EmbedderKey key,
                                     EmbedderEntry& entry,
                                     const CloseOptions& options) {
  OnEmbedderClosed(key);
  if (entry.embedder) {
    // May delete this.
    entry.embedder->Close(options);
  }
}

void GlicInstanceImpl::OnEmbedderClosed(EmbedderKey key) {
  native_fre_controller_.OnEmbedderClosed(IsActiveEmbedder(key));
  if (auto* entry = GetEmbedderEntry(key)) {
    entry->had_focus_on_tab_deactivation = false;
  }
  if (instance_metrics_.ResetShownState(key)) {
    instance_metrics_.OnClose(IsActiveEmbedder(key));
  }
}

GlicUiEmbedder* GlicInstanceImpl::GetEmbedderForTab(tabs::TabInterface* tab) {
  return GetEmbedderForKey(GetEmbedderKeyForTab(tab));
}

EmbedderKey GlicInstanceImpl::GetEmbedderKeyForTab(
    tabs::TabInterface* tab) const {
  return SidePanelEmbedderKey(tab);
}

bool GlicInstanceImpl::ContextAccessIndicatorEnabled() {
  return host().IsContextAccessIndicatorEnabled();
}

GlicUiEmbedder* GlicInstanceImpl::GetEmbedderForKey(EmbedderKey key) {
  if (auto* entry = GetEmbedderEntry(key)) {
    return entry->embedder.get();
  }
  return nullptr;
}

GlicInstanceImpl::EmbedderEntry* GlicInstanceImpl::GetEmbedderEntry(
    EmbedderKey key) {
  auto it = embedders_.find(key);
  if (it != embedders_.end()) {
    return &it->second;
  }
  return nullptr;
}

GlicSharingManagerInternal& GlicInstanceImpl::GetSharingManagerInternal() {
  return sharing_manager_coordinator_.GetActiveSharingManager();
}

GlicPinCandidateProvider& GlicInstanceImpl::pin_candidate_provider() {
  return sharing_manager_coordinator_.pin_candidate_provider();
}

void GlicInstanceImpl::CloseInstanceAndShutdown() {
  VLOG(1) << "Glic [InstanceImpl] CloseInstanceAndShutdown, id=" << id_.value();
  // Subscribers may end an experimental triggering session synchronously;
  // nothing about this instance's removal should be re-evaluated mid-teardown.
  experimental_triggering_session_subscription_ = {};
  native_fre_controller_.Reset();
  web_tabs_.clear();
  will_be_destroyed_callbacks_.Notify(this);

  SetAwaitingResponse(false);

  if (actor_task_manager_) {
    // We have to do this here before the ActorKeyedService is shutdown.
    actor_task_manager_->CancelTask();
  }
}

void GlicInstanceImpl::RegisterConversation(
    glic::mojom::ConversationInfoPtr info,
    mojom::WebClientHandler::RegisterConversationCallback callback) {
  instance_metrics_.OnRegisterConversation(info->conversation_id);

  if (!conversation_info_->conversation_id.empty() &&
      conversation_info_->conversation_id != info->conversation_id) {
    std::move(callback).Run(mojom::RegisterConversationErrorReason::
                                kInstanceAlreadyHasConversationId);
    return;
  }

  conversation_info_ = std::move(info);
  NotifyInstanceChanged();
  conversation_info_changed_callback_list_.Notify(*conversation_info_);

  // TODO(b/561944228): CriticalActionService needs conversation_id, this is a
  // temporary solution while b/494212836 is in place; remove once fixed.
  if (actor_task_manager_) {
    actor_task_manager_->OnConversationRegistered(
        conversation_info_->conversation_id);
  }

  observers_.Notify(&GlicInstanceObserver::OnInstanceConversationRegistered,
                    *this);
  std::move(callback).Run(std::nullopt);
}

void GlicInstanceImpl::CreateTab(
    const ::GURL& url,
    bool open_in_background,
    const std::optional<int32_t>& window_id,
    glic::mojom::WebClientHandler::CreateTabCallback callback,
    bool show_side_panel) {
  instance_metrics_.OnCreateTab();
  auto* active_embedder = GetActiveEmbedder();
  bool embedder_has_focus = active_embedder && active_embedder->HasFocus();

  tabs::TabInterface* source_tab = nullptr;
  if (active_embedder_key_.has_value()) {
    source_tab = GetTabFromEmbedderKey(active_embedder_key_.value());
  }

  const bool is_tutorial_marketing_url =
      IsTutorialMarketingUrl(url, service_->provider_spec());
  const bool is_onboarding = !GlicEnabling::HasConsentedForProfile(profile_) &&
                             !is_tutorial_marketing_url;

  base::AutoReset<bool> auto_reset(&is_creating_tab_from_glic_panel_link_click_,
                                   true);
  tabs::TabInterface* created_tab = service_->CreateTab(
      url, open_in_background || is_onboarding, window_id, std::move(callback));

  // Prevent links clicked inside the side panel during the onboarding from
  // being daisy chained.
  if (is_onboarding) {
    return;
  }

  // TODO(b/501276046): Figure out how to ensure that instance helper is
  // initialized when we get to this point.
  if (!created_tab || !GlicInstanceHelper::From(created_tab)) {
    instance_metrics_.OnDaisyChain(DaisyChainSource::kGlicContents,
                                   /*success=*/false, nullptr, source_tab);
    return;
  }

  const bool pin_on_bind = service_->provider_spec().PinOnBindEnabled();

  // If showing the side panel is not requested, we only bind the tab.
  if (!show_side_panel) {
    BindTab(created_tab, GlicPinTrigger::kDaisyChain, pin_on_bind);
  } else if (base::FeatureList::IsEnabled(
                 kGlicBindOnlyForDaisyChainingFromFloatingUi) &&
             IsDetached()) {
    // If the floating UI is active and the feature flag is enabled, bind the
    // tab and keep focus on the floating UI.
    BindTab(created_tab, GlicPinTrigger::kDaisyChain, pin_on_bind);
    if (embedder_has_focus) {
      GetActiveEmbedder()->Focus();
    }
  } else {
    SidePanelShowOptions side_panel_options{*created_tab};
    side_panel_options.suppress_opening_animation = true;
    side_panel_options.prefer_peek = !is_tutorial_marketing_url;
    side_panel_options.pin_on_bind = pin_on_bind;
    auto show_options = ShowOptions{side_panel_options};
    show_options.invocation_source =
        mojom::InvocationSource::kDaisyChainOnFollowLink;
    Show(show_options);
  }
  instance_metrics_.OnDaisyChain(DaisyChainSource::kGlicContents,
                                 /*success=*/true, created_tab, source_tab);
}

void GlicInstanceImpl::CreateZeroStateSuggestionsHandler(
    mojo::PendingReceiver<mojom::ZeroStateSuggestionsHandler> receiver) {
  if (zero_state_suggestions_manager_) {
    zero_state_suggestions_manager_->Bind(std::move(receiver));
  }
}

void GlicInstanceImpl::CreateGeminiEnterpriseHandler(
    mojo::PendingReceiver<mojom::GeminiEnterpriseHandler> receiver) {
  if (!gemini_enterprise_manager_) {
    gemini_enterprise_manager_ =
        std::make_unique<GlicGeminiEnterpriseManager>(profile_);
  }
  gemini_enterprise_manager_->Bind(std::move(receiver));
}

void GlicInstanceImpl::PrepareForOpen() {
  // TODO(crbug.com/444463509): Update this when we have per-instance
  // sharing managers set up without auto-focus.
  auto* active_web_contents =
      GetSharingManagerInternal().GetFocusedTabData().focus()
          ? GetSharingManagerInternal()
                .GetFocusedTabData()
                .focus()
                ->GetContents()
          : nullptr;
  ContextualCueingService* contextual_cueing_service =
      ContextualCueingServiceFactory::GetForProfile(profile_);
  if (contextual_cueing_service && active_web_contents &&
      GlicEnabling::HasConsentedForProfile(profile_)) {
    contextual_cueing_service->PrepareToFetchContextualGlicZeroStateSuggestions(
        active_web_contents);
  }
}

void GlicInstanceImpl::OnUserInputSubmitted(mojom::WebClientMode mode,
                                            mojom::PromptType /*prompt_type*/) {
  last_prompt_submission_time_ = base::TimeTicks::Now();
  has_input_submitted_in_current_web_client_ = true;
  daisy_chaining_suppression_state_ = DaisyChainingSuppressionState::kUnlocked;
  tabs::TabInterface* tab =
      GetSharingManagerInternal().GetFocusedTabData().focus();
  // TODO(harringtond): The only subscriber to this event is the tab underline
  // controller and I think it makes more sense for it to get that signal from
  // sharing manager instead of going through the keyed service.
  service_->OnUserInputSubmitted(mode, GetUkmSourceIdForTab(tab));
}

void GlicInstanceImpl::OnConversationStatusChanged(
    mojom::ConversationStatusPtr status,
    Host::InstanceDelegate::ConversationStatusSource source) {
  if (!status) {
    return;
  }
  instance_metrics_.OnConversationStatusChanged(status->which());
  SetAwaitingResponse(status->is_responding());
  if (source == Host::InstanceDelegate::ConversationStatusSource::kExplicit) {
    observers_.Notify(
        &GlicInstanceObserver::OnInstanceConversationStatusChanged, *this,
        *status);
  }
}

void GlicInstanceImpl::OnResponseStarted() {
  observers_.Notify(&GlicInstanceObserver::OnInstanceResponseStarted, *this);
}

void GlicInstanceImpl::OnResponseStopped(mojom::ResponseStopCause cause) {
  service_->OnResponseStopped(cause);
  observers_.Notify(&GlicInstanceObserver::OnInstanceResponseStopped, *this,
                    cause);
}

void GlicInstanceImpl::OnInteractionModeChange(mojom::WebClientMode new_mode) {
  interaction_mode_ = new_mode;
  instance_metrics_.SetWebClientMode(new_mode);
  sharing_manager_coordinator_.UpdateState(GetPanelState()->kind,
                                           interaction_mode_);
  ContextAccessIndicatorChanged(host().IsContextAccessIndicatorEnabled());
}

void GlicInstanceImpl::UnbindEmbedder(EmbedderKey key,
                                      InstanceRemovalReason removal_reason) {
  instance_metrics_.OnUnbindEmbedder(key);
  tabs::TabInterface* tab = GetTabFromEmbedderKey(key);

  if (tab) {
    auto tab_handle = tab->GetHandle();
    std::optional<GlicPinnedTabUsage> usage =
        GetSharingManagerInternal().GetPinnedTabUsage(tab_handle);
    // If the conversation hasn't had a turn since the tab was pinned and the
    // tab was not manually pinned, then we will unpin the tab. While an
    // experimental triggering session is active the unpin is deferred to the
    // end of the session instead, so unbinding the panel neither drops the
    // actuation target tab nor lets the instance be removed mid-session.
    if (base::FeatureList::IsEnabled(kGlicUnpinOnUnbindIfUnused) && usage &&
        usage->pin_event.trigger != GlicPinTrigger::kRestore &&
        usage->Unused() && !usage->IsExplicitlyPinnedByUser() &&
        !(experimental_triggering_manager_ &&
          experimental_triggering_manager_->DeferUnusedTabUnpinOnUnbind(
              tab_handle))) {
      GetSharingManagerInternal().UnpinTabs({tab_handle});
    }

    if (auto* helper = GlicInstanceHelper::From(tab)) {
      helper->SetBoundInstance(nullptr);
    }
  }

  if (auto* entry = GetEmbedderEntry(key)) {
    CloseInternal(key, *entry, {.suppress_animations = true});
  }

  MaybeDeactivateEmbedder(key);
  const bool removed_embedder = embedders_.erase(key) > 0;

  if (tab_group_binding_ && GetEmbedderBoundTabs().empty()) {
    UnbindTabGroup();
  }

  NotifyVisibilityChange();

  UpdateFloatingPanelCanAttach();

  if (removed_embedder) {
    MaybeScheduleEmbedderlessHibernation();
  }

  MaybeRemoveInstance(removal_reason);

  if (tab && tab_group_binding_) {
    EnsureTabNotInGroup(tab, tab_group_binding_->id);
  }
}

void GlicInstanceImpl::UnbindTab(tabs::TabInterface* tab) {
  std::vector<EmbedderKey> keys_to_unbind;
  for (const auto& [key, entry] : embedders_) {
    if (GetTabFromEmbedderKey(key) == tab) {
      keys_to_unbind.push_back(key);
    }
  }
  for (const auto& key : keys_to_unbind) {
    UnbindEmbedder(key);
  }
}

Host& GlicInstanceImpl::host() {
  return host_;
}

void GlicInstanceImpl::AttachWebTab(WebHostId web_host_id,
                                    tabs::TabInterface* tab,
                                    bool is_active) {
  CHECK(tab);
  const bool had_active_web_tab = HasActiveWebTab();
  web_tabs_[web_host_id] =
      WebTabEntry{.tab_handle = tab->GetHandle(), .is_active = is_active};

  if (GetSharingManagerInternal().IsTabPinned(tab->GetHandle())) {
    GetSharingManagerInternal().UnpinTabs({tab->GetHandle()},
                                          GlicUnpinTrigger::kUnknown);
  }

  remove_blank_instance_timer_.Stop();

  if (is_active) {
    NotifyInstanceActivationChanged(true);
  } else {
    UpdateActivationState();
  }

  if (had_active_web_tab != HasActiveWebTab()) {
    NotifyWebTabVisibilityChanged();
  }
}

void GlicInstanceImpl::DetachWebTab(WebHostId web_host_id,
                                    GlicWebHost::DetachReason reason) {
  auto it = web_tabs_.find(web_host_id);
  if (it == web_tabs_.end()) {
    return;
  }

  const bool had_active_web_tab = HasActiveWebTab();
  web_tabs_.erase(it);
  UpdateActivationState();

  if (had_active_web_tab != HasActiveWebTab()) {
    NotifyWebTabVisibilityChanged();
  }

  if (!HasAttachedWebTabs()) {
    if (IsBlankAndUncommitted() &&
        reason != GlicWebHost::DetachReason::kBackForwardCache) {
      CleanupDetachedBlankWebInstance();
    } else {
      MaybeRemoveInstance(InstanceRemovalReason::kUnbound);
    }
  }
}

void GlicInstanceImpl::CleanupDetachedBlankWebInstance() {
  if (HasAttachedWebTabs() || !IsBlankAndUncommitted()) {
    return;
  }
  if (embedders_.empty()) {
    if (GetSharingManagerInternal().GetNumPinnedTabs() > 0) {
      GetSharingManagerInternal().UnpinAllTabs(
          GlicUnpinTrigger::kInstanceDestruction);
    }
    MaybeRemoveInstance(InstanceRemovalReason::kBlankInstanceClosed);
  } else if (!IsShowing()) {
    remove_blank_instance_timer_.Start(
        FROM_HERE, kRemoveBlankInstanceDelay.Get(), this,
        &GlicInstanceImpl::MaybeRemoveBlankInstanceOnClose);
  }
}

base::CallbackListSubscription
GlicInstanceImpl::RegisterInstanceWillBeDestroyed(base::OnceClosure callback) {
  return RegisterWillBeDestroyed(
      base::IgnoreArgs<GlicInstance*>(std::move(callback)));
}

bool GlicInstanceImpl::SwitchWebTabConversation(
    GlicWebHost& web_host,
    std::optional<std::string> conversation_id,
    std::optional<std::string> title,
    std::optional<std::string> turn_id) {
  if (!coordinator_delegate_) {
    return false;
  }
  return coordinator_delegate_->SwitchWebTabConversation(
      *this, web_host, std::move(conversation_id), std::move(title),
      std::move(turn_id));
}

bool GlicInstanceImpl::RegisterWebTabConversation(
    GlicWebHost& web_host,
    std::string conversation_id,
    std::optional<std::string> title,
    std::optional<std::string> turn_id) {
  if (!coordinator_delegate_) {
    return false;
  }
  return coordinator_delegate_->RegisterWebTabConversation(
      *this, web_host, std::move(conversation_id), std::move(title),
      std::move(turn_id));
}

bool GlicInstanceImpl::IsActiveSidePanelShowingForTab(
    const tabs::TabInterface& tab) const {
  return coordinator_delegate_ &&
         coordinator_delegate_->IsActiveSidePanelShowingForTab(tab);
}

void GlicInstanceImpl::SetWebTabActive(WebHostId web_host_id, bool is_active) {
  auto it = web_tabs_.find(web_host_id);
  if (it == web_tabs_.end() || it->second.is_active == is_active) {
    return;
  }

  const bool had_active_web_tab = HasActiveWebTab();
  it->second.is_active = is_active;

  if (is_active) {
    NotifyInstanceActivationChanged(true);
  } else {
    UpdateActivationState();
  }

  if (had_active_web_tab != HasActiveWebTab()) {
    NotifyWebTabVisibilityChanged();
  }
}

bool GlicInstanceImpl::HasAttachedWebTabs() const {
  return !web_tabs_.empty();
}

bool GlicInstanceImpl::HasActiveWebTab() const {
  return std::ranges::any_of(
      web_tabs_, [](const auto& pair) { return pair.second.is_active; });
}

std::vector<tabs::TabHandle> GlicInstanceImpl::GetWebTabHandles() const {
  std::vector<tabs::TabHandle> handles;
  for (const auto& [id, entry] : web_tabs_) {
    if (entry.tab_handle.Get() &&
        !std::ranges::contains(handles, entry.tab_handle)) {
      handles.push_back(entry.tab_handle);
    }
  }
  return handles;
}

void GlicInstanceImpl::SendAdditionalContext(
    mojom::AdditionalContextPtr context) {
  host_.NotifyAdditionalContext(std::move(context));
}

void GlicInstanceImpl::NotifyDataTransferActionsBlocked(
    mojom::DataTransferActionsBlockedNoticePtr notice) {
  host_.NotifyDataTransferActionsBlocked(std::move(notice));
}

void GlicInstanceImpl::FocusIfActive() {
  if (!IsActive()) {
    return;
  }
  if (auto* embedder = GetActiveEmbedder()) {
    embedder->Focus();
  }
}

void GlicInstanceImpl::NotifyActorTaskListRowClicked(int32_t task_id) {
  host_.NotifyActorTaskListRowClicked(task_id);
}

const InstanceId& GlicInstanceImpl::id() const {
  return id_;
}

void GlicInstanceImpl::SetIdForRestoration(InstanceId id) {
  id_ = id;
}

base::CallbackListSubscription GlicInstanceImpl::RegisterWillBeDestroyed(
    DestructionCallback callback) {
  return will_be_destroyed_callbacks_.Add(std::move(callback));
}

base::CallbackListSubscription
GlicInstanceImpl::AddConversationInfoChangedCallback(
    base::RepeatingCallback<void(const mojom::ConversationInfo&)> callback) {
  return conversation_info_changed_callback_list_.Add(std::move(callback));
}

void GlicInstanceImpl::CancelTask() {
  if (actor_task_manager_) {
    actor_task_manager_->CancelTask();
  }
}

bool GlicInstanceImpl::IsInvoking() const {
  if (coordinator_delegate_) {
    return coordinator_delegate_->IsInvoking(this);
  }
  return false;
}

void GlicInstanceImpl::CancelInvoke() {
  if (coordinator_delegate_) {
    coordinator_delegate_->CancelInvoke(this, GlicInvokeError::kCancelled);
  }
}

GlicActorTaskManager* GlicInstanceImpl::GetActorTaskManager() {
  return actor_task_manager_.get();
}

GlicExperimentalTriggeringManager*
GlicInstanceImpl::GetExperimentalTriggeringManager() {
  return experimental_triggering_manager_.get();
}

GlicSharingManager* GlicInstanceImpl::GetSharingManager() {
  return &GetSharingManagerInternal();
}

void GlicInstanceImpl::UpdateSkillPreviews(
    std::optional<tabs::TabInterface*> updated_tab) {
  skills_manager().UpdateSkillPreviews(updated_tab);
}

void GlicInstanceImpl::SetHiddenInitializing(bool initializing) {
  offscreen_rendering_controller_.SetHiddenInitializing(initializing);
}

void GlicInstanceImpl::OnActuatingChanged(bool actuating) {
  UpdateAwaitingResponseTimeoutTimer();
  offscreen_rendering_controller_.UpdateState();
}

void GlicInstanceImpl::SetAwaitingResponse(bool awaiting_response) {
  const bool changed = awaiting_response_.get() != awaiting_response;
  awaiting_response_.Set(awaiting_response);
  // Always refresh the safety window on repeated `kResponding` updates so a
  // multi-step turn does not expire early.
  UpdateAwaitingResponseTimeoutTimer();
  if (!changed) {
    return;
  }
  offscreen_rendering_controller_.UpdateState();
}

void GlicInstanceImpl::UpdateAwaitingResponseTimeoutTimer() {
  if (*awaiting_response_ && !IsActuating()) {
    awaiting_response_timeout_timer_.Start(
        FROM_HERE, kAwaitingResponseTimeout,
        base::BindOnce(&GlicInstanceImpl::SetAwaitingResponse,
                       base::Unretained(this), false));
  } else {
    awaiting_response_timeout_timer_.Stop();
  }
}

void GlicInstanceImpl::OnExperimentalTriggeringSessionChanged(bool active) {
  offscreen_rendering_controller_.UpdateState();
  // A blank instance whose side panel was closed during the session was kept
  // alive by MaybeRemoveBlankInstanceOnClose(); re-evaluate it now. Tabs whose
  // unpin was deferred by UnbindEmbedder() are unpinned by the manager, which
  // reaches MaybeRemoveInstance() through OnTabPinningStatusEvent().
  if (!active && !HasActiveEmbedder()) {
    MaybeRemoveBlankInstanceOnClose();
  }
}

content::WebContents* GlicInstanceImpl::GetOffscreenRenderingContents() const {
  return host_.web_client_contents();
}

content::Visibility GlicInstanceImpl::GetExpectedVisibility() const {
  return host_.web_contents_visibility();
}

void GlicInstanceImpl::FetchZeroStateSuggestions(
    bool is_first_run,
    std::optional<std::vector<std::string>> supported_tools,
    mojom::WebClientHandler::GetZeroStateSuggestionsForFocusedTabCallback
        callback) {
  // TODO(crbug.com/444463509): Update this when we have per-instance
  // sharing managers set up without auto-focus.
  auto* active_web_contents =
      GetSharingManagerInternal().GetFocusedTabData().focus()
          ? GetSharingManagerInternal()
                .GetFocusedTabData()
                .focus()
                ->GetContents()
          : nullptr;

  ContextualCueingService* contextual_cueing_service =
      ContextualCueingServiceFactory::GetForProfile(profile_);

  if (contextual_cueing_service && active_web_contents && IsShowing()) {
    auto suggestions = mojom::ZeroStateSuggestions::New();
    suggestions->tab_id = GetTabId(active_web_contents);
    suggestions->url = active_web_contents->GetLastCommittedURL();
    contextual_cueing_service
        ->GetContextualGlicZeroStateSuggestionsForFocusedTab(
            active_web_contents, is_first_run, supported_tools,
            mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                base::BindOnce(&GlicInstanceImpl::OnZeroStateSuggestionsFetched,
                               weak_ptr_factory_.GetWeakPtr(),
                               std::move(suggestions), std::move(callback)),
                std::vector<std::string>({})));

  } else {
    std::move(callback).Run(nullptr);
  }
}

void GlicInstanceImpl::OnZeroStateSuggestionsFetched(
    mojom::ZeroStateSuggestionsPtr suggestions,
    mojom::WebClientHandler::GetZeroStateSuggestionsForFocusedTabCallback
        callback,
    std::vector<std::string> returned_suggestions) {
  std::vector<mojom::SuggestionContentPtr> output_suggestions;
  for (const std::string& suggestion_string : returned_suggestions) {
    output_suggestions.push_back(
        mojom::SuggestionContent::New(suggestion_string));
  }
  suggestions->suggestions = std::move(output_suggestions);

  std::move(callback).Run(std::move(suggestions));
}

std::optional<std::string> GlicInstanceImpl::conversation_id() const {
  if (!conversation_info_->conversation_id.empty()) {
    return conversation_info_->conversation_id;
  }
  return std::nullopt;
}

std::string GlicInstanceImpl::conversation_title() const {
  return conversation_info_->conversation_title;
}

std::optional<int> GlicInstanceImpl::task_id() const {
  return actor_task_manager_ ? actor_task_manager_->current_task_id()
                             : std::nullopt;
}

std::optional<mojom::InvocationSource>
GlicInstanceImpl::GetInitialInvocationSource() const {
  return instance_metrics_.initial_invocation_source();
}

std::vector<raw_ptr<tabs::TabInterface>>
GlicInstanceImpl::GetEmbedderBoundTabs() const {
  std::vector<raw_ptr<tabs::TabInterface>> tabs;
  for (const auto& [key, entry] : embedders_) {
    if (tabs::TabInterface* tab = GetTabFromEmbedderKey(key)) {
      tabs.push_back(tab);
    }
  }
  return tabs;
}

std::vector<raw_ptr<tabs::TabInterface>> GlicInstanceImpl::GetBoundTabs()
    const {
  std::vector<raw_ptr<tabs::TabInterface>> tabs = GetEmbedderBoundTabs();
  for (const auto& [id, entry] : web_tabs_) {
    tabs::TabInterface* tab = entry.tab_handle.Get();
    if (tab && !std::ranges::contains(tabs, tab)) {
      tabs.push_back(tab);
    }
  }
  return tabs;
}

std::optional<Target::Surface> GlicInstanceImpl::GetLastActiveSurface() const {
  auto key_to_surface = [](const EmbedderKey& key) {
    return std::visit(absl::Overload{[](const SidePanelEmbedderKey& sp_key) {
                                       return Target::Surface(ExistingTab{
                                           sp_key.tab->GetHandle()});
                                     },
                                     [](const FloatingEmbedderKey&) {
                                       return Target::Surface(Floating());
                                     }},
                      key);
  };
  if (active_embedder_key_.has_value()) {
    return key_to_surface(*active_embedder_key_);
  }
  if (embedders_.empty()) {
    // A side panel closed and unbound during an experimental triggering
    // session leaves its tab pinned (DeferUnusedTabUnpinOnUnbind). That tab is
    // still the conversation's surface: later turns continue on it rather than
    // opening a new tab.
    if (experimental_triggering_manager_) {
      if (tabs::TabInterface* tab =
              experimental_triggering_manager_->GetLastDeferredUnpinTab()) {
        return Target::Surface(ExistingTab{tab->GetHandle()});
      }
    }
    return std::nullopt;
  }

  auto most_recent = std::max_element(
      embedders_.begin(), embedders_.end(), [](const auto& a, const auto& b) {
        return a.second.last_active_time < b.second.last_active_time;
      });
  return key_to_surface(most_recent->first);
}

base::ScopedClosureRunner GlicInstanceImpl::SuppressAutomaticActivation() {
  ++automatic_activation_suppression_count_;
  return base::ScopedClosureRunner(base::BindOnce(
      [](base::WeakPtr<GlicInstanceImpl> self) {
        if (self) {
          CHECK_GT(self->automatic_activation_suppression_count_, 0);
          --self->automatic_activation_suppression_count_;
        }
      },
      weak_ptr_factory_.GetWeakPtr()));
}

glic::mojom::ConversationInfoPtr GlicInstanceImpl::GetConversationInfo() const {
  return conversation_info_->Clone();
}

bool GlicInstanceImpl::IsAutomaticActivationSuppressed() const {
  return automatic_activation_suppression_count_ > 0;
}

// Automatic activation should be suppressed if a floating embedder is active.
// The floating UI is a more deliberate user choice, and we don't want a
// tab switch to unexpectedly close the floating UI.
bool GlicInstanceImpl::ShouldDoAutomaticActivation() const {
  if (is_in_show_ || IsAutomaticActivationSuppressed() ||
      IsAnyBrowserLockedFullscreen()) {
    return false;
  }
  return !active_embedder_key_.has_value() ||
         !std::holds_alternative<FloatingEmbedderKey>(
             active_embedder_key_.value());
}

void GlicInstanceImpl::OnBrowserActivated(BrowserWindowInterface* browser) {
  if (!ShouldDoAutomaticActivation()) {
    return;
  }
  tabs::TabInterface* active_tab =
      TabListInterface::From(browser)->GetActiveTab();
  if (!active_tab) {
    return;
  }
  EmbedderKey key = SidePanelEmbedderKey(active_tab);
  if (auto* entry = GetEmbedderEntry(key)) {
    if (entry->embedder && entry->embedder->IsShowing()) {
      SidePanelShowOptions side_panel_options{*active_tab};
      if (auto* coordinator = GlicSidePanelCoordinator::GetForTab(active_tab)) {
        side_panel_options.prefer_peek =
            coordinator->state() == GlicSidePanelCoordinator::State::kPeek;
      }
      ShowOptions show_options{side_panel_options};
      show_options.invocation_source = mojom::InvocationSource::kReshowInactive;
      show_options.propagate_to_group = false;
      // Focusing a window isn't the user showing Glic.
      base::AutoReset<bool> suppress_report(&suppress_activation_report_, true);
      Show(show_options);
    }
  }
}

GlicUiEmbedder* GlicInstanceImpl::GetActiveEmbedder() {
  if (!active_embedder_key_.has_value()) {
    return nullptr;
  }
  auto it = embedders_.find(active_embedder_key_.value());
  if (it != embedders_.end()) {
    return it->second.embedder.get();
  }
  return nullptr;
}

GlicUiEmbedder* GlicInstanceImpl::GetActiveEmbedderForKey(EmbedderKey key) {
  if (!IsActiveEmbedder(key)) {
    return nullptr;
  }
  return GetActiveEmbedder();
}

void GlicInstanceImpl::DeactivateCurrentEmbedder() {
  auto* old_embedder = GetActiveEmbedder();
  if (!old_embedder) {
    ClearActiveEmbedderAndNotifyVisibilityChange();
    return;
  }

  EmbedderKey key = active_embedder_key_.value();
  const bool had_focus = old_embedder->HasFocus();

  auto* entry = GetEmbedderEntry(key);
  CHECK(entry);
  // Avoid Use-After-Free.
  host_.SetDelegate(&empty_embedder_delegate_);

  entry->embedder = old_embedder->CreateInactiveEmbedder();
  ClearActiveEmbedderAndNotifyVisibilityChange();

  if (entry->embedder) {
    entry->embedder->InitializeAfterRegistration();
  } else {
    // Special case: call back to DidCloseFor if the embedder was closed by
    // deletion (eg. floating embedder).
    DidCloseFor(key, EmbedderCloseReason::kExplicitlyClosed);
  }

  // If SidePanel had focus when it was being closed, focus tab's webcontents.
  if (had_focus) {
    tabs::TabInterface* tab = GetTabFromEmbedderKey(key);
    if (tab && tab->GetContents()) {
      tab->GetContents()->Focus();
    }
  }
}

GlicUiEmbedder* GlicInstanceImpl::CreateActiveEmbedder(ShowOptions& options) {
  return std::visit(
      absl::Overload{[&](const SidePanelShowOptions& opts) {
                       return CreateActiveEmbedderForSidePanel(opts);
                     },
                     [&](const FloatingShowOptions& opts) {
                       return CreateActiveEmbedderForFloaty(opts.initial_bounds,
                                                            opts.source_tab);
                     }},
      options.embedder_options);
}

GlicUiEmbedder* GlicInstanceImpl::CreateActiveEmbedderForSidePanel(
    const SidePanelShowOptions& options) {
  tabs::TabInterface& tab = options.tab.get();
  auto& entry = BindTab(&tab, options.pin_trigger, options.pin_on_bind);
  entry.embedder = std::make_unique<GlicSidePanelUi>(profile_, tab.GetWeakPtr(),
                                                     *this, instance_metrics_);
  return entry.embedder.get();
}

GlicUiEmbedder* GlicInstanceImpl::CreateActiveEmbedderForFloaty(
    const gfx::Rect& initial_bounds,
    tabs::TabInterface::Handle source_tab) {
  CHECK(GlicEnabling::IsLiveAndFloatyEnabledForProfile(profile_));
  if (coordinator_delegate_) {
    coordinator_delegate_->OnWillCreateFloaty();
  }
  EmbedderKey key = FloatingEmbedderKey();
  auto [entry_iter, _] = embedders_.try_emplace(key);
  entry_iter->second.embedder = std::make_unique<GlicFloatingUi>(
      profile_, initial_bounds, source_tab, *this, instance_metrics_);
  return entry_iter->second.embedder.get();
}

void GlicInstanceImpl::ShowInactiveSidePanelEmbedderFor(
    const SidePanelShowOptions& options) {
  tabs::TabInterface& tab = options.tab.get();
  CHECK(!IsActiveEmbedder(SidePanelEmbedderKey(tab)))
      << "ShowInactiveSidePanelEmbedderFor called for active embedder. "
         "Converting an active embedder to an inactive one needs to be done "
         "with DeactivateCurrentEmbedder.";
  auto& entry = BindTab(&tab, options.pin_trigger, options.pin_on_bind);
  entry.embedder =
      GlicInactiveSidePanelUi::CreateForBackgroundTab(tab.GetWeakPtr(), *this);
  entry.embedder->Show(ShowOptions(options));
}

void GlicInstanceImpl::SetActiveEmbedderAndNotifyVisibilityChange(
    std::optional<EmbedderKey> new_key) {
  maybe_activate_foreground_embedder_timer_.Stop();

  bool notify_panel_newly_shown = false;
  if (new_key != active_embedder_key_) {
    notify_panel_newly_shown =
        new_key.has_value() && !suppress_activation_report_;
    active_embedder_activation_reported_ = notify_panel_newly_shown;
  }
  active_embedder_key_ = new_key;
  if (active_embedder_key_.has_value()) {
    UpdateLastActiveTime(active_embedder_key_.value());
  }
  UpdatePanelState();
  sharing_manager_coordinator_.UpdateState(GetPanelState()->kind,
                                           interaction_mode_);
  NotifyVisibilityChange(notify_panel_newly_shown);
  if (active_embedder_key_.has_value()) {
    host_.OnPanelSizeChanged();
  }
}

void GlicInstanceImpl::UpdateLastActiveTime(EmbedderKey key) {
  auto it = embedders_.find(key);
  if (it != embedders_.end()) {
    it->second.last_active_time = base::Time::Now();
  }
}

void GlicInstanceImpl::ClearActiveEmbedderAndNotifyVisibilityChange() {
  if (active_embedder_key_.has_value()) {
    active_embedder_key_.reset();
    active_embedder_activation_reported_ = false;
    embedder_has_focus_ = false;
    UpdatePanelState();
    NotifyVisibilityChange();
    host().PanelWasClosed();
#if !BUILDFLAG(IS_ANDROID)
    // KeyedService lookups are illegal once profile destruction has started.
    if (!profile_->ShutdownStarted()) {
      MaybeShowCriticalActionFeaturePromo();
      MaybeShowShortcutSnoozePromo();
    }
#endif  // !BUILDFLAG(IS_ANDROID)
  }
  return;
}

void GlicInstanceImpl::MaybeShowShortcutSnoozePromo() {
  if (!g_browser_process->local_state()->GetBoolean(
          prefs::kGlicLauncherEnabled)) {
    // Hotkey might not be registered, skip the promo.
    return;
  }

  // TODO(b/483455896): implement hotkey promo for android.
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* browser =
      ProfileBrowserCollection::GetForProfile(profile_)->FindTabbedBrowser();
  if (!browser) {
    // If there is no browser window open for the profile, skip the promo.
    return;
  }

  user_education::FeaturePromoParams params(
      feature_engagement::
          kIPHGlicTrustFirstOnboardingShortcutSnoozePromoFeature);
  params.body_params = l10n_util::GetStringFUTF16(
      IDS_GLIC_SHORTCUT_IPH_TEXT,
      glic::GlicLauncherConfiguration::GetToggleHotkey().GetShortcutText());

  BrowserUserEducationInterface::From(browser)->MaybeShowFeaturePromo(
      std::move(params));
#endif
}

void GlicInstanceImpl::MaybeShowCriticalActionFeaturePromo() {
#if !BUILDFLAG(IS_ANDROID)
  if (!base::FeatureList::IsEnabled(
          critical_actions::features::kCriticalActionHistory)) {
    return;
  }
  BrowserWindowInterface* browser =
      ProfileBrowserCollection::GetForProfile(profile_)->FindTabbedBrowser();
  if (!browser) {
    return;
  }
  if (auto* user_education = BrowserUserEducationInterface::From(browser)) {
    user_education->MaybeShowFeaturePromo(
        feature_engagement::kIPHCriticalActionAppMenuFeature);
  }
#endif
}

void GlicInstanceImpl::UpdateFloatingPanelCanAttach() {
  host().FloatingPanelCanAttachChanged(embedders_.size() > 1);
}

bool GlicInstanceImpl::MaybeShowHostUi(
    GlicUiEmbedder& embedder,
    mojom::InvocationSource invocation_source,
    std::optional<std::string> prompt_suggestion,
    mojom::FreOverride fre_override,
    std::optional<std::string> turn_id) {
  Host::EmbedderDelegate* delegate = embedder.GetHostEmbedderDelegate();
  if (!delegate) {
    return false;
  }
  VLOG(2) << "Glic [InstanceImpl] MaybeShowHostUi, id=" << id_.value();

  host_.SetDelegate(delegate);
  host_.ReloadIfNeeded();

  return NotifyPanelWillOpen(invocation_source, std::move(prompt_suggestion),
                             fre_override, std::move(turn_id));
}

void GlicInstanceImpl::OnBoundTabDestroyed(tabs::TabInterface* tab) {
  EmbedderKey key = GetEmbedderKeyForTab(tab);
  instance_metrics_.OnBoundTabDestroyed(tab, IsActiveEmbedder(key));
  OnEmbedderClosed(key);
  if (active_embedder_key_ == key) {
    // Closing the tab Glic was showing in counts as leaving it.
    if (BrowserWindowInterface* window = tab->GetBrowserWindowInterface()) {
      OnUserLeftPanel(*window, /*closed_by_user=*/true);
    }
    host_.SetDelegate(&empty_embedder_delegate_);
    ClearActiveEmbedderAndNotifyVisibilityChange();
  }
  const bool removed_embedder = embedders_.erase(key) > 0;

  NotifyVisibilityChange();
  UpdateFloatingPanelCanAttach();
  MaybeActivateForegroundEmbedder();
  if (removed_embedder) {
    MaybeScheduleEmbedderlessHibernation();
  }
  MaybeRemoveInstance(InstanceRemovalReason::kUnbound);
}

void GlicInstanceImpl::OnBoundTabActivated(tabs::TabInterface* tab) {
  if (!ShouldDoAutomaticActivation()) {
    if (auto* entry = GetEmbedderEntry(GetEmbedderKeyForTab(tab))) {
      entry->had_focus_on_tab_deactivation = false;
    }
    return;
  }
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&GlicInstanceImpl::OnBoundTabActivatedAsync,
                     weak_ptr_factory_.GetWeakPtr(), tab->GetWeakPtr()));
}

void GlicInstanceImpl::OnBoundTabWillDeactivate(tabs::TabInterface* tab) {
  EmbedderKey key = GetEmbedderKeyForTab(tab);
  if (auto* entry = GetEmbedderEntry(key)) {
    entry->had_focus_on_tab_deactivation =
        IsActiveEmbedder(key) && entry->embedder && entry->embedder->HasFocus();
  }
}

void GlicInstanceImpl::OnBoundTabActivatedAsync(
    base::WeakPtr<tabs::TabInterface> tab) {
  // It is possible for the tab to be deactivated between the time this async
  // task is posted and when it runs (e.g., during rapid tab switching). If the
  // tab is no longer active, we should abort to avoid erroneously showing the
  // side panel on a background tab.
  if (!tab || !tab->IsActivated()) {
    return;
  }
  EmbedderKey key = GetEmbedderKeyForTab(tab.get());
  auto* entry = GetEmbedderEntry(key);
  if (!entry) {
    return;
  }
  const bool had_focus_on_tab_deactivation =
      std::exchange(entry->had_focus_on_tab_deactivation, false);
  auto* embedder = entry->embedder.get();
  if (!embedder || !embedder->IsShowingOrBackgrounded()) {
    return;
  }

  const bool prefer_peek = ShouldPreferPeekOnTabActivation(*tab);
  const bool should_focus = ShouldRestoreFocusOnTabActivation(
      *tab, had_focus_on_tab_deactivation, prefer_peek);
  ReshowSidePanelForActivatedTab(*tab, prefer_peek, should_focus);
}

void GlicInstanceImpl::ReshowSidePanelForActivatedTab(tabs::TabInterface& tab,
                                                      bool prefer_peek,
                                                      bool focus_on_show) {
  SidePanelShowOptions side_panel_options{tab};
  side_panel_options.suppress_opening_animation = true;
  side_panel_options.prefer_peek = prefer_peek;
  side_panel_options.open_trigger = SidePanelOpenTrigger::kTabChanged;
  ShowOptions show_options{side_panel_options};
  show_options.invocation_source = mojom::InvocationSource::kReshowInactive;
  show_options.propagate_to_group = false;
  show_options.focus_on_show = focus_on_show;
  Show(show_options);
}

void GlicInstanceImpl::SwitchConversation(
    const ShowOptions& options,
    glic::mojom::ConversationInfoPtr info,
    mojom::WebClientHandler::SwitchConversationCallback callback) {
  instance_metrics_.OnSwitchFromConversation(options, active_embedder_key_);

  if (active_embedder_key_ &&
      std::holds_alternative<FloatingEmbedderKey>(*active_embedder_key_)) {
    instance_metrics_.ResetShownState(*active_embedder_key_);
  }

  if (coordinator_delegate_) {
    coordinator_delegate_->SwitchConversation(*this, options, std::move(info),
                                              std::move(callback));
  } else {
    std::move(callback).Run(mojom::SwitchConversationErrorReason::kUnknown);
  }
}

bool GlicInstanceImpl::IsActiveEmbedder(EmbedderKey key) const {
  return active_embedder_key_.has_value() &&
         active_embedder_key_.value() == key;
}

void GlicInstanceImpl::MaybeDeactivateEmbedder(EmbedderKey key) {
  if (IsActiveEmbedder(key)) {
    // TODO: Figure out what else should go into host_.PanelWasClosed() and
    // maybe call it here.
    DeactivateCurrentEmbedder();
    // Start a timer to maybe activate another embedder. This is to avoid
    // a race condition where the deactivation of an old embedder (e.g. during a
    // tab/window switch) tries to show the new embedder before the browser's
    // own tab activation logic has had a chance to run. We allow the
    // synchronous activation logic to complete, and then this timer will fire.
    // The timer is canceled if an embedder becomes active before it fires.
    // TODO(crbug.com/451667367): Find another way to do this that doesn't
    // require a timer. Spoiler alert, it might not be possible.
    maybe_activate_foreground_embedder_timer_.Start(
        FROM_HERE, base::Milliseconds(30), this,
        &GlicInstanceImpl::MaybeActivateForegroundEmbedder);
  }
}

void GlicInstanceImpl::UpdateDaisyChainingSuppressionState(
    mojom::InvocationSource invocation_source) {
  // Daisy-chaining suppression state machine:
  // - Showing via a source in `kDaisyChainingSuppressedInvocationSources` while
  //   in `kDefault` enters `kSuppressed`.
  // - Internal/implicit sources (`kUnsupported`, `kImplicitInvocationSources`)
  //   and `kDaisyChainOnFollowLink` preserve the current state.
  // - Any other explicit invocation (as well as panel interaction or prompt
  //   submission) transitions monotonically to `kUnlocked`.
  if (std::ranges::contains(kDaisyChainingSuppressedInvocationSources,
                            invocation_source)) {
    if (daisy_chaining_suppression_state_ ==
        DaisyChainingSuppressionState::kDefault) {
      daisy_chaining_suppression_state_ =
          DaisyChainingSuppressionState::kSuppressed;
    }
  } else if (invocation_source != mojom::InvocationSource::kUnsupported &&
             invocation_source !=
                 mojom::InvocationSource::kDaisyChainOnFollowLink &&
             !std::ranges::contains(kImplicitInvocationSources,
                                    invocation_source)) {
    // Unlock on explicit user invocations (preserving state for
    // internal/implicit sources or daisy-chained shows).
    daisy_chaining_suppression_state_ =
        DaisyChainingSuppressionState::kUnlocked;
  }
}

bool GlicInstanceImpl::ShouldSuppressDaisyChaining() const {
  return daisy_chaining_suppression_state_ ==
             DaisyChainingSuppressionState::kSuppressed &&
         base::FeatureList::IsEnabled(
             features::kGlicDisableDaisyChainingFromPromotionPage);
}

void GlicInstanceImpl::MaybeWarmZeroStateSuggestions(
    mojom::InvocationSource invocation_source) {
  if (conversation_id() ||
      !GlicEnabling::IsEnabledAndConsentForProfile(profile_) ||
      !IsZeroStateSuggestionsEnabled(profile_)) {
    return;
  }

  // ZSS warming state machine logic:
  // - Blocklisted invocation sources disable ZSS warming.
  // - Implicit invocation sources preserve the current ZSS warming state.
  // - ZSS warming is only re-enabled with a non-blocked invocation source.
  if (std::ranges::contains(kZssWarmingBlocklist, invocation_source)) {
    zss_warming_enabled_ = false;
  } else if (!std::ranges::contains(kImplicitInvocationSources,
                                    invocation_source)) {
    zss_warming_enabled_ = true;
  }

  if (!zss_warming_enabled_) {
    return;
  }

  // Warm ZSS to reduce latency. But only do it for new conversations.
  // Conversations with an ID won't have ZSS.
  FetchZeroStateSuggestions(/*is_first_run=*/false, std::nullopt,
                            base::DoNothing());
}

GlicInstanceImpl::EmbedderEntry& GlicInstanceImpl::BindTab(
    tabs::TabInterface* tab,
    GlicPinTrigger pin_trigger,
    bool pin_on_bind) {
  EmbedderKey key = SidePanelEmbedderKey(tab);
  auto [it, inserted] = embedders_.try_emplace(key);

  if (!inserted) {
    return it->second;
  }

  if (coordinator_delegate_) {
    coordinator_delegate_->UnbindTabFromAnyInstance(tab);
  }

  instance_metrics_.OnBind();

  EmbedderEntry& new_entry = it->second;
  new_entry.tab = tab;
  auto* helper = GlicInstanceHelper::From(tab);
  CHECK(helper);
  helper->SetBoundInstance(this);
  new_entry.destruction_subscription = helper->SubscribeToDestruction(
      base::BindRepeating(&GlicInstanceImpl::OnBoundTabDestroyed,
                          weak_ptr_factory_.GetWeakPtr()));
  new_entry.tab_activation_subscription = tab->RegisterDidActivate(
      base::BindRepeating(&GlicInstanceImpl::OnBoundTabActivated,
                          weak_ptr_factory_.GetWeakPtr()));
  new_entry.tab_deactivation_subscription = tab->RegisterWillDeactivate(
      base::BindRepeating(&GlicInstanceImpl::OnBoundTabWillDeactivate,
                          weak_ptr_factory_.GetWeakPtr()));

  if (pin_on_bind && ShouldPinOnBind(profile_)) {
    // Auto-pin on bind.
    GetSharingManagerInternal().PinTabs({tab->GetHandle()}, pin_trigger);
  }

  if (tab_group_binding_) {
    EnsureTabInGroup(tab, tab_group_binding_->id);
  }

  UpdateFloatingPanelCanAttach();

  return new_entry;
}

GlicInstanceImpl::ShowResult GlicInstanceImpl::ShowForTabGroup(
    tab_groups::TabGroupId group_id,
    std::optional<ShowOptions> options) {
  BindTabGroup(group_id);

  BrowserWindowInterface* window = FindBrowserWithTabGroup(profile_, group_id);
  if (!window) {
    return {};
  }
  TabListInterface* tab_list = TabListInterface::From(window);
  if (!tab_list) {
    return {};
  }

  std::vector<raw_ptr<tabs::TabInterface>> group_tabs =
      GetTabsInTabGroup(window, group_id);
  if (group_tabs.empty()) {
    return {};
  }

  const SidePanelShowOptions* side_panel_options =
      options ? std::get_if<SidePanelShowOptions>(&options->embedder_options)
              : nullptr;

  ShowResult result;
  for (tabs::TabInterface* tab : group_tabs) {
    ShowOptions new_opts = options.value_or(
        ShowOptions::ForSidePanel(*tab, GlicPinTrigger::kTabGroupIntegration,
                                  mojom::InvocationSource::kUnsupported));
    if (side_panel_options) {
      SidePanelShowOptions tab_side_opts = *side_panel_options;
      tab_side_opts.tab = *tab;
      new_opts.embedder_options = tab_side_opts;
    } else if (options) {
      SidePanelShowOptions tab_side_opts(*tab);
      tab_side_opts.pin_trigger = GlicPinTrigger::kTabGroupIntegration;
      new_opts.embedder_options = tab_side_opts;
    }
    new_opts.propagate_to_group = false;
    if (tab != tab_list->GetActiveTab()) {
      new_opts.invocation_source = mojom::InvocationSource::kUnsupported;
      new_opts.turn_id = std::nullopt;
    }
    result.turn_id_delivered |=
        ShowWithResult(std::move(new_opts)).turn_id_delivered;
  }
  return result;
}

void GlicInstanceImpl::OnTabGroupingChanged(tabs::TabInterface* tab,
                                            bool is_added) {
  if (!tab_group_binding_) {
    return;
  }

  if (is_added) {
    if (tab->GetGroup() == tab_group_binding_->id) {
      BindTabWithoutShowing(tab, GlicPinTrigger::kTabGroupIntegration,
                            /*pin_on_bind=*/true);
    }
  } else {
    if (tab->GetGroup() == tab_group_binding_->id) {
      return;
    }
    EmbedderKey key = SidePanelEmbedderKey(tab);
    if (GetEmbedderEntry(key)) {
      GetSharingManagerInternal().UnpinTabs(
          {tab->GetHandle()}, GlicUnpinTrigger::kTabGroupIntegration);
      UnbindEmbedder(key);
    }
    if (GetEmbedderBoundTabs().empty()) {
      UnbindTabGroup();
    }
  }
}
void GlicInstanceImpl::BindTabWithoutShowing(tabs::TabInterface* tab,
                                             GlicPinTrigger pin_trigger,
                                             bool pin_on_bind) {
  BindTab(tab, pin_trigger, pin_on_bind);
}

void GlicInstanceImpl::SuppressShowOnNextTabAddedToTask(bool suppress) {
  suppress_show_on_tab_added_to_task_ = suppress;
}

bool GlicInstanceImpl::MaybeInitializeHiddenClient(
    mojom::InvocationSource invocation_source,
    mojom::FreOverride fre_override,
    std::optional<std::string> turn_id) {
  if (IsHibernated()) {
    host_.SetDelegate(&empty_embedder_delegate_);
    EnsureHostAwake();
  }

  host_.ReloadIfNeeded();
  return NotifyPanelWillOpen(
      invocation_source, std::nullopt,
      native_fre_controller_.ResolveFreOverride(fre_override),
      std::move(turn_id));
}

void GlicInstanceImpl::OnUserLeftPanel(BrowserWindowInterface& window,
                                       bool closed_by_user) {
  if (coordinator_delegate_) {
    coordinator_delegate_->OnUserLeftPanel(window, closed_by_user);
  }
}

void GlicInstanceImpl::DidCloseFor(EmbedderKey key,
                                   EmbedderCloseReason reason) {
  TRACE_EVENT("glic", "GlicInstanceImpl::DidCloseFor", "reason", reason);
  // Must be called early to avoid use-after-free if instance is deleted.
  if (reason == EmbedderCloseReason::kExplicitlyClosed) {
    OnEmbedderClosed(key);
    // The user dismissed the UI this instance was showing before the
    // invocation could finish, so an invocation that only came to show that UI
    // before the client became usable, or any invocation still waiting on FRE
    // completion in that UI, is abandoned rather than left to time out. Only
    // the active embedder counts: closing an inactive one, or the old embedder
    // while moving the conversation to another surface (detach/attach), does
    // not take the UI away. Invocations that will send something to a
    // consented client keep running, as the client may still act on them (and
    // keep the instance alive, see MaybeRemoveBlankInstanceOnClose()).
    if (IsActiveEmbedder(key) && coordinator_delegate_) {
      coordinator_delegate_->CancelInvokesOnPanelClose(
          this, GlicInvokeError::kPanelClosed);
    }
  }

  // Deactivation might delete 'this'
  MaybeDeactivateEmbedder(key);

  NotifyVisibilityChange();
}

void GlicInstanceImpl::ClientReadyToShow(
    const mojom::OpenPanelInfo& open_info) {
  TRACE_EVENT("glic", "GlicInstanceImpl::ClientReadyToShow",
              perfetto::Flow::FromPointer(this));
  instance_metrics_.OnClientReady();
}

void GlicInstanceImpl::ContentsCreated() {
  has_input_submitted_in_current_web_client_ = false;
  // Offscreen rendering must follow the new contents, e.g. after a reload.
  offscreen_rendering_controller_.UpdateState();
}

void GlicInstanceImpl::WebClientDisconnected() {
  has_input_submitted_in_current_web_client_ = false;
}

void GlicInstanceImpl::ClientLoadErrorOccurred(const ClientLoadError& error) {
  TRACE_EVENT_INSTANT("glic", "GlicInstanceImpl::ClientLoadErrorOccurred",
                      perfetto::Flow::FromPointer(this), "reason",
                      error.reason);
  instance_metrics_.OnClientLoadError(error);
}

void GlicInstanceImpl::ContextAccessIndicatorChanged(bool enabled) {
  if (coordinator_delegate_) {
    coordinator_delegate_->ContextAccessIndicatorChanged(*this, enabled);
  }
}

void GlicInstanceImpl::PanelUserInteraction() {
  daisy_chaining_suppression_state_ = DaisyChainingSuppressionState::kUnlocked;
}

void GlicInstanceImpl::OnEmbedderWindowActivationChanged(bool has_focus) {
  const bool embedder_had_focus = embedder_has_focus_;
  embedder_has_focus_ = has_focus;
  NotifyInstanceActivationChanged(embedder_has_focus_ || HasActiveWebTab());
  if (!embedder_had_focus && embedder_has_focus_ && !is_in_show_ &&
      HasActiveEmbedder()) {
    host_.ReloadIfNeeded();
  }
}

void GlicInstanceImpl::UpdatePanelState() {
  panel_state_.Set(ComputePanelState());
}

ObservableValueView<mojom::PanelState>& GlicInstanceImpl::GetPanelState()
    const {
  return panel_state_.view();
}

mojom::PanelState GlicInstanceImpl::ComputePanelState() {
  auto* embedder = GetActiveEmbedder();
  if (embedder) {
    return embedder->GetPanelState();
  }
  mojom::PanelState panel_state;
  panel_state.kind = mojom::PanelStateKind::kHidden;
  return panel_state;
}

tabs::TabInterface* GlicInstanceImpl::FindForegroundTabToActivate() const {
  for (const auto& [key, entry] : embedders_) {
    tabs::TabInterface* tab = GetTabFromEmbedderKey(key);
    if (!tab || !entry.embedder || !tab->IsActivated()) {
      continue;
    }
    // Note that this will only happen for a fully showing panel, not peek.
    auto* coordinator = GlicSidePanelCoordinator::GetForTab(tab);
    if (coordinator &&
        coordinator->state() == GlicSidePanelCoordinator::State::kShown) {
      return tab;
    }
  }
  return nullptr;
}

// If no embedder is active, finds an embedder associated with an active
// tab and activates it. Note: The order is not guaranteed to be MRU.
void GlicInstanceImpl::MaybeActivateForegroundEmbedder() {
  if (active_embedder_key_.has_value()) {
    return;
  }
  if (tabs::TabInterface* tab = FindForegroundTabToActivate()) {
    SidePanelShowOptions side_panel_options{*tab};
    side_panel_options.open_trigger = SidePanelOpenTrigger::kTabChanged;
    ShowOptions show_options{side_panel_options};
    show_options.invocation_source = mojom::InvocationSource::kReshowInactive;
    show_options.propagate_to_group = false;
    // Automatically reactivating a panel that was already visible in another
    // window's active tab (after the active embedder was deactivated, e.g. on
    // panel close or tab switch, or its bound tab was destroyed) isn't the user
    // showing Glic. If this fires just before a tab-switch reshow arrives,
    // Show() reports the activation once that unsuppressed show runs.
    base::AutoReset<bool> suppress_report(&suppress_activation_report_, true);
    Show(show_options);
    return;
  }

  OnAllEmbeddersInactive();
}

void GlicInstanceImpl::OnAllEmbeddersInactive() {
  TRACE_EVENT("glic", "GlicInstanceImpl::OnAllEmbeddersInactive");

  embedder_has_focus_ = false;
  NotifyInstanceActivationChanged(HasActiveWebTab());
  host_.SetDebouncedVisibility(false);
  offscreen_rendering_controller_.UpdateState();
  if (actor_task_manager_) {
    // Attempt to show toast on UI deactivated (and not replaced by anything
    // else).
    actor_task_manager_->MaybeShowDeactivationToastUi();
  }
  if (!HasAttachedWebTabs()) {
    remove_blank_instance_timer_.Start(
        FROM_HERE, kRemoveBlankInstanceDelay.Get(), this,
        &GlicInstanceImpl::MaybeRemoveBlankInstanceOnClose);
  }
}

void GlicInstanceImpl::MaybeRemoveBlankInstanceOnClose() {
  if (!base::FeatureList::IsEnabled(kGlicRemoveBlankInstancesOnClose)) {
    return;
  }
  if (HasAttachedWebTabs()) {
    return;
  }
  if (!IsBlankAndUncommitted()) {
    return;
  }
  if (embedders_.size() != 1) {
    return;
  }

  const auto& [key, entry] = *embedders_.begin();
  tabs::TabInterface* tab = GetTabFromEmbedderKey(key);
  if (!tab) {
    // The single embedder is not a side panel (e.g., it's a floating embedder).
    return;
  }

  GlicSidePanelCoordinator* coordinator =
      GlicSidePanelCoordinator::GetForTab(tab);
  if (!coordinator) {
    return;
  }
  // Only delete the instance if the side panel is actually closed, as opposed
  // to just being on a backgrounded tab.
  if (coordinator->state() != GlicSidePanelCoordinator::State::kClosed) {
    return;
  }

  // Only remove the instance if there are no pinned tabs, or if the only pinned
  // tab is the one for this embedder.
  if (GetSharingManagerInternal().GetNumPinnedTabs() > 1) {
    return;
  }
  if (GetSharingManagerInternal().GetNumPinnedTabs() == 1 &&
      !GetSharingManagerInternal().IsTabPinned(tab->GetHandle())) {
    return;
  }

  UnbindEmbedder(key, InstanceRemovalReason::kBlankInstanceClosed);
}

void GlicInstanceImpl::UpdateActivationState() {
  const bool should_be_active = embedder_has_focus_ || HasActiveWebTab();
  if (is_active_ != should_be_active) {
    NotifyInstanceActivationChanged(should_be_active);
  }
}

void GlicInstanceImpl::NotifyWebTabVisibilityChanged() {
  for (tabs::TabInterface* tab : GetSharingManagerInternal().GetPinnedTabs()) {
    if (auto* helper = GlicInstanceHelper::From(tab)) {
      helper->OnPinnedInstanceVisibilityChanged(this);
    }
  }
}

bool GlicInstanceImpl::IsBlankAndUncommitted() const {
  // If the conversation id is set, then the instance isn't blank.
  if (conversation_id().has_value()) {
    return false;
  }
  // If non-empty client data is persisted on the conversation (for example,
  // local state stored before a server conversation id is assigned), the
  // instance isn't blank.
  if (conversation_info_->client_data.has_value() &&
      !conversation_info_->client_data->empty()) {
    return false;
  }
  // If an invocation or experimental triggering session is active, do not
  // remove the instance.
  if (IsInvoking() || HasActiveExperimentalTriggeringSession()) {
    return false;
  }
  // If the user has submitted input, the instance is not blank.
  if (!last_prompt_submission_time_.is_null()) {
    return false;
  }
  // If the instance is bound to a tab group, do not treat it as blank.
  if (tab_group_binding_) {
    return false;
  }
  return true;
}

void GlicInstanceImpl::NotifyInstanceActivationChanged(bool is_active) {
  is_active_ = is_active;
  // Panel session and activation metrics track Glic embedder focus only; a
  // dormant Gemini Web tab without a showing embedder must not start panel
  // sessions or skew panel activation histograms.
  instance_metrics_.OnActivationChanged(embedder_has_focus_);
  if (is_active) {
    last_activation_timestamp_ = base::Time::Now();
    inactivity_timer_.Stop();
    remove_blank_instance_timer_.Stop();
  } else {
    last_deactivation_timestamp_ = base::TimeTicks::Now();
    if (!IsHibernated()) {
      inactivity_timer_.Start(
          FROM_HERE, base::Hours(23),
          base::BindOnce(&GlicInstanceImpl::Hibernate, base::Unretained(this),
                         GlicHibernationReason::kInactivity));
    }
  }

  sharing_manager_coordinator_.OnGlicWindowActivationChanged(is_active &&
                                                             IsDetached());
  if (coordinator_delegate_) {
    coordinator_delegate_->OnInstanceActivationChanged(this, is_active);
  }
  host_.NotifyInstanceActivationChanged(is_active);
}

bool GlicInstanceImpl::IsActive() {
  return is_active_;
}

base::Time GlicInstanceImpl::GetLastActivationTimestamp() const {
  return last_activation_timestamp_;
}

base::TimeDelta GlicInstanceImpl::GetTimeSinceLastActive() const {
  if (is_active_) {
    return base::TimeDelta();
  }
  return base::TimeTicks::Now() - last_deactivation_timestamp_;
}

base::TimeDelta GlicInstanceImpl::GetTimeSinceLastPromptSubmission() const {
  if (last_prompt_submission_time_.is_null()) {
    return base::TimeDelta::Max();
  }
  return base::TimeTicks::Now() - last_prompt_submission_time_;
}

bool GlicInstanceImpl::IsHibernated() const {
  return !host_.IsAwake();
}

bool GlicInstanceImpl::IsEligibleForHibernation() const {
  if (IsHibernated() || IsActuating() || IsAwaitingResponse() ||
      HasActiveExperimentalTriggeringSession() || IsShowing() || IsInvoking()) {
    return false;
  }
  if (has_input_submitted_in_current_web_client_ &&
      !conversation_id().has_value() &&
      base::FeatureList::IsEnabled(
          kGlicPreventHibernationBeforeConversationId)) {
    return false;
  }
  return true;
}

bool GlicInstanceImpl::HibernateIfEligible(GlicHibernationReason reason) {
  if (!IsEligibleForHibernation()) {
    return false;
  }
  Hibernate(reason);
  return true;
}

void GlicInstanceImpl::EnsureHostAwake() {
  host_.Awaken();
}

void GlicInstanceImpl::Hibernate(GlicHibernationReason reason) {
  VLOG(1) << "Glic [InstanceImpl] Hibernate, id=" << id_.value();
  DeactivateCurrentEmbedder();
  UpdateActivationState();
  // Hibernating destroys `host_`'s contents while leaving `client_load_state()`
  // at `kLoading`, so any in-flight invocation waiting on the host would
  // otherwise remain stranded until `kTimeout` or `kTabClosed`.
  if (coordinator_delegate_) {
    coordinator_delegate_->CancelInvoke(this,
                                        GlicInvokeError::kInstanceHibernated);
  }
  SetAwaitingResponse(false);
  has_input_submitted_in_current_web_client_ = false;
  embedderless_hibernation_grace_timer_.Stop();
  const bool was_awake = host_.IsAwake();
  if (was_awake) {
    instance_metrics_.OnHibernated(reason);
  }
  offscreen_rendering_controller_.Stop();
  host_.Hibernate();
  if (was_awake) {
    instance_metrics_.OnWebClientCleared();
    observers_.Notify(&GlicInstanceObserver::OnInstanceWebClientCleared, *this);
  }
}

void GlicInstanceImpl::MaybeScheduleEmbedderlessHibernation() {
  if (!base::FeatureList::IsEnabled(kGlicHibernateEmbedderlessInstances) ||
      HasEmbedders() || IsHibernated()) {
    return;
  }
  const base::TimeDelta grace_period =
      std::max(kGlicHibernateEmbedderlessGracePeriod.Get(), base::TimeDelta());
  embedderless_hibernation_grace_timer_.Start(
      FROM_HERE, grace_period, this,
      &GlicInstanceImpl::OnEmbedderlessHibernationGracePeriodExpired);
}

void GlicInstanceImpl::OnEmbedderlessHibernationGracePeriodExpired() {
  if (HasEmbedders()) {
    return;
  }
  HibernateIfEligible(GlicHibernationReason::kEmbedderless);
}

void GlicInstanceImpl::Shutdown() {
  native_fre_controller_.Reset();
  // `will_be_destroyed_callbacks_` is a OnceCallbackList, so subscribers fire
  // at most once across Shutdown() and CloseInstanceAndShutdown(), and always
  // before the host WebContents are torn down.
  experimental_triggering_session_subscription_ = {};
  const bool had_active_web_tab = HasActiveWebTab();
  web_tabs_.clear();
  will_be_destroyed_callbacks_.Notify(this);
  if (had_active_web_tab && !profile_->ShutdownStarted()) {
    UpdateActivationState();
    NotifyWebTabVisibilityChanged();
  }
  SetAwaitingResponse(false);
  has_input_submitted_in_current_web_client_ = false;
  offscreen_rendering_controller_.Stop();
  host_.Hibernate();
}

void GlicInstanceImpl::OnTabPinningStatusEvent(tabs::TabInterface* tab,
                                               GlicPinningStatusEvent event) {
  bool pinned = std::holds_alternative<GlicPinEvent>(event);

  auto* helper = GlicInstanceHelper::From(tab);
  if (!helper) {
    return;
  }
  if (!pinned) {
    helper->OnUnpinnedByInstance(this);
    MaybeRemoveInstance(InstanceRemovalReason::kUnbound);
    return;
  }
  helper->OnPinnedByInstance(this);

  // If the trigger is kRestore, we should not bind the tab to the instance
  // automatically. This prevents a circular dependency where restoring a
  // pinned tab would automatically bind it, which would then try to pin it
  // again, etc.
  if (std::get<GlicPinEvent>(event).trigger == GlicPinTrigger::kRestore) {
    return;
  }

  auto instance_id = helper->GetInstanceId();
  if (!base::FeatureList::IsEnabled(kGlicAlwaysBindOnPin) &&
      instance_id.has_value()) {
    return;
  }

  // Don't try to rebind/show if the tab is already bound to this instance.
  if (instance_id == id()) {
    return;
  }

  if (base::FeatureList::IsEnabled(
          kGlicBindOnPinFromFloatingUiDoesntShowSidePanel) &&
      IsDetached()) {
    // Bind without showing if floaty is open. We pass in the unknown pin
    // trigger because the tab is already pinned, so we don't expect any
    // pinning to actually happen on bind.
    BindTab(tab, GlicPinTrigger::kUnknown, /*pin_on_bind=*/false);
  } else if (IsShowing() || !HasAttachedWebTabs()) {
    ShowInactiveSidePanelEmbedderFor(SidePanelShowOptions(*tab));
  }
}

bool GlicInstanceImpl::NotifyPanelWillOpen(
    mojom::InvocationSource invocation_source,
    std::optional<std::string> prompt_suggestion,
    mojom::FreOverride fre_override,
    std::optional<std::string> turn_id) {
  if (invocation_source == mojom::InvocationSource::kConversationSwitch &&
      !conversation_id().has_value()) {
    has_input_submitted_in_current_web_client_ = false;
  }
  Host::PanelWillOpenOptions options;
  options.conversation_info = GetConversationInfo();
  bool turn_id_delivered = false;
  if (turn_id && !turn_id->empty() && options.conversation_info) {
    options.conversation_info->turn_id = std::move(turn_id);
    turn_id_delivered = true;
  }
  if (coordinator_delegate_) {
    options.recently_active_conversations =
        coordinator_delegate_->GetRecentlyActiveConversations(
            kMaxRecentConversationsForPanel);
  }
  options.prompt_suggestion = prompt_suggestion;
  options.fre_override = fre_override;
  host_.PanelWillOpen(invocation_source, std::move(options));

  if (base::FeatureList::IsEnabled(features::kGlicClearTurnIdOnPanelWillOpen)) {
    conversation_info_->turn_id = std::nullopt;
  }
  return turn_id_delivered;
}

void GlicInstanceImpl::OnWebClientCleared() {
  SetAwaitingResponse(false);
  has_input_submitted_in_current_web_client_ = false;
  instance_metrics_.OnWebClientCleared();
  observers_.Notify(&GlicInstanceObserver::OnInstanceWebClientCleared, *this);
  NotifyPanelWillOpen(mojom::InvocationSource::kDefaultValue, std::nullopt,
                      native_fre_controller_.ResolveFreOverride(
                          mojom::FreOverride::kUnspecified),
                      /*turn_id=*/std::nullopt);
}

bool GlicInstanceImpl::HasPrimaryWebClient() const {
  return host_.GetPrimaryWebClient() != nullptr;
}

void GlicInstanceImpl::PromoteActiveEmbedderToNativeFre(
    mojom::InvocationSource invocation_source,
    std::optional<std::string> prompt_suggestion) {
  GlicUiEmbedder* embedder = GetActiveEmbedder();
  CHECK(embedder);
  base::WeakPtr<GlicInstanceImpl> weak_self = GetWeakPtr();
  MaybeShowHostUi(*embedder, invocation_source, std::move(prompt_suggestion),
                  mojom::FreOverride::kNativeFre,
                  host_.GetPendingPanelOpenTurnId(invocation_source));
  if (auto* active = weak_self ? GetActiveEmbedder() : nullptr) {
    active->ShowNativeFre();
  }
}

void GlicInstanceImpl::UpdateInactivePendingFreOverride(
    mojom::InvocationSource invocation_source,
    std::optional<std::string> prompt_suggestion,
    mojom::FreOverride fre_override) {
  CHECK(!HasActiveEmbedder());
  NotifyPanelWillOpen(invocation_source, std::move(prompt_suggestion),
                      fre_override,
                      host_.GetPendingPanelOpenTurnId(invocation_source));
  host_.PanelWasClosed();
}

void GlicInstanceImpl::CloseAllEmbedders(const CloseOptions& options) {
  // Copy the keys before iterating because Close() might modify `embedders_`.
  std::vector<EmbedderKey> keys;
  for (auto& [key, entry] : embedders_) {
    keys.push_back(key);
  }
  for (const auto& key : keys) {
    Close(key, options);
  }
}

#if !BUILDFLAG(IS_ANDROID)
views::View* GlicInstanceImpl::GetActiveEmbedderGlicViewForTesting() {
  auto* embedder = GetActiveEmbedder();
  if (!embedder) {
    return nullptr;
  }
  return embedder->GetView().get();
}

GlicFloatingUi* GlicInstanceImpl::GetFloatingUiForTesting() {
  if (!IsDetached()) {
    return nullptr;
  }
  auto* embedder = GetActiveEmbedder();
  if (!embedder) {
    return nullptr;
  }
  return static_cast<GlicFloatingUi*>(embedder);
}
#endif

void GlicInstanceImpl::OnTabAddedToTask(
    actor::TaskId task_id,
    const tabs::TabInterface::Handle& tab_handle) {
  tabs::TabInterface* tab = tab_handle.Get();
  if (!tab || !task_id) {
    instance_metrics_.OnDaisyChain(DaisyChainSource::kActorAddTab,
                                   /*success=*/false);
    return;
  }

  if (!GetGlicProviderSpec(profile_).SupportsFeature(
          GlicFeature::kActivityHub)) {
    if (auto* activity_manager = LegacyGlicActivityManager::Get(profile_)) {
      activity_manager->OnTabAddedToTask(task_id);
    }
  }
  observers_.Notify(&GlicInstanceObserver::OnInstanceTabAddedToTask, *this,
                    task_id);

  if (IsActiveEmbedder(SidePanelEmbedderKey(tab))) {
    return;
  }

  SidePanelShowOptions side_panel_options{*tab};
  side_panel_options.suppress_opening_animation = true;
  side_panel_options.prefer_peek = true;

  if (base::FeatureList::IsEnabled(
          kGlicActorDaisyChainingFromFloatingUiDoesntClose) &&
      IsDetached()) {
    side_panel_options.pin_trigger = GlicPinTrigger::kActuation;
    ShowInactiveSidePanelEmbedderFor(side_panel_options);
  } else if (suppress_show_on_tab_added_to_task_) {
    BindTab(tab, GlicPinTrigger::kActuation, /*pin_on_bind=*/true);
    suppress_show_on_tab_added_to_task_ = false;
  } else {
    Show(ShowOptions{side_panel_options});
  }
  instance_metrics_.OnDaisyChain(DaisyChainSource::kActorAddTab,
                                 /*success=*/true, tab);
}

void GlicInstanceImpl::OnTaskIdChanged(std::optional<int> task_id) {
  NotifyInstanceChanged();
}

bool GlicInstanceImpl::HasFocus() {
  auto* embedder = GetActiveEmbedder();
  return embedder && embedder->HasFocus();
}

tabs::TabInterface* GlicInstanceImpl::GetActiveEmbedderTabForTesting() {
  if (!active_embedder_key_.has_value()) {
    return nullptr;
  }
  return GetTabFromEmbedderKey(active_embedder_key_.value());
}

void GlicInstanceImpl::SetActiveEmbedderForTesting(
    std::optional<EmbedderKey> new_key) {
  SetActiveEmbedderAndNotifyVisibilityChange(new_key);
}

std::string GlicInstanceImpl::DescribeForTesting() {
  std::stringstream ss;
  ss << "GlicInstance[" << id_ << "]:\n";
  for (const auto& entry : embedders_) {
    ss << "  Embedder ["
       << DescribeEmbedderKeyForTesting(entry.first)            // IN-TEST
       << "]: " << entry.second.embedder->DescribeForTesting()  // IN-TEST
       << '\n';
  }

  return ss.str();
}

void GlicInstanceImpl::MaybeRemoveInstance(InstanceRemovalReason reason) {
  if (CanBeRemoved() && coordinator_delegate_) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&GlicInstanceImpl::ExecuteRemoveInstance,
                                  weak_ptr_factory_.GetWeakPtr(), reason));
  }
}

void GlicInstanceImpl::ExecuteRemoveInstance(InstanceRemovalReason reason) {
  // Re-verify that the instance is still ready to be removed when this task
  // executes. For example, if a tab was closed and then restored synchronously
  // before this task ran, the instance will have been reused, so we must not
  // remove it.
  if (CanBeRemoved() && coordinator_delegate_) {
    coordinator_delegate_->RemoveInstance(id_, reason);
  }
}

bool GlicInstanceImpl::CanBeRemoved() {
  return embedders_.empty() && !HasAttachedWebTabs() &&
         GetSharingManagerInternal().GetNumPinnedTabs() == 0 &&
         !tab_group_binding_;
}

std::optional<tab_groups::TabGroupId> GlicInstanceImpl::GetTabGroup() const {
  return tab_group_binding_
             ? std::optional<tab_groups::TabGroupId>(tab_group_binding_->id)
             : std::nullopt;
}

void GlicInstanceImpl::BindTabGroup(tab_groups::TabGroupId group_id) {
  if (coordinator_delegate_) {
    coordinator_delegate_->UnbindTabGroupFromAnyInstance(group_id, this);
  }
  if (tab_group_binding_) {
    tab_group_binding_->id = group_id;
  } else {
    tab_group_binding_.emplace(group_id);
  }
}

void GlicInstanceImpl::UnbindTabGroup() {
  if (!tab_group_binding_) {
    return;
  }

  tab_group_binding_.reset();

  std::vector<raw_ptr<tabs::TabInterface>> bound_tabs = GetEmbedderBoundTabs();
  std::vector<tabs::TabHandle> handles;
  for (tabs::TabInterface* t : bound_tabs) {
    handles.push_back(t->GetHandle());
  }
  if (!handles.empty()) {
    GetSharingManagerInternal().UnpinTabs(
        handles, GlicUnpinTrigger::kTabGroupIntegration);
  }

  for (tabs::TabInterface* t : bound_tabs) {
    UnbindEmbedder(SidePanelEmbedderKey(t));
  }
}
}  // namespace glic
