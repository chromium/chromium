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

ForegroundDurationUKMObserver::ForegroundDurationUKMObserver() = default;

ForegroundDurationUKMObserver::~ForegroundDurationUKMObserver() = default;

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
ForegroundDurationUKMObserver::OnStart(
    content::NavigationHandle* navigation_handle,
    const GURL& currently_committed_url,
    bool started_in_foreground) {
  currently_in_foreground_ = started_in_foreground;
  if (currently_in_foreground_) {
    last_time_shown_ = navigation_handle->NavigationStart();
  }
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
  // When a navigation replaces this page, the page end time is the start of
  // that navigation. Ending the session there counts the time between
  // navigation start and commit for the new page only (see `OnStart()`).
  // `END_STOP` is the exception: stopping a load sets a page end time, but the
  // page stays open, so that time does not end the session.
  const page_load_metrics::PageEndReason page_end_reason =
      GetDelegate().GetPageEndReason();
  const bool use_page_end_time =
      page_end_reason != page_load_metrics::END_NONE &&
      page_end_reason != page_load_metrics::END_STOP;
  if (!use_page_end_time) {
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
      GetDelegate().GetPageUkmSourceId());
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
