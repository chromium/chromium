// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/omnibox/composebox_query_controller_bridge.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/base64.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "chrome/browser/android/omnibox/tab_context_capture_request.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/page_content_annotations/page_content_extraction_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/common/channel_info.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/input_state_model_routing.h"
#include "components/contextual_search/internal/composebox_query_controller.h"
#include "components/contextual_tasks/public/account_utils.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_bitmap_processing.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_url_utils.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "net/base/url_util.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

namespace jni_zero {
template <>
inline omnibox::InputType FromJniType<omnibox::InputType>(
    JNIEnv* env,
    const JavaRef<jobject>& val) {
  return static_cast<omnibox::InputType>(
      FromJniType<int32_t>(val.As<JInteger>()));
}

template <>
inline ScopedJavaLocalRef<jobject> ToJniType<omnibox::InputType>(
    JNIEnv* env,
    const omnibox::InputType& val) {
  return ToJniType<JInteger>(std::to_underlying(val));
}
}  // namespace jni_zero

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/omnibox/jni_headers/ComposeboxQueryControllerBridge_jni.h"
#include "chrome/browser/ui/android/omnibox/jni_headers/SuggestedTabInfo_jni.h"
#include "components/contextual_search/jni_headers/InputState_jni.h"

namespace {
bool IsFuseboxEligibleForProfileInternal(Profile* profile) {
  if (!profile) {
    return false;
  }
  if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile->GetPrefs())) {
    return false;
  }
  AimEligibilityService* aim_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  return aim_service && aim_service->IsFuseboxEligible();
}

struct IdentityState {
  bool is_signed_in = false;
  bool browser_identity_matches_aim_identity = false;
};

IdentityState GetIdentityState(Profile* profile) {
  IdentityState identity;
  if (auto* ui_service =
          profile ? contextual_tasks::ContextualTasksUiServiceFactory::
                        GetForBrowserContext(profile)
                  : nullptr) {
    identity.is_signed_in =
        ui_service->IsSignedInToBrowserWithValidCredentials();
    identity.browser_identity_matches_aim_identity =
        identity.is_signed_in && ui_service->IsUrlForPrimaryAccount(GURL());
  } else if (profile && omnibox::kComposeboxDriveIdentityFallback.Get()) {
    // `ContextualTasksUiService` is null when the Contextual Tasks UI is
    // disabled. Fall back to `IdentityManager`.
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    identity.is_signed_in =
        contextual_tasks::IsSignedInToBrowserWithValidCredentials(
            identity_manager);
    identity.browser_identity_matches_aim_identity =
        identity.is_signed_in &&
        contextual_tasks::IsUrlForPrimaryAccount(identity_manager, GURL());
  }
  return identity;
}
}  // namespace

static jni_zero::JniUniquePtr<ComposeboxQueryControllerBridge>
JNI_ComposeboxQueryControllerBridge_Init(
    const base::android::JavaRef<jobject>& java_obj,
    Profile* profile,
    content::WebContents* web_contents) {
  auto* aim_service = AimEligibilityServiceFactory::GetForProfile(profile);
  if (!aim_service || !aim_service->IsAimEligible()) {
    return nullptr;
  }

  // TODO(crbug.com/469142288): this should only disable sharing; for now the
  // resolution is that in M144 we disable all of the fusebox.
  if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile->GetPrefs())) {
    return nullptr;
  }

  return jni_zero::MakeUnique<ComposeboxQueryControllerBridge>(
      java_obj, profile, web_contents);
}

ComposeboxQueryControllerBridge::ComposeboxQueryControllerBridge(
    const base::android::JavaRef<jobject>& java_obj,
    Profile* profile,
    content::WebContents* web_contents)
    : profile_{profile},
      web_contents_{web_contents ? web_contents->GetWeakPtr() : nullptr},
      java_obj_{java_obj} {
  auto query_controller_config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  query_controller_config_params->send_lns_surface = false;
  query_controller_config_params->enable_viewport_images = true;
  query_controller_config_params
      ->prioritize_suggestions_for_the_first_attached_document =
      OmniboxFieldTrial::kOmniboxMultimodalPrioritizeSuggestionsForFirstDocument
          .Get();

  contextual_search::ContextualSearchService* search_service =
      ContextualSearchServiceFactory::GetForProfile(profile);
  session_handle_ = search_service->CreateSession(
      std::move(query_controller_config_params),
      contextual_search::ContextualSearchSource::kOmnibox,
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery);

  if (!session_handle_->CheckSearchContentSharingSettings(
          profile->GetPrefs())) {
    // TODO(https://crbug.com/470404040): Handle should support a broken state
    // where the service is null and calls are no-oped. Otherwise we allow
    // future calls to fail when things already should be disabled.
    return;
  }

  if (AimEligibilityService* aim_service =
          AimEligibilityServiceFactory::GetForProfile(profile_)) {
    aim_eligibility_subscription_ =
        aim_service->RegisterEligibilityChangedCallback(base::BindRepeating(
            &ComposeboxQueryControllerBridge::OnAimEligibilityChanged,
            weak_ptr_factory_.GetWeakPtr()));
  }

  InitializeInputStateModel();

  contextual_tasks::ContextualTasksService* tasks_service =
      contextual_tasks::ContextualTasksServiceFactory::GetForProfile(profile);
  query_contextualizer_ =
      std::make_unique<contextual_tasks::QueryContextualizer>(tasks_service,
                                                              this);

  if (auto* controller = session_handle_->GetController()) {
    controller_observation_.Observe(controller);
  }
}

ComposeboxQueryControllerBridge::ComposeboxQueryControllerBridge(
    std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
        session_handle)
    : profile_(nullptr), session_handle_(std::move(session_handle)) {
  CHECK_IS_TEST();
  CHECK(session_handle_);
  query_contextualizer_ =
      std::make_unique<contextual_tasks::QueryContextualizer>(nullptr, this);
  if (auto* controller = session_handle_->GetController()) {
    controller_observation_.Observe(controller);
  }
}

ComposeboxQueryControllerBridge::PendingSearchUrlRequest::
    PendingSearchUrlRequest(GURL url, base::OnceCallback<void(GURL)> callback)
    : url(std::move(url)), callback(std::move(callback)) {}

ComposeboxQueryControllerBridge::PendingSearchUrlRequest::
    PendingSearchUrlRequest(PendingSearchUrlRequest&&) noexcept = default;

ComposeboxQueryControllerBridge::PendingSearchUrlRequest&
ComposeboxQueryControllerBridge::PendingSearchUrlRequest::operator=(
    PendingSearchUrlRequest&&) noexcept = default;

ComposeboxQueryControllerBridge::PendingSearchUrlRequest::
    ~PendingSearchUrlRequest() = default;

ComposeboxQueryControllerBridge::~ComposeboxQueryControllerBridge() = default;

size_t ComposeboxQueryControllerBridge::GetAttachmentCount() const {
  // Uploaded context tokens are updated as soon as
  // session_handle_->CreateContextToken() is called in the file or tab context
  // upload flows.
  return session_handle_->GetUploadedContextTokens().size();
}

base::WeakPtr<ComposeboxQueryControllerBridge>
ComposeboxQueryControllerBridge::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

GURL ComposeboxQueryControllerBridge::GetTabUrl(
    contextual_tasks::QueryContextualizer::TabId id) {
  // No-op.
  return GURL();
}

SessionID ComposeboxQueryControllerBridge::GetTabSessionId(
    contextual_tasks::QueryContextualizer::TabId id) {
  // No-op.
  return SessionID::InvalidValue();
}

void ComposeboxQueryControllerBridge::GetPageContext(
    contextual_tasks::QueryContextualizer::TabId id,
    base::OnceCallback<void(std::unique_ptr<lens::ContextualInputData>)>
        callback) {
  // No-op.
  std::move(callback).Run(nullptr);
}

bool ComposeboxQueryControllerBridge::IsTabValid(
    contextual_tasks::QueryContextualizer::TabId id) {
  // No-op.
  return false;
}

std::optional<lens::ImageEncodingOptions> ComposeboxQueryControllerBridge::
    GetTabViewportEncodingOptionsForQueryContextualizer() {
  // No-op.
  return std::nullopt;
}

contextual_search::ContextualSearchSessionHandle*
ComposeboxQueryControllerBridge::
    GetOrCreateSessionHandleForQueryContextualizer() {
  return session_handle_.get();
}

void ComposeboxQueryControllerBridge::GetRelevantTabsForQuery(
    const std::string& query_text,
    const std::vector<GURL>& attached_context_urls,
    base::OnceCallback<void(
        std::vector<contextual_tasks::QueryContextualizer::TabId>)> callback) {
  std::move(callback).Run({});
}

void ComposeboxQueryControllerBridge::NotifySessionStarted() {
  session_handle_->NotifySessionStarted();
}

void ComposeboxQueryControllerBridge::NotifySessionAbandoned() {
  pending_tab_context_tokens_.clear();
  if (pending_search_url_request_) {
    base::OnceCallback<void(GURL)> callback =
        std::move(pending_search_url_request_->callback);
    pending_search_url_request_.reset();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), GURL()));
  }
  session_handle_->NotifySessionAbandoned();
}

std::string ComposeboxQueryControllerBridge::AddFile(
    JNIEnv* env,
    const std::string& file_name,
    const std::string& file_type,
    const jni_zero::JavaRef<jbyteArray>& file_data) {
  std::optional<lens::ImageEncodingOptions> image_options;
  if (file_type.find("image") != std::string::npos) {
    image_options = lens::ImageEncodingOptions{.max_size = 1500000,
                                               .max_height = 1600,
                                               .max_width = 1600,
                                               .compression_quality = 40};
  } else if (file_type.find("pdf") != std::string::npos ||
             lens::features::IsLensSendRawFileMediaTypesEnabled()) {
    AimEligibilityService* aim_service =
        AimEligibilityServiceFactory::GetForProfile(profile_);
    if (!aim_service || !aim_service->IsPdfUploadEligible()) {
      return {};
    }
  } else {
    // Unsupported mime type.
    return {};
  }

  CHECK(file_data);
  mojo_base::BigBuffer file_buffer(file_data.GetSize(env));
  base::android::JavaByteArrayToByteSpan(env, file_data,
                                         base::span(file_buffer));
  base::UnguessableToken file_token = session_handle_->CreateContextToken();
  session_handle_->StartFileContextUploadFlow(file_token, file_name, file_type,
                                              std::move(file_buffer),
                                              std::move(image_options));

  return file_token.ToString();
}

std::string ComposeboxQueryControllerBridge::AddDriveFile(
    const std::string& drive_id,
    const std::optional<std::string>& resource_key,
    const std::string& file_name,
    const std::string& mime_type) {
  base::UnguessableToken file_token = session_handle_->CreateContextToken();

  contextual_search::ContextualSearchSessionHandle::DriveUploadParams params{
      .drive_id = drive_id,
      .resource_key = resource_key,
      .mime_type = mime_type,
      .file_name = file_name,
  };
  session_handle_->StartDriveContextUploadFlow(file_token, params);

  return file_token.ToString();
}

std::string ComposeboxQueryControllerBridge::AddTabContext(
    content::WebContents* web_contents,
    bool is_suggested_tab) {
  tabs::TabInterface* const tab =
      tabs::TabInterface::GetFromContents(web_contents);

  if (!tab) {
    return {};
  }

  lens::TabContextualizationController* tab_contextualization_controller =
      lens::TabContextualizationController::From(tab);
  if (!tab_contextualization_controller) {
    return {};
  }

  SessionID tab_session_id = sessions::SessionTabHelper::IdForTab(web_contents);
  base::UnguessableToken file_token = session_handle_->CreateContextToken();
  pending_tab_context_tokens_.insert(file_token);
  // Leak this pointer it will delete itself when it's done.
  TabContextCaptureRequest* tab_context_capture = new TabContextCaptureRequest(
      tab_contextualization_controller, tab,
      base::BindOnce(
          &ComposeboxQueryControllerBridge::StartTabContextUploadFlow,
          weak_ptr_factory_.GetWeakPtr(), file_token, tab_session_id,
          /*was_cached=*/false, base::TimeTicks::Now()));
  tab_context_capture->Start();

  return file_token.ToString();
}

std::string ComposeboxQueryControllerBridge::AddTabContextFromCache(
    int64_t tab_id,
    bool is_suggested_tab) {
  page_content_annotations::PageContentExtractionService* service =
      page_content_annotations::PageContentExtractionServiceFactory::
          GetForProfile(profile_);
  if (!service || !service->IsOnDiskCacheEnabled()) {
    return {};
  }

  base::UnguessableToken file_token = session_handle_->CreateContextToken();
  pending_tab_context_tokens_.insert(file_token);

  service->GetPageContentFromOnDiskCache(
      tab_id,
      base::BindOnce(
          &ComposeboxQueryControllerBridge::OnGetPageContentFromCache,
          weak_ptr_factory_.GetWeakPtr(), file_token, base::TimeTicks::Now()));

  return file_token.ToString();
}

std::unique_ptr<ComposeboxQueryController::CreateSearchUrlRequestInfo>
ComposeboxQueryControllerBridge::CreateSearchUrlRequestInfoFromUrl(GURL url) {
  std::unique_ptr<ComposeboxQueryController::CreateSearchUrlRequestInfo>
      search_url_request_info = std::make_unique<
          ComposeboxQueryController::CreateSearchUrlRequestInfo>();
  net::GetValueForKeyInQuery(url, "q", &search_url_request_info->query_text);
  search_url_request_info->additional_params =
      lens::GetParametersMapWithoutQuery(url);
  search_url_request_info->query_start_time = base::Time::Now();
  search_url_request_info->aim_entry_point =
      omnibox::ANDROID_CHROME_FUSEBOX_ENTRY_POINT;
  return search_url_request_info;
}

void ComposeboxQueryControllerBridge::OnSearchUrlCreated(
    base::OnceCallback<void(GURL)> callback,
    GURL url) {
  // Store a copy of the session handle in the central web contents helper with
  // the tab session IDs. This is required to answer IsTabInContext() correctly
  // during navigation interception.
  // TODO(crbug.com/470404040): Deduplicate session handle copying and state
  // transfer logic with ContextualSearchboxHandler::OpenUrl.
  if (web_contents_ && session_handle_) {
    contextual_search::ContextualSearchService* search_service =
        ContextualSearchServiceFactory::GetForProfile(profile_);
    if (search_service) {
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          handle_copy =
              search_service->GetSession(session_handle_->session_id(),
                                         session_handle_->invocation_source());
      if (handle_copy) {
        handle_copy->SetSubmittedContextTokens(
            session_handle_->GetSubmittedContextTokens());
        handle_copy->CheckSearchContentSharingSettings(profile_->GetPrefs());

        auto* helper =
            ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
                web_contents_.get());
        helper->SetTaskSession(std::nullopt, std::move(handle_copy), nullptr);
      }
    }
  }

  std::move(callback).Run(url);
}

void ComposeboxQueryControllerBridge::ContextualizeAndCreateSearchUrl(
    std::unique_ptr<ComposeboxQueryController::CreateSearchUrlRequestInfo>
        search_url_request_info,
    base::OnceCallback<void(GURL)> callback) {
  std::string query_text = search_url_request_info->query_text;

  auto search_url_callback = base::BindOnce(
      &contextual_search::ContextualSearchSessionHandle::CreateSearchUrl,
      session_handle_->AsWeakPtr(), std::move(search_url_request_info),
      base::BindOnce(&ComposeboxQueryControllerBridge::OnSearchUrlCreated,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));

  contextual_tasks::QueryContextualizer::ContextualizeParams params;
  params.task_id = std::nullopt;
  params.query_text = query_text;
  params.on_ineligible_callback = base::DoNothing();
  params.on_processed_callback = base::DoNothing();
  params.complete_callback = base::BindOnce(
      [](base::OnceClosure closure,
         base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
             ignored_handle) { std::move(closure).Run(); },
      std::move(search_url_callback));
  params.enable_smart_tab_selection = false;
  query_contextualizer_->Contextualize(std::move(params));
}

void ComposeboxQueryControllerBridge::GetAimUrlFromInputState(
    GURL url,
    base::OnceCallback<void(GURL)> callback) {
  if (pending_search_url_request_) {
    base::OnceCallback<void(GURL)> stale_callback =
        std::move(pending_search_url_request_->callback);
    pending_search_url_request_.reset();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(stale_callback), GURL()));
  }
  if (!pending_tab_context_tokens_.empty()) {
    pending_search_url_request_.emplace(std::move(url), std::move(callback));
    return;
  }
  auto search_url_request_info =
      CreateSearchUrlRequestInfoFromUrl(std::move(url));
  ApplyInputStateToRequest(input_state_model_.get(), *search_url_request_info);
  if (input_state_model_ &&
      input_state_model_->dynamic_aim_fulfillment_enabled()) {
    if (auto* metrics_recorder = session_handle_->GetMetricsRecorder()) {
      using Destination =
          contextual_search::ContextualSearchDynamicAimFulfillmentDestination;
      metrics_recorder->RecordDynamicAimFulfillmentDestination(
          search_url_request_info->search_url_type ==
                  ComposeboxQueryController::SearchUrlType::kAim
              ? Destination::kAim
              : Destination::kSrp);
    }
  }
  ContextualizeAndCreateSearchUrl(std::move(search_url_request_info),
                                  std::move(callback));
}

// static
void ComposeboxQueryControllerBridge::ApplyInputStateToRequest(
    contextual_search::InputStateModel* model,
    ComposeboxQueryController::CreateSearchUrlRequestInfo& request_info) {
  if (!model) {
    return;
  }
  if (model->dynamic_aim_fulfillment_enabled()) {
    // Typed queries go where the model decided (AIM or SRP). Suggestions carry
    // their own params for routing.
    contextual_search::FulfillmentDecision decision =
        contextual_search::ResolveSubmitFulfillment(
            model->GetFulfillmentDecision(),
            std::move(request_info.additional_params));
    request_info.additional_params = std::move(decision.url_params);
    request_info.search_url_type =
        decision.will_fulfill_in_aim
            ? ComposeboxQueryController::SearchUrlType::kAim
            : ComposeboxQueryController::SearchUrlType::kSrp;
    return;
  }
  for (const auto& [key, value] : model->GetAdditionalQueryParams()) {
    request_info.additional_params[key] = value;
  }
}

// static
void ComposeboxQueryControllerBridge::EnableDynamicAimFulfillment(
    contextual_search::InputStateModel& model,
    const omnibox::AimEligibilityResponse& response) {
  model.EnableDynamicAimFulfillment();
  UpdateServerSrpInputMode(model, &response);
}

// static
void ComposeboxQueryControllerBridge::UpdateServerSrpInputMode(
    contextual_search::InputStateModel& model,
    const omnibox::AimEligibilityResponse* response) {
  if (!model.dynamic_aim_fulfillment_enabled()) {
    return;
  }
  model.SetServerSrpInputMode(
      response ? contextual_search::ServerSrpInputModeFromResponse(*response)
               : std::nullopt);
}

// static
void ComposeboxQueryControllerBridge::RemoveAttachmentFromSession(
    contextual_search::ContextualSearchSessionHandle& session_handle,
    const base::UnguessableToken& token) {
  if (session_handle.DeleteFile(token)) {
    return;
  }
  contextual_search::ContextualSearchContextController* controller =
      session_handle.GetController();
  if (!controller || !controller->GetFileInfo(token)) {
    session_handle.RemoveUploadedContextToken(token);
  }
}

void ComposeboxQueryControllerBridge::RemoveAttachment(
    const std::string& token) {
  std::optional<base::UnguessableToken> unguessable_token =
      base::UnguessableToken::DeserializeFromString(token);
  if (unguessable_token.has_value()) {
    base::WeakPtr<ComposeboxQueryControllerBridge> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    RemoveAttachmentFromSession(*session_handle_, unguessable_token.value());
    if (input_state_model_) {
      input_state_model_->OnContextChanged();
    }
    if (weak_this) {
      OnTabContextCaptureFinished(unguessable_token.value());
    }
  }
}

bool ComposeboxQueryControllerBridge::IsFuseboxEligible() {
  return IsFuseboxEligibleForProfileInternal(profile_);
}

void ComposeboxQueryControllerBridge::SetActiveTool(
    omnibox::ToolKey tool_mode) {
  if (input_state_model_) {
    input_state_model_->SetActiveTool(tool_mode);
  }
}

void ComposeboxQueryControllerBridge::SetActiveModel(
    omnibox::ModelKey model_mode) {
  if (input_state_model_) {
    input_state_model_->SetActiveModel(model_mode);
  }
}

void ComposeboxQueryControllerBridge::EnterExplicitAimMode() {
  if (input_state_model_) {
    input_state_model_->EnterAimMode();
  }
}

std::unique_ptr<lens::proto::LensOverlaySuggestInputs>
ComposeboxQueryControllerBridge::CreateLensOverlaySuggestInputs() const {
  std::optional<lens::proto::LensOverlaySuggestInputs> suggest_inputs =
      session_handle_->GetSuggestInputs();
  if (!suggest_inputs.has_value()) {
    return std::make_unique<lens::proto::LensOverlaySuggestInputs>();
  }
  return std::make_unique<lens::proto::LensOverlaySuggestInputs>(
      *suggest_inputs);
}

void ComposeboxQueryControllerBridge::OnContextUploadStatusChanged(
    const base::UnguessableToken& context_token,
    lens::MimeType mime_type,
    contextual_search::ContextUploadStatus context_upload_status,
    const std::optional<contextual_search::ContextUploadErrorType>&
        error_type) {
  const bool update_before_java =
      contextual_search::IsValidContextUploadStatusForMultimodalRequest(
          context_upload_status);
  // For active or successful uploads, update `input_state_model_` first so
  // synchronous Java observers (such as zero-suggest reloads once wired to
  // `InputState`) read up-to-date state. For failed or expired statuses, notify
  // Java first so it can remove the failed token before `InputStateModel`
  // recalculates routing and avoid latching AI Mode on a failed pending tab.
  if (update_before_java && input_state_model_) {
    input_state_model_->OnContextChanged();
  }

  base::WeakPtr<ComposeboxQueryControllerBridge> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  NotifyJavaContextUploadStatusChanged(
      context_token, context_upload_status,
      error_type.value_or(contextual_search::ContextUploadErrorType::kUnknown));
  if (!weak_this) {
    return;
  }

  if (!update_before_java && input_state_model_) {
    input_state_model_->OnContextChanged();
  }
}

void ComposeboxQueryControllerBridge::NotifyJavaContextUploadStatusChanged(
    const base::UnguessableToken& context_token,
    contextual_search::ContextUploadStatus context_upload_status,
    contextual_search::ContextUploadErrorType error_type) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_ComposeboxQueryControllerBridge_onContextUploadStatusChanged(
      env, java_obj_, context_token.ToString(),
      static_cast<int>(context_upload_status), static_cast<int>(error_type));
}

void ComposeboxQueryControllerBridge::OnControllerDestroyed() {
  controller_observation_.Reset();
}

void ComposeboxQueryControllerBridge::OnGetPageContentFromCache(
    const base::UnguessableToken& context_token,
    base::TimeTicks start_time,
    std::optional<optimization_guide::proto::PageContext> page_context) {
  // TODO(crbug.com/457869241): Merge this and the code in
  // TabContextualizationController.
  if (!page_context.has_value()) {
    StartTabContextUploadFlow(context_token, /*tab_session_id=*/std::nullopt,
                              /*was_cached=*/true, start_time, nullptr);
    return;
  }

  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;

  // Page URL and Title.
  if (page_context->has_url()) {
    input_data->page_url = GURL(page_context->url());
  }
  if (page_context->has_title()) {
    input_data->page_title = page_context->title();
  }

#if BUILDFLAG(ENABLE_PDF)
  // TODO(crbug.com/457869538): Handle pdf.
#endif  // BUILDFLAG(ENABLE_PDF)

  // If the page is not a PDF, get the annotated page content.
  if (page_context->has_annotated_page_content()) {
    std::string serialized_apc;
    page_context->annotated_page_content().SerializeToString(&serialized_apc);
    input_data->context_input->emplace_back(
        std::vector<uint8_t>(serialized_apc.begin(), serialized_apc.end()),
        lens::MimeType::kAnnotatedPageContent);
  }

  if (page_content_annotations::features::kPageContentCacheEnableScreenshot
          .Get() &&
      page_context->has_tab_screenshot()) {
    const std::string& base64_string = page_context->tab_screenshot();
    std::string png_data_string;

    if (base::Base64Decode(base64_string, &png_data_string)) {
      input_data->viewport_screenshot_bytes =
          std::vector<uint8_t>(png_data_string.begin(), png_data_string.end());
    }
  }

  StartTabContextUploadFlow(context_token, /*tab_session_id=*/std::nullopt,
                            /*was_cached=*/true, start_time,
                            std::move(input_data));
}

void ComposeboxQueryControllerBridge::StartTabContextUploadFlow(
    const base::UnguessableToken& context_token,
    std::optional<SessionID> tab_session_id,
    bool was_cached,
    base::TimeTicks start_time,
    std::unique_ptr<lens::ContextualInputData> page_content_data) {
  base::WeakPtr<ComposeboxQueryControllerBridge> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (page_content_data && tab_session_id.has_value() &&
      tab_session_id->is_valid()) {
    page_content_data->tab_session_id = *tab_session_id;
  }
  if (!page_content_data || !page_content_data->context_input.has_value() ||
      page_content_data->context_input->size() <= 0) {
    session_handle_->RemoveUploadedContextToken(context_token);
    OnContextUploadStatusChanged(
        context_token, lens::MimeType::kUnknown,
        contextual_search::ContextUploadStatus::kValidationFailed,
        contextual_search::ContextUploadErrorType::kBrowserProcessingError);
    if (weak_this) {
      OnTabContextCaptureFinished(context_token);
    }
    return;
  }
  base::UmaHistogramMediumTimes(
      was_cached
          ? "Android.ComposeboxQueryController.AddTabContextCachedDuration"
          : "Android.ComposeboxQueryController.AddTabContextDuration",
      base::TimeTicks::Now() - start_time);

  std::optional<lens::ImageEncodingOptions> image_options =
      lens::ImageEncodingOptions{.max_size = 1500000,
                                 .max_height = 1600,
                                 .max_width = 1600,
                                 .compression_quality = 40};

  session_handle_->StartTabContextUploadFlow(
      context_token, std::move(page_content_data), std::move(image_options));
  if (weak_this) {
    OnTabContextCaptureFinished(context_token);
  }
}

void ComposeboxQueryControllerBridge::OnTabContextCaptureFinished(
    const base::UnguessableToken& context_token) {
  pending_tab_context_tokens_.erase(context_token);
  if (pending_tab_context_tokens_.empty() && pending_search_url_request_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &ComposeboxQueryControllerBridge::RunPendingSearchUrlRequest,
            weak_ptr_factory_.GetWeakPtr()));
  }
}

void ComposeboxQueryControllerBridge::RunPendingSearchUrlRequest() {
  if (pending_tab_context_tokens_.empty() && pending_search_url_request_) {
    PendingSearchUrlRequest request = std::move(*pending_search_url_request_);
    pending_search_url_request_.reset();
    GetAimUrlFromInputState(std::move(request.url),
                            std::move(request.callback));
  }
}

void ComposeboxQueryControllerBridge::OnInputStateChanged(
    const contextual_search::InputState& state) {
  JNIEnv* env = base::android::AttachCurrentThread();

  std::vector<std::vector<uint8_t>> tool_configs;
  for (const auto& config : state.tool_configs) {
    std::string serialized;
    config.SerializeToString(&serialized);
    tool_configs.emplace_back(
        std::vector<uint8_t>(serialized.begin(), serialized.end()));
  }

  std::vector<std::vector<uint8_t>> model_configs;
  for (const auto& config : state.model_configs) {
    std::string serialized;
    config.SerializeToString(&serialized);
    model_configs.emplace_back(
        std::vector<uint8_t>(serialized.begin(), serialized.end()));
  }

  std::vector<std::vector<uint8_t>> input_type_configs;
  for (const auto& config : state.input_type_configs) {
    std::string serialized;
    config.SerializeToString(&serialized);
    input_type_configs.emplace_back(
        std::vector<uint8_t>(serialized.begin(), serialized.end()));
  }

  std::vector<uint8_t> tools_section_config;
  if (state.tools_section_config.has_value()) {
    std::string serialized;
    state.tools_section_config->SerializeToString(&serialized);
    tools_section_config.assign(serialized.begin(), serialized.end());
  }

  std::vector<uint8_t> model_section_config;
  if (state.model_section_config.has_value()) {
    std::string serialized;
    state.model_section_config->SerializeToString(&serialized);
    model_section_config.assign(serialized.begin(), serialized.end());
  }

  base::TimeTicks start_time = base::TimeTicks::Now();
  base::android::ScopedJavaLocalRef<jobject> j_input_state =
      contextual_search::Java_InputState_Constructor(
          env, state.hint_text, state.allowed_input_types,
          state.disabled_input_types, state.max_total_inputs,
          state.max_inputs_by_type,
          base::android::ToJavaArrayOfByteArray(env, input_type_configs),
          state.active_tool, state.allowed_tools, state.disabled_tools,
          state.image_gen_upload_active,
          base::android::ToJavaArrayOfByteArray(env, tool_configs),
          tools_section_config, state.active_model, state.GetDefaultModel(),
          state.allowed_models, state.disabled_models,
          base::android::ToJavaArrayOfByteArray(env, model_configs),
          model_section_config, state.will_fulfill_in_aim);

  Java_ComposeboxQueryControllerBridge_onInputStateChanged(env, java_obj_,
                                                           j_input_state);
  base::UmaHistogramTimes(
      "Android.ComposeboxQueryController.OnInputStateChangedDuration",
      base::TimeTicks::Now() - start_time);
}

void ComposeboxQueryControllerBridge::OnAimEligibilityChanged() {
  if (!input_state_model_) {
    return;
  }
  IdentityState identity = GetIdentityState(profile_);
  input_state_model_->SetIdentityState(
      identity.is_signed_in, identity.browser_identity_matches_aim_identity);
  AimEligibilityService* aim_service =
      AimEligibilityServiceFactory::GetForProfile(profile_);
  if (const omnibox::SearchboxConfig* config =
          aim_service ? aim_service->GetSearchboxConfig() : nullptr) {
    input_state_model_->UpdateConfig(*config);
  }
  UpdateServerSrpInputMode(
      *input_state_model_,
      aim_service ? &aim_service->GetMostRecentResponse() : nullptr);
}

void ComposeboxQueryControllerBridge::ResetInputStateModel() {
  input_state_model_.reset();
}

void ComposeboxQueryControllerBridge::UpdateSuggestedTabContext(
    const contextual_tasks::SuggestedTabInfo* suggested_tab) {
  JNIEnv* env = base::android::AttachCurrentThread();
  std::vector<base::android::ScopedJavaLocalRef<jobject>> j_suggested_tabs;
  if (suggested_tab) {
    j_suggested_tabs.push_back(
        contextual_tasks::Java_SuggestedTabInfo_Constructor(
            env, suggested_tab->tab_id, suggested_tab->title,
            suggested_tab->url,
            suggested_tab->last_active.since_origin().InMilliseconds()));
  }

  Java_ComposeboxQueryControllerBridge_onSuggestedTabsUpdated(env, java_obj_,
                                                              j_suggested_tabs);
}

void ComposeboxQueryControllerBridge::OnTaskChanged() {
  // TODO(crbug.com/493281303): Implement this.
}

void ComposeboxQueryControllerBridge::InitializeInputStateModel() {
  AimEligibilityService* aim_service =
      AimEligibilityServiceFactory::GetForProfile(profile_);
  IdentityState identity = GetIdentityState(profile_);
  const omnibox::SearchboxConfig* config_ptr =
      aim_service ? aim_service->GetSearchboxConfig() : nullptr;
  input_state_model_ = std::make_unique<contextual_search::InputStateModel>(
      *session_handle_, config_ptr ? *config_ptr : omnibox::SearchboxConfig(),
      GURL(), profile_ ? profile_->IsOffTheRecord() : false,
      identity.is_signed_in, identity.browser_identity_matches_aim_identity);
  if (omnibox::IsDynamicAimFulfillmentEnabledForAndroidOmnibox()) {
    if (aim_service) {
      EnableDynamicAimFulfillment(*input_state_model_,
                                  aim_service->GetMostRecentResponse());
    } else {
      input_state_model_->EnableDynamicAimFulfillment();
    }
  }
  input_state_subscription_ = input_state_model_->Subscribe(
      base::BindRepeating(&ComposeboxQueryControllerBridge::OnInputStateChanged,
                          weak_ptr_factory_.GetWeakPtr()));
  input_state_model_->Initialize();
}

void ComposeboxQueryControllerBridge::UpdateStateFromUrl(const GURL& url) {
  if (input_state_model_) {
    input_state_model_->UpdateStateFromUrl(url);
  }
}

// Returns an empty list as tab selection state for this workflow is managed
// on the Java side in Clank, and this method is primarily consumed by
// Desktop-specific WebUI controllers.
std::vector<int32_t> ComposeboxQueryControllerBridge::GetSelectedTabIds()
    const {
  return {};
}

// static
std::unique_ptr<ComposeboxQueryControllerBridge>
ComposeboxQueryControllerBridge::CreateForTesting(
    Profile* profile,
    content::WebContents* web_contents) {
  CHECK_IS_TEST();
  JNIEnv* env = base::android::AttachCurrentThread();
  return std::make_unique<ComposeboxQueryControllerBridge>(
      Java_ComposeboxQueryControllerBridge_Constructor(env),  // IN-TEST
      profile, web_contents);
}

static bool JNI_ComposeboxQueryControllerBridge_IsFuseboxEligibleForProfile(
    Profile* profile) {
  return IsFuseboxEligibleForProfileInternal(profile);
}

DEFINE_JNI(ComposeboxQueryControllerBridge)
