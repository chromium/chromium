// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_LOAD_METRICS_RENDERER_FAKE_PAGE_TIMING_SENDER_H_
#define COMPONENTS_PAGE_LOAD_METRICS_RENDERER_FAKE_PAGE_TIMING_SENDER_H_

#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "components/page_load_metrics/common/page_load_metrics.mojom.h"
#include "components/page_load_metrics/renderer/page_timing_sender.h"
#include "third_party/blink/public/common/subresource_load_metrics.h"
#include "third_party/blink/public/common/use_counter/use_counter_feature.h"

namespace page_load_metrics {

// PageTimingSender implementation for use in tests that records all dispatched
// PageLoadMetrics IPC transmissions and user timings.
class FakePageTimingSender : public PageTimingSender {
 public:
  struct PageTimingUpdate {
    PageTimingUpdate();
    ~PageTimingUpdate();
    PageTimingUpdate(const PageTimingUpdate&) = delete;
    PageTimingUpdate& operator=(const PageTimingUpdate&) = delete;
    PageTimingUpdate(PageTimingUpdate&&) noexcept;
    PageTimingUpdate& operator=(PageTimingUpdate&&) noexcept;

    mojom::PageLoadTimingPtr timing;
    mojom::FrameMetadataPtr metadata;
    std::vector<blink::UseCounterFeature> new_features;
    std::vector<mojom::ResourceDataUpdatePtr> resources;
    mojom::FrameRenderDataUpdatePtr render_data;
    mojom::CpuTimingPtr cpu_timing;
    std::vector<mojom::EventTimingPtr> event_timings;
    std::optional<blink::SubresourceLoadMetrics> subresource_load_metrics;
    std::vector<mojom::SoftNavigationMetricsPtr> soft_navigation_metrics;
    std::vector<mojom::LargestContentfulPaintTimingPtr>
        soft_largest_contentful_paint;
    std::vector<mojom::CustomUserTimingMarkPtr> user_timings;
    mojom::FontLoadingMetricsPtr font_loading_metrics;
  };

  class PageTimingRecorder {
   public:
    PageTimingRecorder();
    PageTimingRecorder(const PageTimingRecorder&) = delete;
    PageTimingRecorder& operator=(const PageTimingRecorder&) = delete;
    ~PageTimingRecorder();

    void AddUpdate(PageTimingUpdate update);
    void AddCustomUserTiming(mojom::CustomUserTimingMarkPtr timing);

    const std::vector<PageTimingUpdate>& updates() const { return updates_; }
    const std::vector<mojom::CustomUserTimingMarkPtr>& custom_user_timings()
        const {
      return custom_user_timings_;
    }

   private:
    std::vector<PageTimingUpdate> updates_;
    std::vector<mojom::CustomUserTimingMarkPtr> custom_user_timings_;
  };

  explicit FakePageTimingSender(PageTimingRecorder* recorder);
  FakePageTimingSender(const FakePageTimingSender&) = delete;
  FakePageTimingSender& operator=(const FakePageTimingSender&) = delete;
  ~FakePageTimingSender() override;

  void SendTiming(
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
      const mojom::FontLoadingMetricsPtr& font_loading_metrics) override;

  void SendCustomUserTiming(mojom::CustomUserTimingMarkPtr timing) override;

 private:
  const raw_ptr<PageTimingRecorder> recorder_;
};

}  // namespace page_load_metrics

#endif  // COMPONENTS_PAGE_LOAD_METRICS_RENDERER_FAKE_PAGE_TIMING_SENDER_H_
