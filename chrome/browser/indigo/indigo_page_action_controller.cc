// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/indigo/indigo_page_action_controller.h"

#include <algorithm>
#include <memory>
#include <optional>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notimplemented.h"
#include "base/task/sequenced_task_runner.h"
#include "base/token.h"
#include "base/types/pass_key.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/indigo/api_client.h"
#include "chrome/browser/indigo/indigo_agent_host.h"
#include "chrome/browser/indigo/indigo_image_replacement.h"
#include "chrome/browser/indigo/indigo_image_replacement_manager.h"
#include "chrome/browser/indigo/indigo_menu_model.h"
#include "chrome/browser/indigo/indigo_metrics.h"
#include "chrome/browser/indigo/indigo_prefs.h"
#include "chrome/browser/indigo/indigo_service.h"
#include "chrome/browser/indigo/indigo_service_factory.h"
#include "chrome/browser/indigo/indigo_toolbar_anchor.h"
#include "chrome/browser/indigo/onboarding/indigo_onboarding_dialog.h"
#include "chrome/browser/indigo/resources/grit/indigo_strings.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/skills/skills_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/optimization_guide/core/hints/optimization_guide_decider.h"
#include "components/optimization_guide/core/hints/optimization_guide_decision.h"
#include "components/page_content_annotations/core/tracked_element_feature.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/skills/public/skill.h"
#include "components/skills/public/skills_service.h"
#include "components/user_education/common/user_education_data.h"
#include "components/user_education/common/user_education_storage_service.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "net/base/url_util.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/view.h"

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/indigo/resources/vector_icons.h"
#endif

namespace indigo {

const char kForceIndigoSwitch[] = "force-indigo";

namespace {
const char kForceIndigoOnboardingSwitch[] = "force-indigo-onboarding";

class Require1PSkillRefreshObserver : public skills::SkillsService::Observer {
 public:
  Require1PSkillRefreshObserver() = default;
  ~Require1PSkillRefreshObserver() override = default;

  // skills::SkillsService::Observer:
  bool Require1PSkillRefresh() override { return true; }
};

}  // namespace

DEFINE_USER_DATA(IndigoPageActionController);

IndigoPageActionController::IndigoPageActionController(
    tabs::TabInterface& tab_interface,
    page_actions::PageActionController& page_action_controller)
    : tabs::ContentsObservingTabFeature(tab_interface),
      page_actions::PageActionObserver(kActionIndigo),
      page_action_controller_(page_action_controller),
      optimization_guide_(OptimizationGuideKeyedServiceFactory::GetForProfile(
          Profile::FromBrowserContext(
              tab_interface.GetContents()->GetBrowserContext()))),
      indigo_service_(
          IndigoServiceFactory::GetForProfile(Profile::FromBrowserContext(
              tab_interface.GetContents()->GetBrowserContext()))),
      scoped_unowned_user_data_(tab_interface.GetUnownedUserDataHost(), *this),
      metadata_classifier_(
          indigo_service_,
          base::BindRepeating(
              &IndigoPageActionController::UpdateEntryPointsState,
              base::Unretained(this))) {
  CHECK(base::FeatureList::IsEnabled(features::kIndigo));

  RegisterAsPageActionObserver(page_action_controller);

  if (indigo_service_) {
    indigo_service_subscription_ =
        indigo_service_->RegisterLocalEligibilityChangedCallback(
            base::BindRepeating(
                &IndigoPageActionController::OnLocalEligibilityChanged,
                base::Unretained(this)));
  }

  // TODO(b/511166876): Split view visual swaps (reversing panels) and some
  // other related changes do not fire tab visibility changes, even though it
  // may have changed which ContentsContainerView shows a tab contents.
  // We'll need to either observe these directly or create a higher level
  // event that describes when a tab may have changed how it is rendered in the
  // BrowserView.
  tab_became_hidden_subscription_ = tab_interface.RegisterWillBecomeHidden(
      base::BindRepeating(&IndigoPageActionController::TabWillBecomeHidden,
                          base::Unretained(this)));
  tab_became_visible_subscription_ = tab_interface.RegisterDidBecomeVisible(
      base::BindRepeating(&IndigoPageActionController::TabDidBecomeVisible,
                          base::Unretained(this)));

  content::RenderWidgetHost* host = nullptr;
  if (tab_interface.GetContents() &&
      tab_interface.GetContents()->GetRenderViewHost()) {
    host = tab_interface.GetContents()->GetRenderViewHost()->GetWidget();
  }
  RegisterObserverWithHost(host);

  UpdateEntryPointsState();
}

IndigoPageActionController::~IndigoPageActionController() {
  UnregisterObserverFromHost(current_host_);
  // If there is a toolbar, hide it before anything else. This makes sure that
  // the OnClose delegate function isn't called after some members have been
  // destroyed.
  DestroyToolbar();
}

// static
IndigoPageActionController* IndigoPageActionController::From(
    tabs::TabInterface* tab) {
  if (!tab) {
    return nullptr;
  }
  return Get(tab->GetUnownedUserDataHost());
}

// static
const gfx::VectorIcon& IndigoPageActionController::GetEntryPointVectorIcon() {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return kFaceRetouchIcon;
#else
  return vector_icons::kButtonMagicIcon;
#endif
}

bool IndigoPageActionController::IsPageEligible() const {
  return EvaluateTriggerState().source.has_value();
}

void IndigoPageActionController::OnContextMenuShown() {
  if (context_menu_shown_on_current_page_) {
    return;
  }
  context_menu_shown_on_current_page_ = true;
  RecordShownEntryPoint(IndigoPageActionEntryPoint::kContextMenu);
  RecordTriggerSource();
}

void IndigoPageActionController::InvokeAction(EntryPoint entry_point) {
  RecordClickedEntryPoint(entry_point, last_anchored_message_priority_);

  if (!indigo_service_) {
    return;
  }

  // Must run before the promo is closed below, so a showing IPH records zero
  // time.
  MaybeRecordSnoozeIphStateOnFirstUse();

  // Engaging with Try on You from any entry point means the user no longer
  // needs the snooze promo that introduces it.
  if (auto* user_ed = BrowserUserEducationInterface::From(
          tab().GetBrowserWindowInterface())) {
    user_ed->NotifyFeaturePromoFeatureUsed(
        feature_engagement::kIPHIndigoContextMenuSnoozeFeature,
        FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
  }

  switch (entry_point) {
    case EntryPoint::kErrorToast:
      indigo_service_->GetCombinedEligibility(base::BindOnce(
          &IndigoPageActionController::CheckEligibilityForOnboarding,
          invoke_weak_ptr_factory_.GetWeakPtr(), base::TimeTicks::Now(),
          IndigoTransformationTriggerSource::kErrorToastRetry));
      return;
    case EntryPoint::kContextMenu:
      indigo_service_->GetCombinedEligibility(base::BindOnce(
          &IndigoPageActionController::CheckEligibilityForOnboarding,
          invoke_weak_ptr_factory_.GetWeakPtr(), base::TimeTicks::Now(),
          IndigoTransformationTriggerSource::kContextMenu));
      return;
    case EntryPoint::kAnchoredMessage:
      indigo_service_->GetCombinedEligibility(base::BindOnce(
          &IndigoPageActionController::CheckEligibilityForOnboarding,
          invoke_weak_ptr_factory_.GetWeakPtr(), base::TimeTicks::Now(),
          IndigoTransformationTriggerSource::kPageAction));
      return;
    case EntryPoint::kSuggestionChip:
      if (glic::GlicSidePanelCoordinator::IsShowing(&tab())) {
        indigo_service_->GetCombinedEligibility(base::BindOnce(
            &IndigoPageActionController::CheckEligibilityForOnboarding,
            invoke_weak_ptr_factory_.GetWeakPtr(), base::TimeTicks::Now(),
            IndigoTransformationTriggerSource::kPageAction));
        return;
      }
      ShowAnchoredMessage(
          page_actions::PageActionPriorityCategory::kUserInteraction);
      return;
  }
}

void IndigoPageActionController::CheckEligibilityForOnboarding(
    base::TimeTicks start_time,
    IndigoTransformationTriggerSource trigger_source,
    const CombinedEligibility& eligibility) {
  base::UmaHistogramTimes("Indigo.Discovery.EligibilityCheck.Latency",
                          base::TimeTicks::Now() - start_time);
  if (eligibility.local_eligibility ==
      LocalEligibility::kRefreshTokenInPersistentErrorState) {
    RecordTransformationResultCannotGenerateImage(eligibility);
    content::WebContents* web_contents = tab().GetContents();
    if (web_contents) {
      Profile* profile =
          Profile::FromBrowserContext(web_contents->GetBrowserContext());
      // TODO(b/513564094): Consider a gentler UI (e.g. a toast/bubble) if users
      // are confused by the sudden tab launch.
      signin_ui_util::ShowReauthForPrimaryAccountWithAuthError(
          profile, signin_metrics::AccessPoint::kIndigo);
    }
    return;
  }

  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  const bool force_onboarding =
      command_line->HasSwitch(kForceIndigoOnboardingSwitch);

  // Show onboarding if the user is ready to onboard, or if it's forced.
  if (eligibility.ReadyToOnboard() || force_onboarding) {
    ShowOnboardingDialog(OnboardingDisposition::kDefault, trigger_source);
    return;
  }

  ContinueInvoke(trigger_source, eligibility);
}

void IndigoPageActionController::ContinueInvoke(
    IndigoTransformationTriggerSource trigger_source,
    const CombinedEligibility& eligibility) {
  content::WebContents* web_contents = tab().GetContents();
  if (!web_contents) {
    return;
  }

  if (!eligibility.CanGenerateImage()) {
    RecordTransformationResultCannotGenerateImage(eligibility);
    // The account isn't supported, which in practice means Web & App Activity
    // is off.
    if (eligibility.local_eligibility == LocalEligibility::kEligible &&
        eligibility.remote_eligibility.has_value() &&
        !eligibility.remote_eligibility->is_service_supported_for_account) {
      if (ToastController* toast_controller =
              ToastController::MaybeGetForTabInterface(&tab())) {
        toast_controller->MaybeShowToast(
            ToastParams(ToastId::kIndigoWebAndAppActivityOff));
      }
      return;
    }
    // TODO(b/505743640): Show a toast for the other reasons we can't generate
    // an image.
    LOG(WARNING)
        << "Indigo not eligible for generation and not ready to onboard";
    return;
  }

  if (trigger_source != IndigoTransformationTriggerSource::kErrorToastRetry) {
    last_non_retry_trigger_source_ = trigger_source;
  }

  // Only the primary page action chip opens the Glic side panel; retries and
  // secondary entry points execute the agent inline.
  const bool should_invoke_glic =
      (trigger_source == IndigoTransformationTriggerSource::kPageAction);
  const bool invoked_glic = should_invoke_glic && MaybeInvokeGlic();
  if (!invoked_glic) {
    // The glic invocation path will trigger the Indigo agent after the panel is
    // opened.
    TriggerIndigoAgent(trigger_source);
  }
}

bool IndigoPageActionController::MaybeInvokeGlic() {
  content::WebContents* web_contents = tab().GetContents();
  if (!web_contents) {
    base::UmaHistogramEnumeration(kMaybeInvokeGlicResultHistogramName,
                                  IndigoMaybeInvokeGlicResult::kNoWebContents);
    return false;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  const glic::GlicProviderSpec& spec = glic::GetGlicProviderSpec(profile);
  if (!spec.SupportsFeature(glic::GlicFeature::kIndigoOpenGlic)) {
    base::UmaHistogramEnumeration(
        kMaybeInvokeGlicResultHistogramName,
        IndigoMaybeInvokeGlicResult::kFeatureDisabled);
    return false;
  }

  if (glic::GlicSidePanelCoordinator::IsShowing(&tab())) {
    base::UmaHistogramEnumeration(kMaybeInvokeGlicResultHistogramName,
                                  IndigoMaybeInvokeGlicResult::kAlreadyShowing);
    return false;
  }

  auto* glic_keyed_service = glic::GlicKeyedService::Get(profile);
  if (!glic_keyed_service) {
    base::UmaHistogramEnumeration(
        kMaybeInvokeGlicResultHistogramName,
        IndigoMaybeInvokeGlicResult::kNoGlicKeyedService);
    return false;
  }

  if (auto* instance = glic_keyed_service->GetInstanceForTab(&tab())) {
    if (instance->conversation_id().has_value()) {
      base::UmaHistogramEnumeration(
          kMaybeInvokeGlicResultHistogramName,
          IndigoMaybeInvokeGlicResult::kExistingConversation);
      return false;
    }
  }

  base::UmaHistogramBoolean(
      "Indigo.PageAction.IsGlicOptedOutOnIndigoInvocation",
      !glic::IsAnyEntryPointEnabled(profile));

  glic::GlicInvokeOptions options(
      glic::Target(tab(), glic::NewConversation()),
      glic::mojom::InvocationSource::kIndigoPageAction);

  const glic::GlicIndigoFeatureParams params = spec.GetIndigoFeatureParams();
  std::string skill_id = params.skill_id;
  const skills::Skill* skill = nullptr;
  if (!skill_id.empty()) {
    if (auto* skills_service =
            skills::SkillsServiceFactory::GetForProfile(profile)) {
      skill = skills_service->GetSkillById(skill_id);
    }
  }

  std::string prompt;
  if (skill) {
    prompt = skill->prompt;
    options.skill_id = skill_id;
  } else {
    prompt = params.prompt;
    if (prompt.empty()) {
      std::string prompt_key = params.prompt_key;
      if (!prompt_key.empty() && indigo_service_) {
        std::optional<std::string> proto_prompt =
            indigo_service_->GetPrompt(prompt_key);
        if (proto_prompt.has_value()) {
          prompt = *proto_prompt;
        }
      }
    }
  }

  if (prompt.empty()) {
    base::UmaHistogramEnumeration(kMaybeInvokeGlicResultHistogramName,
                                  IndigoMaybeInvokeGlicResult::kPromptEmpty);
    return false;
  }

  options.wait_for_panel_open = true;
  // We introduce a delay here to give the page some time to process the
  // viewport size change after the side panel opens. Some sites can
  // significantly alter the page on resize, removing and re-inserting new
  // image elements in the process.
  options.on_panel_opened =
      base::BindOnce(&IndigoPageActionController::TriggerIndigoAgentWithDelay,
                     invoke_weak_ptr_factory_.GetWeakPtr(),
                     IndigoTransformationTriggerSource::kPageAction);

  options.prompts.push_back(std::move(prompt));
  auto instance = glic_keyed_service->InvokeWithAutoSubmit(
      glic::InvokeWithAutoSubmitPasskeyProvider::GetPassKey(),
      std::move(options));
  if (!instance) {
    base::UmaHistogramEnumeration(kMaybeInvokeGlicResultHistogramName,
                                  IndigoMaybeInvokeGlicResult::kInvokeRejected);
    return false;
  }

  base::UmaHistogramEnumeration(kMaybeInvokeGlicResultHistogramName,
                                IndigoMaybeInvokeGlicResult::kInvoked);
  return true;
}

void IndigoPageActionController::TriggerIndigoAgent(
    IndigoTransformationTriggerSource source) {
  content::WebContents* web_contents = tab().GetContents();
  if (!web_contents) {
    return;
  }
  if (IndigoAgentHost::GetOrCreateForPage(web_contents->GetPrimaryPage())
          ->Invoke()) {
    RecordTransformationTrigger(source);
  }
}

void IndigoPageActionController::TriggerIndigoAgentWithDelay(
    IndigoTransformationTriggerSource source) {
  content::WebContents* web_contents = tab().GetContents();
  Profile* profile =
      web_contents
          ? Profile::FromBrowserContext(web_contents->GetBrowserContext())
          : nullptr;
  const glic::GlicProviderSpec& spec = glic::GetGlicProviderSpec(profile);
  CHECK(spec.SupportsFeature(glic::GlicFeature::kIndigoOpenGlic));
  base::UmaHistogramBoolean(kPanelActuallyShowingOnCallbackHistogramName,
                            glic::GlicSidePanelCoordinator::IsShowing(&tab()));
  delay_agent_invoke_timer_.Start(
      FROM_HERE, spec.GetIndigoFeatureParams().trigger_delay,
      base::BindOnce(&IndigoPageActionController::TriggerIndigoAgent,
                     invoke_weak_ptr_factory_.GetWeakPtr(), source));
}

void IndigoPageActionController::ShowOnboardingDialog(
    OnboardingDisposition disposition,
    IndigoTransformationTriggerSource trigger_source) {
  if (!indigo_service_ || onboarding_dialog_) {
    return;
  }

  std::string onboarding_url =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          kForceIndigoOnboardingSwitch);
  if (onboarding_url.empty()) {
    onboarding_url = features::kIndigoOnboardingUrl.Get();
  }

  GURL url(onboarding_url);

  const bool model_improvement_allowed =
      indigo_service_->IsModelImprovementAllowed();
  url = net::AppendQueryParameter(
      url, "toyut", model_improvement_allowed ? "chrome-mi" : "chrome-nomi");

  if (disposition == OnboardingDisposition::kReplacePhoto) {
    url = net::AppendQueryParameter(url, "toyri", "1");
    base::RecordAction(base::UserMetricsAction("Indigo.ReplaceImage.Trigger"));
  } else {
    base::RecordAction(base::UserMetricsAction("Indigo.Onboarding.Trigger"));
  }

  auto callback = base::BindOnce(
      &IndigoPageActionController::OnOnboardingDialogClosed,
      invoke_weak_ptr_factory_.GetWeakPtr(), disposition, trigger_source);

  if (onboarding_dialog_factory_for_testing_) {
    onboarding_dialog_ = onboarding_dialog_factory_for_testing_.Run(
        tab(), url, std::move(callback));
  } else {
    onboarding_dialog_ =
        IndigoOnboardingDialog::Show(tab(), url, std::move(callback));
  }
}

void IndigoPageActionController::Reset(ResetType reset_type) {
  DestroyToolbar();
  tracked_bounds_ = std::nullopt;
  delay_agent_invoke_timer_.Stop();
  delete_photo_in_flight_ = false;

  content::WebContents* web_contents = tab().GetContents();
  if (!web_contents) {
    return;
  }

  content::Page& primary_page = web_contents->GetPrimaryPage();
  if (auto* manager = IndigoImageReplacementManager::GetForPage(primary_page)) {
    manager->ResetAllReplacements(base::PassKey<IndigoPageActionController>());
  }

  if (reset_type == ResetType::kResetReplacementsAndContentScript) {
    if (auto* host = IndigoAgentHost::GetForPage(primary_page)) {
      host->Reset();
    }
  }
}

void IndigoPageActionController::DismissAnchoredMessage() {
  page_action_controller_->HideAnchoredMessage(kActionIndigo);
}

void IndigoPageActionController::ShowToolbar() {
  if (!toolbar_) {
    toolbar_ = std::make_unique<IndigoToolbar>(this);
  }
  views::View* parent_view = GetIndigoOverlayView();
  toolbar_->Show(parent_view);
  if (tracked_bounds_) {
    toolbar_->UpdateTrackedPosition(*tracked_bounds_);
  }
  if (tab().IsVisible() &&
      last_non_retry_trigger_source_ ==
          IndigoTransformationTriggerSource::kPageAction &&
      base::FeatureList::IsEnabled(features::kIndigoContextMenu)) {
    if (auto* user_ed = BrowserUserEducationInterface::From(
            tab().GetBrowserWindowInterface())) {
      user_ed->MaybeShowFeaturePromo(
          feature_engagement::kIPHIndigoContextMenuToastFeature);
    }
  }
}

void IndigoPageActionController::ShowInvocationErrorToast(
    IndigoTransformationResult result) {
  CHECK_NE(result, IndigoTransformationResult::kSuccess);
  RecordTransformationResult(result);

  ToastController* toast_controller =
      ToastController::MaybeGetForTabInterface(&tab());
  if (toast_controller) {
    toast_controller->MaybeShowToast(ToastParams(ToastId::kIndigoInvokeError));
  }
}

void IndigoPageActionController::OpenSettings() {
  chrome::ShowSettingsSubPageForProfile(
      tab().GetBrowserWindowInterface()->GetProfile(),
      chrome::kSuggestionsSubPage);
}

void IndigoPageActionController::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  ContentsObservingTabFeature::DidFinishNavigation(navigation_handle);

  // Only care about navigations where the URL seems to have changed, excluding
  // the URL fragment. Notably we _do_ care about navigation within a
  // single-page application.
  if (!navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  if (navigation_handle->IsSameDocument() &&
      navigation_handle->GetPreviousPrimaryMainFrameURL().EqualsIgnoringRef(
          navigation_handle->GetURL())) {
    return;
  }

  // We only listen for same document navigations here because for
  // cross-document navigations, the previous page gets destroyed (the
  // replacements will already be reset as part of page destruction).
  // Note: A page with active IndigoImageReplacements will never enter BFCache
  // since we don't currently support keeping extension frames in BFCache.
  if (navigation_handle->IsSameDocument()) {
    Reset(ResetType::kResetReplacementsAndContentScript);
  } else {
    last_tracked_element_rects_.reset();
    last_device_scale_factor_ = 1.0f;
    tracked_bounds_ = std::nullopt;
    DestroyToolbar();
  }

  if (onboarding_dialog_) {
    onboarding_dialog_->Close();
  }

  invoke_weak_ptr_factory_.InvalidateWeakPtrs();

  if (tab().IsVisible()) {
    AbortContextMenuSnoozeIph();
  }

  // The Indigo optimization type is only registered in supported regions (see
  // IndigoService). There, query even if the profile isn't locally eligible
  // yet, since hints are fetched during navigation and the decision can be
  // used if the profile becomes eligible later (e.g., once the component is
  // ready, or the user signs in). Otherwise, there won't be a decision to wait
  // for.
  const bool query_optimization_guide =
      optimization_guide_ && indigo_service_ &&
      indigo_service_->IsOptimizationTypeRegistered();

  last_evaluated_url_ = navigation_handle->GetURL();
  optimization_guide_decision_ =
      query_optimization_guide
          ? optimization_guide::OptimizationGuideDecision::kUnknown
          : optimization_guide::OptimizationGuideDecision::kFalse;
  metadata_classifier_.OnNavigationCommitted(
      tab().GetContents(), navigation_handle->IsSameDocument());
  last_anchored_message_priority_ = std::nullopt;
  last_trigger_source_ = std::nullopt;
  last_non_retry_trigger_source_ = std::nullopt;
  context_menu_shown_on_current_page_ = false;
  trigger_source_recorded_on_current_page_ = false;
  snooze_iph_state_recorded_on_current_page_ = false;
  page_eligible_time_ = std::nullopt;
  hidden_since_page_appeared_ = false;
  if (navigation_handle->IsPageActivation()) {
    // These pages painted before the user saw them, so start at activation.
    page_appeared_time_ = base::TimeTicks::Now();
  } else if (navigation_handle->IsSameDocument()) {
    // There's no paint signal for these, so once the document has painted,
    // start at navigation start.
    if (page_appeared_time_) {
      page_appeared_time_ = navigation_handle->NavigationStart();
    }
  } else {
    page_appeared_time_ = std::nullopt;
  }
  if (page_appeared_time_ &&
      web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
    hidden_since_page_appeared_ = true;
  }
  context_menu_snooze_iph_attempted_on_current_page_ = false;
  UpdateEntryPointsState();

  if (query_optimization_guide) {
    const GURL& url = navigation_handle->GetURL();
    optimization_guide_->CanApplyOptimization(
        url, optimization_guide::proto::OptimizationType::INDIGO,
        base::BindOnce(&IndigoPageActionController::OnOptimizationGuideDecision,
                       weak_ptr_factory_.GetWeakPtr(), url));
  }
}

void IndigoPageActionController::TabWillBecomeHidden(tabs::TabInterface* tab) {
  CHECK_EQ(tab, &this->tab(), base::NotFatalUntil::M161);
  AbortContextMenuSnoozeIph();
  if (toolbar_) {
    toolbar_->TabWillBecomeHidden();
  }
}

void IndigoPageActionController::TabDidBecomeVisible(tabs::TabInterface* tab) {
  CHECK_EQ(tab, &this->tab(), base::NotFatalUntil::M161);
  MaybeShowContextMenuSnoozeIph();
  if (!toolbar_) {
    return;
  }

  auto* parent_view = GetIndigoOverlayView();
  if (!parent_view) {
    return;
  }

  toolbar_->TabDidBecomeVisible(parent_view);
}

void IndigoPageActionController::OnClose(IndigoToolbar* toolbar) {
  Reset(ResetType::kResetReplacementsAndContentScript);
}

void IndigoPageActionController::OnRegenerate(IndigoToolbar* toolbar) {
  TriggerRegeneration(IndigoTransformationTriggerSource::kRegenerate);
}

void IndigoPageActionController::TriggerRegeneration(
    IndigoTransformationTriggerSource source) {
  if (source != IndigoTransformationTriggerSource::kErrorToastRetry) {
    last_non_retry_trigger_source_ = source;
  }

  content::WebContents* web_contents = tab().GetContents();
  if (!web_contents) {
    return;
  }

  base::RecordAction(base::UserMetricsAction("Indigo.Regenerate.Trigger"));

  auto* manager =
      IndigoImageReplacementManager::GetForPage(web_contents->GetPrimaryPage());
  if (manager && manager->RegenerateImage()) {
    RecordTransformationTrigger(source);
    DestroyToolbar();
  }
}

void IndigoPageActionController::OnReplaceOriginalPhoto(
    IndigoToolbar* toolbar) {
  ShowOnboardingDialog(OnboardingDisposition::kReplacePhoto,
                       IndigoTransformationTriggerSource::kReplacePhoto);
}

void IndigoPageActionController::OnDeleteOriginalPhoto(IndigoToolbar* toolbar) {
  DeleteOriginalPhoto();
}

void IndigoPageActionController::DeleteOriginalPhoto() {
  if (!indigo_service_ || delete_photo_in_flight_) {
    return;
  }

  base::RecordAction(
      base::UserMetricsAction("Indigo.DeleteOriginalPhoto.Trigger"));
  delete_photo_in_flight_ = true;
  indigo_service_->GetApiClient().Delete(
      base::BindOnce(&IndigoPageActionController::OnDeleteOriginalPhotoComplete,
                     weak_ptr_factory_.GetWeakPtr()));
}

void IndigoPageActionController::OnDeleteOriginalPhotoComplete(
    base::expected<void, DeleteError> result) {
  delete_photo_in_flight_ = false;
  ToastController* toast_controller =
      ToastController::MaybeGetForTabInterface(&tab());
  if (result.has_value()) {
    base::RecordAction(
        base::UserMetricsAction("Indigo.DeleteOriginalPhoto.Complete"));
    if (indigo_service_) {
      indigo_service_->NotifyPhotoChanged();
    }
    Reset(ResetType::kResetReplacementsAndContentScript);
    if (toast_controller) {
      toast_controller->MaybeShowToast(
          ToastParams(ToastId::kIndigoDeleteSuccess));
    }
  } else {
    DVLOG(1) << "Delete original photo failed: " << result.error().message;
    if (toast_controller) {
      toast_controller->MaybeShowToast(
          ToastParams(ToastId::kIndigoDeleteError));
    }
  }
}

IndigoPageActionController::TriggerEvaluation
IndigoPageActionController::EvaluateTriggerState() const {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(kForceIndigoSwitch)) {
    return {.is_pending = false,
            .source = IndigoTriggerSource::kForced,
            .holds_regardless_of_url = true};
  }
  if (!indigo_service_ || !indigo_service_->IsLocallyEligible()) {
    return {.is_pending = false,
            .source = std::nullopt,
            .holds_regardless_of_url = true};
  }
  if (optimization_guide_decision_ ==
      optimization_guide::OptimizationGuideDecision::kTrue) {
    return {.is_pending = false,
            .source = IndigoTriggerSource::kOptimizationGuide};
  }
  if (metadata_classifier_.matches()) {
    return {.is_pending = false,
            .source = IndigoTriggerSource::kLocalProductKeywordHeuristic};
  }

  if (optimization_guide_decision_ ==
      optimization_guide::OptimizationGuideDecision::kUnknown) {
    return {.is_pending = true, .source = std::nullopt};
  }

  CHECK_EQ(optimization_guide_decision_,
           optimization_guide::OptimizationGuideDecision::kFalse);

  if (base::FeatureList::IsEnabled(features::kIndigoMetadataKeywordHeuristic) &&
      metadata_classifier_.is_pending()) {
    return {.is_pending = true, .source = std::nullopt};
  }

  return {.is_pending = false, .source = std::nullopt};
}

void IndigoPageActionController::ResetTriggeringState() {
  if (tab().IsVisible()) {
    AbortContextMenuSnoozeIph();
  }
  optimization_guide_decision_ =
      optimization_guide::OptimizationGuideDecision::kUnknown;
  metadata_classifier_.Reset();
  last_anchored_message_priority_ = std::nullopt;
  last_trigger_source_ = std::nullopt;
  last_non_retry_trigger_source_ = std::nullopt;
  context_menu_shown_on_current_page_ = false;
  trigger_source_recorded_on_current_page_ = false;
  snooze_iph_state_recorded_on_current_page_ = false;
  context_menu_snooze_iph_attempted_on_current_page_ = false;
  UpdateEntryPointsState();
}

void IndigoPageActionController::UpdateEntryPointsState() {
  CHECK(base::FeatureList::IsEnabled(features::kIndigo));

  if (!indigo_service_) {
    return;
  }

  TriggerEvaluation eval = EvaluateTriggerState();
  last_trigger_source_ = eval.source;
  const bool should_show = eval.source.has_value();
  if (should_show && !page_eligible_time_) {
    page_eligible_time_ = base::TimeTicks::Now();
    MaybeRecordTimeToPageEligible();
  }

  // Delegate chip and anchored message cueing to Contextual Cues whenever CCV2
  // is enabled and doing so will leave at least one functioning entry point
  // (either through CCV2 or alternate UI).
  const bool delegate_to_contextual_cues =
      base::FeatureList::IsEnabled(contextual_cueing::kContextualCueingV2) &&
      (base::FeatureList::IsEnabled(features::kIndigoContextualCueingV2) ||
       base::FeatureList::IsEnabled(features::kIndigoContextMenu));

  if (should_show) {
    ResolvePendingEligibilityCallbacks(/*eligible=*/true);
    // For V2, we defer recording the trigger source until
    // `IndigoCueTarget::GenerateContent` is called. This ensures we only record
    // it when the cue is actually prepared to be shown, rather than just when
    // eligibility is evaluated (which might be called multiple times or not
    // lead to a shown cue).
    if (!delegate_to_contextual_cues) {
      RecordTriggerSource();
    }
    MaybeShowContextMenuSnoozeIph();
  } else if (!eval.is_pending) {
    ResolvePendingEligibilityCallbacks(/*eligible=*/false);
    if (tab().IsVisible()) {
      AbortContextMenuSnoozeIph();
    }
  }

  if (delegate_to_contextual_cues) {
    return;
  }

  if (should_show == is_shown_) {
    return;
  }

  if (should_show) {
    page_action_controller_->Show(kActionIndigo);
    if (indigo_service_->CanShowContextualCue() &&
        !glic::GlicSidePanelCoordinator::IsShowing(&tab())) {
      ShowAnchoredMessage(
          page_actions::PageActionPriorityCategory::kProactiveSuggestion);
    } else {
      page_action_controller_->ShowSuggestionChip(kActionIndigo);
    }

    RefreshDiscoverySkills();
  } else {
    page_action_controller_->Hide(kActionIndigo);
  }
  is_shown_ = should_show;
}

void IndigoPageActionController::MaybeRecordTimeToPageEligible() {
  if (!page_appeared_time_ || !page_eligible_time_ ||
      hidden_since_page_appeared_) {
    return;
  }
  base::UmaHistogramMediumTimes(
      "Indigo.Discovery.TimeToPageEligible",
      std::max(base::TimeDelta(), *page_eligible_time_ - *page_appeared_time_));
}

void IndigoPageActionController::RefreshDiscoverySkills() {
  if (content::WebContents* web_contents = tab().GetContents()) {
    if (Profile* profile =
            Profile::FromBrowserContext(web_contents->GetBrowserContext())) {
      if (skills::SkillsService* skills_service =
              skills::SkillsServiceFactory::GetForProfile(profile)) {
        Require1PSkillRefreshObserver observer;
        skills_service->AddObserver(&observer);
        skills_service->RefreshDiscoverySkills();
        skills_service->RemoveObserver(&observer);
      }
    }
  }
}

void IndigoPageActionController::RecordTriggerSource() {
  if (!last_trigger_source_.has_value() ||
      trigger_source_recorded_on_current_page_) {
    return;
  }
  trigger_source_recorded_on_current_page_ = true;
  base::UmaHistogramEnumeration("Indigo.PageAction.TriggerSource",
                                *last_trigger_source_);
}

void IndigoPageActionController::OnOnboardingDialogClosed(
    OnboardingDisposition disposition,
    IndigoTransformationTriggerSource trigger_source,
    const OnboardingResult& result) {
  const bool acknowledged = result.acknowledge_chrome_disclaimer;
  onboarding_dialog_.reset();

  if (acknowledged) {
    content::WebContents* web_contents = tab().GetContents();
    if (!web_contents) {
      return;
    }

    Profile* profile =
        Profile::FromBrowserContext(web_contents->GetBrowserContext());
    profile->GetPrefs()->SetBoolean(prefs::kIndigoHasOnboarded, true);

    if (disposition == OnboardingDisposition::kReplacePhoto) {
      base::RecordAction(
          base::UserMetricsAction("Indigo.ReplaceImage.Complete"));
    } else {
      base::RecordAction(base::UserMetricsAction("Indigo.Onboarding.Complete"));
    }

    if (!indigo_service_) {
      return;
    }

    if (disposition == OnboardingDisposition::kReplacePhoto) {
      indigo_service_->NotifyPhotoChanged();
      TriggerRegeneration(trigger_source);
    } else {
      indigo_service_->GetCombinedEligibility(base::BindOnce(
          &IndigoPageActionController::ContinueInvoke,
          invoke_weak_ptr_factory_.GetWeakPtr(), trigger_source));
    }
  }
}

void IndigoPageActionController::OnLocalEligibilityChanged(
    LocalEligibility state) {
  // If the current page was skipped while the profile was ineligible, it may
  // be worth evaluating now.
  metadata_classifier_.OnLocalEligibilityChanged();
  UpdateEntryPointsState();
}

void IndigoPageActionController::OnPageActionAnchoredMessageShown(
    const page_actions::PageActionState& page_action) {
  if (indigo_service_) {
    indigo_service_->ContextualCueShown();
  }
  if (last_anchored_message_priority_ ==
      page_actions::PageActionPriorityCategory::kUserInteraction) {
    RecordShownEntryPoint(IndigoPageActionEntryPoint::kReactiveAnchoredMessage);
  } else if (last_anchored_message_priority_ ==
             page_actions::PageActionPriorityCategory::kProactiveSuggestion) {
    RecordShownEntryPoint(
        IndigoPageActionEntryPoint::kProactiveAnchoredMessage);
  }
}

void IndigoPageActionController::OnPageActionChipShown(
    const page_actions::PageActionState& page_action) {
  RecordShownEntryPoint(IndigoPageActionEntryPoint::kSuggestionChip);
}

void IndigoPageActionController::OnOptimizationGuideDecision(
    const GURL& url,
    optimization_guide::OptimizationGuideDecision decision,
    const optimization_guide::OptimizationMetadata& metadata) {
  // If the answer comes after another navigation, ignore it.
  if (!url.EqualsIgnoringRef(tab().GetContents()->GetLastCommittedURL())) {
    return;
  }
  optimization_guide_decision_ = decision;
  if (optimization_guide_decision_ ==
      optimization_guide::OptimizationGuideDecision::kTrue) {
    metadata_classifier_.CancelPendingClassification();
  }
  base::UmaHistogramEnumeration("Indigo.Discovery.OptimizationGuideDecision",
                                optimization_guide_decision_);
  UpdateEntryPointsState();
}

views::View* IndigoPageActionController::GetIndigoOverlayView() const {
  if (!tab().IsVisible()) {
    return nullptr;
  }

  auto* browser_view =
      BrowserView::GetBrowserViewForBrowser(tab().GetBrowserWindowInterface());
  if (!browser_view) {
    return nullptr;
  }

  auto* contents_container =
      browser_view->GetContentsContainerViewFor(tab().GetContents());
  CHECK(contents_container);

  return contents_container->indigo_overlay_view();
}

void IndigoPageActionController::ShowAnchoredMessage(
    page_actions::PageActionPriorityCategory priority) {
  last_anchored_message_priority_ = priority;
  page_action_controller_->SetAnchoredMessageText(
      kActionIndigo,
      l10n_util::GetStringUTF16(IDS_INDIGO_ENTRYPOINT_ANCHORED_MESSAGE_TEXT));
  gfx::ImageSkia* icon =
      ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
          IDR_GLIC_BUTTON_ALT_ICON);
  page_action_controller_->SetAnchoredMessageIcon(
      kActionIndigo,
      icon ? ui::ImageModel::FromImageSkia(*icon) : ui::ImageModel());

  if (priority == page_actions::PageActionPriorityCategory::kUserInteraction) {
    page_action_controller_->SetAnchoredMessageAction(
        kActionIndigo, page_actions::AnchoredMessageActionIconType::kClose,
        nullptr);
  } else {
    CHECK_EQ(priority,
             page_actions::PageActionPriorityCategory::kProactiveSuggestion);
    content::WebContents* web_contents = tab().GetContents();
    Profile* profile =
        web_contents
            ? Profile::FromBrowserContext(web_contents->GetBrowserContext())
            : nullptr;
    page_action_controller_->SetAnchoredMessageAction(
        kActionIndigo, page_actions::AnchoredMessageActionIconType::kMenu,
        std::make_unique<IndigoMenuModel>(profile, GetWeakPtr()));
  }

  page_action_controller_->ShowAnchoredMessage(
      kActionIndigo, page_actions::AnchoredMessageConfig(priority));
}

bool IndigoPageActionController::ShouldOfferContextMenuSnoozeIph() const {
  // Users who can receive Indigo cues from Contextual Cueing may already see
  // a proactive anchored message, so they are not offered this promo.
  const bool cued_via_contextual_cues =
      base::FeatureList::IsEnabled(contextual_cueing::kContextualCueingV2) &&
      base::FeatureList::IsEnabled(features::kIndigoContextualCueingV2);
  return base::FeatureList::IsEnabled(features::kIndigoContextMenu) &&
         !cued_via_contextual_cues;
}

void IndigoPageActionController::MaybeShowContextMenuSnoozeIph() {
  if (context_menu_snooze_iph_attempted_on_current_page_ ||
      !ShouldOfferContextMenuSnoozeIph() || !tab().IsVisible() ||
      !IsPageEligible()) {
    return;
  }
  context_menu_snooze_iph_attempted_on_current_page_ = true;
  if (auto* user_ed = BrowserUserEducationInterface::From(
          tab().GetBrowserWindowInterface())) {
    user_ed->MaybeShowFeaturePromo(
        feature_engagement::kIPHIndigoContextMenuSnoozeFeature);
  }
}

void IndigoPageActionController::AbortContextMenuSnoozeIph() {
  if (!context_menu_snooze_iph_attempted_on_current_page_) {
    return;
  }
  if (auto* user_ed = BrowserUserEducationInterface::From(
          tab().GetBrowserWindowInterface())) {
    user_ed->AbortFeaturePromo(
        feature_engagement::kIPHIndigoContextMenuSnoozeFeature);
  }
}

void IndigoPageActionController::MaybeRecordSnoozeIphStateOnFirstUse() {
  // Clicks while the onboarding dialog is open don't count as a first use.
  if (snooze_iph_state_recorded_on_current_page_ || onboarding_dialog_) {
    return;
  }
  content::WebContents* web_contents = tab().GetContents();
  if (!web_contents) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (profile->GetPrefs()->GetBoolean(prefs::kIndigoHasOnboarded)) {
    return;
  }
  // Every path below records a sample.
  snooze_iph_state_recorded_on_current_page_ = true;

  const base::Feature& iph_feature =
      feature_engagement::kIPHIndigoContextMenuSnoozeFeature;
  auto record_shown = [](base::TimeDelta time_since_last_show) {
    RecordSnoozeIphStateOnFirstUse(IndigoSnoozeIphStateOnFirstUse::kShown);
    RecordTimeSinceSnoozeIphLastShown(time_since_last_show);
  };

  if (auto* user_ed = BrowserUserEducationInterface::From(
          tab().GetBrowserWindowInterface());
      user_ed && user_ed->IsFeaturePromoActive(iph_feature)) {
    record_shown(base::TimeDelta());
    return;
  }

  auto* user_education_service =
      UserEducationServiceFactory::GetForBrowserContext(profile);
  if (!user_education_service) {
    RecordSnoozeIphStateOnFirstUse(
        IndigoSnoozeIphStateOnFirstUse::kNotEligible);
    return;
  }

  const auto& storage =
      user_education_service->user_education_storage_service();
  if (std::optional<user_education::FeaturePromoData> data =
          storage.ReadPromoData(iph_feature);
      data && data->show_count > 0) {
    record_shown(std::max(base::TimeDelta(),
                          storage.GetCurrentTime() - data->last_show_time));
    return;
  }

  RecordSnoozeIphStateOnFirstUse(
      ShouldOfferContextMenuSnoozeIph() &&
              base::FeatureList::IsEnabled(iph_feature)
          ? IndigoSnoozeIphStateOnFirstUse::kEligibleNeverShown
          : IndigoSnoozeIphStateOnFirstUse::kNotEligible);
}

void IndigoPageActionController::DestroyToolbar() {
  if (toolbar_) {
    toolbar_->Hide();
    toolbar_.reset();
  }
}

void IndigoPageActionController::RenderViewHostChanged(
    content::RenderViewHost* old_host,
    content::RenderViewHost* new_host) {
  content::RenderWidgetHost* new_widget =
      new_host ? new_host->GetWidget() : nullptr;
  RegisterObserverWithHost(new_widget);
}

void IndigoPageActionController::FrameSizeChanged(
    content::RenderFrameHost* render_frame_host,
    const gfx::Size& frame_size) {
  if (!render_frame_host) {
    return;
  }
  content::WebContents* web_contents = tab().GetContents();
  if (!web_contents) {
    return;
  }
  auto* manager =
      IndigoImageReplacementManager::GetForPage(web_contents->GetPrimaryPage());
  if (!manager) {
    return;
  }
  IndigoImageReplacement* replacement =
      manager->GetImageReplacementForFrame(*render_frame_host);
  if (!replacement || !replacement->is_primary()) {
    return;
  }

  if (frame_size.IsEmpty()) {
    // When a replacement iframe is first created and navigated to the
    // component extension, its LocalFrameView is initialized with a 0x0 size
    // before its layout geometry is synchronized from the parent frame. Ignore
    // this initial 0x0 size before the replacement has been rendered.
    // TODO(b/576343115): Handle the case where the replacement iframe is
    // genuinely 0x0 after it is ready to render.
    if (frame_size.IsZero() && !replacement->rendering_replacement()) {
      return;
    }
    Reset(ResetType::kResetReplacementsAndContentScript);
    ShowInvocationErrorToast(
        IndigoTransformationResult::kEmptyPrimaryImageSize);
    return;
  }

  float device_scale_factor = 1.0f;
  if (auto* view = web_contents->GetRenderWidgetHostView()) {
    device_scale_factor = view->GetDeviceScaleFactor();
  }
  float width_dips = frame_size.width() / device_scale_factor;
  if (width_dips < kMinPrimaryImageWidthDips) {
    Reset(ResetType::kResetReplacementsAndContentScript);
    ShowInvocationErrorToast(IndigoTransformationResult::kPrimaryImageTooSmall);
  }
}

void IndigoPageActionController::RegisterObserverWithHost(
    content::RenderWidgetHost* host) {
  if (current_host_ == host) {
    return;
  }
  last_tracked_element_rects_.reset();
  last_device_scale_factor_ = 1.0f;
  UnregisterObserverFromHost(current_host_);
  current_host_ = host;
  if (current_host_) {
    current_host_->AddTrackedElementObserver(this);
  }
}

void IndigoPageActionController::UnregisterObserverFromHost(
    content::RenderWidgetHost* host) {
  if (host) {
    host->RemoveTrackedElementObserver(this);
    if (current_host_ == host) {
      current_host_ = nullptr;
    }
  }
}

void IndigoPageActionController::OnDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  tabs::ContentsObservingTabFeature::OnDiscardContents(tab, old_contents,
                                                       new_contents);

  RegisterObserverWithHost(nullptr);
  Reset(ResetType::kResetReplacementsAndContentScript);
  last_evaluated_url_ = GURL();
  ResetTriggeringState();
}

void IndigoPageActionController::OnTrackedElementRectsChanged(
    const viz::TrackedElementRects& rects,
    float device_scale_factor) {
  last_tracked_element_rects_ = rects;
  last_device_scale_factor_ = device_scale_factor;
  RefreshTrackedBounds();
}

void IndigoPageActionController::RefreshTrackedBounds() {
  if (!last_tracked_element_rects_) {
    return;
  }

  content::WebContents* web_contents = tab().GetContents();
  if (!web_contents) {
    return;
  }

  auto* manager =
      IndigoImageReplacementManager::GetForPage(web_contents->GetPrimaryPage());
  if (!manager) {
    return;
  }

  std::optional<base::Token> primary_token =
      manager->GetPrimaryTrackedElementId();

  const auto feature_id = static_cast<viz::TrackedElementFeature>(
      page_content_annotations::TrackedElementFeature::kIndigoImageReplacement);

  auto it = last_tracked_element_rects_->find(feature_id);
  if (it == last_tracked_element_rects_->end()) {
    SetTrackedBounds(std::nullopt);
    return;
  }

  const viz::TrackedElementRect* anchor = nullptr;
  if (base::FeatureList::IsEnabled(
          features::kIndigoToolbarFollowsReplacedImage)) {
    anchor = SelectToolbarAnchor(it->second, primary_token,
                                 last_device_scale_factor_,
                                 manager->GetTrackedReplacementIds());
  } else if (primary_token) {
    auto primary = std::ranges::find(it->second, *primary_token,
                                     &viz::TrackedElementRect::id);
    if (primary != it->second.end()) {
      anchor = &*primary;
    }
  }
  if (!anchor) {
    SetTrackedBounds(std::nullopt);
    return;
  }

  float dip_scale = 1.0f / last_device_scale_factor_;
  SetTrackedBounds(gfx::ScaleToRoundedRect(anchor->visible_bounds, dip_scale));
}

void IndigoPageActionController::SetTrackedBounds(
    const std::optional<gfx::Rect>& bounds) {
  if (bounds == tracked_bounds_) {
    return;
  }
  tracked_bounds_ = bounds;
  if (toolbar_) {
    toolbar_->UpdateTrackedPosition(tracked_bounds_.value_or(gfx::Rect()));
  }
}

void IndigoPageActionController::DOMContentLoaded(
    content::RenderFrameHost* render_frame_host) {
  metadata_classifier_.OnDOMContentLoaded(render_frame_host);
}

void IndigoPageActionController::DocumentOnLoadCompletedInPrimaryMainFrame() {
  metadata_classifier_.OnDocumentOnLoadCompletedInPrimaryMainFrame();
}

void IndigoPageActionController::OnFirstContentfulPaintInPrimaryMainFrame(
    base::TimeTicks presentation_time) {
  // Prerender activation replays an older FCP; keep the activation time.
  if (page_appeared_time_) {
    return;
  }
  page_appeared_time_ = presentation_time;
  // A paint while hidden (e.g. a thumbnail capture) isn't one the user saw.
  if (web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
    hidden_since_page_appeared_ = true;
  }
  MaybeRecordTimeToPageEligible();
}

void IndigoPageActionController::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility != content::Visibility::VISIBLE && page_appeared_time_) {
    hidden_since_page_appeared_ = true;
  }
}

void IndigoPageActionController::CheckEligibilityForCueing(
    EligibilityCallback callback) {
  TriggerEvaluation eval = EvaluateTriggerState();

  // Check if our state is for the current URL.
  // This check is needed because Contextual Cueing can call CheckEligibility
  // before IndigoPageActionController::DidFinishNavigation has had a chance to
  // run and update the state. In this case, the decision might appear
  // up-to-date but is actually for the previous page. We can't assert here
  // because this race condition is expected in normal operation.
  bool url_matches = false;
  if (content::WebContents* web_contents = tab().GetContents()) {
    url_matches = web_contents->GetLastCommittedURL().EqualsIgnoringRef(
        last_evaluated_url_);
  }

  if (eval.is_pending || (!eval.holds_regardless_of_url && !url_matches)) {
    if (pending_eligibility_callback_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(std::move(pending_eligibility_callback_), false));
    }
    pending_eligibility_callback_ = std::move(callback);
    eligibility_timeout_timer_.Stop();
    eligibility_timeout_timer_.Start(
        FROM_HERE,
        features::kIndigoMetadataKeywordHeuristicMaxWaitTime.Get() +
            base::Milliseconds(500),
        this, &IndigoPageActionController::OnEligibilityTimeout);
    return;
  }

  const bool eligible = eval.source.has_value();
  last_trigger_source_ = eval.source;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), eligible));
}

void IndigoPageActionController::ResolvePendingEligibilityCallbacks(
    bool eligible) {
  eligibility_timeout_timer_.Stop();
  if (pending_eligibility_callback_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(pending_eligibility_callback_), eligible));
  }
}

void IndigoPageActionController::OnEligibilityTimeout() {
  TriggerEvaluation eval = EvaluateTriggerState();
  ResolvePendingEligibilityCallbacks(eval.source.has_value());
}

}  // namespace indigo
