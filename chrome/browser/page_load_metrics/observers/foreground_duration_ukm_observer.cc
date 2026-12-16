// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_load_metrics/observers/foreground_duration_ukm_observer.h"

#include <algorithm>

#include "base/time/time.h"
#include "components/page_load_metrics/browser/page_load_metrics_observer_delegate.h"
#include "components/page_load_metrics/browser/page_load_metrics_util.h"
#include "components/page_load_metrics/common/page_end_reason.h"
#include "components/page_load_metrics/common/page_load_timing.h"
#include "content/public/browser/navigation_handle.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

ForegroundDurationUKMObserver::ForegroundDurationUKMObserver() = default;

ForegroundDurationUKMObserver::~ForegroundDurationUKMObserver() = default;

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
ForegroundDurationUKMObserver::OnStart(
    content::NavigationHandle* navigation_handle,
    const GURL& currently_committed_url,
    bool started_in_foreground) {
  StartSession(started_in_foreground, navigation_handle->NavigationStart());
  return CONTINUE_OBSERVING;
}

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
ForegroundDurationUKMObserver::OnPrerenderStart(
    content::NavigationHandle* navigation_handle,
    const GURL& currently_committed_url) {
  return CONTINUE_OBSERVING;
}

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
ForegroundDurationUKMObserver::FlushMetricsOnAppEnterBackground(
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  RecordUkmIfInForeground(base::TimeTicks::Now());
  return CONTINUE_OBSERVING;
}

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
ForegroundDurationUKMObserver::OnHidden(
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  RecordUkmIfInForeground(base::TimeTicks::Now());
  return CONTINUE_OBSERVING;
}

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
ForegroundDurationUKMObserver::OnShown() {
  if (!currently_in_foreground_) {
    last_time_shown_ = base::TimeTicks::Now();
    currently_in_foreground_ = true;
  }
  return CONTINUE_OBSERVING;
}

void ForegroundDurationUKMObserver::OnComplete(
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  RecordUkmOnPageEnd();
}

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
ForegroundDurationUKMObserver::OnEnterBackForwardCache(
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  // The page ends for now. Keep observing, because the page spends more time
  // in the foreground if it is restored.
  RecordUkmOnPageEnd();
  return CONTINUE_OBSERVING;
}

void ForegroundDurationUKMObserver::OnRestoreFromBackForwardCache(
    const page_load_metrics::mojom::PageLoadTiming& timing,
    content::NavigationHandle* navigation_handle) {
  back_forward_cache_restore_source_id_ = ukm::ConvertToSourceId(
      navigation_handle->GetNavigationId(), ukm::SourceIdType::NAVIGATION_ID);

  // As in `OnStart()`, a page that is restored in the foreground counts from
  // the start of the navigation, which is when the page that it replaces stops
  // counting. The tab's visibility is only known as of the commit, because the
  // page is not told about visibility changes while it is in the cache.
  const auto& restore = GetDelegate().GetBackForwardCacheRestore(
      GetDelegate().GetNumBackForwardCacheRestores() - 1);
  StartSession(restore.was_in_foreground, restore.navigation_start_time);
}

void ForegroundDurationUKMObserver::StartSession(
    bool started_in_foreground,
    base::TimeTicks navigation_start_time) {
  currently_in_foreground_ = started_in_foreground;
  if (currently_in_foreground_) {
    last_time_shown_ = navigation_start_time;
  }
}

void ForegroundDurationUKMObserver::RecordUkmOnPageEnd() {
  // When a navigation replaces this page, the page end time is the start of
  // that navigation. Ending the session there counts the time between
  // navigation start and commit for the new page only (see `OnStart()`).
  if (GetDelegate().GetPageEndReason() == page_load_metrics::END_NONE) {
    // The page end time is expected to be set by now. Fall back to the current
    // time if it is not.
    RecordUkmIfInForeground(base::TimeTicks::Now());
    return;
  }

  // The page end time can precede `last_time_shown_`: the tab can be shown
  // after the navigation that replaces this page has started. The new page
  // counts the time from that show, so this page has no session to record.
  const base::TimeTicks page_end_time = GetDelegate().GetPageEndTime();
  if (currently_in_foreground_ && page_end_time < last_time_shown_) {
    currently_in_foreground_ = false;
    return;
  }
  RecordUkmIfInForeground(page_end_time);
}

void ForegroundDurationUKMObserver::RecordUkmIfInForeground(
    base::TimeTicks end_time) {
  if (!currently_in_foreground_)
    return;

  if (GetDelegate().GetPrerenderingState() ==
      page_load_metrics::PrerenderingState::kInPrerendering) {
    return;
  }

  // `last_time_shown_` can be a `NavigationStart()` supplied by a renderer,
  // whose clock is not guaranteed to match the browser's, so it can be later
  // than `end_time`. Record a zero-length session in that case.
  const base::TimeDelta foreground_duration =
      std::max(end_time - last_time_shown_, base::TimeDelta());
  ukm::builders::PageForegroundSession ukm_builder(
      back_forward_cache_restore_source_id_.value_or(
          GetDelegate().GetPageUkmSourceId()));
  ukm::UkmRecorder* ukm_recorder = ukm::UkmRecorder::Get();
  ukm_builder.SetForegroundDuration(foreground_duration.InMilliseconds());
  ukm_builder.Record(ukm_recorder);
  currently_in_foreground_ = false;
}

void ForegroundDurationUKMObserver::DidActivatePrerenderedPage(
    content::NavigationHandle* navigation_handle) {
  if (GetDelegate().WasPrerenderedThenActivatedInForeground()) {
    last_time_shown_ = base::TimeTicks::Now();
    currently_in_foreground_ = true;
  } else {
    currently_in_foreground_ = false;
  }
}
