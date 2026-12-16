-- Copyright 2026 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- Finds the timestamps and durations of sub-slices of 'ScrollJankV4' main
-- slices with the given `sub_slice_names`.
--
-- If available (in newer Chrome versions), we associate sub-slices with the
-- main slice based on the `scroll_jank_v4.result_id` argument. Otherwise (in
-- older Chrome versions), we associate sub-slices with the main slice based on
-- the `descendant_slice` operator instead. We prefer the former approach
-- because it's more robust. See below for more details.
--
-- The returned table is guaranteed to contain at most one row for each
-- 'ScrollJankV4' slice ID in `scroll_jank_v4_slice`.
CREATE PERFETTO MACRO _chrome_scroll_jank_v4_sub_slice(
    -- Table which contains slice `id`s and `result_id`s (NULL if not available)
    -- of 'ScrollJankV4' slices.
    scroll_jank_v4_slice TableOrSubquery,
    -- Table of candidate sub-slices with pre-extracted `result_id`s. Empty if
    -- `scroll_jank_v4.result_id` arguments are not available in the trace.
    sub_slices_with_result_id TableOrSubquery,
    -- Table which indicates whether `scroll_jank_v4.result_id` arguments are
    -- available in the trace. Non-empty if they're available. Empty if they're
    -- not available.
    has_result_id TableOrSubquery,
    -- The possible names of the sub-slices to filter for.
    sub_slice_names Expr
)
RETURNS TableOrSubquery AS
(
  WITH
    branches AS (
      -- Main logic (newer Chrome versions): Associate sub-slices with the main
      -- slice based on the `scroll_jank_v4.result_id` argument.
      SELECT
        main_slice.id,
        sub_slice.ts,
        sub_slice.dur
      FROM $scroll_jank_v4_slice AS main_slice
      JOIN $sub_slices_with_result_id AS sub_slice
        ON sub_slice.result_id = main_slice.result_id
        AND sub_slice.id != main_slice.id
        AND sub_slice.name IN $sub_slice_names
      UNION ALL
      -- Fallback logic (older Chrome versions): Associate sub-slices with the
      -- main slice based on the `descendant_slice` operator. This usually
      -- doesn't work for the final instant sub-slice ("Presentation",
      -- "Extrapolated presentation" or "Begin frame") due to
      -- https://github.com/google/perfetto/issues/4880.
      SELECT
        *
      FROM (
        SELECT
          main_slice.id,
          sub_slice.ts,
          sub_slice.dur
        FROM $scroll_jank_v4_slice AS main_slice, descendant_slice(main_slice.id) AS sub_slice
        WHERE
          sub_slice.name IN $sub_slice_names
      )
      WHERE
        NOT EXISTS(
          SELECT
            1
          FROM $has_result_id
        )
    )
  -- Select the first sub-slice for each main slice to avoid double counting
  -- 'ScrollJankV4' slices.
  SELECT
    id,
    min(ts) AS ts,
    -- Note: SQLite documentation guarantees to choose a `dur` from a row that
    -- has `MIN(ts)`. See
    -- https://sqlite.org/lang_select.html#bare_columns_in_an_aggregate_query.
    dur
  FROM branches
  GROUP BY
    id
);

-- Results of the Scroll Jank V4 metric for frames which contain one or more
-- scroll updates.
--
-- See
-- https://docs.google.com/document/d/1AaBvTIf8i-c-WTKkjaL4vyhQMkSdynxo3XEiwpofdeA
-- and `EventLatency.ScrollJankV4Result` in
-- https://source.chromium.org/chromium/chromium/src/+/main:base/tracing/protos/chrome_track_event.proto
-- for more information.
--
-- Available since Chrome 145.0.7573.0 and cherry-picked into 144.0.7559.31.
CREATE PERFETTO TABLE chrome_scroll_jank_v4_results (
  -- Slice ID of the 'ScrollJankV4' slice.
  id ID(slice.id),
  -- Slice name ('ScrollJankV4').
  name STRING,
  -- The timestamp at the start of the slice.
  ts TIMESTAMP,
  -- The duration of the slice.
  dur DURATION,
  -- Perfetto track ID of the 'ScrollJankV4' slice.
  track_id JOINID(track.id),
  -- Unique process ID of the renderer process that emitted the 'ScrollJankV4'
  -- slice. NULL if process track metadata is missing from the trace (e.g.
  -- due to ring-buffer eviction of the `TrackDescriptor`).
  upid JOINID(process.id),
  -- ID of this frame's result.
  result_id LONG,
  -- Whether this frame is janky. True if and only if there's at least one row
  -- with `id` in `chrome_scroll_jank_v4_reasons`. If true, then
  -- `vsyncs_since_previous_frame` must be greater than one.
  is_janky BOOL,
  -- How many VSyncs were between (A) this frame and (B) the previous frame.
  -- If this value is greater than one, then Chrome potentially missed one or
  -- more VSyncs (i.e. might have been able to present this scroll update
  -- earlier). NULL if this frame is the first frame in a scroll.
  vsyncs_since_previous_frame LONG,
  -- The running delivery cut-off based on frames preceding this frame. NULL
  -- if ANY of the following holds:
  --
  --   * This frame is the first frame in a scroll.
  --   * All frames since the beginning of the scroll up to and including the
  --     previous frame have been non-damaging.
  --   * The most recent janky frame was non-damaging and all frames since
  --     then up to and including the previous frame have been non-damaging.
  running_delivery_cutoff DURATION,
  -- The running delivery cut-off adjusted for this frame. NULL if ANY of the
  -- following holds:
  --
  --   * This frame is the first frame in a scroll.
  --   * This frame is non-damaging.
  --   * All frames since the beginning of the scroll up to and including the
  --     previous frame have been non-damaging.
  --   * The most recent janky frame was non-damaging and all frames since
  --     then up to and including the previous frame have been non-damaging.
  --   * `vsyncs_since_previous_frame` is equal to one.
  adjusted_delivery_cutoff DURATION,
  -- The delivery cut-off of this frame. NULL if this frame is non-damaging.
  current_delivery_cutoff DURATION,
  -- Trace ID of the first real scroll update included in this frame. Can be
  -- joined with `chrome_event_latencies.scroll_update_id`. NULL if this frame
  -- contains no real scroll updates.
  real_first_event_latency_id LONG,
  -- The actual generation timestamp of the first real scroll update included
  -- (coalesced) in this frame. NULL if this frame contains no real scroll
  -- updates.
  real_first_input_generation_ts TIMESTAMP,
  -- The actual generation timestamp of the last real scroll update included
  -- (coalesced) in this frame. NULL if this frame contains no real scroll
  -- updates.
  real_last_input_generation_ts TIMESTAMP,
  -- The absolute total raw (unpredicted) delta of all real scroll updates
  -- included in this frame (in pixels). NULL if this frame contains no real
  -- scroll updates.
  real_abs_total_raw_delta_pixels DOUBLE,
  -- The total raw (unpredicted) delta of all real scroll updates included in
  -- this frame (in pixels). NULL if this frame contains no real scroll
  -- updates, or if the trace was recorded before the field was added.
  real_total_raw_delta_pixels DOUBLE,
  -- The maximum absolute raw (unpredicted) delta out of all inertial (fling)
  -- scroll updates included in this frame (in pixels). NULL if there were no
  -- inertial scroll updates in this frame.
  real_max_abs_inertial_raw_delta_pixels DOUBLE,
  -- Trace ID of the first synthetic scroll update included in this frame. Can
  -- be joined with `chrome_event_latencies.scroll_update_id`. NULL if this
  -- frame contains no synthetic scroll updates.
  synthetic_first_event_latency_id LONG,
  -- The generation timestamp of the first synthetic scroll update included
  -- (coalesced) in this frame extrapolated based on the input generation →
  -- begin frame duration of the most recent real scroll update. NULL if ANY of
  -- the following holds:
  --
  --   * This frame contains no synthetic scroll updates.
  --   * This frame is janky (i.e. `is_janky` is true).
  --   * All frames since the beginning of the scroll up to and including the
  --     previous frame have contained only synthetic scroll updates.
  --   * The most recent janky frame contained only synthetic scroll updates and
  --     all frames since then up to and including the previous frame have
  --     contained only synthetic scroll updates.
  synthetic_first_extrapolated_input_generation_ts TIMESTAMP,
  -- The begin frame timestamp of the first synthetic scroll update included
  -- (coalesced) in this frame. NULL if this frame contains no synthetic scroll
  -- updates. If not NULL, it's less than or equal to `begin_frame_ts`.
  synthetic_first_original_begin_frame_ts TIMESTAMP,
  -- Whether any synthetic scroll update included in this frame was generated
  -- from an inertial input (e.g. a fling). NULL if this frame contains no
  -- synthetic scroll updates, or if the trace was recorded before the field was
  -- added.
  synthetic_has_inertial_input BOOL,
  -- Type of the first scroll update in this frame. Possible values:
  --
  --   * 'REAL'
  --   * 'SYNTHETIC_WITH_EXTRAPOLATED_INPUT_GENERATION_TIMESTAMP'
  --   * 'SYNTHETIC_WITHOUT_EXTRAPOLATED_INPUT_GENERATION_TIMESTAMP'
  --
  -- The first scroll update is decided as follows:
  --
  --   * For real scroll updates, we consider their actual input generation
  --     timestamp.
  --   * For synthetic scroll updates, we extrapolate their input generation
  --     timestamp based on the input generation → begin frame duration of the
  --     most recent real scroll update UNLESS ANY of the following holds (in
  --     which case we DON'T extrapolate input generation timestamps for
  --     synthetic scroll updates in this frame):
  --       * This frame is janky.
  --       * All frames since the beginning of the scroll up to and
  --         including the previous frame have contained only synthetic
  --         scroll updates.
  --       * The most recent janky frame contained only synthetic scroll
  --         updates and all frames since then up to and including the
  --         previous frame have contained only synthetic scroll updates.
  --
  -- If, based on the above rules, the scroll update with the earliest input
  -- generation timestamp is a real scroll update, then this frame's type is
  -- 'REAL'. If the scroll update with the earliest input generation timestamp
  -- is a synthetic scroll update, then this frame's type is
  -- 'SYNTHETIC_WITH_EXTRAPOLATED_INPUT_GENERATION_TIMESTAMP'.
  --
  -- If this frame contains only synthetic scroll updates but it wasn't
  -- possible to extrapolate their input generation timestamp (for any of
  -- the reasons listed above), then this frame's type is
  -- 'SYNTHETIC_WITHOUT_EXTRAPOLATED_INPUT_GENERATION_TIMESTAMP'.
  first_scroll_update_type STRING,
  -- Trace ID of the first scroll update included in this frame.
  --
  --   * If `first_scroll_update_type` is 'REAL', then `first_event_latency_id`
  --     is equal to `real_first_event_latency_id`.
  --   * If `first_scroll_update_type` is
  --     'SYNTHETIC_WITH_EXTRAPOLATED_INPUT_GENERATION_TIMESTAMP' or
  --     'SYNTHETIC_WITHOUT_EXTRAPOLATED_INPUT_GENERATION_TIMESTAMP', then
  --     `first_event_latency_id` equal to `synthetic_first_event_latency_id`.
  --
  -- Can be joined with `chrome_event_latencies.scroll_update_id`.
  first_event_latency_id LONG,
  -- The timestamp (in microseconds) of when the scroll begin event which
  -- started the scroll containing this frame's scroll updates arrived in the
  -- renderer compositor. Zero if those updates arrived before any scroll begin.
  -- NULL if the trace was recorded before the field was added.
  --
  -- This value effectively serves as the ID of the scroll that this frame
  -- belongs to and can be joined with `EventLatency.scroll_begin_arrival_us`.
  --
  -- Note: Intentionally typed as `LONG` (in microseconds) rather than
  -- `TIMESTAMP` because it is recorded as a raw integer in Chrome's
  -- `base::TimeTicks` clock domain (`CLOCK_MONOTONIC` on
  -- Android/Linux/ChromeOS/Fuchsia; `CLOCK_BOOTTIME` on macOS/Windows), not
  -- Perfetto's trace-time nanosecond domain (typically `CLOCK_BOOTTIME` on
  -- Android/Linux, which diverges from `CLOCK_MONOTONIC` after suspend). Do not
  -- compare it directly against `TIMESTAMP` columns such as `ts` or
  -- `begin_frame_ts`.
  scroll_begin_arrival_us LONG,
  -- Type of scroll damage in this frame. Possible values:
  --
  --   * 'DAMAGING'
  --   * 'NON_DAMAGING_WITH_EXTRAPOLATED_PRESENTATION_TIMESTAMP'
  --   * 'NON_DAMAGING_WITHOUT_EXTRAPOLATED_PRESENTATION_TIMESTAMP'
  --
  -- A frame F is non-damaging if the following conditions are BOTH true:
  --
  --   1. All scroll updates in F are non-damaging. A scroll update is
  --      non-damaging if it didn't cause a frame update and/or didn't change
  --      the scroll offset.
  --
  --   2. All frames between (both ends exclusive):
  --        a. the last frame presented by Chrome before F and
  --        b. F
  --      are non-damaging.
  --
  -- If this frame is damaging, its type is 'DAMAGING'. If this frame is
  -- non-damaging and its presentation timestamp could be extrapolated based on
  -- the begin frame → presentation duration of the most recent damaging frame,
  -- its type is 'NON_DAMAGING_WITH_EXTRAPOLATED_PRESENTATION_TIMESTAMP'.
  --
  -- If this frame is non-damaging and its presentation timestamp couldn't be
  -- extrapolated for ANY of the reasons below, its type is
  -- 'NON_DAMAGING_WITHOUT_EXTRAPOLATED_PRESENTATION_TIMESTAMP':
  --
  --   * This frame is janky and non-damaging.
  --   * All frames since the beginning of the scroll up to and including this
  --     frame have been non-damaging.
  --   * The most recent janky frame was non-damaging and all frames since
  --     then up to and including the this frame have been non-damaging.
  --
  -- Note: The `first_scroll_update_type` and `damage_type` columns are
  -- orthogonal. The former depends on whether the frame is synthetic (only
  -- contains synthetic scroll updates). The latter depends on whether the
  -- frame is damaging. For example:
  --
  --   * If a frame is synthetic and damaging, it will[1] have an extrapolated
  --     input generation timestamp.
  --   * If a frame is real and non-damaging, it will[1] have an extrapolated
  --     presentation timestamp.
  --   * If a frame is both synthetic and damaging, it will[1] have both
  --     timestamps extrapolated.
  --
  -- [1] As long as there's Chrome past performance to extrapolate based on.
  damage_type STRING,
  -- The VSync interval that was used to evaluate this frame for scroll jank.
  -- See `vsync_interval_type`.
  --
  -- In older Chrome versions (before `vsync_interval_type` was added), this was
  -- always the interval from `BeginFrameArgs`, even when the metric used a
  -- deadline-derived interval from the previous frame.
  vsync_interval DURATION,
  -- The type of the VSync interval that was used to evaluate this frame for
  -- scroll jank. Possible values:
  --
  --   * 'CURRENT_OS_PROVIDED': VSync interval that the OS provided to Chrome
  --     for the current frame (or most recently before the current frame),
  --     used because neither the previous frame nor the current frame had a
  --     deadline-derived VSync interval.
  --   * 'PREVIOUS_DEADLINE_DERIVED': VSync interval which Chrome derived from
  --     possible deadlines for the previous frame, used because only the
  --     previous frame had a deadline-derived VSync interval (but the current
  --     frame did not, which is very unlikely in practice). In Chrome
  --     M154-M160, the previous frame's deadline-derived interval was always
  --     used regardless of the current frame's interval.
  --   * 'CURRENT_DEADLINE_DERIVED': VSync interval which Chrome derived from
  --     possible deadlines for the current frame, used because only the
  --     current frame had a deadline-derived VSync interval (e.g. the first
  --     frame in a scroll).
  --   * 'BOTH_DEADLINE_DERIVED_EQUAL': VSync interval which Chrome derived
  --     from possible deadlines for both the previous and current frames,
  --     which were equal.
  --   * 'BOTH_DEADLINE_DERIVED_PREVIOUS_GREATER': VSync interval which Chrome
  --     derived from possible deadlines for the previous frame, used because
  --     both the previous and current frames had a deadline-derived VSync
  --     interval and the previous frame's was strictly greater (e.g. a refresh
  --     rate increase).
  --   * 'BOTH_DEADLINE_DERIVED_CURRENT_GREATER': VSync interval which Chrome
  --     derived from possible deadlines for the current frame, used because
  --     both the previous and current frames had a deadline-derived VSync
  --     interval and the current frame's was strictly greater (e.g. a refresh
  --     rate decrease).
  --
  -- NULL if the trace was recorded before the field was added.
  vsync_interval_type STRING,
  -- The begin frame timestamp, at which this frame started, according to the
  -- BeginFrameArgs.
  --
  -- In older Chrome versions, this column is incorrectly NULL for frames whose
  -- `damage_type` is
  -- 'NON_DAMAGING_WITHOUT_EXTRAPOLATED_PRESENTATION_TIMESTAMP'.
  begin_frame_ts TIMESTAMP,
  -- The presentation timestamp of the frame.
  --
  --   * If `damage_type` is 'DAMAGING', then `presentation_ts` is the actual
  --     presentation timestamp.
  --   * If `damage_type` is
  --     'NON_DAMAGING_WITH_EXTRAPOLATED_PRESENTATION_TIMESTAMP', then
  --     `presentation_ts` is an extrapolated timestamp based on the begin frame
  --     → presentation duration of the most recent damaging frame.
  --   * If `damage_type` is
  --     'NON_DAMAGING_WITHOUT_EXTRAPOLATED_PRESENTATION_TIMESTAMP', then
  --     `presentation_ts` is NULL.
  --
  -- In older Chrome versions, this column is incorrectly always NULL.
  presentation_ts TIMESTAMP
) AS
WITH
  scroll_jank_v4_slice AS MATERIALIZED (
    SELECT
      slice.id,
      slice.name,
      slice.ts,
      slice.dur,
      slice.track_id,
      process_track.upid,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.result_id') AS result_id,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.is_janky') AS is_janky,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.vsyncs_since_previous_frame') AS vsyncs_since_previous_frame,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.running_delivery_cutoff_us') AS running_delivery_cutoff,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.adjusted_delivery_cutoff_us') AS adjusted_delivery_cutoff,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.current_delivery_cutoff_us') AS current_delivery_cutoff,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.updates.real.first_event_latency_id') AS real_first_event_latency_id,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.updates.real.abs_total_raw_delta_pixels') AS real_abs_total_raw_delta_pixels,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.updates.real.total_raw_delta_pixels') AS real_total_raw_delta_pixels,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.updates.real.max_abs_inertial_raw_delta_pixels') AS real_max_abs_inertial_raw_delta_pixels,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.updates.synthetic.first_event_latency_id') AS synthetic_first_event_latency_id,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.updates.synthetic.has_inertial_input') AS synthetic_has_inertial_input,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.updates.first_scroll_update_type') AS first_scroll_update_type,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.updates.scroll_begin_arrival_us') AS scroll_begin_arrival_us,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.damage_type') AS damage_type,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.vsync_interval_us') AS vsync_interval,
      extract_arg(slice.arg_set_id, 'scroll_jank_v4.vsync_interval_type') AS vsync_interval_type
    FROM slice
    LEFT JOIN process_track
      ON slice.track_id = process_track.id
    WHERE
      slice.name = 'ScrollJankV4'
      -- Filter out argument-less 'ScrollJankV4' slices (emitted by Chrome
      -- 145.0.7565.0 - 145.0.7573.0 before privacy allowlisting) and slices
      -- whose `scroll_jank_v4` args were stripped. `is_janky` has been set
      -- unconditionally on every valid 'ScrollJankV4' slice since day 1, and
      -- `extract_arg` returns NULL when `arg_set_id` is NULL.
      AND extract_arg(slice.arg_set_id, 'scroll_jank_v4.is_janky') IS NOT NULL
  ),
  has_result_id AS MATERIALIZED (
    SELECT
      1
    FROM scroll_jank_v4_slice
    WHERE
      result_id IS NOT NULL
    LIMIT 1
  ),
  -- Scan `slice` once for all relevant sub-slice names and pre-extract
  -- `scroll_jank_v4.result_id` instead of joining `args` and `slice` in
  -- each `_chrome_scroll_jank_v4_sub_slice` invocation below.
  sub_slices_with_result_id AS MATERIALIZED (
    SELECT
      sub_slice.id,
      extract_arg(sub_slice.arg_set_id, 'scroll_jank_v4.result_id') AS result_id,
      sub_slice.name,
      sub_slice.ts,
      sub_slice.dur
    FROM has_result_id
    CROSS JOIN slice AS sub_slice
    WHERE
      /* LINT.IfChange(sub_slice_names) */
      sub_slice.name IN (
        'Real scroll update input generation',
        'Extrapolated first synthetic scroll update input generation',
        'First synthetic scroll update original begin frame',
        'Begin frame',
        'Presentation',
        'Extrapolated presentation'
      )
      /* LINT.ThenChange(:sub_slice_joins) */
      AND result_id IS NOT NULL
  )
SELECT
  scroll_jank_v4_slice.id,
  scroll_jank_v4_slice.name,
  scroll_jank_v4_slice.ts,
  scroll_jank_v4_slice.dur,
  scroll_jank_v4_slice.track_id,
  scroll_jank_v4_slice.upid,
  scroll_jank_v4_slice.result_id,
  scroll_jank_v4_slice.is_janky,
  scroll_jank_v4_slice.vsyncs_since_previous_frame,
  scroll_jank_v4_slice.running_delivery_cutoff,
  scroll_jank_v4_slice.adjusted_delivery_cutoff,
  scroll_jank_v4_slice.current_delivery_cutoff,
  scroll_jank_v4_slice.real_first_event_latency_id,
  real_input_generation_slice.ts AS real_first_input_generation_ts,
  real_input_generation_slice.ts + real_input_generation_slice.dur AS real_last_input_generation_ts,
  coalesce(scroll_jank_v4_slice.real_abs_total_raw_delta_pixels, abs(scroll_jank_v4_slice.real_total_raw_delta_pixels)) AS real_abs_total_raw_delta_pixels,
  scroll_jank_v4_slice.real_total_raw_delta_pixels,
  scroll_jank_v4_slice.real_max_abs_inertial_raw_delta_pixels,
  scroll_jank_v4_slice.synthetic_first_event_latency_id,
  synthetic_first_extrapolated_input_generation_slice.ts AS synthetic_first_extrapolated_input_generation_ts,
  synthetic_first_original_begin_frame_slice.ts AS synthetic_first_original_begin_frame_ts,
  scroll_jank_v4_slice.synthetic_has_inertial_input,
  scroll_jank_v4_slice.first_scroll_update_type,
  CASE scroll_jank_v4_slice.first_scroll_update_type
    WHEN 'REAL'
    THEN real_first_event_latency_id
    WHEN 'SYNTHETIC_WITH_EXTRAPOLATED_INPUT_GENERATION_TIMESTAMP'
    THEN synthetic_first_event_latency_id
    WHEN 'SYNTHETIC_WITHOUT_EXTRAPOLATED_INPUT_GENERATION_TIMESTAMP'
    THEN synthetic_first_event_latency_id
    ELSE coalesce(real_first_event_latency_id, synthetic_first_event_latency_id)
  END AS first_event_latency_id,
  scroll_jank_v4_slice.scroll_begin_arrival_us,
  scroll_jank_v4_slice.damage_type,
  scroll_jank_v4_slice.vsync_interval,
  scroll_jank_v4_slice.vsync_interval_type,
  begin_frame_slice.ts AS begin_frame_ts,
  presentation_slice.ts AS presentation_ts
FROM scroll_jank_v4_slice
/* LINT.IfChange(sub_slice_joins) */
LEFT JOIN _chrome_scroll_jank_v4_sub_slice!(scroll_jank_v4_slice, sub_slices_with_result_id, has_result_id, ('Real scroll update input generation')) AS real_input_generation_slice
  USING (id)
LEFT JOIN _chrome_scroll_jank_v4_sub_slice!(scroll_jank_v4_slice, sub_slices_with_result_id, has_result_id, ('Extrapolated first synthetic scroll update input generation')) AS synthetic_first_extrapolated_input_generation_slice
  USING (id)
LEFT JOIN _chrome_scroll_jank_v4_sub_slice!(scroll_jank_v4_slice, sub_slices_with_result_id, has_result_id, ('First synthetic scroll update original begin frame')) AS synthetic_first_original_begin_frame_slice
  USING (id)
LEFT JOIN _chrome_scroll_jank_v4_sub_slice!(scroll_jank_v4_slice, sub_slices_with_result_id, has_result_id, ('Begin frame')) AS begin_frame_slice
  USING (id)
LEFT JOIN _chrome_scroll_jank_v4_sub_slice!(scroll_jank_v4_slice, sub_slices_with_result_id, has_result_id, ('Presentation', 'Extrapolated presentation')) AS presentation_slice
  USING (id)
/* LINT.ThenChange(:sub_slice_names) */
ORDER BY
  scroll_jank_v4_slice.ts ASC;

-- Reasons why the Scroll Jank V4 metric marked frames as janky.
--
-- A frame might be janky for multiple reasons, so this table might contain
-- multiple rows with the same `id` and distinct `jank_reason`s.
--
-- Available since Chrome 145.0.7573.0 and cherry-picked into 144.0.7559.31.
CREATE PERFETTO TABLE chrome_scroll_jank_v4_reasons (
  -- Slice ID of the 'ScrollJankV4' slice. Can be joined with
  -- `chrome_scroll_jank_v4_results.id`.
  id JOINID(slice.id),
  -- A reason why the frame is janky. Possible values:
  --
  --   * 'MISSED_VSYNC_DUE_TO_DECELERATING_INPUT_FRAME_DELIVERY': Chrome's
  --     input→frame delivery slowed down to the point that it missed one or
  --     more VSyncs.
  --   * 'MISSED_VSYNC_DURING_FAST_SCROLL': Chrome missed one or more VSyncs in
  --     the middle of a fast regular scroll.
  --   * 'MISSED_VSYNC_AT_START_OF_FLING': Chrome missed one or more VSyncs
  --     during the transition from a fast regular scroll to a fling.
  --   * 'MISSED_VSYNC_DURING_FLING': Chrome missed one or more VSyncs in the
  --     middle of a fling.
  jank_reason STRING,
  -- Number of VSyncs that that Chrome missed (for `jank_reason`) before
  -- presenting the first scroll update in the frame. Greater than zero.
  missed_vsyncs LONG
) AS
WITH
  -- Find all 'scroll_jank_v4.missed_vsyncs_per_jank_reason[N]' argument key
  -- prefixes.
  key_prefixes_with_indices AS (
    SELECT DISTINCT
      slice.id,
      arg_set_id,
      substr(args.key, 1, instr(args.key, ']')) AS key_prefix_with_index
    FROM slice
    JOIN args
      USING (arg_set_id)
    WHERE
      slice.name = 'ScrollJankV4'
      -- "[...]" represents a range in a glob pattern, so we must escape "[" as
      -- "[[]" and "]" as "[]]".
      AND args.key GLOB 'scroll_jank_v4.missed_vsyncs_per_jank_reason[[]*[]].*'
  )
SELECT
  id,
  extract_arg(arg_set_id, key_prefix_with_index || '.jank_reason') AS jank_reason,
  extract_arg(arg_set_id, key_prefix_with_index || '.missed_vsyncs') AS missed_vsyncs
FROM key_prefixes_with_indices;
