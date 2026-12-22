// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate_base.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/json/values_util.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/model_execution/remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/features/scam_detection.pb.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"

namespace safe_browsing {

namespace {
using ModelType = IntelligentScanDelegate::ModelType;
using ScamDetectionRequest = optimization_guide::proto::ScamDetectionRequest;
using ScamDetectionResponse = optimization_guide::proto::ScamDetectionResponse;

// The maximum number of intelligent scans that can be performed per day.
constexpr int kMaxIntelligentScansPerDay = 5;
}  // namespace

class IntelligentScanDelegateBase::Inquiry {
 public:
  Inquiry(IntelligentScanDelegateBase* parent,
          const base::UnguessableToken& scan_id,
          IntelligentScanDoneCallback callback);
  ~Inquiry();

  void Start(std::string rendered_texts,
             std::string url,
             std::optional<std::string> tab_screenshot);

 private:
  void RemoteExecutionCallback(
      base::TimeTicks remote_execution_start_time,
      optimization_guide::OptimizationGuideModelExecutionResult result,
      std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry);

  // The parent object is guaranteed to outlive this object because the parent
  // owns this object.
  const raw_ptr<IntelligentScanDelegateBase> parent_;
  base::UnguessableToken scan_id_;
  IntelligentScanDoneCallback callback_;
  bool was_start_called_ = false;

  base::WeakPtrFactory<Inquiry> weak_factory_{this};
};

IntelligentScanDelegateBase::Inquiry::Inquiry(
    IntelligentScanDelegateBase* parent,
    const base::UnguessableToken& scan_id,
    IntelligentScanDoneCallback callback)
    : parent_(parent), scan_id_(scan_id), callback_(std::move(callback)) {}

IntelligentScanDelegateBase::Inquiry::~Inquiry() = default;

void IntelligentScanDelegateBase::Inquiry::Start(
    std::string rendered_texts,
    std::string url,
    std::optional<std::string> tab_screenshot) {
  CHECK(!was_start_called_)
      << "Start() should only be called once per inquiry.";
  was_start_called_ = true;

  parent_->AddIntelligentScanQuota();
  ScamDetectionRequest request;
  request.set_rendered_text(std::move(rendered_texts));
  if (base::FeatureList::IsEnabled(
          kClientSideDetectionScamDetectionRequestWithUrl)) {
    request.set_url(std::move(url));
  }
  if (tab_screenshot.has_value()) {
    request.set_tab_screenshot(std::move(*tab_screenshot));
  }
  parent_->remote_model_executor_->ExecuteModel(
      optimization_guide::ModelBasedCapabilityKey::kScamDetection, request,
      /*options=*/{},
      base::BindOnce(
          &IntelligentScanDelegateBase::Inquiry::RemoteExecutionCallback,
          weak_factory_.GetWeakPtr(), base::TimeTicks::Now()));
  // Do not access `this` or `parent_` at this point. The callback may be
  // invoked synchronously and destroy this object.
}

void IntelligentScanDelegateBase::Inquiry::RemoteExecutionCallback(
    base::TimeTicks remote_execution_start_time,
    optimization_guide::OptimizationGuideModelExecutionResult result,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry> /*log_entry*/) {
  CHECK(callback_);
  bool execution_success = result.response.has_value();
  base::UmaHistogramBoolean("SBClientPhishing.ServerSideModelExecutionSuccess",
                            execution_success);
  base::UmaHistogramMediumTimes(
      "SBClientPhishing.ServerSideModelExecutionDuration",
      base::TimeTicks::Now() - remote_execution_start_time);

  int model_version = parent_->GetServerModelVersion();
  IntelligentScanResult scan_result;
  if (!execution_success) {
    base::UmaHistogramEnumeration(
        "SBClientPhishing.ServerSideModelExecutionError",
        result.response.error().error());
    scan_result = IntelligentScanResult::Failure(
        model_version, ModelType::kServerSide,
        IntelligentScanInfo::SERVER_SIDE_MODEL_OUTPUT_MISSING);
  } else if (auto scam_detection_response =
                 optimization_guide::ParsedAnyMetadata<ScamDetectionResponse>(
                     result.response.value());
             !scam_detection_response) {
    scan_result = IntelligentScanResult::Failure(
        model_version, ModelType::kServerSide,
        IntelligentScanInfo::SERVER_SIDE_MODEL_OUTPUT_MISSING);
  } else {
    std::optional<float> scam_score;
    if (scam_detection_response->has_scam_score()) {
      scam_score = scam_detection_response->scam_score();
    }
    scan_result = IntelligentScanResult::Success(
        std::move(*scam_detection_response->mutable_brand()),
        std::move(*scam_detection_response->mutable_intent()), model_version,
        ModelType::kServerSide, scam_score);
  }

  // Move `callback_` to the stack before `CancelIntelligentScan()` destroys
  // `this`, so `this` is never accessed after the callback runs.
  auto callback = std::move(callback_);
  parent_->CancelIntelligentScan(scan_id_);
  std::move(callback).Run(std::move(scan_result));
}

IntelligentScanDelegateBase::IntelligentScanDelegateBase(
    PrefService& pref,
    optimization_guide::RemoteModelExecutor* remote_model_executor)
    : pref_(pref),
      remote_model_executor_(remote_model_executor),
      is_feature_enabled_(
          !base::FeatureList::IsEnabled(kClientSideDetectionKillswitch)) {
  if (!is_feature_enabled_) {
    return;
  }
  pref_change_registrar_.Init(&pref);
  pref_change_registrar_.Add(
      prefs::kSafeBrowsingEnhanced,
      base::BindRepeating(&IntelligentScanDelegateBase::OnPrefsUpdated,
                          base::Unretained(this)));
}

IntelligentScanDelegateBase::~IntelligentScanDelegateBase() = default;

bool IntelligentScanDelegateBase::ShouldRequestIntelligentScan(
    ClientPhishingRequest* verdict) {
  if (!verdict || !is_feature_enabled_ ||
      !IsEnhancedProtectionEnabled(*pref_)) {
    return false;
  }

  if (verdict->client_side_detection_type() ==
          ClientSideDetectionType::IMAGE_EMBEDDING_MATCH &&
      verdict->is_phishing() &&
      kCsdImageEmbeddingMatchWithIntelligentScan.Get()) {
    return true;
  }

  if (verdict->client_side_detection_type() ==
          ClientSideDetectionType::FORCE_REQUEST &&
      verdict->has_llama_forced_trigger_info() &&
      verdict->llama_forced_trigger_info().intelligent_scan()) {
    return true;
  }

  return ShouldRequestIntelligentScanForPlatformTrigger(*verdict);
}

ModelType IntelligentScanDelegateBase::GetIntelligentScanModelType(
    bool /*log_failed_eligibility_reason*/) {
  if (!is_feature_enabled_ || !remote_model_executor_) {
    return ModelType::kNotSupportedServerSide;
  }
  return ModelType::kServerSide;
}

bool IntelligentScanDelegateBase::IsAtIntelligentScanQuota() {
  const base::Time now = base::Time::Now();
  auto is_expired = [now](const base::Value& timestamp_value) {
    constexpr base::TimeDelta kIntelligentScanQuotaInterval = base::Days(1);
    std::optional<base::Time> report_time = base::ValueToTime(timestamp_value);
    // If the value cannot be converted to a time, consider it invalid and
    // remove it.
    return !report_time.has_value() ||
           *report_time + kIntelligentScanQuotaInterval < now;
  };

  const base::ListValue& timestamps =
      pref_->GetList(prefs::kSafeBrowsingCsdIntelligentScanTimestamps);
  if (std::ranges::any_of(timestamps, is_expired)) {
    ScopedListPrefUpdate update(
        pref_.get(), prefs::kSafeBrowsingCsdIntelligentScanTimestamps);
    update->EraseIf(is_expired);
  }

  return pref_->GetList(prefs::kSafeBrowsingCsdIntelligentScanTimestamps)
             .size() >= static_cast<size_t>(kMaxIntelligentScansPerDay);
}

std::optional<base::UnguessableToken>
IntelligentScanDelegateBase::StartIntelligentScan(
    std::string rendered_texts,
    std::string url,
    std::optional<std::string> tab_screenshot,
    IntelligentScanDoneCallback callback) {
  ModelType model_type =
      GetIntelligentScanModelType(/*log_failed_eligibility_reason=*/false);
  if (!IntelligentScanDelegate::IsIntelligentScanAvailable(model_type)) {
    std::move(callback).Run(IntelligentScanResult::Failure(
        IntelligentScanResult::kModelVersionUnavailable, model_type,
        IntelligentScanInfo::SERVER_SIDE_MODEL_UNAVAILABLE));
    return std::nullopt;
  }

  // Re-check quota after page extraction so concurrent inquiries cannot exceed
  // the daily cap. Logged separately from
  // `ServerSideModelHitQuotaAtInquiryTime` (recorded before extraction) to keep
  // both histograms symmetric and avoid double-logging.
  bool is_at_quota = IsAtIntelligentScanQuota();
  base::UmaHistogramBoolean(
      "SBClientPhishing.ServerSideModelHitQuotaAfterExtraction", is_at_quota);
  if (is_at_quota) {
    std::move(callback).Run(IntelligentScanResult::Failure(
        IntelligentScanResult::kModelVersionUnavailable, ModelType::kServerSide,
        IntelligentScanInfo::SERVER_SIDE_MODEL_EXCEED_QUOTA));
    return std::nullopt;
  }

  base::UnguessableToken scan_id = base::UnguessableToken::Create();
  auto [it, inserted] = inquiries_.try_emplace(
      scan_id, std::make_unique<Inquiry>(this, scan_id, std::move(callback)));
  CHECK(inserted);
  it->second->Start(std::move(rendered_texts), std::move(url),
                    std::move(tab_screenshot));
  return scan_id;
}

bool IntelligentScanDelegateBase::CancelIntelligentScan(
    const base::UnguessableToken& scan_id) {
  return inquiries_.erase(scan_id) > 0;
}

bool IntelligentScanDelegateBase::ShouldShowScamWarning(
    std::optional<IntelligentScanVerdict> verdict) {
  if (!verdict.has_value()) {
    return false;
  }

  switch (*verdict) {
    case IntelligentScanVerdict::INTELLIGENT_SCAN_VERDICT_UNSPECIFIED:
    case IntelligentScanVerdict::INTELLIGENT_SCAN_VERDICT_SAFE:
    case IntelligentScanVerdict::SCAM_EXPERIMENT_CATCH_ALL_TELEMETRY:
      return false;
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_BILLING:
      return base::FeatureList::IsEnabled(kClientSideDetectionTrickToBill);
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_1:
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_2:
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_3:
    case IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_4:
    case IntelligentScanVerdict::SCAM_EXPERIMENT_CATCH_ALL_ENFORCEMENT:
      return true;
    default:
      return false;
  }
}

void IntelligentScanDelegateBase::OnScamWarningShown() {
  base::UmaHistogramCounts100(
      "SBClientPhishing.ServerSideModelQuotaCountOnScamWarningShown",
      pref_->GetList(prefs::kSafeBrowsingCsdIntelligentScanTimestamps).size());

  // The scan shows a warning and is effective, so we refund the quota.
  RefundIntelligentScanQuota();
}

void IntelligentScanDelegateBase::RefundIntelligentScanQuota() {
  ScopedListPrefUpdate update(pref_.get(),
                              prefs::kSafeBrowsingCsdIntelligentScanTimestamps);
  base::UmaHistogramBoolean(
      "SBClientPhishing.ServerSideModelPrefEmptyWhenRemovingQuota",
      update->empty());
  if (!update->empty()) {
    update->erase(update->end() - 1);
  }
}

void IntelligentScanDelegateBase::Shutdown() {
  ResetAllInquiries();
  remote_model_executor_ = nullptr;
  pref_change_registrar_.RemoveAll();
}

void IntelligentScanDelegateBase::OnPrefsUpdated() {
  if (!IsEnhancedProtectionEnabled(*pref_)) {
    ResetAllInquiries();
  }
}

void IntelligentScanDelegateBase::ResetAllInquiries() {
  inquiries_.clear();
}

void IntelligentScanDelegateBase::AddIntelligentScanQuota() {
  ScopedListPrefUpdate update(pref_.get(),
                              prefs::kSafeBrowsingCsdIntelligentScanTimestamps);
  update->Append(base::TimeToValue(base::Time::Now()));
  base::UmaHistogramCounts100(
      "SBClientPhishing.ServerSideModelQuotaCountOnLookup", update->size());
}

}  // namespace safe_browsing
