// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_LARGEST_CONTENTFUL_PAINT_MANAGER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_LARGEST_CONTENTFUL_PAINT_MANAGER_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/paint/timing/largest_contentful_paint_calculator.h"
#include "third_party/blink/renderer/core/paint/timing/lcp_objects.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing_client.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"

namespace blink {
struct DOMPaintTimingInfo;
class ImageRecord;
class LargestContentfulPaint;
class LayoutObject;
class LocalDOMWindow;
class MediaTiming;
class TextRecord;
class TracedValue;

// `LargestContentfulPaintManager` is responsible for computing Largest
// Contentful Paint (LCP) for hard navigations. It mainly does so by delegating
// to `LargestContentfulPaintCalculator`.
class CORE_EXPORT LargestContentfulPaintManager
    : public GarbageCollected<LargestContentfulPaintManager>,
      public PaintTimingClient,
      public LargestContentfulPaintCalculator::MetricsDelegate {
 public:
  explicit LargestContentfulPaintManager(LocalDOMWindow*);

  // LargestContentfulPaintCalculator::MetricsDelegate:
  void OnLcpMetricsForReportingChanged() override;
  bool IsHardNavigation() const override { return true; }
  void Trace(Visitor* visitor) const override;

  // PaintTimingClient:
  Type GetType() const override;
  void OnElementFirstContentfulPaint(ImageRecord*) override;
  OptionalPaintTimingCallback OnPaintFinished(
      const HeapVector<Member<ImageRecord>>&,
      const HeapVector<Member<TextRecord>>&) override;
  void OnFramePresented(const HeapVector<Member<ImageRecord>>&,
                        const HeapVector<Member<TextRecord>>&,
                        const base::TimeTicks& presentation_timestamp,
                        const DOMPaintTimingInfo&,
                        uint64_t navigation_id) override;
  void OnImageRemoved(const LayoutObject&, const MediaTiming*) override;
  // Shuts down the manager and stops recording LCP. The last value pushed to
  // PerformanceTimingForReporting will be the final value.
  void OnInputOrScroll() override;

  // Called when a text or image element is painted while paints are being
  // ignored. The image version returns true if `record` is now the largest.
  void MaybeUpdateLargestIgnoredText(const LayoutObject&, TextRecord*);
  bool MaybeUpdateLargestIgnoredImage(ImageRecord*);

  // Returns the current largest ignored `TextRecord` if it exists and the
  // underlying node has not been removed from the DOM, and nullptr otherwise.
  TextRecord* TakeLargestIgnoredText();

  // Returns the current largest ignored `ImageRecord` if it exists and the
  // underlying node has not been removed from the DOM, and nullptr otherwise.
  ImageRecord* TakeLargestIgnoredImage();

  LargestContentfulPaintCalculator* LargestContentfulPaintCalculatorForTest() {
    return largest_contentful_paint_calculator_;
  }

  bool MaybeHasIgnoredContent() const {
    return largest_ignored_image_ || largest_ignored_text_.value;
  }

  bool HasLargestIgnoredTextForTest() {
    return !!GetLargestIgnoredTextIfNotRemoved();
  }

  bool HasLargestIgnoredImageForTest() {
    return !!GetLargestIgnoredImageIfNotRemoved();
  }

 private:
  // Updates the current LCP candidate info based on the given candidates
  // computed for a single paint. Returns a callback to flush the candidate and
  // metrics at presentation time, or std::nullopt if the candidate info didn't
  // change.
  OptionalPaintTimingCallback MaybeUpdateLargestContentfulPaint(
      LargestContentfulPaintCalculator::LcpCandidates*);

  // Called when the new LCP candidate has been presented or metrics need to be
  // updated. Invokes the `metrics_callback` and emits `lcp_entry` and the
  // corresponding trace data, if non-null.
  void FlushCandidateAndMetricsOnFramePresented(
      OptionalPaintTimingCallback metrics_callback,
      LargestContentfulPaint* lcp_entry,
      std::unique_ptr<TracedValue> trace_data,
      const base::TimeTicks& presentation_timestamp,
      const DOMPaintTimingInfo& paint_timing_info,
      uint64_t navigation_id);

  bool IsRecordingLcp() const { return is_recording_lcp_; }

  // Returns the current largest ignored text or image if it exists and the
  // underlying node has not been removed from the DOM, and nullptr otherwise.
  TextRecord* GetLargestIgnoredTextIfNotRemoved() const;
  ImageRecord* GetLargestIgnoredImageIfNotRemoved() const;

  Member<LocalDOMWindow> window_;
  const Member<LargestContentfulPaintCalculator>
      largest_contentful_paint_calculator_;

  // Text and image paints are ignored when they (or an ancestor) have opacity
  // 0. This can be a problem later on if the opacity changes to nonzero but
  // this change is composited. We solve this for the special case of
  // documentElement by storing a record for the largest ignored text or image
  // without nested opacity. We consider this an LCP candidate when the
  // documentElement's opacity changes from zero to nonzero.
  //
  // TODO(crbug.com/457794552): This is currently best-effort since only one
  // record is tracked and removing the corresponding node resets tracking.
  // Consider improving this by tracking all ignored content or not emitting
  // anything if the largest content was removed.
  EphemeronPair<const LayoutObject, TextRecord> largest_ignored_text_{nullptr,
                                                                      nullptr};
  Member<ImageRecord> largest_ignored_image_;

  bool is_recording_lcp_ = true;
  bool contains_full_viewport_image_ = false;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_LARGEST_CONTENTFUL_PAINT_MANAGER_H_
