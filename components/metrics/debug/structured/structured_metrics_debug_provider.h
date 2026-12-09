// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_METRICS_DEBUG_STRUCTURED_STRUCTURED_METRICS_DEBUG_PROVIDER_H_
#define COMPONENTS_METRICS_DEBUG_STRUCTURED_STRUCTURED_METRICS_DEBUG_PROVIDER_H_

#include "base/memory/raw_ptr.h"
#include "components/metrics/structured/event.h"
#include "components/metrics/structured/recorder.h"
#include "components/metrics/structured/structured_metrics_recorder.h"

namespace metrics::structured {

class StructuredMetricsService;

// Provides events recorded by Structured Metrics Recorder.
// TODO(b/314841749): Update this class to use a watcher interface.
class StructuredMetricsDebugProvider
    : public StructuredMetricsRecorder::Observer {
 public:
  explicit StructuredMetricsDebugProvider(StructuredMetricsService* service);

  StructuredMetricsDebugProvider(const StructuredMetricsDebugProvider&) =
      delete;
  StructuredMetricsDebugProvider& operator=(
      const StructuredMetricsDebugProvider&) = delete;

  ~StructuredMetricsDebugProvider() override;

  // StructuredMetricsRecorder::Observer:
  void OnEventRecorded(const StructuredEventProto& event) override;
  void OnEventsPurged() override;

  // Returns buffered events when debug data is allowed, or an empty list
  // otherwise.
  const base::ListValue& GetEvents() const;

 private:
  // Returns whether structured metrics debug data may currently be exposed to
  // the debug page. On ChromeOS this is false while more than one user is
  // signed in, so that a debug page owned by one user cannot observe events
  // recorded during another user's activity.
  bool IsDebugDataAllowed() const;
  // Loads the events that are recorded before the page is loaded.
  void LoadRecordedEvents();

  // Maintain copy of the events to be displayed by the debug page.
  base::ListValue events_;

  raw_ptr<StructuredMetricsService> service_;
};

}  // namespace metrics::structured

#endif  // COMPONENTS_METRICS_DEBUG_STRUCTURED_STRUCTURED_METRICS_DEBUG_PROVIDER_H_
