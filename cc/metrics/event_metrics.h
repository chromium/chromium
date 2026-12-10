// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_METRICS_EVENT_METRICS_H_
#define CC_METRICS_EVENT_METRICS_H_

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "base/types/id_type.h"
#include "cc/cc_export.h"
#include "cc/paint/element_id.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "ui/events/types/event_type.h"
#include "ui/events/types/scroll_input_type.h"
#include "ui/latency/latency_info.h"
namespace cc {
class PinchEventMetrics;
class ScrollEventMetrics;
class ScrollUpdateEventMetrics;

// Data about an event used by CompositorFrameReporter in generating event
// latency metrics.
class CC_EXPORT EventMetrics {
 public:
  using List = std::vector<std::unique_ptr<EventMetrics>>;
  using TraceId = base::IdType64<class ui::LatencyInfo>;
  // Event types we are interested in. This list should be in the same order as
  // values of EventLatencyEventType enum from enums.xml file.
  enum class EventType {
    kMousePressed,
    kMouseReleased,
    kMouseWheel,
    // TODO(crbug.com/40126863): Currently, all EventType::kKeyPressed events
    // are reported under EventLatency.KeyPressed histogram. This includes both
    // key-down and key-char events. Consider reporting them separately.
    kKeyPressed,
    kKeyReleased,
    kTouchPressed,
    kTouchReleased,
    kTouchMoved,
    kGestureScrollBegin,
    kGestureScrollUpdate,
    kGestureScrollEnd,
    kGestureDoubleTap,
    kGestureLongPress,
    kGestureLongTap,
    kGestureShowPress,
    kGestureTap,
    kGestureTapCancel,
    kGestureTapDown,
    kGestureTapUnconfirmed,
    kGestureTwoFingerTap,
    kFirstGestureScrollUpdate,
    kMouseDragged,
    kGesturePinchBegin,
    kGesturePinchEnd,
    kGesturePinchUpdate,
    kInertialGestureScrollUpdate,
    kMouseMoved,
    kInertialGestureScrollEnd,
    kMaxValue = kInertialGestureScrollEnd,
  };

  // Stages of event dispatch in different processes/threads.
  enum class DispatchStage {
    kGenerated,
    // 'kScrollsBlockingTouchDispatchedToRenderer' is used by Scroll events to
    // understand when a corresponding TouchMove event arrived in the Browser
    // Main. If the related TouchMove wasn't blocking, this stage field is not
    // set.
    kScrollsBlockingTouchDispatchedToRenderer,
    kArrivedInBrowserMain,
    kArrivedInRendererCompositor,
    kRendererCompositorStarted,
    kRendererCompositorFinished,
    kRendererMainStarted,
    kRendererMainFinished,
    kMaxValue = kRendererMainFinished,
  };

  static std::unique_ptr<EventMetrics> Create(ui::EventType type,
                                              base::TimeTicks timestamp,
                                              std::optional<TraceId> trace_id);

  // Returns a new instance if the event is of a type we are interested in.
  // Otherwise, returns `nullptr`. For scroll and pinch events, use the
  // appropriate subcalss instead.
  static std::unique_ptr<EventMetrics> Create(
      ui::EventType type,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      std::optional<TraceId> trace_id);

  // Similar to `Create()` with an extra `base::TickClock` to use in tests.
  static std::unique_ptr<EventMetrics> CreateForTesting(
      ui::EventType type,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      const base::TickClock* tick_clock,
      std::optional<TraceId> trace_id);

  // Used to create an instance for an event generated based on an existing
  // event. If the new event is of an interesting type, we expect that the
  // existing event is also of an interesting type in which case `existing` is
  // not `nullptr` and timestamps (up to and including `last_dispatch_stage`)
  // and tick clock from `existing` will be used for the new metrics object. If
  // the new event is not an interesting one, return value would be `nullptr`.
  // For scroll and pinch events, use the appropriate subclass instead.
  static std::unique_ptr<EventMetrics> CreateFromExisting(
      ui::EventType type,
      DispatchStage last_dispatch_stage,
      const EventMetrics* existing);

  virtual ~EventMetrics();

  EventMetrics& operator=(const EventMetrics&) = delete;

  EventType type() const { return type_; }

  std::optional<TraceId> trace_id() const { return trace_id_; }

  // Returns a string representing event type.
  const char* GetTypeName() const;
  static const char* GetTypeName(EventType type);

  // Whether `EventMetrics` with `type` should be kept around even if handling
  // the event didn't cause a frame update.
  static bool ShouldKeepEvenWithoutCausingFrameUpdate(EventType type);

  // Returns custom histogram bucketing for the metric. If returns `nullopt`,
  // default bucketing will be used.
  struct HistogramBucketing {
    base::TimeDelta min;
    base::TimeDelta max;
    size_t count;
    const char* version_suffix;
  };
  const std::optional<HistogramBucketing>& GetHistogramBucketing() const;

  void SetHighLatencyStage(const std::string& stage);
  const std::vector<std::string>& GetHighLatencyStages() const {
    return high_latency_stages_;
  }
  void ClearHighLatencyStagesForTesting() { high_latency_stages_.clear(); }

  void SetDispatchStageTimestamp(DispatchStage stage);
  base::TimeTicks GetDispatchStageTimestamp(DispatchStage stage) const;

  // Resets the metrics object to dispatch stage `stage` by setting timestamps
  // of dispatch stages after `stage` to null timestamp,
  void ResetToDispatchStage(DispatchStage stage);

  bool HasSmoothInputEvent() const;

  virtual ScrollEventMetrics* AsScroll();
  const ScrollEventMetrics* AsScroll() const;

  virtual ScrollUpdateEventMetrics* AsScrollUpdate();
  const ScrollUpdateEventMetrics* AsScrollUpdate() const;

  virtual PinchEventMetrics* AsPinch();
  const PinchEventMetrics* AsPinch() const;

  virtual std::unique_ptr<EventMetrics> Clone() const;

  bool should_record_tracing() const { return should_record_tracing_; }
  void tracing_recorded() {
    DCHECK(should_record_tracing_);
    should_record_tracing_ = false;
  }

  bool requires_main_thread_update() const {
    return requires_main_thread_update_;
  }
  void set_requires_main_thread_update() {
    DCHECK(!requires_main_thread_update_);
    requires_main_thread_update_ = true;
  }

  bool caused_frame_update() const { return caused_frame_update_; }
  void set_caused_frame_update(bool caused_frame_update) {
    caused_frame_update_ = caused_frame_update;
  }

 protected:
  EventMetrics(EventType type,
               base::TimeTicks timestamp,
               const base::TickClock* tick_clock,
               std::optional<TraceId> trace_id);

  EventMetrics(EventType type,
               base::TimeTicks timestamp,
               base::TimeTicks arrived_in_browser_main_timestamp,
               const base::TickClock* tick_clock,
               std::optional<TraceId> trace_id);

  // Creates a clone of `other` that might be used in creating `EventMetrics`
  // objects for some injected events. Since this object itself does not
  // directly correspond to an event, it won't be used in recording trace
  // events.
  EventMetrics(const EventMetrics& other);

  void CoalesceWith(const EventMetrics& newer_event);

  // Copy timestamps of dispatch stages (up to and including
  // `last_dispatch_stage`) from `other`.
  void CopyTimestampsFrom(const EventMetrics& other,
                          DispatchStage last_dispatch_stage);

  void SetDispatchStageTimestamp(DispatchStage stage,
                                 base::TimeTicks timestamp);

 private:
  friend class ScrollEventMetrics;
  friend class ScrollUpdateEventMetrics;

  static std::unique_ptr<EventMetrics> CreateInternal(
      ui::EventType type,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      const base::TickClock* tick_clock,
      std::optional<TraceId> trace_id);

  EventType type_;

  std::vector<std::string> high_latency_stages_;

  const raw_ptr<const base::TickClock> tick_clock_;

  // Timestamps of different stages of event dispatch. Timestamps are set as the
  // event moves forward in the pipeline. In the end, some stages might not have
  // a timestamp which means the event did not pass those stages.
  std::array<base::TimeTicks, static_cast<int>(DispatchStage::kMaxValue) + 1>
      dispatch_stage_timestamps_;

  // Determines whether a tracing event should be recorded for this object or
  // not. This is `true` by default and set to `false` after a tracing event is
  // recorded to avoid multiple recordings. Also, it is `false` for cloned
  // objects as they are not meant to be recorded in tracings.
  bool should_record_tracing_ = true;

  // This is set on an EventMetrics object that comes from the impl thread, if
  // the visual update from the event requires the main thread. Currently used
  // for GestureScrollUpdate with scroll unification, when the scroller isn't
  // composited or has main-thread scrolling reasons on the ScrollNode.
  bool requires_main_thread_update_ = false;

  // This is a trace id of an input event. It can be null for events which don't
  // have a corresponding input, for example a generated event based on existing
  // event.
  std::optional<TraceId> trace_id_;

  // Whether handling the event caused a frame update. See
  // `EventsMetricsManager::ScopedMonitor`.
  bool caused_frame_update_ = true;
};

class CC_EXPORT ScrollEventMetrics : public EventMetrics {
 public:
  // Type of scroll events. This list should be in the same order as values of
  // `EventLatencyScrollInputType` enum from enums.xml file.
  enum class ScrollType {
    kAutoscroll,
    kScrollbar,
    kTouchscreen,
    kWheel,
    kMaxValue = kWheel,
  };

  // A small number of fields from `viz::BeginFrameArgs` about the frame in
  // which an event was dispatched to avoid copying the whole args (>100 bytes).
  struct CC_EXPORT DispatchBeginFrameArgs {
    // See `viz::BeginFrameArgs::frame_time`.
    base::TimeTicks frame_time;

    // See `viz::BeginFrameArgs::interval`.
    base::TimeDelta interval;

    // See `viz::BeginFrameArgs::deadline_derived_interval`.
    std::optional<base::TimeDelta> deadline_derived_interval;

    // See `viz::BeginFrameArgs::frame_id`.
    viz::BeginFrameId frame_id;

    // Note: If this was an explicit constructor, it would prevent us from using
    // designated initializers (e.g.
    // `{.frame_time = X, .interval = Y, .frame_id = Z}`).
    static DispatchBeginFrameArgs From(const viz::BeginFrameArgs& args);

    bool operator==(const DispatchBeginFrameArgs&) const = default;
  };

  // Returns a new instance if the event is of a type we are interested in.
  // Otherwise, returns `nullptr`. Should only be used for scroll events other
  // than scroll-update.
  // The |blocking_touch_dispatched_to_renderer| must be not null only for
  // scrolls which corresponding TouchMove was blocking.
  //
  // If `type` is `ui::EventType::kGestureScrollBegin`, this method ignores
  // `scroll_begin_generated_timestamp` and uses `timestamp` instead. This
  // method likewise ignores `scroll_begin_arrival_timestamp` and sets the
  // returned object's `scroll_begin_arrival_timestamp()` to the same value as
  // `GetDispatchStageTimestamp(DispatchStage::kArrivedInRendererCompositor)`,
  // i.e. the current timestamp.
  // TODO(b/224960731): Fix tests and stop supporting the case when
  // `arrived_in_browser_main_timestamp` is null.
  static std::unique_ptr<ScrollEventMetrics> Create(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      base::TimeTicks blocking_touch_dispatched_to_renderer,
      std::optional<TraceId> trace_id,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  // Prefer to use `Create()` above. This method is used only by the Browser
  // process which have own breakdowns.
  // Similar to `Create()` above but doesn't set kArrivedInBrowserMain and
  // kScrollsBlockingTouchDispatchedToRenderer.
  static std::unique_ptr<ScrollEventMetrics> CreateForBrowser(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      base::TimeTicks timestamp,
      std::optional<TraceId> trace_id,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  // Similar to `Create()` with an extra `base::TickClock` to use in tests.
  // Should only be used for scroll events other than scroll-update.
  static std::unique_ptr<ScrollEventMetrics> CreateForTesting(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      const base::TickClock* tick_clock,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  // Used to create an instance for an event generated based on an existing
  // event. If the new event is of an interesting type, we expect that the
  // existing event is also of an interesting type in which case `existing` is
  // not `nullptr` and timestamps (up to and including `last_dispatch_stage`)
  // and tick clock from `existing` will be used for the new metrics object. If
  // the new event is not an interesting one, return value would be `nullptr`.
  // Should only be used for scroll events other than scroll-update.
  static std::unique_ptr<ScrollEventMetrics> CreateFromExisting(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      DispatchStage last_dispatch_stage,
      const EventMetrics* existing,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  ~ScrollEventMetrics() override;

  ScrollType scroll_type() const { return scroll_type_; }

  // Returns a string representing input type for a scroll event.
  const char* GetScrollTypeName() const;

  ScrollEventMetrics* AsScroll() override;

  std::unique_ptr<EventMetrics> Clone() const override;

  void set_begin_frame_args(const viz::BeginFrameArgs& args) { args_ = args; }

  const viz::BeginFrameArgs& begin_frame_args() const { return args_; }

  void set_dispatch_args(const DispatchBeginFrameArgs& dispatch_args) {
    dispatch_args_ = dispatch_args;
  }

  const DispatchBeginFrameArgs& dispatch_args() const { return dispatch_args_; }

  void set_scroll_jank_v4_result_id(std::optional<uint64_t> id) {
    scroll_jank_v4_result_id_ = id;
  }
  std::optional<uint64_t> scroll_jank_v4_result_id() const {
    return scroll_jank_v4_result_id_;
  }

  // The `DispatchStage::kGenerated` timestamp of the scroll begin event which
  // started this event's scroll, i.e. the timestamp the input pipeline
  // assigned to the gesture at its source.
  //
  // See `scroll_begin_generated_timestamp_` for the cases where this is null
  // and for how the value is propagated.
  base::TimeTicks scroll_begin_generated_timestamp() const {
    return scroll_begin_generated_timestamp_;
  }

  // The timestamp of when the scroll begin event which started this event's
  // scroll arrived in the renderer compositor. Effectively the ID of the
  // scroll that this event belongs to.
  //
  // See `scroll_begin_arrival_timestamp_` for the case where this is null and
  // for how the value is propagated.
  base::TimeTicks scroll_begin_arrival_timestamp() const {
    return scroll_begin_arrival_timestamp_;
  }

 protected:
  ScrollEventMetrics(EventType type,
                     ScrollType scroll_type,
                     base::TimeTicks timestamp,
                     base::TimeTicks arrived_in_browser_main_timestamp,
                     const base::TickClock* tick_clock,
                     std::optional<TraceId> trace_id,
                     base::TimeTicks scroll_begin_generated_timestamp,
                     base::TimeTicks scroll_begin_arrival_timestamp);
  ScrollEventMetrics(const ScrollEventMetrics&);

  void CoalesceWith(const ScrollEventMetrics& newer_event);

 private:
  static std::unique_ptr<ScrollEventMetrics> CreateInternal(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      const base::TickClock* tick_clock,
      std::optional<TraceId> trace_id,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  // Type of the input device for the event.
  ScrollType scroll_type_;

  // The active viz::BeginFrameArgs when the event arrived in the Renderer.
  // These may not match those of CompositorFrameReporter for which the event
  // is eventually displayed.
  viz::BeginFrameArgs args_;

  // A small number of fields from `viz::BeginFrameArgs` about the frame in
  // which this event was dispatched. It's usually the next frame after `args_`.
  //
  // These may not match those of CompositorFrameReporter for which the event
  // is eventually displayed.
  DispatchBeginFrameArgs dispatch_args_;

  // The ID of the result of the scroll jank V4 metric for the frame in which
  // this event was first presented. This ID makes it easy to retrieve the
  // mapping between "EventLatency" and "ScrollJankV4" slices in traces. Only
  // set for scroll updates and ends.
  std::optional<uint64_t> scroll_jank_v4_result_id_;

  // The `DispatchStage::kGenerated` timestamp of the scroll begin event which
  // started the scroll containing this scroll event, i.e. the timestamp the
  // input pipeline assigned to the gesture at its source. Propagated to the
  // scroll's later events exactly like `scroll_begin_arrival_timestamp_` below.
  //
  // Null before the first scroll begin is seen, and also when the scroll begin
  // produced no `EventMetrics` (e.g. an inertial scroll begin, which is not an
  // interesting event type).
  //
  // In that second case `scroll_begin_arrival_timestamp_` is still set, so the
  // two fields are not guaranteed to be both null or both non-null:
  // `ScrollSequenceTracker` observes the scroll begin as it arrives, so `Now()`
  // is an accurate stand-in for the arrival timestamp, but nothing can stand in
  // for a timestamp minted upstream of the renderer.
  //
  // Not ordered against the carrying event's own timestamp, because it comes
  // from whichever component produced the scroll begin. A scroll end
  // synthesized by `input::FlingController::EndCurrentFling()`, for example,
  // can be older than the scroll begin timestamp it carries.
  const base::TimeTicks scroll_begin_generated_timestamp_;

  // The timestamp of when the scroll begin event which started the scroll
  // containing this scroll event arrived in the renderer compositor.
  //
  // Null if this event arrived before any scroll begins.
  //
  // If the most recent `ScrollEventMetrics` of type
  // `EventType::kGestureScrollBegin` were created via
  // `ScrollEventMetrics::CreateFromExisting()` or
  // `ScrollUpdateEventMetrics::CreateFromExisting()`, then this field is equal
  // to the timestamp of the `CreateFromExisting()` call.
  //
  // Otherwise, this field is equal to
  // `GetDispatchStageTimestamp(DispatchStage::kArrivedInRendererCompositor)` of
  // the most recent `ScrollEventMetrics` of type
  // `EventType::kGestureScrollBegin`. For example, if the renderer compositor
  // receives the sequence of events GSB1, GSU1a, GSU1b, GSE1, GSB2, GSU2a,
  // GSU2b, GSE, then:
  //
  //   * `GSB1.scroll_begin_arrival_timestamp_`,
  //     `GSU1a.scroll_begin_arrival_timestamp_`,
  //     `GSU1b.scroll_begin_arrival_timestamp_` and
  //     `GSE1.scroll_begin_arrival_timestamp_` will all be equal to
  //     `GSB1.GetDispatchStageTimestamp(
  //      DispatchStage::kArrivedInRendererCompositor)`.
  //   * `GSB2.scroll_begin_arrival_timestamp_`,
  //     `GSU2a.scroll_begin_arrival_timestamp_`,
  //     `GSU2b.scroll_begin_arrival_timestamp_` and
  //     `GSE2.scroll_begin_arrival_timestamp_` will all be equal to
  //     `GSB2.GetDispatchStageTimestamp(
  //      DispatchStage::kArrivedInRendererCompositor)`.
  //
  // This value effectively serves as the ID of the scroll that this event
  // belongs to.
  const base::TimeTicks scroll_begin_arrival_timestamp_;
};

class CC_EXPORT ScrollUpdateEventMetrics : public ScrollEventMetrics {
 public:
  // Determines whether a scroll-update event is the first one in a gesture
  // scroll sequence or not.
  enum class ScrollUpdateType {
    kStarted,
    kContinued,
    kMaxValue = kContinued,
  };

  // Records that content actually moved while applying a scroll update, and
  // which scroller moved. The aggregated scroll delta does not identify the
  // target, and the target can change within a gesture.
  struct AppliedScrollObservation {
    // `GetDispatchStageTimestamp(DispatchStage::kGenerated)` of the
    // `ScrollUpdateEventMetrics` this observation was recorded on. A frame's
    // observations come from several `ScrollUpdateEventMetrics` objects and
    // `EventMetrics::List` is not required to be sorted, so the consumer needs
    // a per-observation timestamp to order them.
    base::TimeTicks update_input_timestamp;

    ElementId element_id;

    bool operator==(const AppliedScrollObservation&) const = default;
  };

  // Returns a new instance if the event is of a type we are interested in.
  // Otherwise, returns `nullptr`. Should only be used for scroll-update events.
  // The `arrived_in_browser_main_timestamp` can be null for events that were
  // generated synthetically within the Renderer.  The
  // `blocking_touch_dispatched_to_renderer` must be not null only for
  // scrolls which corresponding TouchMove was blocking.
  //
  // TODO(b/329346768): Build `trace_id` generation for synthetic events.
  static std::unique_ptr<ScrollUpdateEventMetrics> Create(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      ScrollUpdateType scroll_update_type,
      float delta,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      base::TimeTicks blocking_touch_dispatched_to_renderer,
      std::optional<TraceId> trace_id,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  // Prefer to use `Create()` above. This method is used only by the Browser
  // process which have own breakdowns.
  // Similar to `Create()` above but doesn't set kArrivedInBrowserMain and
  // kScrollsBlockingTouchDispatchedToRenderer.
  static std::unique_ptr<ScrollUpdateEventMetrics> CreateForBrowser(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      ScrollUpdateType scroll_update_type,
      float delta,
      base::TimeTicks timestamp,
      TraceId trace_id,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  // Similar to `Create()` with an extra `base::TickClock` to use in tests.
  // Should only be used for scroll-update events.
  static std::unique_ptr<ScrollUpdateEventMetrics> CreateForTesting(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      ScrollUpdateType scroll_update_type,
      float delta,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      const base::TickClock* tick_clock,
      std::optional<TraceId> trace_id,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  // Used to create an instance for an event generated based on an existing
  // event. If the new event is of an interesting type, we expect that the
  // existing event is also of an interesting type in which case `existing` is
  // not `nullptr` and timestamps (up to and including `last_dispatch_stage`)
  // and tick clock from `existing` will be used for the new metrics object. If
  // the new event is not an interesting one, return value would be `nullptr`.
  // Should only be used for scroll-update events.
  static std::unique_ptr<ScrollUpdateEventMetrics> CreateFromExisting(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      ScrollUpdateType scroll_update_type,
      float delta,
      DispatchStage last_dispatch_stage,
      const EventMetrics* existing,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  ~ScrollUpdateEventMetrics() override;

  // Note: Synthetic scroll updates (see `is_synthetic_`) should never be
  // coalesced.
  void CoalesceWith(const ScrollUpdateEventMetrics& newer_scroll_update);

  ScrollUpdateEventMetrics* AsScrollUpdate() override;

  float delta() const { return delta_; }

  float predicted_delta() const { return predicted_delta_; }

  int32_t coalesced_event_count() const { return coalesced_event_count_; }

  void set_predicted_delta(float predicted_delta) {
    predicted_delta_ = predicted_delta;
  }

  base::TimeTicks last_timestamp() const { return last_timestamp_; }

  std::unique_ptr<EventMetrics> Clone() const override;

  void set_is_janky_scrolled_frame(std::optional<bool> is_janky) {
    is_janky_scrolled_frame_ = is_janky;
  }
  std::optional<bool> is_janky_scrolled_frame() const {
    return is_janky_scrolled_frame_;
  }

  void set_did_scroll(bool did_scroll) { did_scroll_ = did_scroll; }
  bool did_scroll() const { return did_scroll_; }

  void set_is_synthetic(bool is_synthetic) { is_synthetic_ = is_synthetic; }
  bool is_synthetic() const { return is_synthetic_; }

  // Ordered oldest first. An empty vector is valid: an update can consume delta
  // without moving content (e.g. moving only browser controls), which sets
  // `did_scroll()` but records no observation.
  const std::vector<AppliedScrollObservation>& applied_scroll_observations()
      const {
    return applied_scroll_observations_;
  }

  // Records that `element_id`'s scroller moved for this update; see
  // `AppliedScrollObservation`. `element_id` must be valid.
  void AddAppliedScrollObservation(ElementId element_id);

 protected:
  ScrollUpdateEventMetrics(EventType type,
                           ScrollType scroll_type,
                           ScrollUpdateType scroll_update_type,
                           float delta,
                           base::TimeTicks timestamp,
                           base::TimeTicks arrived_in_browser_main_timestamp,
                           const base::TickClock* tick_clock,
                           std::optional<TraceId> trace_id,
                           base::TimeTicks scroll_begin_generated_timestamp,
                           base::TimeTicks scroll_begin_arrival_timestamp);
  ScrollUpdateEventMetrics(const ScrollUpdateEventMetrics&);

 private:
  static std::unique_ptr<ScrollUpdateEventMetrics> CreateInternal(
      ui::EventType type,
      ui::ScrollInputType input_type,
      bool is_inertial,
      ScrollUpdateType scroll_update_type,
      float delta,
      base::TimeTicks timestamp,
      base::TimeTicks arrived_in_browser_main_timestamp,
      const base::TickClock* tick_clock,
      std::optional<TraceId> trace_id,
      base::TimeTicks scroll_begin_generated_timestamp,
      base::TimeTicks scroll_begin_arrival_timestamp);

  float delta_;
  float predicted_delta_;

  // The maximum `DispatchStage::kGenerated` timestamp across all events
  // coalesced into this one. Always greater than or equal to
  // `GetDispatchStageTimestamp(DispatchStage::kGenerated)`.
  base::TimeTicks last_timestamp_;

  // Total events that were coalesced into this into this ScrollUpdate
  int32_t coalesced_event_count_ = 1;

  std::optional<bool> is_janky_scrolled_frame_ = std::nullopt;

  // The scroll delta may not be actually applied. Event if it is consumed. This
  // denotes that a scroll did actually occur.
  bool did_scroll_ = false;

  // Whether the scroll update is a synthetic event, which was predicted by
  // Chrome (see `blink::ScrollPredictor::GenerateSyntheticScrollUpdate()`). In
  // contrast to real scroll updates, metrics cannot blindly "trust" synthetic
  // scroll updates' input generation timestamps
  // (`GetDispatchStageTimestamp(DispatchStage::kGenerated)`) and raw scroll
  // deltas (`delta_`) because the scroll updates didn't originate from
  // hardware/OS.
  // TODO(crbug.com/456180776): For now, while we incrementally implement
  // support for synthetic scroll updates in the scroll jank v4 metric, this
  // field is only set to true in unit tests. Set this to true in
  // `blink::ScrollPredictor::GenerateSyntheticScrollUpdate()` once the metric
  // fully supports synthetic scroll updates.
  bool is_synthetic_ = false;

  std::vector<AppliedScrollObservation> applied_scroll_observations_;
};

class CC_EXPORT PinchEventMetrics : public EventMetrics {
 public:
  // Type of pinch events. This list should be in the same order as values of
  // `EventLatencyPinchInputType` enum from enums.xml file.
  enum class PinchType {
    kTouchpad,
    kTouchscreen,
    kMaxValue = kTouchscreen,
  };

  // Returns a new instance if the event is of a type we are interested in.
  // Otherwise, returns `nullptr`. Should only be used for pinch events.
  static std::unique_ptr<PinchEventMetrics> Create(
      ui::EventType type,
      ui::ScrollInputType input_type,
      base::TimeTicks timestamp,
      TraceId trace_id);

  // Similar to `Create()` with an extra `base::TickClock` to use in tests.
  // Should only be used for pinch events.
  static std::unique_ptr<PinchEventMetrics> CreateForTesting(
      ui::EventType type,
      ui::ScrollInputType input_type,
      base::TimeTicks timestamp,
      const base::TickClock* tick_clock);

  ~PinchEventMetrics() override;

  PinchType pinch_type() const { return pinch_type_; }

  // Returns a string representing input type for a pinch event. Should only be
  // called for pinch events.
  const char* GetPinchTypeName() const;

  PinchEventMetrics* AsPinch() override;

  std::unique_ptr<EventMetrics> Clone() const override;

 protected:
  PinchEventMetrics(EventType type,
                    PinchType pinch_type,
                    base::TimeTicks timestamp,
                    const base::TickClock* tick_clock,
                    std::optional<TraceId> trace_id);
  PinchEventMetrics(const PinchEventMetrics&);

 private:
  static std::unique_ptr<PinchEventMetrics> CreateInternal(
      ui::EventType type,
      ui::ScrollInputType input_type,
      base::TimeTicks timestamp,
      const base::TickClock* tick_clock,
      std::optional<TraceId> trace_id);

  PinchType pinch_type_;
};

// Struct storing event metrics from both main and impl threads.
struct CC_EXPORT EventMetricsSet {
  EventMetricsSet();
  ~EventMetricsSet();
  EventMetricsSet(EventMetrics::List main_thread_event_metrics,
                  EventMetrics::List impl_thread_event_metrics,
                  EventMetrics::List raster_thread_event_metrics);
  EventMetricsSet(EventMetricsSet&&);
  EventMetricsSet& operator=(EventMetricsSet&&);

  EventMetricsSet(const EventMetricsSet&) = delete;
  EventMetricsSet& operator=(const EventMetricsSet&) = delete;

  EventMetrics::List main_event_metrics;
  EventMetrics::List impl_event_metrics;
  EventMetrics::List raster_event_metrics;
};

}  // namespace cc

#endif  // CC_METRICS_EVENT_METRICS_H_
