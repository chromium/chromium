// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/omnibox/autocomplete_controller_android.h"

#include <jni.h>
#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/android/autocomplete/tab_matcher_android.h"
#include "chrome/browser/android/omnibox/chrome_omnibox_navigation_observer_android.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_provider_client.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/autocomplete/shortcuts_backend_factory.h"
#include "chrome/browser/omnibox/autocomplete_controller_emitter_factory.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/predictors/autocomplete_action_predictor.h"
#include "chrome/browser/predictors/autocomplete_action_predictor_factory.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service_factory.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/preloading/prerender/prerender_manager.h"
#include "chrome/browser/preloading/search_preload/search_preload_service.h"
#include "chrome/browser/preloading/search_preload/search_preload_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/webui_url_constants.h"
#include "components/browser_ui/util/android/url_constants.h"
#include "components/contextual_search/input_state_model.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/actions/omnibox_action_concepts.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_controller_config.h"
#include "components/omnibox/browser/autocomplete_controller_emitter.h"
#include "components/omnibox/browser/autocomplete_enums.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/autocomplete_provider.h"
#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/geolocation_header_service.h"
#include "components/omnibox/browser/keyword_provider.h"
#include "components/omnibox/browser/lens_suggest_inputs_utils.h"
#include "components/omnibox/browser/omnibox_event_global_tracker.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_log.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/page_classification_functions.h"
#include "components/omnibox/browser/voice_suggest_provider.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/open_from_clipboard/clipboard_recent_content.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "components/search_engines/android/template_url_android.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/spare_render_process_host_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "net/cookies/cookie_util.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/omnibox/jni_headers/AutocompleteController_jni.h"

using base::android::AttachCurrentThread;
using base::android::JavaRef;
using base::android::ScopedJavaLocalRef;
using metrics::OmniboxEventProto;

namespace {

void RecordClipboardMetrics(omnibox::AutocompleteMatchType match_type) {
  if (match_type != omnibox::AutocompleteMatchType::kClipboardUrl &&
      match_type != omnibox::AutocompleteMatchType::kClipboardText &&
      match_type != omnibox::AutocompleteMatchType::kClipboardImage) {
    return;
  }

  base::TimeDelta age =
      ClipboardRecentContent::GetInstance()->GetClipboardContentAge();
  UMA_HISTOGRAM_LONG_TIMES_100("MobileOmnibox.PressedClipboardSuggestionAge",
                               age);
  if (match_type == omnibox::AutocompleteMatchType::kClipboardUrl) {
    UMA_HISTOGRAM_LONG_TIMES_100(
        "MobileOmnibox.PressedClipboardSuggestionAge.URL", age);
  } else if (match_type == omnibox::AutocompleteMatchType::kClipboardText) {
    UMA_HISTOGRAM_LONG_TIMES_100(
        "MobileOmnibox.PressedClipboardSuggestionAge.TEXT", age);
  } else if (match_type == omnibox::AutocompleteMatchType::kClipboardImage) {
    UMA_HISTOGRAM_LONG_TIMES_100(
        "MobileOmnibox.PressedClipboardSuggestionAge.IMAGE", age);
  }
}

content::WebContents* GetContextualTaskSpecificWebContents(
    base::WeakPtr<AutocompleteControllerAndroid> weak_ptr) {
  if (weak_ptr.MaybeValid()) {
    return weak_ptr->GetContextualTasksWebContents();
  }

  return nullptr;
}

// Copying `InputState` directly leaks `sam=`/`shaq=1` on flag-off or
// non-composebox sessions and diverges from `tool_mode` during image uploads.
// TODO(crbug.com/594876173): Pass `InputState` directly and drop `tool_mode`.
omnibox::InputState BuildSuggestInputState(
    const ComposeboxQueryControllerBridge& bridge,
    OmniboxEventProto::PageClassification page_classification,
    omnibox::ToolKey tool_mode) {
  omnibox::InputState input_state;
  input_state.active_tool = tool_mode;
  if (const contextual_search::InputStateModel* model =
          bridge.input_state_model();
      model && model->dynamic_aim_fulfillment_enabled() &&
      omnibox::IsComposebox(page_classification)) {
    const omnibox::InputState& model_state = model->GetInputState();
    input_state.active_model = model_state.active_model;
    input_state.will_fulfill_in_aim = model_state.will_fulfill_in_aim;
  }
  return input_state;
}

}  // namespace

AutocompleteControllerAndroid::AutocompleteControllerAndroid(
    Profile* profile,
    bool is_low_memory_device)
    : is_low_memory_device_{is_low_memory_device},
      profile_{profile},
      java_controller_{Java_AutocompleteController_Constructor(
          AttachCurrentThread(),
          reinterpret_cast<intptr_t>(this))} {
  auto autocomplete_provider_client =
      std::make_unique<ChromeAutocompleteProviderClient>(
          profile, base::BindRepeating(&GetContextualTaskSpecificWebContents,
                                       weak_ptr_factory_.GetWeakPtr()));

  autocomplete_controller_ = std::make_unique<AutocompleteController>(
      std::move(autocomplete_provider_client),
      AutocompleteControllerConfig{
          .provider_types = AutocompleteClassifier::DefaultOmniboxProviders(
              is_low_memory_device)});
  autocomplete_controller_->AddObserver(this);

  AutocompleteControllerEmitter* emitter =
      AutocompleteControllerEmitterFactory::GetForBrowserContext(profile_);
  if (emitter) {
    autocomplete_controller_->AddObserver(emitter);
  }
}

void AutocompleteControllerAndroid::Start(
    content::WebContents* web_contents,
    const std::u16string& text,
    int32_t cursor_pos,
    const std::string& desired_tld,
    const GURL& current_url,
    ::metrics::OmniboxEventProto::PageClassification page_classification,
    ::omnibox::ToolKey tool_mode,
    bool prevent_inline_autocomplete,
    bool in_keyword_mode,
    bool allow_exact_keyword_match,
    bool want_asynchronous_matches) {
  autocomplete_controller_->result().DestroyJavaObject();

  if (web_contents) {
    contextual_tasks_web_contents_ = web_contents->GetWeakPtr();
  }

  size_t actual_cursor_pos =
      cursor_pos == -1 ? std::u16string::npos : cursor_pos;
  input_ = AutocompleteInput(text, actual_cursor_pos, desired_tld,
                             page_classification,
                             ChromeAutocompleteSchemeClassifier(profile_));
  input_.set_current_url(current_url);
  input_.set_prevent_inline_autocomplete(prevent_inline_autocomplete);
  input_.set_in_keyword_mode(in_keyword_mode);
  input_.set_allow_exact_keyword_match(allow_exact_keyword_match);
  input_.set_omit_asynchronous_matches(!want_asynchronous_matches);
  input_.set_num_visible_matches(num_visible_matches_);

  auto* bridge = composebox_query_controller_bridge_.get();
  if (bridge) {
    input_.set_num_contextual_attachments(bridge->GetAttachmentCount());

    std::unique_ptr<lens::proto::LensOverlaySuggestInputs> inputs =
        bridge->CreateLensOverlaySuggestInputs();
    if (AreLensSuggestInputsReady(*inputs)) {
      input_.set_lens_overlay_suggest_inputs(std::move(inputs));
    }
    input_.set_input_state(
        BuildSuggestInputState(*bridge, page_classification, tool_mode));
  }
  autocomplete_controller_->Start(input_);
}

void AutocompleteControllerAndroid::StartPrefetch(
    content::WebContents* web_contents,
    const GURL& current_url,
    ::metrics::OmniboxEventProto::PageClassification page_classification) {
  std::u16string auto_complete_text =
      omnibox::IsNTPPage(page_classification)
          ? u""
          : base::UTF8ToUTF16(current_url.spec());

  AutocompleteInput input(auto_complete_text, page_classification,
                          ChromeAutocompleteSchemeClassifier(profile_));
  input.set_current_url(current_url);
  input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  autocomplete_controller_->StartPrefetch(input);
}

ScopedJavaLocalRef<jobject> AutocompleteControllerAndroid::Classify(
    JNIEnv* env,
    const std::u16string& text) {
  // The old AutocompleteResult is about to be invalidated.
  autocomplete_controller_->result().DestroyJavaObject();

  inside_synchronous_start_ = true;
  Start(nullptr, text, -1, "", GURL(), ::metrics::OmniboxEventProto::OTHER,
        omnibox::TOOL_MODE_UNSPECIFIED, true, false, false, false);
  inside_synchronous_start_ = false;
  CHECK(autocomplete_controller_->done(), base::NotFatalUntil::M161);
  const AutocompleteResult& result = autocomplete_controller_->result();
  if (result.empty()) {
    return ScopedJavaLocalRef<jobject>();
  }

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile_);
  return ScopedJavaLocalRef<jobject>(
      result.begin()->GetOrCreateJavaObject(env, template_url_service));
}

void AutocompleteControllerAndroid::OnOmniboxFocused(
    content::WebContents* web_contents,
    const std::u16string& omnibox_text_in,
    const GURL& current_url,
    ::metrics::OmniboxEventProto::PageClassification page_classification,
    ::omnibox::ToolKey tool_mode,
    const std::u16string& current_title) {
  using OFT = metrics::OmniboxFocusType;

  // Prevents double triggering of zero suggest when OnOmniboxFocused is issued
  // in quick succession (due to odd timing in the Android focus callbacks).
  if (!autocomplete_controller_->done()) {
    return;
  }

  if (web_contents) {
    contextual_tasks_web_contents_ = web_contents->GetWeakPtr();
  }

  std::u16string url_u16 = base::UTF8ToUTF16(current_url.spec());
  std::u16string omnibox_text = omnibox_text_in;

  // If omnibox text is empty, set it to the current URL for the purposes of
  // populating the verbatim match.
  if (omnibox_text.empty() && !current_url.SchemeIs(content::kChromeUIScheme) &&
      !current_url.SchemeIs(browser_ui::kChromeUINativeScheme)) {
    omnibox_text = url_u16;
  }

  if (!omnibox::IsNTPPage(page_classification)) {
    omnibox_text.clear();
  }

  // Proactively start up a renderer, to reduce the time to display search
  // results, especially if a Service Worker is used. This is done in a PostTask
  // with a delay so that the CPU usage associated with starting a new renderer
  // process does not impact the Omnibox initialization.
  // Note that there's a small chance the renderer will be started after the
  // next navigation if the delay is too long, but the spare renderer will
  // probably get used anyways by a later navigation.
  if (!profile_->IsOffTheRecord() &&
      page_classification != OmniboxEventProto::ANDROID_SEARCH_WIDGET &&
      !omnibox::IsNTPPage(page_classification)) {
    content::GetUIThreadTaskRunner({})->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&AutocompleteControllerAndroid::WarmUpRenderProcess,
                       weak_ptr_factory_.GetWeakPtr()),
        base::Seconds(1));
  }

  input_ = AutocompleteInput(omnibox_text, page_classification,
                             ChromeAutocompleteSchemeClassifier(profile_));
  input_.set_current_url(current_url);
  input_.set_current_title(current_title);
  input_.set_focus_type(OFT::INTERACTION_FOCUS);
  input_.set_num_visible_matches(num_visible_matches_);

  // Apply any AI Modes and Tools.
  auto* bridge = composebox_query_controller_bridge_.get();
  if (bridge) {
    input_.set_num_contextual_attachments(bridge->GetAttachmentCount());

    std::unique_ptr<lens::proto::LensOverlaySuggestInputs> inputs =
        bridge->CreateLensOverlaySuggestInputs();
    // Don't set lens params if in "Create Image" mode. This prevents the
    // contextual client from being used in this tool mode.
    if (AreLensSuggestInputsReady(*inputs) &&
        tool_mode != omnibox::TOOL_MODE_IMAGE_GEN_UPLOAD) {
      input_.set_lens_overlay_suggest_inputs(std::move(inputs));
    }
    input_.set_input_state(
        BuildSuggestInputState(*bridge, page_classification, tool_mode));
  }

  autocomplete_controller_->Start(input_);
}

void AutocompleteControllerAndroid::Stop(AutocompleteStopReason reason) {
  autocomplete_controller_->Stop(reason);

  if (reason == AutocompleteStopReason::kClobbered) {
    contextual_tasks_web_contents_.reset();
  }
}

void AutocompleteControllerAndroid::ResetSession() {
  autocomplete_controller_->ResetSession();
}

void AutocompleteControllerAndroid::StartPrewarm(
    content::WebContents* web_contents) {
  if (web_contents) {
    auto* prerender_manager =
        PrerenderManager::GetOrCreateForWebContents(web_contents);
    CHECK(prerender_manager);
    prerender_manager->MaybeStartPrewarmSearchResult();
  }
}

void AutocompleteControllerAndroid::OnSuggestionSelected(
    content::WebContents* web_contents,
    uintptr_t match_ptr,
    int suggestion_line,
    const int32_t j_window_open_disposition,
    const GURL& current_url,
    ::metrics::OmniboxEventProto::PageClassification page_classification,
    int64_t elapsed_time_since_first_modified,
    int32_t completed_length,
    int64_t omnibox_action_ptr) {
  TRACE_EVENT("omnibox", "AutocompleteControllerAndroid::OnSuggestionSelected");
  const base::TimeTicks& now(base::TimeTicks::Now());

  // Report all OmniboxActions shown to the user when the user completed the
  // interaction.
  const auto* executed_action =
      reinterpret_cast<OmniboxAction*>(omnibox_action_ptr);
  const auto& result = autocomplete_controller_->result();
  {
    TRACE_EVENT("omnibox", "OnSuggestionSelected.RecordActionShown");
    const bool skip_open_lens_action_ctr =
        autocomplete_controller_->ShouldSuppressOpenLensActionMetrics();
    size_t index = 0;
    for (const auto& match : result) {
      for (const auto& action : match.actions) {
        action->RecordActionShown(index, action.get() == executed_action);
      }
      if (match.takeover_action) {
        const bool executed = match.takeover_action.get() == executed_action;
        if (!skip_open_lens_action_ctr ||
            match.takeover_action->ActionId() !=
                OmniboxActionId::CONTEXTUAL_SEARCH_OPEN_LENS) {
          match.takeover_action->RecordActionShown(index, executed);
        }
      }
      index++;
    }
  }

  const auto& match = *reinterpret_cast<AutocompleteMatch*>(match_ptr);
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile_);
  if (template_url_service &&
      template_url_service->IsSearchResultsPageFromDefaultSearchProvider(
          match.destination_url)) {
    UMA_HISTOGRAM_BOOLEAN("Omnibox.Search.OffTheRecord",
                          profile_->IsOffTheRecord());
  }

  {
    TRACE_EVENT("omnibox", "OnSuggestionSelected.RecordClipboardMetrics");
    RecordClipboardMetrics(match.type);
  }

  // The following histogram should be recorded for both TYPED and pasted
  // URLs, but should still exclude reloads.
  if (ui::PageTransitionTypeIncludingQualifiersIs(match.transition,
                                                  ui::PAGE_TRANSITION_TYPED) ||
      ui::PageTransitionTypeIncludingQualifiersIs(match.transition,
                                                  ui::PAGE_TRANSITION_LINK)) {
    net::cookie_util::RecordCookiePortOmniboxHistograms(match.destination_url);
  }

  AutocompleteMatch::LogSearchEngineUsed(
      match, TemplateURLServiceFactory::GetForProfile(profile_));

  OmniboxLog log(
      // For zero suggest, record an empty input string instead of the
      // current URL.
      input_.IsZeroSuggest() ? std::u16string() : input_.text(),
      false,                /* don't know */
      input_.type(), false, /* not keyword mode */
      OmniboxEventProto::INVALID, true, OmniboxPopupSelection(suggestion_line),
      static_cast<ui::mojom::WindowOpenDisposition>(j_window_open_disposition),
      false, sessions::SessionTabHelper::IdForTab(web_contents),
      page_classification,
      base::Milliseconds(elapsed_time_since_first_modified), completed_length,
      now - autocomplete_controller_->last_time_default_match_changed(),
      autocomplete_controller_->result(), match.destination_url,
      profile_->IsOffTheRecord(), input_.IsZeroSuggest(), match.session);
  autocomplete_controller_->AddProviderAndTriggeringLogs(&log);

  {
    TRACE_EVENT("omnibox",
                "OnSuggestionSelected.OmniboxEventGlobalTracker.OnURLOpened");
    OmniboxEventGlobalTracker::GetInstance()->OnURLOpened(&log);
  }

  if (web_contents) {
    // Record the value if prerender for search suggestion was not started.
    // Other values (kHitFinished, kUnused, kCancelled) are recorded in
    // PrerenderManager.
    auto* prerender_manager = PrerenderManager::FromWebContents(web_contents);
    if (!prerender_manager ||
        !prerender_manager->HasSearchResultPagePrerendered()) {
      base::UmaHistogramEnumeration(
          internal::kHistogramPrerenderPredictionStatusDefaultSearchEngine,
          PrerenderPredictionStatus::kNotStarted);
    }
  }
  if (auto* action_predictor =
          predictors::AutocompleteActionPredictorFactory::GetForProfile(
              profile_)) {
    TRACE_EVENT(
        "omnibox",
        "OnSuggestionSelected.AutocompleteActionPredictor.OnOmniboxOpenedUrl");
    action_predictor->OnOmniboxOpenedUrl(log);
  }
  autocomplete_controller_->MaybeProcessInlineLocationSuggestionMatch(match);
}

bool AutocompleteControllerAndroid::OnNavigationLikely(
    content::WebContents* web_contents,
    uintptr_t match_ptr,
    int match_index,
    omnibox::mojom::NavigationPredictor navigation_predictor) {
  CHECK(navigation_predictor ==
            omnibox::mojom::NavigationPredictor::kTouchDown ||
        navigation_predictor ==
            omnibox::mojom::NavigationPredictor::kEnterKeyDown);
  const auto& match = *reinterpret_cast<AutocompleteMatch*>(match_ptr);

  bool started = false;
  if (SearchPrefetchService* search_prefetch_service =
          SearchPrefetchServiceFactory::GetForProfile(profile_)) {
    started = search_prefetch_service->OnNavigationLikely(
        match_index, match, navigation_predictor,
        /*initiator_web_contents=*/nullptr,
        /*target_web_contents=*/web_contents);
  } else if (SearchPreloadService* search_preload_service =
                 SearchPreloadServiceFactory::GetForProfile(profile_)) {
    started = search_preload_service->OnNavigationLikely(
        match_index, match, navigation_predictor,
        /*initiator_web_contents=*/nullptr,
        /*target_web_contents=*/web_contents);
  }

  TRACE_EVENT("omnibox", "AutocompleteControllerAndroid::OnNavigationLikely",
              "url", match.destination_url, "navigation_predictor",
              navigation_predictor, "started", started);
  return started;
}

void AutocompleteControllerAndroid::DeleteMatch(uintptr_t match_ptr) {
  const auto* match = reinterpret_cast<AutocompleteMatch*>(match_ptr);
  if (match->SupportsDeletion()) {
    autocomplete_controller_->DeleteMatch(*match);
  }
}

void AutocompleteControllerAndroid::DeleteMatchElement(uintptr_t match_ptr,
                                                       int32_t element_index) {
  const auto* match = reinterpret_cast<AutocompleteMatch*>(match_ptr);
  if (match->SupportsDeletion()) {
    autocomplete_controller_->DeleteMatchElement(*match, element_index);
  }
}

GURL AutocompleteControllerAndroid::
    UpdateMatchDestinationURLWithAdditionalSearchboxStats(
        uintptr_t match_ptr,
        int64_t elapsed_time_since_input_change) {
  auto* match = reinterpret_cast<AutocompleteMatch*>(match_ptr);
  autocomplete_controller_
      ->UpdateMatchDestinationURLWithAdditionalSearchboxStats(
          base::Milliseconds(elapsed_time_since_input_change), match);
  return match->destination_url;
}

void AutocompleteControllerAndroid::Shutdown() {
  // Cancel all pending actions and clear any remaining matches.
  autocomplete_controller_.reset();
  Java_AutocompleteController_notifyNativeDestroyed(AttachCurrentThread(),
                                                    java_controller_);
}

// static
void AutocompleteControllerAndroid::EnsureFactoryBuilt() {
  AutocompleteControllerAndroid::Factory::GetInstance();
}

void AutocompleteControllerAndroid::SetComposeboxQueryControllerBridge(
    ComposeboxQueryControllerBridge* composebox_controller_bridge) {
  if (!composebox_controller_bridge) {
    composebox_query_controller_bridge_.reset();
    return;
  }

  composebox_query_controller_bridge_ =
      composebox_controller_bridge->AsWeakPtr();
}

void AutocompleteControllerAndroid::SetVoiceMatches(
    const std::vector<std::u16string>& voice_matches,
    const std::vector<float>& confidence_scores) {
  auto* const voice_suggest_provider =
      autocomplete_controller_->voice_suggest_provider();
  DCHECK(voice_suggest_provider)
      << "Voice matches received with no registered VoiceSuggestProvider. "
      << "Either disable voice input, or provision VoiceSuggestProvider.";

  CHECK(voice_matches.size() == confidence_scores.size(),
        base::NotFatalUntil::M161);

  voice_suggest_provider->ClearCache();
  for (size_t index = 0; index < voice_matches.size(); ++index) {
    voice_suggest_provider->AddVoiceSuggestion(voice_matches[index],
                                               confidence_scores[index]);
  }
}

void AutocompleteControllerAndroid::OnSuggestionDropdownHeightChanged(
    int32_t dropdown_height_with_keyboard_active_px,
    int32_t suggestion_height_px) {
  if (suggestion_height_px == 0) {
    // Don't touch the group definitions.
    return;
  }

  size_t num_visible_matches =
      (size_t)(1.f * dropdown_height_with_keyboard_active_px /
                   suggestion_height_px +
               0.5f);

  if (num_visible_matches == 0) {
    return;
  }

  num_visible_matches_ = num_visible_matches;
}

void AutocompleteControllerAndroid::CreateNavigationObserver(
    content::NavigationHandle* navigation_handle,
    uintptr_t match_ptr) {
  if (!navigation_handle) {
    return;
  }

  const auto& match = *reinterpret_cast<AutocompleteMatch*>(match_ptr);

  // TODO(https://crbug.com/517725655): Revisit this part if the metrics show
  // unidentified navigations are too many; it could be that omnibox
  // navigations are not fully covered.
  if (ui::PageTransitionCoreTypeIs(match.transition,
                                   ui::PAGE_TRANSITION_TYPED)) {
    page_load_metrics::NavigationInitiatorHolder::CreateForNavigationHandle(
        *navigation_handle,
        chrome_navigation_initiator::kOmniboxDirectUrlInput);
  } else if (ui::PageTransitionCoreTypeIs(match.transition,
                                          ui::PAGE_TRANSITION_GENERATED)) {
    page_load_metrics::NavigationInitiatorHolder::CreateForNavigationHandle(
        *navigation_handle,
        chrome_navigation_initiator::kOmniboxDefaultSearchEngine);
  }

  AutocompleteMatch alternative_nav_match;
  if (base::FeatureList::IsEnabled(omnibox::kOmniboxAndroidIntranetRedirect)) {
    alternative_nav_match =
        autocomplete_controller_->ComputeAlternativeNavMatch(input_, match);
  }
  ChromeOmniboxNavigationObserverAndroid::Create(
      navigation_handle, profile_, input_.text(), match, alternative_nav_match);
}

base::android::ScopedJavaLocalRef<jobject>
AutocompleteControllerAndroid::GetTemplateUrlForText(
    const std::u16string& text) {
  if (!autocomplete_controller_ ||
      !autocomplete_controller_->keyword_provider()) {
    return nullptr;
  }
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile_);

  // KeywordProvider::GetTemplateURLForText handles text splitting, is_active,
  // and validity checks
  const TemplateURL* template_url =
      autocomplete_controller_->keyword_provider()->GetTemplateUrlForText(
          text, template_url_service);

  if (!template_url) {
    return nullptr;
  }

  return CreateTemplateUrlAndroid(AttachCurrentThread(), template_url);
}

ScopedJavaLocalRef<jobject> AutocompleteControllerAndroid::GetJavaObject()
    const {
  return ScopedJavaLocalRef<jobject>(java_controller_);
}

AutocompleteControllerAndroid::~AutocompleteControllerAndroid() = default;

void AutocompleteControllerAndroid::OnResultChanged(
    AutocompleteController* controller,
    bool default_match_changed) {
  if (!inside_synchronous_start_) {
    NotifySuggestionsReceived(autocomplete_controller_->result());
  }
}

void AutocompleteControllerAndroid::NotifySuggestionsReceived(
    const AutocompleteResult& autocomplete_result) {
  if (is_low_memory_device_ && !autocomplete_controller_->done() &&
      base::FeatureList::IsEnabled(
          omnibox::kSuppressIntermediateACUpdatesOnLowEndDevices)) {
    return;
  }

  JNIEnv* env = AttachCurrentThread();

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile_);
  Java_AutocompleteController_onSuggestionsReceived(
      env, java_controller_,
      autocomplete_result.GetOrCreateJavaObject(env, template_url_service),
      autocomplete_controller_->done());
}

void AutocompleteControllerAndroid::WarmUpRenderProcess() const {
  // It is ok for this to get called multiple times since all the requests
  // will get de-duplicated to the first one.
  content::SpareRenderProcessHostManager::Get().WarmupSpare(profile_);
}

content::WebContents*
AutocompleteControllerAndroid::GetContextualTasksWebContents() const {
  if (contextual_tasks_web_contents_.MaybeValid()) {
    return contextual_tasks_web_contents_.get();
  }
  return nullptr;
}

// static
AutocompleteControllerAndroid*
AutocompleteControllerAndroid::Factory::GetForProfile(Profile* profile) {
  return static_cast<AutocompleteControllerAndroid*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

AutocompleteControllerAndroid::Factory*
AutocompleteControllerAndroid::Factory::GetInstance() {
  static base::NoDestructor<AutocompleteControllerAndroid::Factory> instance;
  return instance.get();
}

AutocompleteControllerAndroid::Factory::Factory()
    : ProfileKeyedServiceFactory(
          "AutocompleteControllerAndroid",
          ProfileSelections::BuildForRegularAndIncognito()) {
  DependsOn(TemplateURLServiceFactory::GetInstance());
  DependsOn(ShortcutsBackendFactory::GetInstance());
}

AutocompleteControllerAndroid::Factory::~Factory() = default;

std::unique_ptr<KeyedService>
AutocompleteControllerAndroid::Factory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  auto* profile = static_cast<Profile*>(context);
  return std::make_unique<AutocompleteControllerAndroid>(profile, false);
}

static ScopedJavaLocalRef<jobject> JNI_AutocompleteController_GetForProfile(
    Profile* profile) {
  AutocompleteControllerAndroid* native_bridge =
      AutocompleteControllerAndroid::Factory::GetForProfile(profile);
  if (!native_bridge) {
    return {};
  }
  return native_bridge->GetJavaObject();
}

DEFINE_JNI(AutocompleteController)
