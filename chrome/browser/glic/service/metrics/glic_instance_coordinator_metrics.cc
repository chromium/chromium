// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/metrics/glic_instance_coordinator_metrics.h"

#include <algorithm>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/memory_coordinator/utils.h"
#include "base/strings/strcat.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_metrics.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_invoke_preparation.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"

namespace glic {

namespace {
int BytesToMB(uint64_t bytes) {
  return static_cast<int>(bytes / 1024 / 1024);
}

const base::FeatureParam<base::TimeDelta> kMemoryMetricsPeriod{
    &features::kGlicRecordMemoryFootprintMetrics, "period", base::Minutes(30)};

constexpr base::TimeDelta kPeriodicInstanceCountMetricsPeriod =
    base::Minutes(10);

constexpr int kMaxInstanceCountExclusive = 51;
}  // namespace

GlicInstanceCoordinatorMetrics::GlicInstanceCoordinatorMetrics(
    DataProvider* data_provider)
    : data_provider_(data_provider) {}

GlicInstanceCoordinatorMetrics::~GlicInstanceCoordinatorMetrics() {
  OnShutdown();
  EndConcurrentVisibility();
}

GlicMetricReporter GlicInstanceCoordinatorMetrics::GetMetricReporter() const {
  // Resolved per call: this class is built during GlicKeyedService
  // construction, when GetGlicProviderSpec() still returns the Consumer
  // fallback (b/574535435).
  return GlicMetricReporter(data_provider_->GetProfile());
}

void GlicInstanceCoordinatorMetrics::StartPeriodicMetricsRecording() {
  if (is_shutdown_) {
    return;
  }
  if (base::FeatureList::IsEnabled(
          features::kGlicRecordMemoryFootprintMetrics)) {
    memory_metrics_timer_.Start(
        FROM_HERE, kMemoryMetricsPeriod.Get(), this,
        &GlicInstanceCoordinatorMetrics::RecordPeriodicMemoryMetrics);
  }
  if (base::FeatureList::IsEnabled(
          features::kGlicRecordPeriodicInstanceCountMetrics)) {
    instance_count_metrics_timer_.Start(
        FROM_HERE, kPeriodicInstanceCountMetricsPeriod, this,
        &GlicInstanceCoordinatorMetrics::RecordPeriodicInstanceCount);
  }
}

void GlicInstanceCoordinatorMetrics::OnInstanceVisibilityChanged() {
  int visible_count = GetVisibleInstanceCount();

  if (visible_count >= 2) {
    // We are in a concurrent visibility period.
    if (!concurrent_visibility_start_time_.has_value()) {
      // Start new concurrent visibility period.
      concurrent_visibility_start_time_ = base::TimeTicks::Now();
      concurrent_visibility_peak_count_ = visible_count;
    } else {
      // Update peak if needed.
      concurrent_visibility_peak_count_ =
          std::max(concurrent_visibility_peak_count_, visible_count);
    }
  } else {
    EndConcurrentVisibility();
  }
}

void GlicInstanceCoordinatorMetrics::RecordSwitchConversationTarget(
    const std::optional<std::string>& requested_conversation_id,
    const std::optional<std::string>& target_instance_conversation_id,
    raw_ptr<GlicInstance> active_instance) {
  GlicSwitchConversationTarget target = GlicSwitchConversationTarget::kUnknown;
  if (!requested_conversation_id.has_value()) {
    target = GlicSwitchConversationTarget::kStartNewConversation;
  } else if (requested_conversation_id ==
             GetMostRecentlyActiveConversationId(active_instance)) {
    target = GlicSwitchConversationTarget::kSwitchedToLastActive;
  } else if (target_instance_conversation_id == requested_conversation_id) {
    target = GlicSwitchConversationTarget::kSwitchedToExistingInstance;
  } else {
    target = GlicSwitchConversationTarget::kSwitchedToNewInstance;
  }
  GetMetricReporter().RecordEnumeration("Interaction.SwitchConversationTarget",
                                        target);
}

void GlicInstanceCoordinatorMetrics::RecordActivateTabCandidateTabCount(
    size_t count) {
  GetMetricReporter().RecordCounts100(
      "ActivateTabWithConversation.CandidateTabCount", count);
}

void GlicInstanceCoordinatorMetrics::RecordNativeFreSelectionOutcome(
    NativeFreSelectionOutcome outcome) {
#if BUILDFLAG(IS_ANDROID)
  // A consented profile gets no FRE, so there is no routing decision to record.
  if (outcome == NativeFreSelectionOutcome::kAlreadyConsented) {
    return;
  }
  GetMetricReporter().RecordEnumeration("Fre.Android.SelectionOutcome2",
                                        outcome);
#endif  // BUILDFLAG(IS_ANDROID)
}

void GlicInstanceCoordinatorMetrics::OnReleaseMemory(
    base::MemoryLimit memory_limit) {
  if (memory_limit > base::kModerateMemoryPressureThreshold) {
    return;
  }

  std::string_view suffix =
      (memory_limit <= base::kCriticalMemoryPressureThreshold)
          ? ".CriticalPressure"
          : ".ModeratePressure";
  RecordMemoryFootprint(suffix);
}

void GlicInstanceCoordinatorMetrics::RecordPeriodicMemoryMetrics() {
  RecordMemoryFootprint(".Periodic");
}

void GlicInstanceCoordinatorMetrics::RecordPeriodicInstanceCount() {
  if (is_shutdown_) {
    return;
  }
  size_t count = data_provider_->GetInstances().size();
  if (count > 0) {
    peak_instance_count_ = std::max(peak_instance_count_, count);
    GetMetricReporter().RecordExactLinear("Instances.Count.Periodic", count,
                                          kMaxInstanceCountExclusive);
  }
}

void GlicInstanceCoordinatorMetrics::RecordMemoryFootprint(
    std::string_view suffix) {
  if (!base::FeatureList::IsEnabled(
          features::kGlicRecordMemoryFootprintMetrics)) {
    return;
  }

  auto web_contents_list = data_provider_->GetAllUnhibernatedWebContents();
  if (web_contents_list.empty()) {
    return;
  }
  size_t instance_count = web_contents_list.size();

  uint64_t total_webui_bytes = 0;
  uint64_t total_client_bytes = 0;
  uint64_t absolute_total_bytes = 0;

  base::flat_set<content::RenderProcessHost*> unique_webui_processes;
  base::flat_set<content::RenderProcessHost*> unique_client_processes;

  for (const auto& item : web_contents_list) {
    if (item.webui_contents &&
        item.webui_contents != item.web_client_contents) {
      if (auto* main_frame = item.webui_contents->GetPrimaryMainFrame()) {
        auto* process = main_frame->GetProcess();
        if (process && process->IsInitializedAndNotDead()) {
          unique_webui_processes.insert(process);
        }
      }
    }
    if (item.web_client_contents) {
      if (auto* main_frame = item.web_client_contents->GetPrimaryMainFrame()) {
        main_frame->ForEachRenderFrameHost([&](content::RenderFrameHost* rfh) {
          auto* process = rfh->GetProcess();
          if (process && process->IsInitializedAndNotDead()) {
            unique_client_processes.insert(process);
          }
        });
      }
    }
  }

  for (auto* process : unique_webui_processes) {
    uint64_t bytes = process->GetPrivateMemoryFootprint();
    total_webui_bytes += bytes;
    absolute_total_bytes += bytes;
  }
  for (auto* process : unique_client_processes) {
    uint64_t bytes = process->GetPrivateMemoryFootprint();
    total_client_bytes += bytes;
    if (!unique_webui_processes.contains(process)) {
      absolute_total_bytes += bytes;
    }
  }

  int avg_webui_mb = BytesToMB(total_webui_bytes / instance_count);
  int avg_client_mb = BytesToMB(total_client_bytes / instance_count);
  int avg_total_mb = BytesToMB(absolute_total_bytes / instance_count);
  int total_mb = BytesToMB(absolute_total_bytes);

  GlicMetricReporter metric_reporter = GetMetricReporter();
  metric_reporter.RecordMemoryLargeMB(
      base::StrCat({"Instance.AvgWebUIPrivateMemoryFootprint2", suffix}),
      avg_webui_mb);
  metric_reporter.RecordMemoryLargeMB(
      base::StrCat({"Instance.AvgClientPrivateMemoryFootprint2", suffix}),
      avg_client_mb);
  metric_reporter.RecordMemoryLargeMB(
      base::StrCat({"Instance.AvgTotalPrivateMemoryFootprint2", suffix}),
      avg_total_mb);
  metric_reporter.RecordMemoryLargeMB(
      base::StrCat({"Instance.TotalPrivateMemoryFootprint2", suffix}),
      total_mb);
}

int GlicInstanceCoordinatorMetrics::GetVisibleInstanceCount() const {
  return data_provider_->GetVisibleInstanceCount();
}

void GlicInstanceCoordinatorMetrics::EndConcurrentVisibility() {
  if (concurrent_visibility_start_time_.has_value()) {
    // We were in a concurrent visibility period, but now we are not. End it.
    base::TimeDelta duration =
        base::TimeTicks::Now() - concurrent_visibility_start_time_.value();
    GlicMetricReporter metric_reporter = GetMetricReporter();
    metric_reporter.RecordLongTimes("ConcurrentVisibility.Duration", duration);
    metric_reporter.RecordExactLinear("ConcurrentVisibility.PeakCount",
                                      concurrent_visibility_peak_count_, 10);

    // Reset state.
    concurrent_visibility_start_time_.reset();
    concurrent_visibility_peak_count_ = 0;
  }
}

std::optional<std::string>
GlicInstanceCoordinatorMetrics::GetMostRecentlyActiveConversationId(
    raw_ptr<GlicInstance> excluded_instance) {
  auto conversations = data_provider_->GetRecentlyActiveConversations(2);
  for (const auto& info : conversations) {
    if (info->conversation_id.empty()) {
      continue;
    }
    if (excluded_instance &&
        info->conversation_id ==
            excluded_instance->conversation_id().value_or("")) {
      continue;
    }
    return info->conversation_id;
  }
  return std::nullopt;
}

void GlicInstanceCoordinatorMetrics::RecordCountOnCreation() {
  if (is_shutdown_) {
    return;
  }
  size_t count = data_provider_->GetInstances().size();
  peak_instance_count_ = std::max(peak_instance_count_, count);
  GetMetricReporter().RecordExactLinear("Instances.Count.OnCreation", count,
                                        10);
}

void GlicInstanceCoordinatorMetrics::OnShutdown() {
  if (is_shutdown_) {
    return;
  }
  is_shutdown_ = true;
  memory_metrics_timer_.Stop();
  instance_count_metrics_timer_.Stop();
  if (peak_instance_count_ > 0) {
    GetMetricReporter().RecordExactLinear("Instances.PeakCount.OnShutdown",
                                          peak_instance_count_,
                                          kMaxInstanceCountExclusive);
  }
}

void GlicInstanceCoordinatorMetrics::RecordCountAwakeOnContentsCreated() {
  size_t unhibernated_count = 0;
  for (GlicInstanceImpl* instance : data_provider_->GetInstances()) {
    if (!instance->IsHibernated()) {
      unhibernated_count++;
    }
  }
  // The current instance is about to become unhibernated by this container
  // creation.
  unhibernated_count++;
  GetMetricReporter().RecordExactLinear(
      "Instances.CountAwake.OnContentsCreated", unhibernated_count, 10);
}

void GlicInstanceCoordinatorMetrics::RecordCountActuatingOnTaskCreation() {
  size_t actuating_count = 0;
  for (GlicInstanceImpl* instance : data_provider_->GetInstances()) {
    if (instance->IsActuating()) {
      actuating_count++;
    }
  }
  GetMetricReporter().RecordExactLinear(
      "Instances.CountActuating.OnTaskCreation", actuating_count, 10);
}

}  // namespace glic
