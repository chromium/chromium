// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/client_side_detection/client_side_detection_service_base.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <ranges>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/escape.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/optimization_guide/core/delivery/optimization_guide_model_provider.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/browser/client_side_detection/client_side_phishing_model.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/phishing_classifier/scorer.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/safe_browsing/core/common/utils.h"
#include "google_apis/google_api_keys.h"
#include "net/base/ip_address.h"
#include "net/base/load_flags.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

namespace safe_browsing {

namespace {

// Creates a `Scorer` from the flatbuffer model `region` and the visual TFLite
// `visual_model`, attaching `embedding_model` when valid. Runs on a background
// thread because `Scorer` memory-maps the model files.
std::unique_ptr<Scorer> CreateScorerOnBackgroundThread(
    base::ReadOnlySharedMemoryRegion region,
    base::File visual_model,
    base::File embedding_model,
    int embedding_width,
    int embedding_height) {
  std::unique_ptr<Scorer> scorer =
      Scorer::Create(std::move(region), std::move(visual_model));
  if (scorer && embedding_model.IsValid()) {
    scorer->AttachImageEmbeddingModel(embedding_width, embedding_height,
                                      std::move(embedding_model));
  }
  return scorer;
}

// Destroys `scorer` on a background thread. Destroying a `Scorer` unmaps and
// closes model files, which is blocking I/O that is forbidden on the UI thread.
void DestroyScorerOnBackgroundThread(std::unique_ptr<Scorer> scorer) {
  if (!scorer) {
    return;
  }
  base::ThreadPool::PostTask(FROM_HERE,
                             {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
                              base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
                             base::DoNothingWithBoundArgs(std::move(scorer)));
}

}  // namespace

const int ClientSideDetectionServiceBase::kReportsIntervalDays = 1;
const int ClientSideDetectionServiceBase::kMaxReportsPerInterval = 3;
const int ClientSideDetectionServiceBase::kNegativeCacheIntervalDays = 1;
const int ClientSideDetectionServiceBase::kPositiveCacheIntervalMinutes = 30;
const char ClientSideDetectionServiceBase::kClientReportPhishingUrl[] =
    "https://sb-ssl.google.com/safebrowsing/clientreport/phishing";

ClientSideDetectionServiceBase::CacheState::CacheState(
    bool phish,
    base::Time time,
    ClientSideDetectionType type)
    : is_phishing(phish), timestamp(time), request_type(type) {}

ClientSideDetectionServiceBase::ClientSideDetectionServiceBase(
    std::unique_ptr<Delegate> delegate,
    optimization_guide::OptimizationGuideModelProvider* opt_guide)
    : ClientSideDetectionServiceBase(delegate ? delegate->GetPrefs() : nullptr,
                                     opt_guide) {
  delegate_ = std::move(delegate);
  if (delegate_) {
    url_loader_factory_ = delegate_->GetSafeBrowsingURLLoaderFactory();
  }
}

ClientSideDetectionServiceBase::ClientSideDetectionServiceBase(
    PrefService* prefs,
    optimization_guide::OptimizationGuideModelProvider* opt_guide)
    : prefs_(prefs) {
  if (!base::FeatureList::IsEnabled(kClientSideDetectionKillswitch) &&
      opt_guide) {
    client_side_phishing_model_ = std::make_unique<ClientSidePhishingModel>(
        opt_guide, base::SequencedTaskRunner::GetCurrentDefault());
  }
  if (prefs_) {
    pref_change_registrar_.Init(prefs_);
    pref_change_registrar_.Add(
        prefs::kSafeBrowsingEnabled,
        base::BindRepeating(&ClientSideDetectionServiceBase::OnPrefsUpdated,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kSafeBrowsingEnhanced,
        base::BindRepeating(&ClientSideDetectionServiceBase::OnPrefsUpdated,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kSafeBrowsingScoutReportingEnabled,
        base::BindRepeating(&ClientSideDetectionServiceBase::OnPrefsUpdated,
                            base::Unretained(this)));
    // Load the report times from preferences.
    LoadPhishingReportTimesFromPrefs();
  }
}

// static
std::unique_ptr<ClientSideDetectionServiceBase>
ClientSideDetectionServiceBase::CreateForTesting(  // IN-TEST
    PrefService* prefs,
    optimization_guide::OptimizationGuideModelProvider* opt_guide) {
  auto service =
      base::WrapUnique(new ClientSideDetectionServiceBase(prefs, opt_guide));
  // The base class is being constructed on its own, so we need to call
  // `OnPrefsUpdated()` to ensure its internal state is properly initialized
  // rather than relying on a derived class's constructor to handle it.
  service->OnPrefsUpdated();
  return service;
}

ClientSideDetectionServiceBase::~ClientSideDetectionServiceBase() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The derived object is already gone; make sure hosts notified below cannot
  // reach back into the service.
  weak_factory_.InvalidateWeakPtrs();
  // Normally already cleared by `Shutdown()`. Clear (and notify) here as well
  // so that no one is left holding a dangling `Scorer*` when the service is
  // destroyed without `Shutdown()` (e.g. in tests).
  ClearScorer();
}

void ClientSideDetectionServiceBase::Shutdown() {
  url_loader_factory_.reset();
  delegate_.reset();
  SetEnabled(false);
  // Notify scorer users before the model (and its files) go away.
  ClearScorer();
  client_side_phishing_model_.reset();
}

base::span<const TfLiteModelMetadata::Threshold>
ClientSideDetectionServiceBase::GetVisualTfLiteModelThresholds() const {
  if (client_side_phishing_model_) {
    return client_side_phishing_model_->GetVisualTfLiteModelThresholds();
  }
  return {};
}

base::span<const TargetEmbedding>
ClientSideDetectionServiceBase::GetTargetImageEmbeddings() const {
  if (client_side_phishing_model_) {
    return client_side_phishing_model_->GetTargetImageEmbeddings();
  }
  return {};
}

bool ClientSideDetectionServiceBase::IsEnabled() const {
  return enabled_;
}

void ClientSideDetectionServiceBase::SetEnabled(bool enabled) {
  if (enabled_ == enabled) {
    return;
  }
  enabled_ = enabled;
  if (!enabled_) {
    ClearCache();
  }
}

void ClientSideDetectionServiceBase::OnPrefsUpdated() {
  // `prefs_` should only ever be null in tests.
  if (!prefs_) {
    return;
  }

  bool enabled = IsSafeBrowsingEnabled(*prefs_);
  bool extended_reporting = IsEnhancedProtectionEnabled(*prefs_) ||
                            IsExtendedReportingEnabled(*prefs_);
  if (enabled == IsEnabled() && extended_reporting_ == extended_reporting) {
    return;
  }

  SetEnabled(enabled);
  extended_reporting_ = extended_reporting;

  if (IsEnabled() && client_side_phishing_model_) {
    if (IsEnhancedProtectionEnabled(*prefs_)) {
      client_side_phishing_model_->SubscribeToImageEmbedderOptimizationGuide();
      if (base::FeatureList::IsEnabled(
              kClientSideDetectionOnlyESBClassification)) {
        client_side_phishing_model_
            ->SubscribeToImageClassifierOptimizationGuide();
      }
    } else {
      UnsubscribeToModelSubscription();
    }
  } else {
    // Invoke pending callbacks with a verdict of false.
    for (auto& client_phishing_report : client_phishing_reports_) {
      ClientPhishingReportInfo* info = client_phishing_report.second.get();
      if (!info->callback.is_null()) {
        std::move(info->callback)
            .Run(info->phishing_url, false, std::nullopt, std::nullopt);
      }
    }
    client_phishing_reports_.clear();
    ClearCache();
    UnsubscribeToModelSubscription();
  }

  OnModelAndServiceStateChanged();
}

void ClientSideDetectionServiceBase::OnModelAndServiceStateChanged() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsEnabled()) {
    if (!update_model_subscription_) {
      update_model_subscription_ =
          RegisterCallbackForModelUpdates(base::BindRepeating(
              &ClientSideDetectionServiceBase::OnModelUpdatedInternal,
              weak_factory_.GetWeakPtr()));
    }
  } else {
    update_model_subscription_ = base::CallbackListSubscription();
  }
  OnModelUpdatedInternal();
}

void ClientSideDetectionServiceBase::OnModelUpdatedInternal() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  MaybeUpdateBrowserScorer();
  OnModelUpdated();
}

bool ClientSideDetectionServiceBase::ShouldCreateBrowserScorer() const {
  return false;
}

void ClientSideDetectionServiceBase::MaybeUpdateBrowserScorer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Increment this now so that replies from in-flight creation tasks are
  // discarded as stale, even if we exit early below.
  current_model_generation_++;

  // Platforms that classify in the browser process hold the `Scorer` here, so
  // it must be cleared to free resources and stop detection as soon as the
  // service is disabled or the model becomes unavailable.
  if (!ShouldCreateBrowserScorer() || !IsEnabled() || !IsModelAvailable()) {
    ClearScorer();
    return;
  }

  // Only use the (virtual, null-safe) accessors here: test doubles commonly
  // run without a `ClientSidePhishingModel`.
  base::ReadOnlySharedMemoryRegion region = GetModelSharedMemoryRegion();
  const base::File& visual_model = GetVisualTfLiteModel();
  if (!region.IsValid() || !visual_model.IsValid()) {
    DVLOG(1) << "Browser-side scorer update failed. Shared memory region is "
             << (region.IsValid() ? "valid" : "invalid")
             << ", visual TFLite file is "
             << (visual_model.IsValid() ? "valid" : "invalid");
    ClearScorer();
    return;
  }

  base::File embedding_model_duplicate;
  if (prefs_ && IsEnhancedProtectionEnabled(*prefs_)) {
    const bool image_embedding_model_version_match =
        IsModelMetadataImageEmbeddingVersionMatching() &&
        HasImageEmbeddingModel();
    if (image_embedding_model_version_match) {
      if (const base::File& embedding_file = GetImageEmbeddingModel();
          embedding_file.IsValid()) {
        embedding_model_duplicate = embedding_file.Duplicate();
      }
    }
    base::UmaHistogramBoolean(
        "SBClientPhishing.ImageEmbeddingModelVersionMatch",
        image_embedding_model_version_match);
  }

  // Do not bind `OnScorerCreated` directly to a `WeakPtr`: if this service is
  // destroyed while `CreateScorerOnBackgroundThread` is in flight,
  // `PostTaskAndReplyWithResult` would drop the cancelled reply and destroy the
  // returned `Scorer` on the UI thread, triggering a blocking I/O assertion.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(
          &CreateScorerOnBackgroundThread, std::move(region),
          visual_model.Duplicate(), std::move(embedding_model_duplicate),
          GetImageEmbeddingInputWidth(), GetImageEmbeddingInputHeight()),
      base::BindOnce(
          [](base::WeakPtr<ClientSideDetectionServiceBase> weak_service,
             int generation_id, std::unique_ptr<Scorer> scorer) {
            if (!weak_service) {
              DestroyScorerOnBackgroundThread(std::move(scorer));
              return;
            }
            weak_service->OnScorerCreated(generation_id, std::move(scorer));
          },
          weak_factory_.GetWeakPtr(), current_model_generation_));
}

void ClientSideDetectionServiceBase::OnScorerCreated(
    int generation_id,
    std::unique_ptr<Scorer> scorer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation_id != current_model_generation_) {
    // Stale task, discard.
    DestroyScorerOnBackgroundThread(std::move(scorer));
    return;
  }
  SetScorer(std::move(scorer));
}

void ClientSideDetectionServiceBase::SetScorer(std::unique_ptr<Scorer> scorer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::unique_ptr<Scorer> previous_scorer = std::move(scorer_);
  scorer_ = std::move(scorer);
  // Notify before destroying the previous `Scorer` so that users can drop
  // their raw pointers to it first. Skip no-op (null -> null) updates so that
  // hosts on platforms without a browser-side scorer are not needlessly
  // interrupted on pref or model churn.
  if (previous_scorer || scorer_) {
    scorer_update_callbacks_.Notify();
  }
  DestroyScorerOnBackgroundThread(std::move(previous_scorer));
}

void ClientSideDetectionServiceBase::ClearScorer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (scorer_) {
    SetScorer(nullptr);
  }
}

Scorer* ClientSideDetectionServiceBase::GetScorer() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return scorer_.get();
}

base::CallbackListSubscription
ClientSideDetectionServiceBase::RegisterCallbackForScorerUpdates(
    base::RepeatingClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return scorer_update_callbacks_.Add(std::move(callback));
}

void ClientSideDetectionServiceBase::SetScorerForTesting(  // IN-TEST
    std::unique_ptr<Scorer> scorer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  SetScorer(std::move(scorer));
}

void ClientSideDetectionServiceBase::UnsubscribeToModelSubscription() {
  // We will check for the model object below because we also call this function
  // when the model object is not available.
  if (client_side_phishing_model_) {
    client_side_phishing_model_->UnsubscribeToImageEmbedderOptimizationGuide();
    if (base::FeatureList::IsEnabled(
            kClientSideDetectionOnlyESBClassification)) {
      client_side_phishing_model_
          ->UnsubscribeToImageClassifierOptimizationGuide();
    }
  }
}

bool ClientSideDetectionServiceBase::IsPrivateIPAddress(
    const net::IPAddress& address) const {
  return !address.IsPubliclyRoutable();
}

void ClientSideDetectionServiceBase::UpdateCache() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Since we limit the number of requests but allow pass-through for cache
  // refreshes, we don't want to remove elements from the cache if they
  // could be used for this purpose even if we will not use the entry to
  // satisfy the request from the cache.
  base::TimeDelta positive_cache_interval =
      std::max(base::Minutes(kPositiveCacheIntervalMinutes),
               base::Days(kReportsIntervalDays));
  base::TimeDelta negative_cache_interval = std::max(
      base::Days(kNegativeCacheIntervalDays), base::Days(kReportsIntervalDays));

  // Remove elements from the cache that will no longer be used.
  for (auto it = cache_.begin(); it != cache_.end();) {
    const CacheState& cache_state = *it->second;
    if (cache_state.is_phishing
            ? cache_state.timestamp >
                  base::Time::Now() - positive_cache_interval
            : cache_state.timestamp >
                  base::Time::Now() - negative_cache_interval) {
      ++it;
    } else {
      cache_.erase(it++);
    }
  }
}

bool ClientSideDetectionServiceBase::GetValidCachedResult(
    const GURL& url,
    bool* is_phishing,
    std::optional<ClientSideDetectionType>* request_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  UpdateCache();

  auto it = cache_.find(url);
  if (it == cache_.end()) {
    return false;
  }

  // We still need to check if the result is valid.
  const CacheState& cache_state = *it->second;
  if (cache_state.is_phishing
          ? cache_state.timestamp >
                base::Time::Now() - base::Minutes(kPositiveCacheIntervalMinutes)
          : cache_state.timestamp >
                base::Time::Now() - base::Days(kNegativeCacheIntervalDays)) {
    *is_phishing = cache_state.is_phishing;
    if (request_type) {
      *request_type = cache_state.request_type ==
                              ClientSideDetectionType::
                                  CLIENT_SIDE_DETECTION_TYPE_UNSPECIFIED
                          ? std::nullopt
                          : std::make_optional(cache_state.request_type);
    }
    return true;
  }
  return false;
}

bool ClientSideDetectionServiceBase::AtPhishingReportLimit() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Clear the expired timestamps
  const auto cutoff = base::Time::Now() - base::Days(kReportsIntervalDays);
  // Erase items older than cutoff because we will never care about them again.
  while (!phishing_report_times_.empty() &&
         phishing_report_times_.front() < cutoff) {
    phishing_report_times_.pop_front();
  }

  // prefs_ can be null in unit tests.
  // Check feature flag after ESB check so that the Finch experiment
  // groups only include eligible clients.
  if (prefs_ && IsEnhancedProtectionEnabled(*prefs_) &&
      base::FeatureList::IsEnabled(kSafeBrowsingDailyPhishingReportsLimit)) {
    return GetPhishingNumReports() >=
           kSafeBrowsingDailyPhishingReportsLimitESB.Get();
  }

  return GetPhishingNumReports() >= kMaxReportsPerInterval;
}

int ClientSideDetectionServiceBase::GetPhishingNumReports() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return phishing_report_times_.size();
}

bool ClientSideDetectionServiceBase::AddPhishingReport(base::Time timestamp) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // We should not be adding a report when we are at the limit when this
  // function calls, but in case it does, we want to track how far back the
  // last report was prior to the current report and exit the function early.
  // Each classification request is made on the tab level, which may not have
  // had |phishing_report_times_| updated because the service class, that's on
  // the profile level, was processing a different request. Therefore, we check
  // one last time before we log the request.
  if (AtPhishingReportLimit()) {
    base::UmaHistogramMediumTimes("SBClientPhishing.TimeSinceLastReportAtLimit",
                                  timestamp - phishing_report_times_.back());
    return false;
  }

  if (!prefs_) {
    base::UmaHistogramBoolean("SBClientPhishing.AddPhishingReportSuccessful",
                              false);
    return false;
  }

  phishing_report_times_.push_back(timestamp);

  base::ListValue time_list;
  for (const base::Time& report_time : phishing_report_times_) {
    time_list.Append(base::Value(report_time.InSecondsFSinceUnixEpoch()));
  }
  prefs_->SetList(prefs::kSafeBrowsingCsdPingTimestamps, std::move(time_list));
  base::UmaHistogramBoolean("SBClientPhishing.AddPhishingReportSuccessful",
                            true);

  return true;
}

void ClientSideDetectionServiceBase::AddCacheEntry(
    const GURL& url,
    bool is_phishing,
    base::Time timestamp,
    ClientSideDetectionType request_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cache_[url] =
      std::make_unique<CacheState>(is_phishing, timestamp, request_type);
}

void ClientSideDetectionServiceBase::ClearCache() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cache_.clear();
}

void ClientSideDetectionServiceBase::LoadPhishingReportTimesFromPrefs() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // prefs_ can be null in unit tests.
  if (!prefs_) {
    return;
  }

  phishing_report_times_.clear();
  const auto cutoff = base::Time::Now() - base::Days(kReportsIntervalDays);
  for (const base::Value& timestamp :
       prefs_->GetList(prefs::kSafeBrowsingCsdPingTimestamps)) {
    auto time = base::Time::FromSecondsSinceUnixEpoch(timestamp.GetDouble());
    if (time >= cutoff) {
      phishing_report_times_.push_back(time);
    }
  }
}

void ClientSideDetectionServiceBase::ClassifyPhishingThroughThresholds(
    ClientPhishingRequest* verdict) {
  // This is added so that client_side_detection_host_unittest.cc can pass.
  // Outside of the test, this should never occur because the model should have
  // been available in order to receive the verdict in the first place.
  if (!IsModelAvailable()) {
    return;
  }

  base::span<const TfLiteModelMetadata::Threshold> thresholds =
      GetVisualTfLiteModelThresholds();

  if (static_cast<int>(verdict->tflite_model_scores().size()) !=
      static_cast<int>(thresholds.size())) {
    // Model is misconfigured, so bail out.
    base::UmaHistogramEnumeration(
        "SBClientPhishing.ClassifyThresholdsResult",
        SBClientDetectionClassifyThresholdsResult::kModelSizeMismatch);
    VLOG(0) << "Model is misconfigured. Size is mismatched. Verdict scores "
               "size is "
            << static_cast<int>(verdict->tflite_model_scores().size())
            << " and model thresholds size is "
            << static_cast<int>(thresholds.size());
    verdict->set_is_phishing(false);
    verdict->set_is_tflite_match(false);
    return;
  }

  for (int i = 0; i < verdict->tflite_model_scores().size(); i++) {
    const TfLiteModelMetadata::Threshold& threshold = thresholds[i];

    ClientPhishingRequest::CategoryScore* category =
        verdict->mutable_tflite_model_scores(i);

    category->set_label(threshold.label());

    if (prefs_ && IsEnhancedProtectionEnabled(*prefs_)) {
      if (category->value() >= threshold.esb_threshold()) {
        verdict->set_is_phishing(true);
        verdict->set_is_tflite_match(true);
      }
    } else {
      if (category->value() >= threshold.threshold()) {
        verdict->set_is_phishing(true);
        verdict->set_is_tflite_match(true);
      }
    }
  }

  verdict->set_tflite_model_version(GetTriggerModelVersion());

  if (!verdict->is_phishing() && verdict->has_image_feature_embedding()) {
    ClassifyThroughEmbeddings(verdict);
  }

  base::UmaHistogramEnumeration(
      "SBClientPhishing.ClassifyThresholdsResult",
      SBClientDetectionClassifyThresholdsResult::kSuccess);
}

void ClientSideDetectionServiceBase::ClassifyThroughEmbeddings(
    ClientPhishingRequest* verdict) {
  // This is added so that client_side_detection_host_unittest.cc can pass.
  // Outside of the test, this should never occur because the model should have
  // been available in order to receive the verdict in the first place.
  if (!IsModelAvailable()) {
    return;
  }

  base::span<const TargetEmbedding> target_image_embeddings =
      GetTargetImageEmbeddings();
  if (target_image_embeddings.empty() ||
      !verdict->has_image_feature_embedding()) {
    return;
  }

  verdict->mutable_image_feature_embedding()->set_embedding_model_version(
      GetImageEmbeddingModelVersion());

  // Compare ImageFeatureEmbedding to target image embeddings.
  for (const TargetEmbedding& target_image_embedding :
       target_image_embeddings) {
    std::optional<double> similarity_score = ComputeCosineSimilarity(
        std::ranges::subrange(
            verdict->image_feature_embedding().embedding_value()),
        target_image_embedding.embedding);
    if (similarity_score.has_value() &&
        *similarity_score >= target_image_embedding.threshold) {
      verdict->set_is_phishing(true);
      ClientPhishingRequest::EmbeddingMatchMetadata embedding_match_metadata;
      embedding_match_metadata.set_id(
          ClientSidePhishingModel::GetHashFromEmbedding(
              target_image_embedding.embedding));
      embedding_match_metadata.set_score(*similarity_score);
      *verdict->mutable_target_image_embedding_score() =
          embedding_match_metadata;
      break;
    }
  }
}

// static
std::optional<double> ClientSideDetectionServiceBase::ComputeCosineSimilarity(
    base::span<const float> u,
    base::span<const float> v) {
  if (u.size() != v.size() || u.empty()) {
    return std::nullopt;
  }
  double dot_product = 0.0;
  double norm_u = 0.0;
  double norm_v = 0.0;
  for (size_t i = 0; i < u.size(); ++i) {
    dot_product += u[i] * v[i];
    norm_u += u[i] * u[i];
    norm_v += v[i] * v[i];
  }
  if (norm_u <= 0.0 || norm_v <= 0.0) {
    return std::nullopt;
  }
  return dot_product / std::sqrt(norm_u * norm_v);
}

// static
GURL ClientSideDetectionServiceBase::GetClientReportUrl(
    const std::string& report_url) {
  GURL url(report_url);
  std::string api_key = google_apis::GetAPIKey();
  if (!api_key.empty()) {
    url = url.Resolve("?key=" + base::EscapeQueryParamValue(api_key, true));
  }

  return url;
}

void ClientSideDetectionServiceBase::SendClientReportPhishingRequest(
    std::unique_ptr<ClientPhishingRequest> verdict,
    ClientReportPhishingRequestCallback callback,
    const std::string& access_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsEnabled()) {
    if (!callback.is_null()) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), GURL(verdict->url()),
                                    false, std::nullopt, std::nullopt));
    }
    return;
  }

  // If the report was not requested by the user, record that we made a request.
  // Logged before the request is made to ensure it gets recorded. If this
  // returns false due to being at ping cap or prefs are null, abandon the
  // request.
  if (verdict->client_side_detection_type() !=
          ClientSideDetectionType::USER_REPORT &&
      !AddPhishingReport(base::Time::Now())) {
    if (!callback.is_null()) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), GURL(verdict->url()),
                                    false, std::nullopt, std::nullopt));
    }
    return;
  }

  std::string request_data;
  verdict->SerializeToString(&request_data);

  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation(
          "safe_browsing_client_side_phishing_detector", R"(
          semantics {
            sender: "Safe Browsing Client-Side Phishing Detector"
            description:
              "If the client-side phishing detector determines that the "
              "current page contents are similar to phishing pages, it will "
              "send a request to Safe Browsing to ask for a final verdict. If "
              "Safe Browsing agrees the page is dangerous, Chrome will show a "
              "full-page interstitial warning."
            trigger:
              "Whenever the client-side detector machine learning model "
              "computes a phishy-ness score above a threshold, after page-load."
            internal {
              contacts {
                email: "chrome-counter-abuse-alerts@google.com"
              }
            }
            user_data {
              type: ACCESS_TOKEN
              type: SENSITIVE_URL
              type: WEB_CONTENT
            }
            data:
              "Top-level page URL without CGI parameters, boolean and double "
              "features extracted from DOM, such as the number of resources "
              "loaded in the page, if certain likely phishing and social "
              "engineering terms found on the page, etc."
            destination: GOOGLE_OWNED_SERVICE
            legacy_api_url: "https://sb-ssl.google.com/safebrowsing/clientreport/phishing"
            last_reviewed: "2026-06-17"
          }
          policy {
            cookies_allowed: YES
            cookies_store: "Safe browsing cookie store"
            setting:
              "Users can enable or disable this feature by toggling 'Protect "
              "you and your device from dangerous sites' in Chrome settings "
              "under Privacy. This feature is enabled by default."
            chrome_policy {
              SafeBrowsingProtectionLevel {
                policy_options {mode: MANDATORY}
                SafeBrowsingProtectionLevel: 0
              }
            }
            chrome_policy {
              SafeBrowsingEnabled {
                policy_options {mode: MANDATORY}
                SafeBrowsingEnabled: false
              }
            }
            deprecated_policies: "SafeBrowsingEnabled"
          })");

  auto resource_request = std::make_unique<network::ResourceRequest>();
  if (!access_token.empty()) {
    SetAccessToken(resource_request.get(), access_token);
  }

  resource_request->url = GetClientReportUrl(kClientReportPhishingUrl);
  resource_request->method = "POST";
  resource_request->load_flags = net::LOAD_DISABLE_CACHE;

  auto loader = network::SimpleURLLoader::Create(std::move(resource_request),
                                                 traffic_annotation);
  loader->AttachStringForUpload(request_data, "application/octet-stream");
  loader->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      url_loader_factory_.get(),
      base::BindOnce(&ClientSideDetectionServiceBase::OnURLLoaderComplete,
                     base::Unretained(this), loader.get(), base::Time::Now()));

  // Remember which callback and URL correspond to the current fetcher object.
  auto info = std::make_unique<ClientPhishingReportInfo>();
  auto* loader_ptr = loader.get();
  info->loader = std::move(loader);
  info->callback = std::move(callback);
  info->phishing_url = GURL(verdict->url());
  info->request_type = verdict->client_side_detection_type();
  client_phishing_reports_[loader_ptr] = std::move(info);

  DidSendClientReportPhishingRequest(std::move(verdict), access_token);
}

CSDModelType ClientSideDetectionServiceBase::GetModelType() const {
  return client_side_phishing_model_
             ? client_side_phishing_model_->GetModelType()
             : CSDModelType::kNone;
}

void ClientSideDetectionServiceBase::OnURLLoaderComplete(
    network::SimpleURLLoader* url_loader,
    base::Time start_time,
    std::optional<std::string> response_body) {
  base::UmaHistogramTimes("SBClientPhishing.NetworkRequestDuration",
                          base::Time::Now() - start_time);

  std::optional<net::HttpStatusCode> response_code = std::nullopt;
  if (url_loader->ResponseInfo() && url_loader->ResponseInfo()->headers) {
    response_code = static_cast<net::HttpStatusCode>(
        url_loader->ResponseInfo()->headers->response_code());
  }
  RecordHttpResponseOrErrorCode(
      "SBClientPhishing.NetworkResult2", url_loader->NetError(),
      response_code.has_value() ? response_code.value() : 0);

  DCHECK(client_phishing_reports_.contains(url_loader));
  HandlePhishingVerdict(url_loader, url_loader->GetFinalURL(),
                        url_loader->NetError(), response_code,
                        std::move(response_body).value_or(""));
}

void ClientSideDetectionServiceBase::HandlePhishingVerdict(
    network::SimpleURLLoader* source,
    const GURL& url,
    int net_error,
    std::optional<net::HttpStatusCode> response_code,
    const std::string& data) {
  ClientPhishingResponse response;
  std::unique_ptr<ClientPhishingReportInfo> info =
      std::move(client_phishing_reports_[source]);
  client_phishing_reports_.erase(source);

  bool is_phishing = false;
  std::optional<IntelligentScanVerdict> intelligent_scan_verdict = std::nullopt;
  if (net_error == net::OK && response_code.has_value() &&
      net::HTTP_OK == response_code.value() && response.ParseFromString(data)) {
    // Cache response, possibly flushing an old one.
    AddCacheEntry(info->phishing_url, response.phishy(), base::Time::Now(),
                  info->request_type);
    is_phishing = response.phishy();
    if (response.has_intelligent_scan_verdict()) {
      intelligent_scan_verdict = response.intelligent_scan_verdict();
    }
  }

  DidReceiveClientPhishingResponse(response);

  if (!info->callback.is_null()) {
    if (response_code.has_value() && response_code.value() == 0) {
      response_code = std::nullopt;
    }

    std::move(info->callback)
        .Run(info->phishing_url, is_phishing, response_code,
             intelligent_scan_verdict);
  }
}

bool ClientSideDetectionServiceBase::IsModelAvailable() const {
  if (base::FeatureList::IsEnabled(kClientSideDetectionKillswitch)) {
    return false;
  }
  return client_side_phishing_model_ &&
         client_side_phishing_model_->IsEnabled();
}

bool ClientSideDetectionServiceBase::HasImageEmbeddingModel() const {
  return client_side_phishing_model_ &&
         client_side_phishing_model_->HasImageEmbeddingModel();
}

bool ClientSideDetectionServiceBase::
    IsModelMetadataImageEmbeddingVersionMatching() const {
  return client_side_phishing_model_ &&
         client_side_phishing_model_
             ->IsModelMetadataImageEmbeddingVersionMatching();
}

int ClientSideDetectionServiceBase::GetTriggerModelVersion() const {
  return client_side_phishing_model_
             ? client_side_phishing_model_->GetTriggerModelVersion()
             : 0;
}

int ClientSideDetectionServiceBase::GetImageEmbeddingModelVersion() const {
  return client_side_phishing_model_
             ? client_side_phishing_model_->GetImageEmbeddingModelVersion()
             : 0;
}

bool ClientSideDetectionServiceBase::IsSubscribedToImageEmbeddingModelUpdates()
    const {
  return client_side_phishing_model_ &&
         client_side_phishing_model_
             ->IsSubscribedToImageEmbeddingModelUpdates();
}

bool ClientSideDetectionServiceBase::IsSubscribedToImageClassifierModelUpdates()
    const {
  return client_side_phishing_model_ &&
         client_side_phishing_model_
             ->IsSubscribedToImageClassifierModelUpdates();
}

void ClientSideDetectionServiceBase::SetModelAndVisualTfLiteForTesting(
    const base::FilePath& model,
    const base::FilePath& visual_tf_lite) {
  if (client_side_phishing_model_) {
    client_side_phishing_model_->SetModelAndVisualTfLiteForTesting(  // IN-TEST
        model, visual_tf_lite);
  }
}

void ClientSideDetectionServiceBase::SetTargetImageEmbeddingsForTesting(
    std::vector<TargetEmbedding> target_embeddings) {
  if (client_side_phishing_model_) {
    client_side_phishing_model_->SetTargetImageEmbeddingsForTesting(  // IN-TEST
        std::move(target_embeddings));
  }
}

const base::File& ClientSideDetectionServiceBase::GetVisualTfLiteModel() const {
  if (client_side_phishing_model_) {
    return client_side_phishing_model_->GetVisualTfLiteModel();
  }
  static const base::NoDestructor<base::File> empty_file;
  return *empty_file;
}

const base::File& ClientSideDetectionServiceBase::GetImageEmbeddingModel()
    const {
  if (client_side_phishing_model_) {
    return client_side_phishing_model_->GetImageEmbeddingModel();
  }
  static const base::NoDestructor<base::File> empty_file;
  return *empty_file;
}

int ClientSideDetectionServiceBase::GetClassificationInputWidth() const {
  return client_side_phishing_model_
             ? client_side_phishing_model_->GetClassificationInputWidth()
             : 0;
}

int ClientSideDetectionServiceBase::GetClassificationInputHeight() const {
  return client_side_phishing_model_
             ? client_side_phishing_model_->GetClassificationInputHeight()
             : 0;
}

int ClientSideDetectionServiceBase::GetImageEmbeddingInputWidth() const {
  return client_side_phishing_model_
             ? client_side_phishing_model_->GetImageEmbeddingInputWidth()
             : 0;
}

int ClientSideDetectionServiceBase::GetImageEmbeddingInputHeight() const {
  return client_side_phishing_model_
             ? client_side_phishing_model_->GetImageEmbeddingInputHeight()
             : 0;
}

base::ReadOnlySharedMemoryRegion
ClientSideDetectionServiceBase::GetModelSharedMemoryRegion() const {
  return client_side_phishing_model_
             ? client_side_phishing_model_->GetModelSharedMemoryRegion()
             : base::ReadOnlySharedMemoryRegion();
}

base::CallbackListSubscription
ClientSideDetectionServiceBase::RegisterCallbackForModelUpdates(
    base::RepeatingClosure callback) {
  return client_side_phishing_model_
             ? client_side_phishing_model_->RegisterCallback(callback)
             : base::CallbackListSubscription();
}

}  // namespace safe_browsing
