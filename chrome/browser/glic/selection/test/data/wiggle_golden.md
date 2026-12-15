# Wiggle detector goldens

`wiggle_golden.json` holds the outputs of Android's wiggle detection, which
`WiggleDetectorImpl` ports.
`wiggle_detector_impl_golden_unittest.cc` replays every case and checks that
the C++ fires on the same samples with the same accumulated angle.

## Format

`{"cases": [{name, source, samples, levels}]}`, one case per line so diffs stay
readable.

- `samples`: `[t_ms, x_dip, y_dip]` (density 1).
- `levels`: one per mouse sensitivity level 0-3, with `fired` (indices of the
  samples where it fired) and `angles` (the smoothed angle after each sample,
  0 after a fire), rounded to 5 decimals.

## Cases

52 synthetic cases, each at levels 0-3:

- The unit tests' paths: `line`, `zigzag_100_100ms`, `zigzag_100_100ms_x30`,
  `circles_r50_300ms`, `zigzag_pause_at_ends`, `zigzag_100_60ms`,
  `slow_zigzag_88_352ms`, `zigzag_pause_2s`, `zigzag_150_80ms`.
- Edge cases: `same_timestamp_reversals` (no decay, so sums land on the
  thresholds), `waypoint_gap_100ms` / `_101ms`, `exact_min_distance_57` /
  `_39` / `_22` / `_15`, `sub_min_distance_jitter`,
  `very_slow_zigzag_2000ms`, `very_fast_zigzag_20ms`, `diagonal_zigzag`,
  `repeated_and_backwards_timestamps`.
- Large and negative coordinates: `zigzag_100_100ms`, `circles_r50_300ms`,
  `zigzag_150_80ms` and `diagonal_zigzag` moved by (+3300, +1600)
  (`*_far`, around x=3800, y=2100) and by (-2400, 0) (`*_negative`, around
  x=-1900).
- Several detections in one path: `fire_keep_wiggling`,
  `fire_pause_wiggle_again`.
- `random_0` to `random_19`: random walks of 5 segments (wiggles in any
  direction, straight moves, holds, idle gaps, jitter, circles), sample
  intervals of 4-16 ms, from `random.Random(583899691)`.
- `long_session_0`: about 5 minutes (3,845 samples), 60 random segments with
  idle gaps of up to 8 s, from the same generator.

## How it was made

The inputs were run through the original, unmodified Kotlin detector on the
JVM, with stand-ins for its Android imports, and the outputs recorded here.
Only change the values when the Android detector changes, by regenerating them
from it.
