// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_load_metrics/renderer/fake_page_timing_sender.h"

#include <utility>

#include "base/check.h"

namespace page_load_metrics {

FakePageTimingSender::PageTimingUpdate::PageTimingUpdate() = default;
FakePageTimingSender::PageTimingUpdate::~PageTimingUpdate() = default;
FakePageTimingSender::PageTimingUpdate::PageTimingUpdate(
    PageTimingUpdate&&) noexcept = default;
FakePageTimingSender::PageTimingUpdate&
FakePageTimingSender::PageTimingUpdate::operator=(PageTimingUpdate&&) noexcept =
    default;

FakePageTimingSender::PageTimingRecorder::PageTimingRecorder() = default;
FakePageTimingSender::PageTimingRecorder::~PageTimingRecorder() = default;

void FakePageTimingSender::PageTimingRecorder::AddUpdate(
    PageTimingUpdate update) {
  updates_.push_back(std::move(update));
}

void FakePageTimingSender::PageTimingRecorder::AddCustomUserTiming(
    mojom::CustomUserTimingMarkPtr timing) {
  custom_user_timings_.push_back(std::move(timing));
}

FakePageTimingSender::FakePageTimingSender(PageTimingRecorder* recorder)
    : recorder_(recorder) {
  CHECK(recorder_);
}

FakePageTimingSender::~FakePageTimingSender() = default;

void FakePageTimingSender::SendTiming(
    const mojom::PageLoadTimingPtr& timing,
    const mojom::FrameMetadataPtr& metadata,
    const std::vector<blink::UseCounterFeature>& new_features,
    std::vector<mojom::ResourceDataUpdatePtr> resources,
    const mojom::FrameRenderDataUpdate& render_data,
    const mojom::CpuTimingPtr& cpu_timing,
    std::vector<mojom::EventTimingPtr> event_timings,
    const std::optional<blink::SubresourceLoadMetrics>&
        subresource_load_metrics,
    std::vector<mojom::SoftNavigationMetricsPtr> soft_navigation_metrics,
    std::vector<mojom::LargestContentfulPaintTimingPtr>
        soft_largest_contentful_paint,
    std::vector<mojom::CustomUserTimingMarkPtr> user_timings,
    const mojom::FontLoadingMetricsPtr& font_loading_metrics) {
  PageTimingUpdate update;
  update.timing = timing.Clone();
  update.metadata = metadata.Clone();
  update.new_features = new_features;
  update.resources = std::move(resources);
  update.render_data = render_data.Clone();
  update.cpu_timing = cpu_timing.Clone();
  update.event_timings = std::move(event_timings);
  update.subresource_load_metrics = subresource_load_metrics;
  update.soft_navigation_metrics = std::move(soft_navigation_metrics);
  update.soft_largest_contentful_paint =
      std::move(soft_largest_contentful_paint);
  update.user_timings = std::move(user_timings);
  update.font_loading_metrics = font_loading_metrics.Clone();

  recorder_->AddUpdate(std::move(update));
}

void FakePageTimingSender::SendCustomUserTiming(
    mojom::CustomUserTimingMarkPtr timing) {
  recorder_->AddCustomUserTiming(std::move(timing));
}

}  // namespace page_load_metrics
