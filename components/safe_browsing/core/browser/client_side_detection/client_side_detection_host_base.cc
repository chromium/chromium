// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/client_side_detection/client_side_detection_host_base.h"

#include <algorithm>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/system/sys_info.h"
#include "base/task/thread_pool.h"
#include "base/time/default_tick_clock.h"
#include "base/trace_event/trace_event.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/history/core/browser/history_service.h"
#include "components/safe_browsing/core/browser/client_side_detection/client_side_detection_feature_cache_base.h"
#include "components/safe_browsing/core/browser/client_side_detection/client_side_detection_service_base.h"
#include "components/safe_browsing/core/browser/verdict_cache_manager.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/phishing_classifier/scorer.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/safe_browsing/core/common/safebrowsing_switches.h"
#include "components/safe_browsing/core/common/utils.h"
#include "components/url_formatter/url_fixer.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace safe_browsing {

namespace {

bool ShouldRecordFinchActiveGroup(std::string_view group) {
  const bool is_experimental =
      group.contains("Enabled") || group.contains("Control");
  const bool is_excluded =
      group.contains("Preperiod") || group.contains("Launch");
  return is_experimental && !is_excluded;
}

bool HasSafeBrowsingPrefix(std::string_view name) {
  return name.starts_with("ClientSideDetection") ||
         name.starts_with("SafeBrowsing");
}

// Populates `population`'s `finch_active_groups` from active non-low-anonymity
// field trials whose trial name or associated feature name(s) start with
// `ClientSideDetection` or `SafeBrowsing`.
void AddCsdFinchActiveGroups(ChromeUserPopulation* population) {
#if !BUILDFLAG(IS_IOS)
  const base::FieldTrial* second_force_request_trial =
      base::FeatureList::GetFieldTrial(
          kClientSideDetectionSecondForceRequestWithDelay);
#endif
  const base::FieldTrial* keyboard_lock_delay_trial =
      base::FeatureList::GetFieldTrial(
          kClientSideDetectionKeyboardLockUniformPageDelay);

  base::FieldTrial::ActiveGroups active_groups;
  base::FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
  base::FeatureList* feature_list = base::FeatureList::GetInstance();
  for (const auto& active : active_groups) {
    // Skip trials which have their own more detailed custom per-ping
    // tags added in `AddMiscellaneousMetadataToClientPhishingRequest`.
    if (
#if !BUILDFLAG(IS_IOS)
        (second_force_request_trial &&
         active.trial_name == second_force_request_trial->trial_name()) ||
#endif
        (keyboard_lock_delay_trial &&
         active.trial_name == keyboard_lock_delay_trial->trial_name()) ||
        !ShouldRecordFinchActiveGroup(active.group_name)) {
      continue;
    }
    const bool matches =
        HasSafeBrowsingPrefix(active.trial_name) ||
        (feature_list &&
         std::ranges::any_of(feature_list->GetFeaturesAssociatedWithTrial(
                                 {.trial_name = active.trial_name}),
                             HasSafeBrowsingPrefix));
    if (!matches) {
      continue;
    }
    std::string entry =
        base::StrCat({active.trial_name, ".", active.group_name});
    if (!std::ranges::contains(population->finch_active_groups(), entry)) {
      population->add_finch_active_groups(std::move(entry));
    }
  }
}

PhishingDetectorResult ToPhishingDetectorResult(
    PhishingClassifier::Result result) {
  switch (result) {
    case PhishingClassifier::Result::kSuccess:
      return PhishingDetectorResult::CLASSIFICATION_SUCCESS;
    case PhishingClassifier::Result::kInvalidScore:
      return PhishingDetectorResult::INVALID_SCORE;
    case PhishingClassifier::Result::kInvalidURLFormatRequest:
      return PhishingDetectorResult::INVALID_URL_FORMAT_REQUEST;
    case PhishingClassifier::Result::kInvalidDocumentLoader:
      return PhishingDetectorResult::INVALID_DOCUMENT_LOADER;
    case PhishingClassifier::Result::kURLFeatureExtractionFailed:
      return PhishingDetectorResult::URL_FEATURE_EXTRACTION_FAILED;
    case PhishingClassifier::Result::kDOMExtractionFailed:
      return PhishingDetectorResult::DOM_EXTRACTION_FAILED;
    case PhishingClassifier::Result::kTermExtractionFailed:
      return PhishingDetectorResult::TERM_EXTRACTION_FAILED;
    case PhishingClassifier::Result::kVisualExtractionFailed:
      return PhishingDetectorResult::VISUAL_EXTRACTION_FAILED;
  }
}

ClientSideDetectionHostBase::ImageEmbeddingResult ToImageEmbeddingResult(
    PhishingImageEmbedder::Result result) {
  switch (result) {
    case PhishingImageEmbedder::Result::kSuccess:
      return ClientSideDetectionHostBase::ImageEmbeddingResult::kSuccess;
    case PhishingImageEmbedder::Result::kInvalidURLFormatRequest:
      return ClientSideDetectionHostBase::ImageEmbeddingResult::
          kInvalidURLFormatRequest;
    case PhishingImageEmbedder::Result::kInvalidDocumentLoader:
      return ClientSideDetectionHostBase::ImageEmbeddingResult::
          kInvalidDocumentLoader;
    case PhishingImageEmbedder::Result::kVisualExtractionFailed:
      return ClientSideDetectionHostBase::ImageEmbeddingResult::kFailed;
  }
}

// Normalizes a potential command to account for capitalization, pathing, and
// file extensions.
std::string NormalizeToken(std::u16string_view token) {
  base::FilePath path(base::FilePath::FromUTF16Unsafe(token));
  std::string filename = path.BaseName().RemoveExtension().AsUTF8Unsafe();
  return base::ToLowerASCII(filename);
}

bool IsPossibleURL(std::string_view token, bool obfuscation_signals_enabled) {
  if (obfuscation_signals_enabled) {
    if (token.starts_with("//")) {
      token.remove_prefix(2);
    }
    if (std::ranges::all_of(token, &base::IsAsciiDigit<char>)) {
      return false;
    }
  }
  GURL url = url_formatter::FixupURL(std::string(token), "");
  if (!url.is_valid()) {
    return false;
  }

  bool has_real_domain =
      !net::registry_controlled_domains::GetDomainAndRegistry(
           url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)
           .empty();
  bool is_ip = url.HostIsIPAddress();

  return has_real_domain || is_ip;
}

constexpr bool IsValidVariableStart(char c) {
  return base::IsAsciiAlpha(c) || c == '_';
}

constexpr bool IsValidVariableChar(char c) {
  return base::IsAsciiAlphaNumeric(c) || c == '_';
}

int CountPairedVariableExpansions(std::string_view token, char delimiter) {
  int count = 0;
  size_t pos = 0;
  while (pos < token.size()) {
    size_t start = token.find(delimiter, pos);
    if (start == std::string_view::npos) {
      break;
    }
    size_t name_start = start + 1;
    if (name_start >= token.size() ||
        !IsValidVariableStart(token[name_start])) {
      pos = name_start;
      continue;
    }
    size_t name_end = name_start + 1;
    while (name_end < token.size() && IsValidVariableChar(token[name_end])) {
      ++name_end;
    }
    if (name_end < token.size() && token[name_end] == delimiter) {
      ++count;
      pos = name_end + 1;
    } else {
      pos = name_end;
    }
  }
  return count;
}

int CountPowerShellEnvExpansions(std::string_view lower_token) {
  constexpr std::string_view kEnvPrefix = "$env:";
  int count = 0;
  size_t pos = 0;
  while (pos < lower_token.size()) {
    size_t start = lower_token.find(kEnvPrefix, pos);
    if (start == std::string_view::npos) {
      break;
    }
    size_t name_start = start + kEnvPrefix.size();
    if (name_start >= lower_token.size() ||
        !IsValidVariableStart(lower_token[name_start])) {
      pos = name_start;
      continue;
    }
    size_t name_end = name_start + 1;
    while (name_end < lower_token.size() &&
           IsValidVariableChar(lower_token[name_end])) {
      ++name_end;
    }
    ++count;
    pos = name_end;
  }
  return count;
}

int CountBracedVariableExpansions(std::string_view raw_payload) {
  constexpr std::string_view kBracedPrefix = "${";
  int count = 0;
  size_t pos = 0;
  while (pos < raw_payload.size()) {
    size_t start = raw_payload.find(kBracedPrefix, pos);
    if (start == std::string_view::npos) {
      break;
    }
    size_t name_start = start + kBracedPrefix.size();
    if (name_start >= raw_payload.size() ||
        !IsValidVariableStart(raw_payload[name_start])) {
      pos = name_start;
      continue;
    }
    size_t name_end = name_start + 1;
    while (name_end < raw_payload.size() &&
           IsValidVariableChar(raw_payload[name_end])) {
      ++name_end;
    }
    if (name_end < raw_payload.size() && raw_payload[name_end] == '}') {
      ++count;
      pos = name_end + 1;
    } else {
      pos = name_end;
    }
  }
  return count;
}

int CountSubstringVariableExpansions(std::string_view raw_payload,
                                     char delimiter) {
  int count = 0;
  size_t pos = 0;
  while (pos < raw_payload.size()) {
    size_t start = raw_payload.find(delimiter, pos);
    if (start == std::string_view::npos) {
      break;
    }
    size_t name_start = start + 1;
    if (name_start >= raw_payload.size() ||
        !IsValidVariableStart(raw_payload[name_start])) {
      pos = name_start;
      continue;
    }
    size_t name_end = name_start + 1;
    while (name_end < raw_payload.size() &&
           IsValidVariableChar(raw_payload[name_end])) {
      ++name_end;
    }
    if (name_end >= raw_payload.size() || raw_payload[name_end] != ':') {
      pos =
          (name_end < raw_payload.size() && raw_payload[name_end] == delimiter)
              ? name_end + 1
              : name_end;
      continue;
    }
    size_t mod_start = name_end + 1;
    size_t mod_end = raw_payload.find(delimiter, mod_start);
    if (mod_end == std::string_view::npos) {
      break;
    }
    std::string_view modifier =
        raw_payload.substr(mod_start, mod_end - mod_start);
    if (modifier.starts_with('~') ||
        modifier.find('=') != std::string_view::npos) {
      ++count;
      pos = mod_end + 1;
    } else {
      pos = mod_end;
    }
  }
  return count;
}

// Threshold value used to skip the intelligent scan.
constexpr int kInnerTextMinThresholdBytes = 5;

void LogPhishingDetectionResult(ClientSideDetectionType request_type,
                                PhishingDetectorResult result,
                                std::optional<base::TimeDelta> duration) {
  std::string_view request_type_name = GetRequestTypeName(request_type);
  base::UmaHistogramEnumeration(
      "SBClientPhishing.PhishingDetectorResult", result,
      static_cast<PhishingDetectorResult>(PhishingDetectorResult_MAX + 1));
  base::UmaHistogramEnumeration(
      base::StrCat(
          {"SBClientPhishing.PhishingDetectorResult.", request_type_name}),
      result,
      static_cast<PhishingDetectorResult>(PhishingDetectorResult_MAX + 1));
  if (duration) {
    base::UmaHistogramMediumTimes("SBClientPhishing.PhishingDetectionDuration",
                                  duration.value());
    base::UmaHistogramMediumTimes(
        base::StrCat(
            {"SBClientPhishing.PhishingDetectionDuration.", request_type_name}),
        duration.value());
  }
}

void LogLlamaForcedTriggerInfoFields(
    LlamaForcedTriggerInfo llama_forced_trigger_info) {
  base::UmaHistogramBoolean(
      "SBClientPhishing.LlamaForcedTriggerInfo.IntelligentScan",
      llama_forced_trigger_info.intelligent_scan());
  size_t rule_infos_size =
      llama_forced_trigger_info.llama_trigger_rule_infos().size();
  base::UmaHistogramCounts100(
      "SBClientPhishing.LlamaForcedTriggerInfo.LlamaTriggerRuleInfosSize",
      rule_infos_size);
  for (size_t i = 0; i < rule_infos_size; i++) {
    base::UmaHistogramCounts1000(
        "SBClientPhishing.LlamaForcedTriggerInfo.LlamaTriggerRuleId",
        llama_forced_trigger_info.llama_trigger_rule_infos()
            .at(i)
            .llama_trigger_rule_id());
  }
}

void WriteFeaturesToDisk(const ClientPhishingRequest& features,
                         const base::FilePath& base_path) {
  base::FilePath path =
      base_path.AppendASCII(base::Uuid::GenerateRandomV4().AsLowercaseString());
  base::File file(path, base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  if (!file.IsValid()) {
    return;
  }
  file.WriteAtCurrentPos(base::as_byte_span(features.SerializeAsString()));
}

bool HasDebugFeatureDirectory() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kCsdDebugFeatureDirectoryFlag);
}

base::FilePath GetDebugFeatureDirectory() {
  return base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
      switches::kCsdDebugFeatureDirectoryFlag);
}

void RecordAsyncCheckTriggerForceRequestResult(
    ClientSideDetectionHostBase::AsyncCheckTriggerForceRequestResult result) {
  base::UmaHistogramEnumeration(
      "SBClientPhishing.ClientSideDetection."
      "AsyncCheckTriggerForceRequestResult",
      result);
}

}  // namespace

std::string_view GetRequestTypeName(
    ClientSideDetectionType client_side_detection_type) {
  switch (client_side_detection_type) {
    case safe_browsing::ClientSideDetectionType::
        CLIENT_SIDE_DETECTION_TYPE_UNSPECIFIED:
      return "Unknown";
    case safe_browsing::ClientSideDetectionType::FORCE_REQUEST:
      return "ForceRequest";
    case safe_browsing::ClientSideDetectionType::NOTIFICATION_PERMISSION_PROMPT:
      return "NotificationPermissionPrompt";
    case safe_browsing::ClientSideDetectionType::TRIGGER_MODELS:
      return "TriggerModel";
    case safe_browsing::ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED:
      return "KeyboardLockRequested";
    case safe_browsing::ClientSideDetectionType::POINTER_LOCK_REQUESTED:
      return "PointerLockRequested";
    case safe_browsing::ClientSideDetectionType::VIBRATION_API:
      return "VibrationApi";
    case safe_browsing::ClientSideDetectionType::FULLSCREEN_API:
      return "FullscreenApi";
    case safe_browsing::ClientSideDetectionType::CLIPBOARD_COPY_API:
      return "ClipboardCopyApi";
    case safe_browsing::ClientSideDetectionType::CREDIT_CARD_FORM:
      return "CreditCardForm";
    case safe_browsing::ClientSideDetectionType::IMAGE_EMBEDDING_MATCH:
      return "ImageEmbeddingMatch";
    case safe_browsing::ClientSideDetectionType::USER_REPORT:
      return "UserReport";
    case safe_browsing::ClientSideDetectionType::UNFAMILIAR_LOGIN_PAGE:
      return "UnfamiliarLoginPage";
    case safe_browsing::ClientSideDetectionType::POLICY_ENGINE:
      return "PolicyEngine";
  }
}

ClientSideDetectionHostBase::ClientSideDetectionHostBase(
    base::WeakPtr<ClientSideDetectionServiceBase> csd_service,
    VerdictCacheManager* cache_manager,
    IntelligentScanDelegate* intelligent_scan_delegate,
    PrefService* pref_service,
    std::unique_ptr<SafeBrowsingTokenFetcher> token_fetcher,
    history::HistoryService* history_service,
    bool is_off_the_record)
    : csd_service_(csd_service),
      cache_manager_(cache_manager),
      intelligent_scan_delegate_(intelligent_scan_delegate),
      pref_service_(pref_service),
      token_fetcher_(std::move(token_fetcher)),
      history_service_(history_service),
      is_off_the_record_(is_off_the_record),
      tick_clock_(base::DefaultTickClock::GetInstance()) {
  if (history_service_) {
    history_service_observer_.Observe(history_service_);
  }
  classifier_ = std::make_unique<PhishingClassifier>();
  image_embedder_ = std::make_unique<PhishingImageEmbedder>();
  SubscribeToScorerUpdates();
}

PrefService* ClientSideDetectionHostBase::GetPrefs() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return pref_service_;
}

base::WeakPtr<ClientSideDetectionServiceBase>
ClientSideDetectionHostBase::GetClientSideDetectionService() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return csd_service_;
}

IntelligentScanDelegate*
ClientSideDetectionHostBase::GetIntelligentScanDelegate() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return intelligent_scan_delegate_;
}

std::optional<base::UnguessableToken>
ClientSideDetectionHostBase::GetIntelligentScanId() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return intelligent_scan_id_;
}

bool ClientSideDetectionHostBase::IsEnhancedProtectionEnabled() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return pref_service_ &&
         safe_browsing::IsEnhancedProtectionEnabled(*pref_service_);
}

bool ClientSideDetectionHostBase::IsModelAvailable() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return csd_service_ && csd_service_->IsModelAvailable();
}

int ClientSideDetectionHostBase::GetTriggerModelVersion() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return csd_service_ ? csd_service_->GetTriggerModelVersion() : 0;
}

void ClientSideDetectionHostBase::
    SetAndObserveHistoryServiceForTesting(  // IN-TEST
        history::HistoryService* service) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  history_service_ = service;
  history_service_observer_.Reset();
  if (history_service_) {
    history_service_observer_.Observe(history_service_);
  }
}

void ClientSideDetectionHostBase::HistoryServiceBeingDeleted(
    history::HistoryService* history_service) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  history_service_ = nullptr;
  history_service_observer_.Reset();
}

ClientSideDetectionHostBase::~ClientSideDetectionHostBase() {
  // The classifier and embedder DCHECK that nothing is pending when they are
  // destroyed.
  CancelBrowserSideClassification();
}

void ClientSideDetectionHostBase::set_client_side_detection_service_for_testing(
    base::WeakPtr<ClientSideDetectionServiceBase> service) {
  OnScorerChanged();
  csd_service_ = service;
  SubscribeToScorerUpdates();
}

void ClientSideDetectionHostBase::SubscribeToScorerUpdates() {
  scorer_update_subscription_ = base::CallbackListSubscription();
  if (!csd_service_) {
    return;
  }
  // `base::Unretained` is safe: the subscription is a member and is destroyed
  // before `this`.
  scorer_update_subscription_ = csd_service_->RegisterCallbackForScorerUpdates(
      base::BindRepeating(&ClientSideDetectionHostBase::OnScorerChanged,
                          base::Unretained(this)));
}

void ClientSideDetectionHostBase::OnScorerChanged() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The previous `Scorer` is destroyed asynchronously on a background thread,
  // unmapping its model file. Cancel in-flight requests and clear cached raw
  // pointers to prevent use-after-free (crbug.com/561910278).
  CancelPendingRequests();
  // Platforms cancel the engines from their `CancelPendingRequests()` too, but
  // the engines must never continue past this point with a stale `Scorer`.
  CancelBrowserSideClassification();
  classifier_->set_scorer(nullptr);
  image_embedder_->set_scorer(nullptr);
  // The dropped request will never report back; do not leave CSD looking busy
  // until the next navigation. (Platforms whose `CancelPendingRequests()`
  // already resets these are unaffected.)
  set_is_classifying(false);
  set_is_csd_running(false);
}

void ClientSideDetectionHostBase::CancelBrowserSideClassification() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Both cancel methods are idempotent and safe to call when nothing is
  // pending.
  classifier_->CancelPendingClassification();
  image_embedder_->CancelPendingImageEmbedding();
  classification_image_ = gfx::Image();
}

void ClientSideDetectionHostBase::OnVisualClassificationEarlyReturn(
    VisualClassificationEarlyReturnReason reason) {
  set_is_classifying(false);
  set_is_csd_running(false);
  base::UmaHistogramEnumeration(
      "SBClientPhishing.VisualClassificationEarlyReturnReason", reason);
}

ClientSideDetectionType
ClientSideDetectionHostBase::MaybeUpgradeRequestTypeForImageEmbeddingMatch(
    ClientSideDetectionType request_type) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsEnhancedProtectionEnabled() &&
      request_type == ClientSideDetectionType::TRIGGER_MODELS &&
      base::FeatureList::IsEnabled(kClientSideDetectionImageEmbeddingMatch)) {
    return ClientSideDetectionType::IMAGE_EMBEDDING_MATCH;
  }
  return request_type;
}

void ClientSideDetectionHostBase::StartVisualClassification(
    const GURL& url,
    ClientSideDetectionType request_type,
    bool is_sample_ping,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    const gfx::Image& image,
    std::optional<base::TimeTicks> classification_start_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Scorer* scorer = csd_service_ ? csd_service_->GetScorer() : nullptr;
  if (!scorer) {
    OnVisualClassificationEarlyReturn(
        VisualClassificationEarlyReturnReason::kScorerMissingAfterSnapshot);
    return;
  }

  classifier_->set_scorer(scorer);
  image_embedder_->set_scorer(scorer);

  // Platforms that capture asynchronously after dispatch (content) already
  // logged the begin event and marked classification as started when they
  // dispatched the request, mirroring their renderer path.
  if (!is_classifying()) {
    LogClientSideDetectionEvent(
        ClientSideDetectionEvent::kImageClassificationBegin, request_type);
  }

  request_type = MaybeUpgradeRequestTypeForImageEmbeddingMatch(request_type);

  set_is_classifying(true);
  classifier_->SetClientSideDetectionType(request_type);
  base::TimeTicks start_time =
      classification_start_time.value_or(tick_clock()->NowTicks());
  classifier_->BeginClassification(
      url, image,
      base::BindOnce(&ClientSideDetectionHostBase::OnVisualClassificationDone,
                     base_weak_factory_.GetWeakPtr(), url, image, request_type,
                     is_sample_ping, did_match_high_confidence_allowlist,
                     is_invalid_ip, start_time));
}

void ClientSideDetectionHostBase::OnVisualClassificationDone(
    const GURL& url,
    const gfx::Image& image,
    ClientSideDetectionType request_type,
    bool is_sample_ping,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    base::TimeTicks classification_start_time,
    const ClientPhishingRequest& verdict,
    PhishingClassifier::Result result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (result == PhishingClassifier::Result::kSuccess) {
    // Retain the capture for subsequent image embedding matching and
    // reporting.
    classification_image_ = image;
  }

  PhishingDetectionDone(request_type, is_sample_ping,
                        did_match_high_confidence_allowlist, is_invalid_ip,
                        classification_start_time,
                        ToPhishingDetectorResult(result), verdict);
}

void ClientSideDetectionHostBase::StartBrowserSideImageEmbedding(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    PhishingDetectorResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_phishing_detector_result_ = result;
  bool should_run_image_embedding =
      IsEnhancedProtectionEnabled() && csd_service_ &&
      csd_service_->HasImageEmbeddingModel() &&
      csd_service_->IsModelMetadataImageEmbeddingVersionMatching() &&
      !verdict->has_image_feature_embedding();

  visual_utils::CanExtractVisualFeaturesResult
      can_extract_visual_features_result = DetermineVisualFeaturesExtraction();

  // Clear the blurred image from the visual features if we should not extract
  // visual features.
  if (can_extract_visual_features_result !=
      visual_utils::CanExtractVisualFeaturesResult::kCanExtractVisualFeatures) {
    if (verdict->has_visual_features()) {
      verdict->mutable_visual_features()->clear_image();
    }
  } else {
    base::UmaHistogramBoolean("SBClientPhishing.HasVisualFeaturesImage2",
                              verdict->has_visual_features() &&
                                  verdict->visual_features().has_image());
  }

  if (!should_run_image_embedding) {
    // Browser-side image embedding is not required or enabled. Release the
    // capture to minimize memory usage.
    ResetUniformImageRetryState();
    classification_image_ = gfx::Image();
    MaybeStartIntelligentScanForScamDetection(
        std::move(verdict), did_match_high_confidence_allowlist, is_invalid_ip);
    return;
  }

  bool can_extract_visual_features =
      result == PhishingDetectorResult::CLASSIFICATION_SKIPPED ||
      can_extract_visual_features_result ==
          visual_utils::CanExtractVisualFeaturesResult::
              kCanExtractVisualFeatures;
  LogClientSideDetectionEvent(ClientSideDetectionEvent::kImageEmbeddingBegin,
                              verdict->client_side_detection_type());
  set_image_embedding_start_time(tick_clock()->NowTicks());

  if (!classification_image_.IsEmpty()) {
    // Hand the retained capture to the embedder and release it to minimize
    // memory usage.
    gfx::Image image = std::exchange(classification_image_, gfx::Image());
    BeginBrowserSideImageEmbedding(
        std::move(verdict), did_match_high_confidence_allowlist, is_invalid_ip,
        can_extract_visual_features, image);
    return;
  }

  // No capture was retained, e.g. because classification was skipped for a
  // non-page-load trigger. Capture the page now, as the renderer-side embedder
  // does on demand, unless no `Scorer` is available to run the embedder anyway.
  // Note that platforms may run the callback synchronously (e.g. when there
  // is nothing to capture), in which case the rest of the ping flow nests
  // inside this call, just like the early-return path above.
  if (!csd_service_ || !csd_service_->GetScorer()) {
    PhishingImageEmbeddingDone(
        std::move(verdict), did_match_high_confidence_allowlist, is_invalid_ip,
        ImageEmbeddingResult::kImageEmbedderNotReady,
        /*image_feature_embedding=*/std::nullopt,
        /*visual_features=*/std::nullopt);
    return;
  }
  CaptureScreenshot(
      base::BindOnce(&ClientSideDetectionHostBase::OnImageEmbeddingCaptureDone,
                     base_weak_factory_.GetWeakPtr(), std::move(verdict),
                     did_match_high_confidence_allowlist, is_invalid_ip,
                     can_extract_visual_features));
}

void ClientSideDetectionHostBase::OnImageEmbeddingCaptureDone(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    bool can_extract_visual_features,
    const gfx::Image& image) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (image.IsEmpty()) {
    PhishingImageEmbeddingDone(std::move(verdict),
                               did_match_high_confidence_allowlist,
                               is_invalid_ip, ImageEmbeddingResult::kFailed,
                               /*image_feature_embedding=*/std::nullopt,
                               /*visual_features=*/std::nullopt);
    return;
  }

  // `StartBrowserSideImageEmbedding()` verified a `Scorer` was present, and
  // any scorer change since then calls `OnScorerChanged()` ->
  // `CancelPendingRequests()`, invalidating `base_weak_factory_`.
  CHECK(csd_service_ && csd_service_->GetScorer());
  BeginBrowserSideImageEmbedding(
      std::move(verdict), did_match_high_confidence_allowlist, is_invalid_ip,
      can_extract_visual_features, image);
}

void ClientSideDetectionHostBase::BeginBrowserSideImageEmbedding(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    bool can_extract_visual_features,
    const gfx::Image& image) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  image_embedder_->set_scorer(csd_service_->GetScorer());
  image_embedder_->BeginImageEmbedding(
      image, can_extract_visual_features,
      base::BindOnce(&ClientSideDetectionHostBase::OnImageEmbeddingDone,
                     base_weak_factory_.GetWeakPtr(), std::move(verdict),
                     did_match_high_confidence_allowlist, is_invalid_ip));
}

void ClientSideDetectionHostBase::OnImageEmbeddingDone(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    PhishingImageEmbedder::Result result,
    const ImageFeatureEmbedding& image_embedding,
    const VisualFeatures& visual_features) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ImageEmbeddingResult final_result = ToImageEmbeddingResult(result);
  if (final_result == ImageEmbeddingResult::kSuccess &&
      image_embedding.embedding_value_size() == 0) {
    final_result = ImageEmbeddingResult::kFailed;
  }
  std::optional<ImageFeatureEmbedding> embedding;
  std::optional<VisualFeatures> visual;
  if (final_result == ImageEmbeddingResult::kSuccess) {
    embedding = image_embedding;
    visual = visual_features;
  }
  // The capture is no longer needed. Release it to minimize memory usage.
  classification_image_ = gfx::Image();
  PhishingImageEmbeddingDone(
      std::move(verdict), did_match_high_confidence_allowlist, is_invalid_ip,
      final_result, std::move(embedding), std::move(visual));
}

void ClientSideDetectionHostBase::ResetUniformImageRetryState() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  keyboard_lock_uniform_image_retry_timer_.Stop();
  is_checking_uniform_image_ = false;
  keyboard_lock_uniform_image_retry_count_ = 0;
}

void ClientSideDetectionHostBase::CancelPendingRequests() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  task_tracker_.TryCancelAll();
// TODO(crbug.com/595941785): Support delayed second FORCE_REQUEST pings on iOS.
#if !BUILDFLAG(IS_IOS)
  if (second_force_request_timer_.IsRunning() ||
      is_waiting_for_second_force_request_inner_text_) {
    base::UmaHistogramEnumeration(
        "SBClientPhishing.ForceRequest.DelayedPingEvent",
        DelayedForceRequestPingEvent::kCancelled);
  }
  second_force_request_timer_.Stop();
  has_triggered_second_force_request_ = false;
  is_waiting_for_second_force_request_inner_text_ = false;
  second_force_request_url_ = GURL();
  first_force_request_inner_text_hash_.reset();
#endif
  ResetUniformImageRetryState();
  keyboard_lock_uniform_image_outcome_.reset();
  base_weak_factory_.InvalidateWeakPtrs();
  if (intelligent_scan_id_.has_value()) {
    intelligent_scan_delegate_->CancelIntelligentScan(*intelligent_scan_id_);
  }
}

#if !BUILDFLAG(IS_IOS)
void ClientSideDetectionHostBase::TriggerSecondForceRequest() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  has_triggered_second_force_request_ = true;
  // Skip if a same-document navigation changed the URL; the renderer ignores
  // requests that don't match the initial load URL (ignoring ref).
  // TODO(crbug.com/579072786): Remove this check once the renderer checks
  // only the host/origin instead of the full URL path on same-document
  // navigations.
  if (GetCurrentUrl().GetWithoutRef() !=
      second_force_request_url_.GetWithoutRef()) {
    first_force_request_inner_text_hash_.reset();
    base::UmaHistogramEnumeration(
        "SBClientPhishing.ForceRequest.DelayedPingEvent",
        DelayedForceRequestPingEvent::kSkippedUrlChanged);
    return;
  }
  if (first_force_request_inner_text_hash_.has_value() &&
      kCsdForceRequestSkipSecondPingIfInnerTextUnchanged.Get()) {
    InnerTextHash first_hash =
        std::exchange(first_force_request_inner_text_hash_, std::nullopt)
            .value();
    is_waiting_for_second_force_request_inner_text_ = true;
    GetInnerText(
        base::BindOnce(
            &ClientSideDetectionHostBase::OnSecondForceRequestInnerTextComplete,
            base_weak_factory_.GetWeakPtr(), first_hash),
        InnerTextPurpose::kSecondForceRequestComparison);
    return;
  }
  StartSecondForceRequestPreClassification();
}

void ClientSideDetectionHostBase::OnSecondForceRequestInnerTextComplete(
    InnerTextHash first_hash,
    std::string inner_text) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_waiting_for_second_force_request_inner_text_ = false;
  if (GetCurrentUrl().GetWithoutRef() !=
      second_force_request_url_.GetWithoutRef()) {
    base::UmaHistogramEnumeration(
        "SBClientPhishing.ForceRequest.DelayedPingEvent",
        DelayedForceRequestPingEvent::kSkippedUrlChanged);
    return;
  }

  const bool inner_text_changed =
      crypto::hash::Sha256(inner_text) != first_hash;
  base::UmaHistogramBoolean(
      "SBClientPhishing.ForceRequest.SecondPingInnerTextChanged",
      inner_text_changed);
  if (!inner_text_changed) {
    base::UmaHistogramEnumeration(
        "SBClientPhishing.ForceRequest.DelayedPingEvent",
        DelayedForceRequestPingEvent::kSkippedInnerTextUnchanged);
    return;
  }

  StartSecondForceRequestPreClassification();
}

void ClientSideDetectionHostBase::StartSecondForceRequestPreClassification() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  first_force_request_inner_text_hash_.reset();
  base::UmaHistogramEnumeration(
      "SBClientPhishing.ForceRequest.DelayedPingEvent",
      DelayedForceRequestPingEvent::kStarted);
  MaybeStartPreClassification(ClientSideDetectionType::FORCE_REQUEST);
}
#endif

void ClientSideDetectionHostBase::TriggerKeyboardLockUniformImageRetry(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    PhishingDetectorResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (GetCurrentUrl().GetWithoutRef() != current_url().GetWithoutRef()) {
    set_image_embedding_start_time(tick_clock()->NowTicks());
    PhishingImageEmbeddingDone(
        std::move(verdict), did_match_high_confidence_allowlist, is_invalid_ip,
        ImageEmbeddingResult::kCancelled, std::nullopt, std::nullopt);
    return;
  }
  MaybeStartImageEmbedding(std::move(verdict),
                           did_match_high_confidence_allowlist, is_invalid_ip,
                           result);
}

void ClientSideDetectionHostBase::LogClientSideDetectionEvent(
    ClientSideDetectionEvent event,
    ClientSideDetectionType request_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::UmaHistogramEnumeration("SBClientPhishing.ClientSideDetectionEvent",
                                event);
  base::UmaHistogramEnumeration(
      base::StrCat({"SBClientPhishing.ClientSideDetectionEvent.",
                    GetRequestTypeName(request_type)}),
      event);
}

void ClientSideDetectionHostBase::
    RecordPreClassificationCheckResultWithAndWithoutSuffix(
        PreClassificationCheckResult result,
        ClientSideDetectionType request_type) {
  base::UmaHistogramEnumeration("SBClientPhishing.PreClassificationCheckResult",
                                result,
                                PreClassificationCheckResult::NO_CLASSIFY_MAX);
  base::UmaHistogramEnumeration(
      base::StrCat({"SBClientPhishing.PreClassificationCheckResult.",
                    GetRequestTypeName(request_type)}),
      result, PreClassificationCheckResult::NO_CLASSIFY_MAX);
}

void ClientSideDetectionHostBase::ReportSkippedClassification(
    ClientSideDetectionType request_type,
    bool is_sample_ping,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip) {
  is_classifying_ = false;
  ClientPhishingRequest verdict;
  verdict.set_url(current_url_.spec());
  verdict.set_client_score(0.0);
  PhishingDetectionDone(
      request_type, is_sample_ping, did_match_high_confidence_allowlist,
      is_invalid_ip, tick_clock_->NowTicks(),
      PhishingDetectorResult::CLASSIFICATION_SKIPPED, std::move(verdict));
}

void ClientSideDetectionHostBase::PhishingDetectionDone(
    ClientSideDetectionType request_type,
    bool is_sample_ping,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    base::TimeTicks start_time,
    PhishingDetectorResult result,
    std::optional<ClientPhishingRequest> verdict) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (result != PhishingDetectorResult::CLASSIFICATION_SKIPPED) {
    LogClientSideDetectionEvent(
        ClientSideDetectionEvent::kImageClassificationComplete, request_type);
    is_classifying_ = false;
  }

  ClientSideDetectionFeatureCacheBase* feature_cache_map = GetFeatureCache();

  base::TimeDelta duration = base::TimeTicks::Now() - start_time;
  LogPhishingDetectionResult(request_type, result, duration);

  if (feature_cache_map && IsEnhancedProtectionEnabled()) {
    feature_cache_map->GetOrCreateDebuggingMetadataForURL(current_url_)
        ->set_phishing_detector_result(result);
  }

  if (result == PhishingDetectorResult::CLASSIFIER_NOT_READY) {
    bool is_model_available = IsModelAvailable();
    base::UmaHistogramBoolean(
        "SBClientPhishing.BrowserReadyOnClassifierNotReady",
        is_model_available);
  } else if (feature_cache_map && IsEnhancedProtectionEnabled()) {
    // We should only add this if the classifier is ready, because then we have
    // the trigger model version in the model class.
    feature_cache_map->GetOrCreateDebuggingMetadataForURL(current_url_)
        ->set_csd_model_version(GetTriggerModelVersion());
  }

  // Send a verdict if the result is SUCCESS, or if it is CLASSIFICATION_SKIPPED
  // to indicate that phishing detection was skipped but a verdict should still
  // be sent.
  if (result != PhishingDetectorResult::CLASSIFICATION_SUCCESS &&
      result != PhishingDetectorResult::CLASSIFICATION_SKIPPED) {
    classification_image_ = gfx::Image();
    is_csd_running_ = false;
    if (request_type == ClientSideDetectionType::USER_REPORT) {
      MaybeRunUserReportCallback();
    }
    return;
  }

  base::UmaHistogramBoolean("SBClientPhishing.VerdictParseSuccessful",
                            verdict.has_value());

  if (GetClientSideDetectionService() && verdict.has_value()) {
    verdict->set_client_side_detection_type(request_type);
    LogClientSideDetectionEvent(
        ClientSideDetectionEvent::kVerdictProtoParseComplete, request_type);
    if (is_sample_ping) {
      verdict->set_report_type(ClientPhishingRequest::SAMPLE_REPORT);
    } else {
      verdict->set_report_type(ClientPhishingRequest::FULL_REPORT);
    }
    // We should only cache the verdict string if the result is SUCCESS, so that
    // in a situation where it is not, PG can retry the classification
    // because classifier can be ready or a new model is ready to address
    // the failure reasons.
    if (feature_cache_map) {
      // Initial implementation of the feature is that only PG will use the
      // cache to reuse the images that are computed by CSD-Phishing/PG. In
      // scenarios where the user reloads the page, we could use the images
      // again, and we will log to see the efficiency if we were to.
      bool cache_csd_phishing_data_available =
          feature_cache_map->GetVerdictForURL(current_url_) != nullptr;

      base::UmaHistogramBoolean(
          "SBClientPhishing.CSDPhishingCachedDataAvailable",
          cache_csd_phishing_data_available);

      feature_cache_map->InsertVerdict(
          current_url_, std::make_unique<ClientPhishingRequest>(*verdict));
    }

    MaybeSendClientPhishingRequest(
        std::make_unique<ClientPhishingRequest>(std::move(*verdict)),
        did_match_high_confidence_allowlist, is_invalid_ip, result);
  } else {
    classification_image_ = gfx::Image();
    is_csd_running_ = false;
    if (request_type == ClientSideDetectionType::USER_REPORT) {
      MaybeRunUserReportCallback();
    }
  }
}

void ClientSideDetectionHostBase::ClassifyPhishingThroughThresholds(
    ClientPhishingRequest* verdict) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto csd_service = GetClientSideDetectionService()) {
    csd_service->ClassifyPhishingThroughThresholds(verdict);
  }
  VLOG(2) << "Phishing classification score: " << verdict->client_score();
  VLOG(2) << "Visual model scores:";
  for (const ClientPhishingRequest::CategoryScore& label_and_value :
       verdict->tflite_model_scores()) {
    VLOG(2) << label_and_value.label() << ": " << label_and_value.value();
  }
}

// To keep the flow consistent, we want to append additional information to the
// ClientPhishingRequest message based on feature availability in the following
// order: image embedding, intelligent scan, then token fetch. If one
// feature is not available, we will move on to the next in the order until we
// ultimately send the request.
void ClientSideDetectionHostBase::MaybeSendClientPhishingRequest(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    PhishingDetectorResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::string_view request_type_name =
      GetRequestTypeName(verdict->client_side_detection_type());
  if (verdict->client_side_detection_type() ==
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED) {
    // A new keyboard-lock request must never inherit the outcome of an
    // earlier one that was never sent.
    keyboard_lock_uniform_image_outcome_.reset();
  }
  if (result != PhishingDetectorResult::CLASSIFICATION_SKIPPED) {
    ClassifyPhishingThroughThresholds(verdict.get());
    base::UmaHistogramBoolean("SBClientPhishing.LocalModelDetectsPhishing",
                              verdict->is_phishing());
    base::UmaHistogramBoolean(
        base::StrCat(
            {"SBClientPhishing.LocalModelDetectsPhishing.", request_type_name}),
        verdict->is_phishing());
    LogClientSideDetectionEvent(
        ClientSideDetectionEvent::kLocalModelResultComplete,
        verdict->client_side_detection_type());
  }
  // When there is a tflite match, the target image embeddings are not
  // evaluated making the detection type effectively TRIGGER_MODELS.
  // Separately, when there is no phishing detected, the client side detection
  // type is set to TRIGGER_MODELS to simplify downstream processing.
  if (verdict->client_side_detection_type() ==
          ClientSideDetectionType::IMAGE_EMBEDDING_MATCH &&
      (verdict->is_tflite_match() || !verdict->is_phishing())) {
    verdict->set_client_side_detection_type(
        ClientSideDetectionType::TRIGGER_MODELS);
  }

  bool force_request_from_rt_url_lookup =
      verdict->client_side_detection_type() ==
      safe_browsing::ClientSideDetectionType::FORCE_REQUEST;

  if (verdict->client_side_detection_type() ==
          ClientSideDetectionType::TRIGGER_MODELS &&
      (should_send_as_force_request_ || HasForceRequestFromRtUrlLookup())) {
    verdict->set_client_side_detection_type(
        safe_browsing::ClientSideDetectionType::FORCE_REQUEST);
    base::UmaHistogramBoolean(
        "SBClientPhishing.TriggerModelsConvertedToForceRequestAtRequest", true);
    force_request_from_rt_url_lookup = true;
  }

  base::UmaHistogramBoolean("SBClientPhishing.RTLookupForceRequest",
                            force_request_from_rt_url_lookup);
  base::UmaHistogramExactLinear(
      "SBClientPhishing.ClientSideDetectionTypeRequest",
      verdict->client_side_detection_type(), ClientSideDetectionType_MAX + 1);

  // We add the debugging metadata relevant for PhishGuard before returning
  // whether we should proceed with sending the ping for CSD.
  if (IsEnhancedProtectionEnabled()) {
    ClientSideDetectionFeatureCacheBase* feature_cache_map = GetFeatureCache();
    LoginReputationClientRequest::DebuggingMetadata* debugging_metadata =
        feature_cache_map->GetOrCreateDebuggingMetadataForURL(current_url_);
    debugging_metadata->set_local_model_detects_phishing(
        verdict->is_phishing());
    debugging_metadata->set_forced_request(force_request_from_rt_url_lookup);
  }

  trigger_model_request_sent_as_force_request_ =
      force_request_from_rt_url_lookup;

  // We only send a phishing verdict if the verdict is phishing, the client
  // side detection type is |TRIGGER_MODELS|, AND the request is not a sample
  // ping. The detection type can be changed to FORCE_REQUEST from a
  // RTLookupResponse for a SBER/ESB user. This can also be changed when the
  // request is made from a notification permission prompt, keyboard & pointer
  // lock API.
  bool trigger_models_request_skipped =
      !verdict->is_phishing() &&
      verdict->client_side_detection_type() ==
          ClientSideDetectionType::TRIGGER_MODELS &&
      verdict->report_type() == ClientPhishingRequest::FULL_REPORT;
  if (trigger_models_request_skipped) {
    classification_image_ = gfx::Image();
    is_csd_running_ = false;
    return;
  }

  last_phishing_detector_result_ = result;
  MaybeStartImageEmbedding(std::move(verdict),
                           did_match_high_confidence_allowlist, is_invalid_ip,
                           result);
}

bool ClientSideDetectionHostBase::CanGetAccessToken() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_off_the_record_) {
    return false;
  }

  // Return true if the primary user account of an ESB user is signed in.
  return IsEnhancedProtectionEnabled() && IsAccountSignedIn();
}

std::optional<double> ClientSideDetectionHostBase::GetSiteEngagementScore(
    const GURL& url) const {
  return std::nullopt;
}

bool ClientSideDetectionHostBase::HasForceRequestFromRtUrlLookup() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // It is possible for the async check force request to complete before page
  // load, and we should have the URL set in case it can match in the verdict
  // cache manager.
  current_url_ = GetCurrentUrl();

  if (!cache_manager_ || !current_url_.is_valid() ||
      !IsEnhancedProtectionEnabled()) {
    return false;
  }

  if (cache_manager_->GetCachedRealTimeUrlClientSideDetectionType(
          current_url_) ==
      safe_browsing::ClientSideDetectionType::FORCE_REQUEST) {
    return true;
  }

  if (base::FeatureList::IsEnabled(
          kClientSideDetectionRedirectChainKillswitch)) {
    return false;
  }

  std::vector<GURL> redirect_chain = GetRedirectChain();

  // We pop the last element because if the redirect chain is not empty, the
  // last element will be the current URL.
  if (!redirect_chain.empty()) {
    redirect_chain.pop_back();
  }

  bool redirect_chain_contains_force_request = false;
  for (const GURL& url : redirect_chain) {
    if (cache_manager_->GetCachedRealTimeUrlClientSideDetectionType(url) ==
        safe_browsing::ClientSideDetectionType::FORCE_REQUEST) {
      redirect_chain_contains_force_request = true;
      break;
    }
  }

  if (!redirect_chain.empty()) {
    base::UmaHistogramBoolean(
        "SBClientPhishing.RedirectChainContainsForceRequest",
        redirect_chain_contains_force_request);
  }

  return redirect_chain_contains_force_request;
}

void ClientSideDetectionHostBase::CheckRedirectChainForLlamaForcedTriggerInfo(
    ClientPhishingRequest* verdict) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (cache_manager_ && current_url_.is_valid()) {
    safe_browsing::LlamaForcedTriggerInfo llama_forced_trigger_info;
    if (cache_manager_->GetCachedRealTimeLlamaForcedTriggerInfo(
            current_url_, &llama_forced_trigger_info)) {
      verdict->mutable_llama_forced_trigger_info()->Swap(
          &llama_forced_trigger_info);
    } else if (!base::FeatureList::IsEnabled(
                   kClientSideDetectionForcedLlamaRedirectChainKillswitch)) {
      std::vector<GURL> redirect_chain = GetRedirectChain();

      // We pop the last element because if the redirect chain is not empty,
      // the last element will be the current URL.
      if (!redirect_chain.empty()) {
        redirect_chain.pop_back();
      }

      bool redirect_chain_contains_forced_trigger_info = false;
      for (const GURL& url : redirect_chain) {
        if (cache_manager_->GetCachedRealTimeLlamaForcedTriggerInfo(
                url, &llama_forced_trigger_info)) {
          redirect_chain_contains_forced_trigger_info = true;
          verdict->mutable_llama_forced_trigger_info()->Swap(
              &llama_forced_trigger_info);
          break;
        }
      }

      if (!redirect_chain.empty()) {
        base::UmaHistogramBoolean(
            "SBClientPhishing.RedirectChainContainsForcedTriggerInfo",
            redirect_chain_contains_forced_trigger_info);
      }
    }
  }
}

bool ClientSideDetectionHostBase::HasDonePreclassificationCheckOnSameURL(
    ClientSideDetectionType client_side_detection_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto last_committed_url =
      last_committed_url_map_.find(client_side_detection_type);
  bool has_done_url = last_committed_url != last_committed_url_map_.end() &&
                      GetCurrentUrl() == last_committed_url->second;
  return has_done_url;
}

void ClientSideDetectionHostBase::OnTextCopiedToClipboard(
    const std::u16string& copied_text) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsEnhancedProtectionEnabled()) {
    return;
  }
  if (HasDonePreclassificationCheckOnSameURL(
          ClientSideDetectionType::CLIPBOARD_COPY_API)) {
    return;
  }

  base::UmaHistogramCounts10000(
      "SBClientPhishing.ClipboardCopyApi.PayloadLength", copied_text.length());

  if (copied_text.length() <
      static_cast<size_t>(kCsdClipboardCopyApiMinLength.Get())) {
    return;
  }
  if (copied_text.length() >
      static_cast<size_t>(kCsdClipboardCopyApiMaxLength.Get())) {
    return;
  }

  if (kCSDClipboardCopyApiSuspiciousTokenFilter.Get()) {
    ClipboardExtractedData extracted_data = ExtractClipboardData(copied_text);
    if (extracted_data.suspicious_tokens().empty()) {
      return;
    }
    clipboard_extracted_data_ =
        std::make_unique<ClipboardExtractedData>(std::move(extracted_data));
  } else {
    last_copied_text_ = copied_text;
    clipboard_extracted_data_.reset();
  }

  MaybeStartPreClassification(ClientSideDetectionType::CLIPBOARD_COPY_API);
}

ClipboardExtractedData ClientSideDetectionHostBase::ExtractClipboardData(
    const std::u16string& payload) {
  ClipboardExtractedData clipboard_data;
  base::TimeTicks start_time = base::TimeTicks::Now();

  bool has_loader = false;
  bool has_endpoint = false;
  bool has_runner = false;

  std::u16string processed_payload = payload;
  // Check for subcommand syntax before tokenizing, as they count as runners.
  if (processed_payload.find(u"$(") != std::u16string::npos ||
      processed_payload.find(u")") != std::u16string::npos ||
      processed_payload.find(u"`") != std::u16string::npos) {
    has_runner = true;
  }

  const bool obfuscation_signals_enabled = base::FeatureList::IsEnabled(
      kClientSideDetectionClipboardObfuscationSignals);

  // Replace shell and scripting delimiters with space to simplify tokenization.
  std::vector<std::u16string> delimiters = {u"&&", u"||", u"$(", u"|",
                                            u";",  u")",  u"`",  u"(",
                                            u"{",  u"}",  u"::", u"\""};
  if (obfuscation_signals_enabled) {
    for (char16_t c :
         base::UTF8ToUTF16(kCsdClipboardCopyApiAdditionalDelimiters.Get())) {
      delimiters.emplace_back(1, c);
    }
  }
  for (const auto& delimiter : delimiters) {
    base::ReplaceSubstringsAfterOffset(&processed_payload, 0, delimiter, u" ");
  }

  std::vector<std::u16string> tokens =
      base::SplitString(processed_payload, u" \t\n\r", base::TRIM_WHITESPACE,
                        base::SPLIT_WANT_NONEMPTY);

  base::UmaHistogramCounts100(
      "SBClientPhishing.ClipboardCopyApi.PayloadExtraction.TokenCount",
      tokens.size());

  if (tokens.empty()) {
    return clipboard_data;
  }

  // Fetch the suspicious tokens that could be used to construct a malicious
  // command. The explanation and rationale behind these lists can be found
  // internally at go/sus-commands.
  const base::flat_set<std::string> loaders =
      base::SplitString(kCsdClipboardCopyApiLoaders.Get(), ",",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  const base::flat_set<std::string> runners =
      base::SplitString(kCsdClipboardCopyApiRunners.Get(), ",",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  const base::flat_set<std::string> remote_runners =
      base::SplitString(kCsdClipboardCopyApiRemoteRunners.Get(), ",",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  const base::flat_set<std::string> decoders =
      base::SplitString(kCsdClipboardCopyApiDecoders.Get(), ",",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  const base::flat_set<std::string> locators =
      obfuscation_signals_enabled
          ? base::SplitString(kCsdClipboardCopyApiLocators.Get(), ",",
                              base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)
          : base::flat_set<std::string>();

  std::vector<std::string> tokens_utf8(tokens.size());
  std::vector<bool> is_url_token(tokens.size(), false);
  bool has_wildcard_token = false;
  for (size_t i = 0; i < tokens.size(); ++i) {
    tokens_utf8[i] = base::UTF16ToUTF8(tokens[i]);
    is_url_token[i] =
        IsPossibleURL(tokens_utf8[i], obfuscation_signals_enabled);
    if (obfuscation_signals_enabled && !is_url_token[i] &&
        tokens_utf8[i].find_first_of("?*") != std::string::npos) {
      has_wildcard_token = true;
    }
  }

  int substring_expansion_count = 0;
  int variable_expansion_count = 0;
  if (obfuscation_signals_enabled) {
    std::string payload_utf8 = base::UTF16ToUTF8(payload);
    substring_expansion_count =
        CountSubstringVariableExpansions(payload_utf8, '%') +
        CountSubstringVariableExpansions(payload_utf8, '!');
    variable_expansion_count =
        CountBracedVariableExpansions(payload_utf8) + substring_expansion_count;
  }
  bool has_locator_wildcard = false;
  for (size_t i = 0; i < tokens.size(); ++i) {
    const std::string& normalized_token = NormalizeToken(tokens[i]);
    bool is_suspicious = false;

    if (decoders.contains(normalized_token)) {
      has_loader = true;
      has_endpoint = true;
      is_suspicious = true;
    }
    if (remote_runners.contains(normalized_token)) {
      has_loader = true;
      has_runner = true;
      is_suspicious = true;
    }
    if (loaders.contains(normalized_token)) {
      has_loader = true;
      is_suspicious = true;
    }
    if (runners.contains(normalized_token)) {
      has_runner = true;
      is_suspicious = true;
    }
    if (obfuscation_signals_enabled && has_wildcard_token &&
        locators.contains(normalized_token)) {
      has_locator_wildcard = true;
      is_suspicious = true;
    }

    if (is_suspicious) {
      clipboard_data.add_suspicious_tokens(normalized_token);
      if (i == 0) {
        clipboard_data.set_is_first_token_suspicious(true);
      }
      if (i == tokens.size() - 1) {
        clipboard_data.set_is_last_token_suspicious(true);
      }
    }

    std::string lower_token = base::ToLowerASCII(tokens_utf8[i]);
    if (obfuscation_signals_enabled && !is_url_token[i]) {
      variable_expansion_count +=
          CountPairedVariableExpansions(tokens_utf8[i], '%') +
          CountPairedVariableExpansions(tokens_utf8[i], '!') +
          CountPowerShellEnvExpansions(lower_token);
    }
    if (is_url_token[i] ||
        lower_token.find("%localappdata%") != std::string::npos ||
        lower_token.find("%userprofile%") != std::string::npos) {
      has_endpoint = true;
      // Use `lower_token` instead of `normalized_token` so URLs and paths
      // retain their full host/path rather than being stripped by BaseName().
      clipboard_data.add_urls(lower_token);
    }
  }

  base::UmaHistogramCounts100(
      "SBClientPhishing.ClipboardCopyApi.PayloadExtraction."
      "SuspiciousTokenCount",
      clipboard_data.suspicious_tokens_size());

  clipboard_data.set_payload_length(payload.length());
  clipboard_data.set_total_parsed_tokens(tokens.size());

  bool has_obfuscation = false;
  bool has_substring_obfuscation = false;
  if (obfuscation_signals_enabled) {
    has_substring_obfuscation =
        substring_expansion_count >=
        kCsdClipboardCopyApiSubstringExpansionThreshold.Get();
    has_obfuscation = has_locator_wildcard || has_substring_obfuscation ||
                      variable_expansion_count >=
                          kCsdClipboardCopyApiVariableExpansionThreshold.Get();
    clipboard_data.set_variable_expansion_count(variable_expansion_count);
    clipboard_data.set_is_obfuscated(has_obfuscation);
    base::UmaHistogramCounts100(
        "SBClientPhishing.ClipboardCopyApi.PayloadExtraction."
        "VariableExpansionCount",
        variable_expansion_count);
    base::UmaHistogramBoolean(
        "SBClientPhishing.ClipboardCopyApi.PayloadExtraction.IsObfuscated",
        has_obfuscation);
  }

  // If the payload has an endpoint to download from, a token to execute
  // commands, and either a token to download a script or obfuscation signals,
  // or if it combines a runner with batch substring/substitution obfuscation,
  // it's overall suspicious.
  bool has_endpoint_and_action =
      has_endpoint && (has_loader || has_obfuscation);
  bool is_overall_suspicious =
      has_runner && (has_endpoint_and_action || has_substring_obfuscation);
  base::UmaHistogramBoolean(
      "SBClientPhishing.ClipboardCopyApi.PayloadExtraction.IsOverallSuspicious",
      is_overall_suspicious);
  if (is_overall_suspicious) {
    clipboard_data.set_is_overall_suspicious(true);
    base::UmaHistogramCounts100(
        "SBClientPhishing.ClipboardCopyApi.PayloadExtraction.UrlCount",
        clipboard_data.urls_size());
    if (kCSDClipboardCopyApiIncludeFullPayload.Get()) {
      clipboard_data.set_content(base::UTF16ToUTF8(payload));
    }
  } else {
    // Otherwise, clear out any URL reporting.
    clipboard_data.clear_urls();
  }

  base::UmaHistogramMediumTimes(
      "SBClientPhishing.ClipboardCopyApi.PayloadExtraction.ProcessingDuration",
      base::TimeTicks::Now() - start_time);
  return clipboard_data;
}

void ClientSideDetectionHostBase::OnFieldTypesDetermined(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form,
    FieldTypeSource source) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  MaybeTriggerCreditCardFormPing(
      manager, form, std::nullopt, "OnFieldTypesDetermined",
      kCsdCreditCardFormEnableDetectionTrigger.Get());
}

// OnAfterFocusOnFormField is an Autofill observer callback that triggers a CSD
// ping when the user interacts with a credit card form field.
void ClientSideDetectionHostBase::OnAfterFocusOnFormField(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id,
    autofill::FieldGlobalId field_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  MaybeTriggerCreditCardFormPing(
      manager, form_id, field_id, "OnAfterFocusOnFormField",
      kCsdCreditCardFormEnableInteractionTrigger.Get());
}

void ClientSideDetectionHostBase::MaybeTriggerCreditCardFormPing(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id,
    std::optional<autofill::FieldGlobalId> field_id,
    std::string event_name,
    bool should_trigger) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Early exit if ESB is not enabled.
  if (!IsEnhancedProtectionEnabled()) {
    return;
  }

  // Determine whether the form was detected as a credit card form.
  const autofill::FormStructure* form = manager.FindCachedFormById(form_id);
  if (!form) {
    return;
  }

  credit_card_form::FieldDetectionHeuristic field_heuristic =
      credit_card_form::kNoDetectionHeuristic;

  if (field_id.has_value()) {
    const autofill::AutofillField* field = form->GetFieldById(*field_id);
    if (!field) {
      return;
    }
    if (autofill::GroupTypeOfFieldType(field->server_type()) ==
        autofill::FieldTypeGroup::kCreditCard) {
      field_heuristic = credit_card_form::kAutofillServer;
    } else if (autofill::GroupTypeOfFieldType(field->heuristic_type()) ==
               autofill::FieldTypeGroup::kCreditCard) {
      field_heuristic = credit_card_form::kAutofillLocal;
    }
  } else {
    // Look for fields with credit card heuristic types. Server heuristic
    // takes precedence over local heuristic.
    for (const auto& field : form->fields()) {
      if (autofill::GroupTypeOfFieldType(field->server_type()) ==
          autofill::FieldTypeGroup::kCreditCard) {
        field_heuristic = credit_card_form::kAutofillServer;
        break;
      } else if (autofill::GroupTypeOfFieldType(field->heuristic_type()) ==
                 autofill::FieldTypeGroup::kCreditCard) {
        field_heuristic = credit_card_form::kAutofillLocal;
      }
    }
  }

  if (field_heuristic == credit_card_form::kNoDetectionHeuristic) {
    return;
  }

  // Site visit count is needed as part of determining whether to send
  // a CSD ping, so look that up via HistoryService and delegate
  // handling the result to OnCreditCardFormVisitCount.
  GURL url = GetCurrentUrl();
  std::optional<history::DailyVisitsResult> cached_history_result;
  if (url == last_history_url_) {
    cached_history_result = last_history_result_;
  }
  if (history_service_ && !cached_history_result) {
    last_history_url_ = url;
    history_service_->GetDailyVisitsToOrigin(
        url::Origin::Create(url), base::Time(),
        base::Time::Now() -
            base::Minutes(kCsdCreditCardFormUserVisitLookback.Get()),
        history::VisitQuery404sPolicy::kExclude404s,
        base::BindOnce(&ClientSideDetectionHostBase::OnCreditCardFormVisitCount,
                       base_weak_factory_.GetWeakPtr(), base::TimeTicks::Now(),
                       field_heuristic, event_name, should_trigger),
        &task_tracker_);
  } else {
    history::DailyVisitsResult history_result = cached_history_result.value_or(
        history::DailyVisitsResult{/*success=*/false});
    OnCreditCardFormVisitCount(std::nullopt, field_heuristic, event_name,
                               should_trigger, history_result);
  }
}

void ClientSideDetectionHostBase::OnCreditCardFormVisitCount(
    std::optional<base::TimeTicks> start_time,
    credit_card_form::FieldDetectionHeuristic field_heuristic,
    std::string event_name,
    bool should_trigger,
    history::DailyVisitsResult history_result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_history_result_ = history_result;
  if (start_time.has_value()) {
    base::UmaHistogramTimes(
        "SBClientPhishing.HistoryServiceDuration.GetDailyVisitsToOrigin",
        base::TimeTicks::Now() - start_time.value());
  }

  credit_card_form::SiteVisit site_visit = credit_card_form::kUnknownSiteVisit;
  if (history_result.success) {
    site_visit = history_result.total_visits >
                         static_cast<int>(kCsdCreditCardFormMaxUserVisit.Get())
                     ? credit_card_form::kRepeatSiteVisit
                     : credit_card_form::kNewSiteVisit;
  }

  credit_card_form::ReferringApp referring_app = GetReferringApp();

  credit_card_form::LogEvent(site_visit, referring_app, field_heuristic,
                             event_name);

  // Do not proceed with preclassification if it has already been done for
  // CREDIT_CARD_FORM on this URL. Only the first credit card event on this
  // page will go through preclassification and none further.
  if (HasDonePreclassificationCheckOnSameURL(
          ClientSideDetectionType::CREDIT_CARD_FORM)) {
    return;
  }

  // Log the event after URL deduplication to provide event telemetry that
  // corresponds to the preclassification check.
  credit_card_form::LogDedupedEvent(site_visit, referring_app, field_heuristic,
                                    event_name);

  // Early exit if the event should not trigger a CSD ping.
  if (!should_trigger) {
    return;
  }

  // Early exit if the user has visited this site before.
  if (kCsdCreditCardFormEnableNewSiteFilter.Get() &&
      site_visit == credit_card_form::kRepeatSiteVisit) {
    return;
  }

  // Early exit if the credit card form was detected using a server heuristic.
  if (kCsdCreditCardFormEnableHeuristicFilter.Get() &&
      field_heuristic == credit_card_form::kAutofillServer) {
    return;
  }

  if (kCsdCreditCardFormEnableReferringAppFilter.Get()) {
    // Early exit if referring app is not an SMS app. On non-Android platforms,
    // we do not have referring app info, so this will always exit early on
    // those platforms.
    if (referring_app != credit_card_form::ReferringApp::kSmsApp) {
      return;
    }
  }

  MaybeStartPreClassification(ClientSideDetectionType::CREDIT_CARD_FORM);
}

void ClientSideDetectionHostBase::
    AddMiscellaneousMetadataToClientPhishingRequest(
        ClientPhishingRequest* verdict,
        bool is_invalid_ip) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  *verdict->mutable_population() = GetUserPopulation();
  AddCsdFinchActiveGroups(verdict->mutable_population());

#if !BUILDFLAG(IS_IOS)
  // Add non-conforming per-ping runtime tags that encode state beyond Finch
  // group membership (e.g. ping order or uniform-image retry outcome).
  if (verdict->client_side_detection_type() ==
      ClientSideDetectionType::FORCE_REQUEST) {
    if (base::FeatureList::IsEnabled(
            kClientSideDetectionSecondForceRequestWithDelay)) {
      const std::string enabled_group_with_delay = base::StrCat(
          {"ClientSideDetectionSecondForceRequestWithDelay.Enabled.",
           base::NumberToString(kCsdForceRequestDelayMs.Get()),
           kCsdForceRequestSkipSecondPingIfInnerTextUnchanged.Get()
               ? ".SkipUnchanged"
               : ""});
      verdict->mutable_population()->add_finch_active_groups(
          enabled_group_with_delay);
      verdict->mutable_population()->add_finch_active_groups(
          base::StrCat({enabled_group_with_delay,
                        has_triggered_second_force_request_ ? ".SecondPing"
                                                            : ".FirstPing"}));
    } else {
      verdict->mutable_population()->add_finch_active_groups(
          "ClientSideDetectionSecondForceRequestWithDelay.Control");
    }
  }
#endif

  if (verdict->client_side_detection_type() ==
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED) {
    if (base::FeatureList::IsEnabled(
            kClientSideDetectionKeyboardLockUniformPageDelay)) {
      constexpr std::string_view kEnabledPrefix =
          "ClientSideDetectionKeyboardLockUniformPageDelay.Enabled.";
      const std::string delay_ms = base::NumberToString(
          kCsdKeyboardLockUniformPageDelayDurationMs.Get());
      // When the uniform-image outcome is known, encode it in the arm tag so
      // pings can be grouped by whether the initial capture was uniform, how
      // many retries were taken, and whether the final capture was still
      // uniform. Otherwise (e.g. the capture sent was never checked) fall back
      // to the bare arm tag.
      if (std::optional<KeyboardLockUniformImageOutcome> outcome =
              std::exchange(keyboard_lock_uniform_image_outcome_,
                            std::nullopt)) {
        verdict->mutable_population()->add_finch_active_groups(base::StrCat(
            {kEnabledPrefix, delay_ms, ".InitialUniform.",
             outcome->initial_image_uniform ? "1" : "0", ".Retries.",
             base::NumberToString(outcome->retry_count), ".FinalUniform.",
             outcome->final_image_uniform ? "1" : "0"}));
      } else {
        verdict->mutable_population()->add_finch_active_groups(
            base::StrCat({kEnabledPrefix, delay_ms}));
      }
    } else {
      verdict->mutable_population()->add_finch_active_groups(
          "ClientSideDetectionKeyboardLockUniformPageDelay.Control");
    }
  }

  if (cache_manager_) {
    ChromeUserPopulation::PageLoadToken token =
        cache_manager_->GetPageLoadToken(current_url_);
    // It's possible that the token is not found because real time URL check
    // is not performed for this navigation. Create a new page load token in
    // this case.
    if (!token.has_token_value()) {
      token = cache_manager_->CreatePageLoadToken(current_url_);
    }
    verdict->mutable_population()->mutable_page_load_tokens()->Add()->Swap(
        &token);
  }

  if (verdict->client_side_detection_type() ==
      ClientSideDetectionType::CLIPBOARD_COPY_API) {
    if (base::FeatureList::IsEnabled(kClientSideDetectionClipboardCopyApi) &&
        kCSDClipboardCopyApiProcessPayload.Get()) {
      if (clipboard_extracted_data_) {
        *verdict->mutable_clipboard_extracted_data() =
            *clipboard_extracted_data_;
      } else {
        *verdict->mutable_clipboard_extracted_data() =
            ExtractClipboardData(last_copied_text_);
      }
    }
  }

  MaybeFillScreenshotData(verdict);

  if (IsEnhancedProtectionEnabled()) {
    AddReferrerChain(verdict);
  }

  if (HasDebugFeatureDirectory()) {
    base::ThreadPool::PostTask(FROM_HERE, {base::MayBlock()},
                               base::BindOnce(&WriteFeaturesToDisk, *verdict,
                                              GetDebugFeatureDirectory()));
  }
}

void ClientSideDetectionHostBase::SendRequest(
    std::unique_ptr<ClientPhishingRequest> verdict,
    const std::string& access_token,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  AddMiscellaneousMetadataToClientPhishingRequest(verdict.get(), is_invalid_ip);
  LogClientSideDetectionEvent(
      ClientSideDetectionEvent::kMiscellaneousFieldsAdded,
      verdict->client_side_detection_type());

  MaybeStartGeminiAntiscamProtection(GURL(verdict->url()),
                                     verdict->client_side_detection_type(),
                                     did_match_high_confidence_allowlist);

  // If another CSD scan for the same page has been triggered and is currently
  // in the classification stage, keep `is_csd_running_` set so that scan is
  // not disabled.
  if (!is_classifying_) {
    is_csd_running_ = false;
  }

  LogClientSideDetectionEvent(ClientSideDetectionEvent::kNetworkRequestSent,
                              verdict->client_side_detection_type());
  if (verdict->client_side_detection_type() ==
      ClientSideDetectionType::USER_REPORT) {
    MaybeRunUserReportCallback();
  }

#if !BUILDFLAG(IS_IOS)
  if (verdict->client_side_detection_type() ==
      ClientSideDetectionType::FORCE_REQUEST) {
    base::UmaHistogramEnumeration("SBClientPhishing.ForceRequest.PingOrder",
                                  has_triggered_second_force_request_
                                      ? ForceRequestPingOrder::kSecondPing
                                      : ForceRequestPingOrder::kFirstPing);
    if (has_triggered_second_force_request_) {
      base::UmaHistogramEnumeration(
          "SBClientPhishing.ForceRequest.DelayedPingEvent",
          DelayedForceRequestPingEvent::kSent);
    }
  }
#endif

  auto callback = base::BindOnce(
      &ClientSideDetectionHostBase::MaybeShowPhishingWarning,
      base_weak_factory_.GetWeakPtr(),
      /*is_from_cache=*/false, verdict->client_side_detection_type(),
      /*cached_request_type=*/std::nullopt,
      did_match_high_confidence_allowlist);

  base::WeakPtr<ClientSideDetectionServiceBase> csd_service =
      GetClientSideDetectionService();
  if (csd_service) {
    csd_service->SendClientReportPhishingRequest(
        std::move(verdict), std::move(callback), access_token);
  }
}

bool ClientSideDetectionHostBase::NewRequestTypeTierHigher(
    ClientSideDetectionType new_request_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (last_request_type_ ==
      ClientSideDetectionType::CLIENT_SIDE_DETECTION_TYPE_UNSPECIFIED) {
    return true;
  }

  if (base::FeatureList::IsEnabled(kClientSideDetectionBypassTiers)) {
    std::string bypass_tiers_list_str =
        kClientSideDetectionBypassTiersList.Get();
    if (!bypass_tiers_list_str.empty()) {
      std::vector<std::string> bypass_tiers =
          base::SplitString(bypass_tiers_list_str, ",", base::TRIM_WHITESPACE,
                            base::SPLIT_WANT_NONEMPTY);
      for (const std::string& tier_str : bypass_tiers) {
        int tier_val;
        if (base::StringToInt(tier_str, &tier_val) &&
            static_cast<int>(new_request_type) == tier_val) {
          return true;
        }
      }
    }
  }

  return GetTierValue(new_request_type) < GetTierValue(last_request_type_);
}

int ClientSideDetectionHostBase::GetTierValue(
    ClientSideDetectionType request_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return GetClientSideDetectionTypeTier(request_type);
}

bool ClientSideDetectionHostBase::CanSendSamplePing(
    ClientSideDetectionType request_type) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return request_type == ClientSideDetectionType::TRIGGER_MODELS &&
         IsEnhancedProtectionEnabled() &&
         base::RandDouble() <= probability_for_sending_sample_request_;
}

bool ClientSideDetectionHostBase::ShouldAcceptHCAllowlist(
    ClientSideDetectionType request_type,
    bool url_on_high_confidence_allowlist) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!url_on_high_confidence_allowlist) {
    return false;
  }

  switch (request_type) {
    case ClientSideDetectionType::TRIGGER_MODELS:
      return base::RandDouble() <=
             probability_for_accepting_hc_allowlist_trigger_;
    case ClientSideDetectionType::CLIPBOARD_COPY_API:
      return base::RandDouble() < kCsdClipboardCopyApiHCAcceptanceRate.Get();
    case ClientSideDetectionType::CREDIT_CARD_FORM:
      return base::RandDouble() < kCsdCreditCardFormHCAcceptanceRate.Get();
    default:
      break;
  }
  return false;
}

void ClientSideDetectionHostBase::PhishingImageEmbeddingDone(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    ImageEmbeddingResult result,
    std::optional<ImageFeatureEmbedding> image_feature_embedding,
    std::optional<VisualFeatures> visual_features) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  LogClientSideDetectionEvent(ClientSideDetectionEvent::kImageEmbeddingComplete,
                              verdict->client_side_detection_type());

  std::string_view request_type_name =
      GetRequestTypeName(verdict->client_side_detection_type());

  base::TimeDelta image_embedding_duration =
      tick_clock_->NowTicks() - image_embedding_start_time_;
  base::UmaHistogramMediumTimes(
      "SBClientPhishing.PhishingImageEmbeddingDuration",
      image_embedding_duration);
  base::UmaHistogramMediumTimes(
      base::StrCat({"SBClientPhishing.PhishingImageEmbeddingDuration.",
                    request_type_name}),
      image_embedding_duration);
  base::UmaHistogramEnumeration("SBClientPhishing.PhishingImageEmbeddingResult",
                                result);
  base::UmaHistogramEnumeration(
      base::StrCat({"SBClientPhishing.PhishingImageEmbeddingResult.",
                    request_type_name}),
      result);

  // If the embedding was not possible due to an invalid document, then exit
  // early without sending a ping since feature extraction is not possible.
  if (result == ImageEmbeddingResult::kInvalidURLFormatRequest ||
      result == ImageEmbeddingResult::kInvalidDocumentLoader) {
    ResetUniformImageRetryState();
    set_is_csd_running(false);
    if (verdict->client_side_detection_type() ==
        ClientSideDetectionType::USER_REPORT) {
      MaybeRunUserReportCallback();
    }
    return;
  }

  if (result == ImageEmbeddingResult::kSuccess) {
    if (visual_features.has_value()) {
      *verdict->mutable_visual_features() = std::move(visual_features.value());
    }
    if (!verdict->has_visual_features()) {
      VLOG(0) << "Failed to parse visual features.";
    }
    base::UmaHistogramBoolean(
        "SBClientPhishing.VisualFeaturesExistAfterImageEmbedding",
        verdict->has_visual_features());

    if (verdict->client_side_detection_type() ==
            ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED &&
        base::FeatureList::IsEnabled(
            kClientSideDetectionKeyboardLockUniformPageDelay)) {
      const bool is_uniform = visual_utils::IsUniformImage(
          verdict->visual_features().image(),
          kCsdKeyboardLockUniformPageMaxColorRange.Get());
      if (keyboard_lock_uniform_image_retry_count_ == 0) {
        base::UmaHistogramBoolean(
            "SBClientPhishing.KeyboardLock.IsInitialImageUniform", is_uniform);
      }

      if (is_uniform && keyboard_lock_uniform_image_retry_count_ <
                            kCsdKeyboardLockUniformPageMaxRetries.Get()) {
        ++keyboard_lock_uniform_image_retry_count_;
        is_checking_uniform_image_ = true;
        verdict->clear_image_feature_embedding();
        keyboard_lock_uniform_image_retry_timer_.Start(
            FROM_HERE,
            base::Milliseconds(
                kCsdKeyboardLockUniformPageDelayDurationMs.Get()),
            base::BindOnce(
                &ClientSideDetectionHostBase::TriggerKeyboardLockUniformImageRetry,
                base_weak_factory_.GetWeakPtr(), std::move(verdict),
                did_match_high_confidence_allowlist, is_invalid_ip,
                last_phishing_detector_result_));
        return;
      }

      base::UmaHistogramBoolean(
          "SBClientPhishing.KeyboardLock.IsFinalImageUniform", is_uniform);
      base::UmaHistogramCounts100(
          "SBClientPhishing.KeyboardLock.UniformImageRetryCount",
          keyboard_lock_uniform_image_retry_count_);
      // This capture is the one that will be sent. Retries are only scheduled
      // for uniform captures, so `retry_count > 0` implies the initial one was
      // uniform. Skip when no image was extracted so the ping falls back to
      // the bare arm tag.
      if (verdict->visual_features().has_image()) {
        keyboard_lock_uniform_image_outcome_ = KeyboardLockUniformImageOutcome{
            .initial_image_uniform =
                keyboard_lock_uniform_image_retry_count_ > 0 || is_uniform,
            .retry_count = keyboard_lock_uniform_image_retry_count_,
            .final_image_uniform = is_uniform,
        };
      }
    }

    if (image_feature_embedding.has_value()) {
      auto csd_service = GetClientSideDetectionService();
      if (csd_service) {
        image_feature_embedding->set_embedding_model_version(
            csd_service->GetImageEmbeddingModelVersion());
      }
      *verdict->mutable_image_feature_embedding() =
          std::move(image_feature_embedding.value());
      // Tier 2 and higher will add embedding metadata information because lower
      // tiers process and require the embedding metadata phishy condition to
      // go further, whereas tier 2 and above do not.
      if (csd_service &&
          base::FeatureList::IsEnabled(kClientSideDetectionTierSystem) &&
          GetClientSideDetectionTypeTier(
              verdict->client_side_detection_type()) <= 2) {
        csd_service->ClassifyThroughEmbeddings(verdict.get());
      }
    } else {
      VLOG(0) << "Failed to parse image feature embedding.";
    }
  }

  ResetUniformImageRetryState();

  MaybeStartIntelligentScanForScamDetection(
      std::move(verdict), did_match_high_confidence_allowlist, is_invalid_ip);
}

void ClientSideDetectionHostBase::MaybeStartIntelligentScanForScamDetection(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip) {
  // Use the address of the verdict object as the unique track_id.
  TRACE_EVENT_BEGIN(
      /*category=*/"safe_browsing",
      /*name=*/"IntelligentScanScamDetection",
      perfetto::NamedTrack::FromPointer("safe_browsing::ClientPhishingRequest",
                                        verdict.get()));

  if (verdict->client_side_detection_type() ==
      ClientSideDetectionType::FORCE_REQUEST) {
    CheckRedirectChainForLlamaForcedTriggerInfo(verdict.get());
    base::UmaHistogramBoolean(
        "SBClientPhishing.RTLookupForceRequest.HasLlamaForcedTriggerInfo",
        verdict->has_llama_forced_trigger_info());
  }

  if (verdict->has_llama_forced_trigger_info()) {
    LogLlamaForcedTriggerInfoFields(verdict->llama_forced_trigger_info());
  }

  if (intelligent_scan_delegate_ &&
      intelligent_scan_delegate_->ShouldRequestIntelligentScan(verdict.get())) {
    if (did_match_high_confidence_allowlist.has_value() &&
        did_match_high_confidence_allowlist.value()) {
      IntelligentScanInfo intelligent_scan_info;
      intelligent_scan_info.set_no_info_reason(
          IntelligentScanInfo::ALLOWLISTED);
      *verdict->mutable_intelligent_scan_info() =
          std::move(intelligent_scan_info);
      MaybeGetAccessToken(std::move(verdict),
                          did_match_high_confidence_allowlist, is_invalid_ip,
                          /*is_intelligent_scan_invoked=*/false);
      return;
    }

    IntelligentScanDelegate::ModelType model_type =
        intelligent_scan_delegate_->GetIntelligentScanModelType(
            /*log_failed_eligibility_reason=*/true);
    bool intelligent_scan_eligible =
        IntelligentScanDelegate::IsIntelligentScanAvailable(model_type);

    base::UmaHistogramBoolean(
        "SBClientPhishing.IsIntelligentScanAvailableAtInquiryTime",
        intelligent_scan_eligible);
    base::UmaHistogramBoolean(
        base::StrCat(
            {"SBClientPhishing.IsIntelligentScanAvailableAtInquiryTime.",
             GetRequestTypeName(verdict->client_side_detection_type())}),
        intelligent_scan_eligible);

    if (!intelligent_scan_eligible) {
      IntelligentScanInfo intelligent_scan_info;
      switch (model_type) {
        case IntelligentScanDelegate::ModelType::kNotSupportedOnDevice:
          intelligent_scan_info.set_no_info_reason(
              IntelligentScanInfo::ON_DEVICE_MODEL_UNAVAILABLE);
          break;
        case IntelligentScanDelegate::ModelType::kNotSupportedServerSide:
          intelligent_scan_info.set_no_info_reason(
              IntelligentScanInfo::SERVER_SIDE_MODEL_UNAVAILABLE);
          break;
        case IntelligentScanDelegate::ModelType::kOnDevice:
        case IntelligentScanDelegate::ModelType::kServerSide:
          NOTREACHED();
      }
      *verdict->mutable_intelligent_scan_info() =
          std::move(intelligent_scan_info);
      MaybeGetAccessToken(std::move(verdict),
                          did_match_high_confidence_allowlist, is_invalid_ip,
                          /*is_intelligent_scan_invoked=*/false);
      return;
    }

    if (model_type == IntelligentScanDelegate::ModelType::kServerSide) {
      bool is_at_quota = intelligent_scan_delegate_->IsAtIntelligentScanQuota();
      base::UmaHistogramBoolean(
          "SBClientPhishing.ServerSideModelHitQuotaAtInquiryTime", is_at_quota);
      if (is_at_quota) {
        // Short-circuit before inner text extraction and multimodal screenshot
        // capture when the server-side daily quota is already exhausted.
        // Post-extraction concurrent quota hits are re-checked and logged
        // separately inside `StartIntelligentScan()`.
        IntelligentScanInfo intelligent_scan_info;
        intelligent_scan_info.set_model_type(
            IntelligentScanModelType::SERVER_SIDE_MODEL);
        intelligent_scan_info.set_no_info_reason(
            IntelligentScanInfo::SERVER_SIDE_MODEL_EXCEED_QUOTA);
        *verdict->mutable_intelligent_scan_info() =
            std::move(intelligent_scan_info);
        MaybeGetAccessToken(std::move(verdict),
                            did_match_high_confidence_allowlist, is_invalid_ip,
                            /*is_intelligent_scan_invoked=*/false);
        return;
      }
    }

    GetInnerText(
        base::BindOnce(&ClientSideDetectionHostBase::OnInnerTextComplete,
                       base_weak_factory_.GetWeakPtr(), std::move(verdict),
                       did_match_high_confidence_allowlist, is_invalid_ip),
        InnerTextPurpose::kIntelligentScan);
    return;
  }

  MaybeGetAccessToken(std::move(verdict), did_match_high_confidence_allowlist,
                      is_invalid_ip, /*is_intelligent_scan_invoked=*/false);
}

void ClientSideDetectionHostBase::OnInnerTextComplete(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    std::string inner_text) {
#if !BUILDFLAG(IS_IOS)
  if (verdict->client_side_detection_type() ==
          ClientSideDetectionType::FORCE_REQUEST &&
      !has_triggered_second_force_request_) {
    first_force_request_inner_text_hash_.reset();
    if (base::FeatureList::IsEnabled(
            kClientSideDetectionSecondForceRequestWithDelay) &&
        kCsdForceRequestSkipSecondPingIfInnerTextUnchanged.Get() &&
        inner_text.size() > kInnerTextMinThresholdBytes) {
      // Only hash inner text longer than `kInnerTextMinThresholdBytes` so pages
      // with no meaningful text (e.g. multimodal visual-only pages) fail open
      // and still run the delayed second ping. Hash before prepending the page
      // title because the title is not rendered in screenshots and title-only
      // changes should not trigger a second ping.
      first_force_request_inner_text_hash_ = crypto::hash::Sha256(inner_text);
    }
  }
#endif

  if (base::FeatureList::IsEnabled(
          kClientSideDetectionIncludeTitleInInnerText) &&
      inner_text.size() > kInnerTextMinThresholdBytes) {
    std::string page_title = GetPageTitle();
    base::UmaHistogramCounts10000(
        "SBClientPhishing.IntelligentScanPageTitleSize", page_title.size());
    if (!page_title.empty()) {
      inner_text = base::StrCat({page_title, "\n", inner_text});
    }
  }

  base::UmaHistogramCounts100000(
      "SBClientPhishing.IntelligentScanInnerTextSize", inner_text.size());
  base::UmaHistogramCounts100000(
      base::StrCat({"SBClientPhishing.IntelligentScanInnerTextSize.",
                    GetRequestTypeName(verdict->client_side_detection_type())}),
      inner_text.size());
  MaybeCaptureScreenshotAndStartIntelligentScan(
      std::move(verdict), did_match_high_confidence_allowlist, is_invalid_ip,
      std::move(inner_text));
}

bool ClientSideDetectionHostBase::ShouldCaptureScreenshotForIntelligentScan()
    const {
  if (!base::FeatureList::IsEnabled(
          kClientSideDetectionServerModelMultimodal)) {
    return false;
  }
  if (kClientSideDetectionServerModelMultimodalExcludeLowEndDevices.Get() &&
      base::SysInfo::IsLowEndDevice()) {
    return false;
  }
  return true;
}

void ClientSideDetectionHostBase::MaybeCaptureScreenshotAndStartIntelligentScan(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    std::string inner_text) {
  StartIntelligentScan(std::move(verdict), did_match_high_confidence_allowlist,
                       is_invalid_ip, std::move(inner_text),
                       /*tab_screenshot=*/std::nullopt);
}

void ClientSideDetectionHostBase::StartIntelligentScan(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    std::string inner_text,
    std::optional<std::string> tab_screenshot) {
  last_intelligent_scan_tab_screenshot_for_testing_.reset();
  if (tab_screenshot.has_value() && !tab_screenshot->empty()) {
    base::UmaHistogramCounts10M(
        "SBClientPhishing.Multimodal.ScreenshotCaptureSize",
        tab_screenshot->size());
    const int max_screenshot_bytes =
        kClientSideDetectionServerModelMultimodalMaxScreenshotBytes.Get();
    const bool exceeds_max_size =
        max_screenshot_bytes >= 0 &&
        tab_screenshot->size() > static_cast<size_t>(max_screenshot_bytes);
    base::UmaHistogramBoolean(
        "SBClientPhishing.Multimodal.ScreenshotExceedsMaxSize",
        exceeds_max_size);
    if (exceeds_max_size) {
      tab_screenshot.reset();
    }
  }
  if ((!tab_screenshot.has_value() || tab_screenshot->empty()) &&
      inner_text.size() <= kInnerTextMinThresholdBytes) {
    IntelligentScanInfo intelligent_scan_info;
    if (inner_text.empty()) {
      intelligent_scan_info.set_no_info_reason(IntelligentScanInfo::EMPTY_TEXT);
    } else {
      intelligent_scan_info.set_no_info_reason(
          IntelligentScanInfo::TEXT_TOO_SHORT);
    }
    *verdict->mutable_intelligent_scan_info() =
        std::move(intelligent_scan_info);
    MaybeGetAccessToken(std::move(verdict), did_match_high_confidence_allowlist,
                        is_invalid_ip, /*is_intelligent_scan_invoked=*/false);
    return;
  }

  last_intelligent_scan_tab_screenshot_for_testing_ = tab_screenshot;
  LogClientSideDetectionEvent(ClientSideDetectionEvent::kIntelligentScanBegin,
                              verdict->client_side_detection_type());
  std::string url = verdict->url();
  intelligent_scan_id_ = intelligent_scan_delegate_->StartIntelligentScan(
      inner_text, std::move(url), std::move(tab_screenshot),
      base::BindOnce(&ClientSideDetectionHostBase::OnIntelligentScanDone,
                     base_weak_factory_.GetWeakPtr(), std::move(verdict),
                     did_match_high_confidence_allowlist, is_invalid_ip));
}

void ClientSideDetectionHostBase::OnIntelligentScanDone(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    IntelligentScanDelegate::IntelligentScanResult response) {
  LogClientSideDetectionEvent(
      ClientSideDetectionEvent::kIntelligentScanComplete,
      verdict->client_side_detection_type());
  intelligent_scan_id_.reset();

  base::UmaHistogramBoolean(
      "SBClientPhishing.IntelligentScanHasSuccessfulResponse",
      response.execution_success);
  base::UmaHistogramBoolean(
      base::StrCat({"SBClientPhishing.IntelligentScanHasSuccessfulResponse.",
                    GetRequestTypeName(verdict->client_side_detection_type())}),
      response.execution_success);

  IntelligentScanInfo intelligent_scan_info;
  if (response.execution_success) {
    intelligent_scan_info.set_brand(response.brand);
    intelligent_scan_info.set_intent(response.intent);
    if (base::FeatureList::IsEnabled(kClientSideDetectionScamScore) &&
        response.scam_score.has_value()) {
      intelligent_scan_info.set_scam_score(response.scam_score.value());
    }
  } else {
    intelligent_scan_info.set_no_info_reason(response.no_info_reason);
  }

  if (response.model_version != IntelligentScanDelegate::IntelligentScanResult::
                                    kModelVersionUnavailable) {
    intelligent_scan_info.set_model_version(response.model_version);
  }

  switch (response.model_type) {
    case IntelligentScanDelegate::ModelType::kNotSupportedOnDevice:
    case IntelligentScanDelegate::ModelType::kNotSupportedServerSide:
      intelligent_scan_info.set_model_type(
          IntelligentScanModelType::NOT_SUPPORTED);
      break;
    case IntelligentScanDelegate::ModelType::kOnDevice:
      intelligent_scan_info.set_model_type(
          IntelligentScanModelType::ON_DEVICE_MODEL);
      break;
    case IntelligentScanDelegate::ModelType::kServerSide:
      intelligent_scan_info.set_model_type(
          IntelligentScanModelType::SERVER_SIDE_MODEL);
      break;
  }

  *verdict->mutable_intelligent_scan_info() = std::move(intelligent_scan_info);

  MaybeGetAccessToken(std::move(verdict), did_match_high_confidence_allowlist,
                      is_invalid_ip, /*is_intelligent_scan_invoked=*/true);
}

void ClientSideDetectionHostBase::MaybeGetAccessToken(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    bool is_intelligent_scan_invoked) {
  TRACE_EVENT_END(
      /*category=*/"safe_browsing",
      perfetto::NamedTrack::FromPointer("safe_browsing::ClientPhishingRequest",
                                        verdict.get()),
      /*arg=*/"inquired_intelligent_scan",
      /*value=*/is_intelligent_scan_invoked);
  if (CanGetAccessToken()) {
    token_fetcher_->Start(
        base::BindOnce(&ClientSideDetectionHostBase::OnGotAccessToken,
                       base_weak_factory_.GetWeakPtr(), std::move(verdict),
                       did_match_high_confidence_allowlist, is_invalid_ip));
    return;
  }

  std::string empty_access_token;
  SendRequest(std::move(verdict), empty_access_token,
              did_match_high_confidence_allowlist, is_invalid_ip);
}

void ClientSideDetectionHostBase::MaybeShowPhishingWarning(
    bool is_from_cache,
    ClientSideDetectionType request_type,
    std::optional<ClientSideDetectionType> cached_request_type,
    std::optional<bool> did_match_high_confidence_allowlist,
    GURL phishing_url,
    bool is_phishing,
    std::optional<net::HttpStatusCode> response_code,
    std::optional<IntelligentScanVerdict> intelligent_scan_verdict) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::string_view request_type_name = GetRequestTypeName(request_type);
  if (!is_from_cache) {
    LogClientSideDetectionEvent(
        ClientSideDetectionEvent::kNetworkResponseReceived, request_type);
    base::UmaHistogramBoolean("SBClientPhishing.ServerModelDetectsPhishing",
                              is_phishing);
    base::UmaHistogramBoolean(
        base::StrCat({"SBClientPhishing.ServerModelDetectsPhishing.",
                      request_type_name}),
        is_phishing);
    if (request_type == ClientSideDetectionType::UNFAMILIAR_LOGIN_PAGE) {
      std::optional<double> score = GetSiteEngagementScore(phishing_url);
      if (score.has_value()) {
        base::UmaHistogramExactLinear(
            base::StrCat(
                {"SBClientPhishing.UnfamiliarLoginPage.SiteEngagementScore.",
                 is_phishing ? "Phishing" : "NotPhishing"}),
            static_cast<int>(score.value()), 101);
      }
    }
  }

  if (IsEnhancedProtectionEnabled() && response_code.has_value()) {
    UpdateDebuggingMetadataWithNetworkResult(phishing_url,
                                             response_code.value());
  }

  if (IsEnhancedProtectionEnabled() && intelligent_scan_verdict.has_value()) {
    base::UmaHistogramExactLinear("SBClientPhishing.IntelligentScanVerdict",
                                  intelligent_scan_verdict.value(),
                                  IntelligentScanVerdict_MAX + 1);
    base::UmaHistogramExactLinear(
        base::StrCat(
            {"SBClientPhishing.IntelligentScanVerdict.", request_type_name}),
        intelligent_scan_verdict.value(), IntelligentScanVerdict_MAX + 1);
  }

  bool should_show_scam_warning = false;
  if (GetIntelligentScanDelegate()) {
    should_show_scam_warning =
        GetIntelligentScanDelegate()->ShouldShowScamWarning(
            intelligent_scan_verdict);
  }

  if (is_phishing || should_show_scam_warning) {
    if (!is_from_cache && did_match_high_confidence_allowlist.has_value()) {
      base::UmaHistogramBoolean(
          "SBClientPhishing.HighConfidenceAllowlistMatchOnServerVerdictPhishy",
          did_match_high_confidence_allowlist.value());
      base::UmaHistogramBoolean(
          base::StrCat({"SBClientPhishing."
                        "HighConfidenceAllowlistMatchOnServerVerdictPhishy.",
                        request_type_name}),
          did_match_high_confidence_allowlist.value());
    }

    ShowBlockingPage(phishing_url, request_type, cached_request_type,
                     intelligent_scan_verdict, is_phishing,
                     should_show_scam_warning);
    CancelPendingRequests();
    return;
  }

#if !BUILDFLAG(IS_IOS)
  if (request_type != ClientSideDetectionType::FORCE_REQUEST ||
      second_force_request_timer_.IsRunning()) {
    return;
  }

  const bool should_schedule_second_ping =
      !is_from_cache && !has_triggered_second_force_request_ &&
      intelligent_scan_verdict ==
          IntelligentScanVerdict::INTELLIGENT_SCAN_VERDICT_SAFE &&
      base::FeatureList::IsEnabled(
          kClientSideDetectionSecondForceRequestWithDelay);

  if (!should_schedule_second_ping) {
    first_force_request_inner_text_hash_.reset();
    return;
  }

  base::UmaHistogramEnumeration(
      "SBClientPhishing.ForceRequest.DelayedPingEvent",
      DelayedForceRequestPingEvent::kScheduled);
  second_force_request_url_ = phishing_url;
  second_force_request_timer_.Start(
      FROM_HERE, base::Milliseconds(kCsdForceRequestDelayMs.Get()),
      base::BindOnce(&ClientSideDetectionHostBase::TriggerSecondForceRequest,
                     base_weak_factory_.GetWeakPtr()));
#endif
}

// static
safe_browsing::ThreatSubtype ClientSideDetectionHostBase::GetThreatSubtype(
    IntelligentScanVerdict intelligent_scan_verdict) {
  switch (intelligent_scan_verdict) {
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_1:
      return safe_browsing::ThreatSubtype::SCAM_EXPERIMENT_VERDICT_1;
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_2:
      return safe_browsing::ThreatSubtype::SCAM_EXPERIMENT_VERDICT_2;
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_3:
      return safe_browsing::ThreatSubtype::SCAM_EXPERIMENT_VERDICT_3;
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_4:
      return safe_browsing::ThreatSubtype::SCAM_EXPERIMENT_VERDICT_4;
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_BILLING:
      return safe_browsing::ThreatSubtype::SCAM_EXPERIMENT_VERDICT_BILLING;
    case IntelligentScanVerdict::SCAM_EXPERIMENT_CATCH_ALL_ENFORCEMENT:
      return safe_browsing::ThreatSubtype::
          SCAM_EXPERIMENT_CATCH_ALL_ENFORCEMENT;
    default:
      NOTREACHED();
  }
  NOTREACHED();
}

// static
ClientSideAllowlistMatchResult
ClientSideDetectionHostBase::GetClientSideAllowlistMatchResult(
    bool match_csd_allowlist,
    bool match_hc_allowlist) {
  // If there is a CSD allowlist match, high-confidence allowlist checking is
  // skipped, so we should never see both allowlists match.
  CHECK(!(match_csd_allowlist && match_hc_allowlist));

  if (match_csd_allowlist) {
    return ClientSideAllowlistMatchResult::kCsdMatch;
  } else if (match_hc_allowlist) {
    return ClientSideAllowlistMatchResult::kHighConfidenceMatch;
  } else {
    return ClientSideAllowlistMatchResult::kNoMatch;
  }
}

// static
SBThreatType ClientSideDetectionHostBase::GetBlockingPageThreatType(
    bool is_phishing,
    safe_browsing::ThreatSubtype threat_subtype) {
  // The phishing interstitial takes precedence over the billing interstitial
  // since it is more severe.
  if (!is_phishing &&
      threat_subtype ==
          safe_browsing::ThreatSubtype::SCAM_EXPERIMENT_VERDICT_BILLING) {
    return SBThreatType::SB_THREAT_TYPE_BILLING;
  }
  return SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING;
}

void ClientSideDetectionHostBase::OnGotAccessToken(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    const std::string& access_token) {
  SendRequest(std::move(verdict), access_token,
              did_match_high_confidence_allowlist, is_invalid_ip);
}

void ClientSideDetectionHostBase::OnAsyncSafeBrowsingCheckCompleted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!HasForceRequestFromRtUrlLookup()) {
    RecordAsyncCheckTriggerForceRequestResult(
        AsyncCheckTriggerForceRequestResult::kSkippedNotForced);
    return;
  }

  // If a TRIGGER_MODELS requested ping is sent as a FORCE_REQUEST, do not allow
  // async check to trigger another request. This is to avoid duplicate pings.
  if (trigger_model_request_sent_as_force_request_) {
    RecordAsyncCheckTriggerForceRequestResult(
        AsyncCheckTriggerForceRequestResult::
            kSkippedTriggerModelsPingSentAsForceRequest);
    return;
  }

  RecordAsyncCheckTriggerForceRequestResult(
      AsyncCheckTriggerForceRequestResult::kTriggered);
  // Any TRIGGER_MODELS from this URL on should be converted to force request.
  set_should_send_as_force_request(true);
  MaybeStartPreClassification(ClientSideDetectionType::FORCE_REQUEST);
}

}  // namespace safe_browsing
