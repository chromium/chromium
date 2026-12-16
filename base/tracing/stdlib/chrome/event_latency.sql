-- Copyright 2024 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- All EventLatency slices.
CREATE PERFETTO TABLE chrome_event_latencies (
  -- Slice Id for the EventLatency scroll event.
  id LONG,
  -- Slice name.
  name STRING,
  -- The start timestamp of the scroll.
  ts TIMESTAMP,
  -- The duration of the scroll.
  dur DURATION,
  -- The id of the scroll update event (aka LatencyInfo.ID).
  scroll_update_id LONG,
  -- The id of the first frame (pre-surface aggregation) which included the
  -- scroll update and was presented. NULL if:
  -- (1) the event is not a scroll update (`event_type` is NOT
  --     GESTURE_SCROLL_UPDATE, FIRST_GESTURE_SCROLL_UPDATE, or
  --     INERTIAL_GESTURE_SCROLL_UPDATE),
  -- (2) the scroll update wasn't presented (e.g. it was an overscroll) or
  -- (3) the trace comes from an old Chrome version (https://crrev.com/c/6185817
  --     was first included in version 134.0.6977.0 and was cherry-picked in
  --     version 133.0.6943.33).
  surface_frame_trace_id LONG,
  -- The id of the first frame (post-surface aggregation) which included the
  -- scroll update and was presented. NULL if:
  -- (1) the event is not a scroll update (`event_type` is NOT
  --     GESTURE_SCROLL_UPDATE, FIRST_GESTURE_SCROLL_UPDATE, or
  --     INERTIAL_GESTURE_SCROLL_UPDATE),
  -- (2) the scroll update wasn't presented (e.g. it was an overscroll) or
  -- (3) the trace comes from an old Chrome version (https://crrev.com/c/6185817
  --     was first included in version 134.0.6977.0 and was cherry-picked in
  --     version 133.0.6943.33).
  display_trace_id LONG,
  -- Whether this input event was presented.
  is_presented BOOL,
  -- EventLatency event type.
  event_type STRING,
  -- Perfetto track this slice is found on.
  track_id LONG,
  -- Unique process ID of the process that emitted this EventLatency slice
  -- (typically a renderer process, or the browser process for UI compositor
  -- events). NULL if process track metadata is missing from the trace (e.g.
  -- due to ring-buffer eviction of the `TrackDescriptor`).
  upid JOINID(process.id),
  -- Vsync interval (in milliseconds).
  vsync_interval_ms DOUBLE,
  -- Whether the corresponding frame is janky based on the
  -- Event.ScrollJank.DelayedFramesPercentage.FixedWindow metric. NULL if the v1
  -- metric did not assign jankiness to this EventLatency (e.g. non-scroll
  -- events, unpresented/coalesced/non-damaging scroll updates, scroll starts
  -- presented in the same frame, or older Chrome versions).
  is_janky_scrolled_frame BOOL,
  -- Timestamp when the event arrived in the renderer compositor, inferred from
  -- the end of `BrowserMainToRendererCompositor` /
  -- `GenerationToRendererCompositor` or the start of
  -- `RendererCompositorQueueingDelay` /
  -- `ArrivedInRendererCompositorToTermination`. NULL if none of those
  -- substages are present.
  arrived_in_renderer_compositor_ts TIMESTAMP,
  -- Timestamp of the BufferAvailableToBufferReady substage.
  buffer_available_timestamp LONG,
  -- Timestamp of the BufferReadyToLatch substage.
  buffer_ready_timestamp LONG,
  -- Timestamp of the LatchToSwapEnd substage (or LatchToPresentation as a
  -- fallback).
  latch_timestamp LONG,
  -- Timestamp of the SwapEndToPresentationCompositorFrame substage.
  swap_end_timestamp LONG,
  -- Frame presentation timestamp aka the timestamp of the
  -- SwapEndToPresentationCompositorFrame substage.
  -- TODO(b/341047059): temporarily use LatchToSwapEnd as a workaround if
  -- SwapEndToPresentationCompositorFrame is missing due to b/247542163.
  presentation_timestamp LONG
) AS
WITH
  -- Scan `descendant_slice` once per `EventLatency` slice and keep the first
  -- matching descendant for each substage.
  first_descendants_per_stage AS (
    SELECT
      el.id AS event_latency_id,
      CASE
        WHEN d.name GLOB 'Submit*ToPresentationCompositorFrame'
        THEN 'Submit*ToPresentationCompositorFrame'
        WHEN d.name != 'LatchToPresentation' AND d.name GLOB '*ToPresentation'
        THEN 'OtherToPresentation'
        ELSE d.name
      END AS stage,
      min(d.id) AS first_descendant_id,
      -- Note: SQLite documentation guarantees to choose `ts` and `end_ts` from
      -- a row that has `MIN(d.id)`. See
      -- https://sqlite.org/lang_select.html#bare_columns_in_an_aggregate_query.
      d.ts,
      iif(d.dur != -1, d.ts + d.dur, NULL) AS end_ts
    FROM slice AS el
    JOIN descendant_slice(el.id) AS d
    WHERE
      el.name = 'EventLatency'
      AND (
        d.name IN (
          'BrowserMainToRendererCompositor',
          'GenerationToRendererCompositor',
          'RendererCompositorQueueingDelay',
          'ArrivedInRendererCompositorToTermination',
          'BufferAvailableToBufferReady',
          'BufferReadyToLatch',
          'LatchToSwapEnd',
          'LatchToPresentation',
          'SwapEndToPresentationCompositorFrame'
        )
        OR d.name GLOB 'Submit*ToPresentationCompositorFrame'
        OR d.name GLOB '*ToPresentation'
      )
    GROUP BY
      el.id,
      stage
  ),
  pivoted_stages AS (
    SELECT
      event_latency_id AS id,
      max(stage = 'Submit*ToPresentationCompositorFrame') AS is_presented,
      coalesce(
        max(iif(stage = 'BrowserMainToRendererCompositor', end_ts, NULL)),
        max(iif(stage = 'GenerationToRendererCompositor', end_ts, NULL)),
        max(iif(stage = 'RendererCompositorQueueingDelay', ts, NULL)),
        max(iif(stage = 'ArrivedInRendererCompositorToTermination', ts, NULL))
      ) AS arrived_in_renderer_compositor_ts,
      max(iif(stage = 'BufferAvailableToBufferReady', ts, NULL)) AS buffer_available_timestamp,
      max(iif(stage = 'BufferReadyToLatch', ts, NULL)) AS buffer_ready_timestamp,
      coalesce(
        max(iif(stage = 'LatchToSwapEnd', ts, NULL)),
        max(iif(stage = 'LatchToPresentation', ts, NULL))
      ) AS latch_timestamp,
      max(iif(stage = 'SwapEndToPresentationCompositorFrame', ts, NULL)) AS swap_end_timestamp,
      -- Presentation timestamp is the end of
      -- SwapEndToPresentationCompositorFrame (if it exists), the end of
      -- LatchToPresentation or another *ToPresentation substage such as
      -- SwapStartToPresentation (if either exists), or the end of
      -- LatchToSwapEnd (workaround in older Chrome versions).
      coalesce(
        max(iif(stage = 'SwapEndToPresentationCompositorFrame', end_ts, NULL)),
        max(iif(stage = 'LatchToPresentation', end_ts, NULL)),
        max(iif(stage = 'OtherToPresentation', end_ts, NULL)),
        max(iif(stage = 'LatchToSwapEnd', end_ts, NULL))
      ) AS presentation_timestamp
    FROM first_descendants_per_stage
    GROUP BY
      event_latency_id
  )
SELECT
  slice.id,
  slice.name,
  slice.ts,
  slice.dur,
  extract_arg(arg_set_id, 'event_latency.event_latency_id') AS scroll_update_id,
  extract_arg(arg_set_id, 'event_latency.surface_frame_trace_id') AS surface_frame_trace_id,
  extract_arg(arg_set_id, 'event_latency.display_trace_id') AS display_trace_id,
  coalesce(pivoted_stages.is_presented, 0) AS is_presented,
  extract_arg(arg_set_id, 'event_latency.event_type') AS event_type,
  slice.track_id,
  process_track.upid,
  extract_arg(arg_set_id, 'event_latency.vsync_interval_ms') AS vsync_interval_ms,
  extract_arg(arg_set_id, 'event_latency.is_janky_scrolled_frame') AS is_janky_scrolled_frame,
  pivoted_stages.arrived_in_renderer_compositor_ts,
  pivoted_stages.buffer_available_timestamp,
  pivoted_stages.buffer_ready_timestamp,
  pivoted_stages.latch_timestamp,
  pivoted_stages.swap_end_timestamp,
  pivoted_stages.presentation_timestamp
FROM slice
LEFT JOIN process_track
  ON slice.track_id = process_track.id
LEFT JOIN pivoted_stages
  USING (id)
WHERE
  slice.name = 'EventLatency';

-- All scroll-related events (frames) including gesture scroll updates, begins
-- and ends with respective scroll ids and start/end timestamps, regardless of
-- being presented. This includes pinches that were presented. See b/315761896
-- for context on pinches.
CREATE PERFETTO TABLE chrome_gesture_scroll_updates (
  -- Slice Id for the EventLatency scroll event.
  id LONG,
  -- Slice name.
  name STRING,
  -- The start timestamp of the scroll.
  ts TIMESTAMP,
  -- The duration of the scroll.
  dur DURATION,
  -- The id of the scroll update event.
  scroll_update_id LONG,
  -- Whether this input event was presented.
  is_presented BOOL,
  -- EventLatency event type.
  event_type STRING,
  -- Perfetto track this slice is found on.
  track_id LONG,
  -- Unique process ID of the renderer process that emitted this EventLatency
  -- slice. NULL if process track metadata is missing from the trace (e.g.
  -- due to ring-buffer eviction of the `TrackDescriptor`).
  upid JOINID(process.id),
  -- Vsync interval (in milliseconds).
  vsync_interval_ms DOUBLE,
  -- Whether the corresponding frame is janky based on the
  -- Event.ScrollJank.DelayedFramesPercentage.FixedWindow metric. NULL if the v1
  -- metric did not assign jankiness to this EventLatency (e.g.
  -- unpresented/coalesced/non-damaging scroll updates, scroll starts presented
  -- in the same frame, or older Chrome versions).
  is_janky BOOL,
  -- Timestamp when the event arrived in the renderer compositor, or NULL if
  -- unavailable.
  arrived_in_renderer_compositor_ts TIMESTAMP,
  -- Timestamp of the BufferAvailableToBufferReady substage.
  buffer_available_timestamp LONG,
  -- Timestamp of the BufferReadyToLatch substage.
  buffer_ready_timestamp LONG,
  -- Timestamp of the LatchToSwapEnd substage (or LatchToPresentation as a
  -- fallback).
  latch_timestamp LONG,
  -- Timestamp of the SwapEndToPresentationCompositorFrame substage.
  swap_end_timestamp LONG,
  -- Frame presentation timestamp aka the timestamp of the
  -- SwapEndToPresentationCompositorFrame substage.
  -- TODO(b/341047059): temporarily use LatchToSwapEnd as a workaround if
  -- SwapEndToPresentationCompositorFrame is missing due to b/247542163.
  presentation_timestamp LONG,
  -- The id of the scroll.
  scroll_id LONG
) AS
-- To compute scroll id, we partition scroll updates by renderer process
-- (`upid`), order them by their renderer compositor arrival timestamp (falling
-- back to generation timestamp `ts` if unavailable), mark all
-- FIRST_GESTURE_SCROLL_UPDATE events (or the first scroll update in each
-- process) as scroll starts, and compute a per-process scroll index. We then
-- number those per-process scrolls chronologically across all processes. As a
-- result, scrolls across all processes receive globally unique,
-- chronologically ordered IDs.
WITH
  updates_without_scroll_ids AS (
    SELECT
      id,
      name,
      ts,
      dur,
      scroll_update_id,
      is_presented,
      event_type,
      track_id,
      upid,
      vsync_interval_ms,
      is_janky_scrolled_frame AS is_janky,
      arrived_in_renderer_compositor_ts,
      buffer_available_timestamp,
      buffer_ready_timestamp,
      latch_timestamp,
      swap_end_timestamp,
      presentation_timestamp,
      coalesce(upid, -1) AS upid_partition,
      (
        event_type = 'FIRST_GESTURE_SCROLL_UPDATE'
        OR row_number() OVER (
          PARTITION BY coalesce(upid, -1)
          ORDER BY coalesce(arrived_in_renderer_compositor_ts, ts), ts, id
        ) = 1
      ) AS is_first_update_in_scroll
    FROM chrome_event_latencies
    WHERE
      event_type IN ('GESTURE_SCROLL_UPDATE', 'FIRST_GESTURE_SCROLL_UPDATE', 'INERTIAL_GESTURE_SCROLL_UPDATE')
      OR (
        -- Pinches are only relevant if the frame was presented.
        event_type GLOB '*GESTURE_PINCH_UPDATE'
        AND is_presented
      )
  ),
  updates_with_process_scroll_ids AS MATERIALIZED (
    SELECT
      *,
      coalesce(
        sum(cast_int!(is_first_update_in_scroll)) OVER (
          PARTITION BY upid_partition
          ORDER BY coalesce(arrived_in_renderer_compositor_ts, ts), ts, id
          ROWS BETWEEN UNBOUNDED PRECEDING AND CURRENT ROW
        ),
        0
      ) AS process_scroll_id
    FROM updates_without_scroll_ids
  ),
  -- Each (upid_partition, process_scroll_id) group has exactly one row with
  -- `is_first_update_in_scroll` (its first update), so numbering those rows in
  -- the same order assigns globally unique, chronologically ordered scroll IDs.
  global_scroll_ids AS (
    SELECT
      upid_partition,
      process_scroll_id,
      row_number() OVER (
        ORDER BY coalesce(arrived_in_renderer_compositor_ts, ts), ts, id
      ) AS scroll_id
    FROM updates_with_process_scroll_ids
    WHERE
      is_first_update_in_scroll
  )
SELECT
  u.id,
  u.name,
  u.ts,
  u.dur,
  u.scroll_update_id,
  u.is_presented,
  u.event_type,
  u.track_id,
  u.upid,
  u.vsync_interval_ms,
  u.is_janky,
  u.arrived_in_renderer_compositor_ts,
  u.buffer_available_timestamp,
  u.buffer_ready_timestamp,
  u.latch_timestamp,
  u.swap_end_timestamp,
  u.presentation_timestamp,
  g.scroll_id
FROM updates_with_process_scroll_ids AS u
JOIN global_scroll_ids AS g
  USING (upid_partition, process_scroll_id);
