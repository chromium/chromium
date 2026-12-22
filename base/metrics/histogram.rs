// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! **Rust API for recording UMA Histograms.**
//!
//! For readability's sake, callers should qualify functions by module name
//! rather than importing them directly, e.g.
//!
//! ```
//! chromium::import! {
//!     "//base:histogram";
//! }
//!
//! // It's clear we're recording a bool for a histogram, specifically.
//! histogram::record_bool("My.Boolean", true);
//! ```
//!
//! Each `record_*` function looks up the histogram by name on every call,
//! which hashes the name and takes a process-wide lock. That is fine for
//! occasional samples. For code that records repeatedly (loops, per-frame or
//! per-message work), declare a `static` histogram handle instead. It looks
//! up the histogram once and caches it, like the C++ `UMA_HISTOGRAM_*` macros:
//!
//! ```
//! static MESSAGE_SIZE: histogram::CountsHistogram =
//!     histogram::CountsHistogram::counts_1m("My.MessageSize");
//!
//! let message_sizes = [3, 128, 4096];
//! for size in message_sizes {
//!     MESSAGE_SIZE.record(size);
//! }
//! ```
//!
//! Each `record_*` function has a matching handle that records to the same
//! histogram with the same buckets. For example,
//! `CountsHistogram::counts_1m(name)` matches `record_counts_1m(name, ..)` and
//! `TimesHistogram::short_times(name)` matches `record_short_times(name, ..)`.
//! `SparseHistogram::new(name)` matches `record_sparse(name, ..)`.

#[cxx::bridge(namespace = "base::rust")]
mod ffi {
    unsafe extern "C++" {
        include!("base/metrics/histogram_rust_shim.h");

        /// Records the boolean value `sample` for boolean histogram `name`.
        fn record_bool(name: &str, sample: bool);

        /// Records the integer value `sample` (up to `exclusive_max`) for
        /// linear histogram `name`.
        fn record_exact_linear(name: &str, sample: i32, exclusive_max: i32);

        /// Records the value `percent` (which denotes a percentage) to
        /// histogram `name`. `percent` should be a value between 1 and
        /// 100, inclusive; if `percent` is outside that range it is
        /// "clamped" to the nearest valid value.
        fn record_percentage(name: &str, percent: i32);

        /// Records the integer `sample` to sparse histogram `name`.
        fn record_sparse(name: &str, sample: i32);

        /// Records the integer `sample` to count histogram `name` using custom
        /// bucket parameters. `min` should be 1 or greater.
        fn record_custom_counts(
            name: &str,
            sample: i32,
            min: i32,
            exclusive_max: i32,
            buckets: usize,
        );

        /// Records the integer `sample` to count histogram `name` with a
        /// maximum value of 100 (50 buckets).
        fn record_counts_100(name: &str, sample: i32);

        /// Records the integer `sample` to count histogram `name` with a
        /// maximum value of 1,000 (50 buckets).
        fn record_counts_1000(name: &str, sample: i32);

        /// Records the integer `sample` to count histogram `name` with a
        /// maximum value of 10,000 (50 buckets).
        fn record_counts_10000(name: &str, sample: i32);

        /// Records the integer `sample` to count histogram `name` with a
        /// maximum value of 100,000 (50 buckets).
        fn record_counts_100000(name: &str, sample: i32);

        /// Records the integer `sample` to count histogram `name` with a
        /// maximum value of 1,000,000 (50 buckets).
        fn record_counts_1m(name: &str, sample: i32);

        /// Records the integer `sample` to count histogram `name` with a
        /// maximum value of 10,000,000 (50 buckets).
        fn record_counts_10m(name: &str, sample: i32);

        /// Records the memory size `sample_kb` (in kilobytes) to memory
        /// histogram `name`. The valid range is 1,000kb to 500mb (50
        /// buckets).
        fn record_memory_kb(name: &str, sample_kb: i32);

        /// Records the memory size `sample_mb` (in megabytes) to memory
        /// histogram `name`. The valid range is 1mb to 1,000mb (50 buckets).
        fn record_memory_mb(name: &str, sample_mb: i32);

        /// Records the memory size `sample_mb` (in megabytes) to memory
        /// histogram `name`. The valid range is 1mb to 64,000MB (100 buckets).
        fn record_memory_large_mb(name: &str, sample_mb: i32);

        fn record_custom_times(
            name: &str,
            sample_us: i64,
            min_us: i64,
            max_us: i64,
            buckets: usize,
        );
        fn record_short_times(name: &str, sample_us: i64);
        fn record_medium_times(name: &str, sample_us: i64);
        fn record_long_times(name: &str, sample_us: i64);
        fn record_long_times_100(name: &str, sample_us: i64);
        fn record_custom_microseconds_times(
            name: &str,
            sample_us: i64,
            min_us: i64,
            max_us: i64,
            buckets: usize,
        );
        fn record_microseconds_times(name: &str, sample_us: i64);
        fn time_ticks_now_microseconds() -> i64;

        /// A C++ histogram object, used by the cached handles below. Every
        /// `get_*_histogram()` function returns a histogram that lives for the
        /// rest of the process: `StatisticsRecorder` never frees registered
        /// histograms, and the fallback `DummyHistogram` is a never-destroyed
        /// singleton.
        #[namespace = "base"]
        type HistogramBase;

        /// Looks up or creates boolean histogram `name`.
        fn get_boolean_histogram(name: &str) -> &'static HistogramBase;
        /// Looks up or creates sparse histogram `name`.
        fn get_sparse_histogram(name: &str) -> &'static HistogramBase;
        /// Looks up or creates exact linear histogram `name`.
        fn get_exact_linear_histogram(name: &str, exclusive_max: i32) -> &'static HistogramBase;
        /// Looks up or creates count histogram `name`.
        fn get_custom_counts_histogram(
            name: &str,
            min: i32,
            exclusive_max: i32,
            buckets: usize,
        ) -> &'static HistogramBase;
        /// Looks up or creates millisecond-resolution time histogram `name`.
        fn get_custom_times_histogram(
            name: &str,
            min_us: i64,
            max_us: i64,
            buckets: usize,
        ) -> &'static HistogramBase;
        /// Looks up or creates microsecond-resolution time histogram `name`.
        fn get_custom_microseconds_times_histogram(
            name: &str,
            min_us: i64,
            max_us: i64,
            buckets: usize,
        ) -> &'static HistogramBase;
        /// Adds `sample` to `histogram`. Safe to call from any thread.
        fn histogram_add(histogram: &HistogramBase, sample: i32);
        /// Adds a time sample with millisecond granularity. Safe to call from
        /// any thread.
        fn histogram_add_time_milliseconds(histogram: &HistogramBase, sample_us: i64);
        /// Adds a time sample with microsecond granularity. Safe to call from
        /// any thread.
        fn histogram_add_time_microseconds(histogram: &HistogramBase, sample_us: i64);
    }
}

pub use ffi::{
    record_bool, record_counts_100, record_counts_1000, record_counts_10000, record_counts_100000,
    record_counts_10m, record_counts_1m, record_custom_counts, record_exact_linear,
    record_memory_kb, record_memory_large_mb, record_memory_mb, record_percentage, record_sparse,
};

chromium::import! {
    "//base:histogram_enum_macro";
}

pub use histogram_enum_macro::UmaEnum;

use core::marker::PhantomData;
use core::time::Duration;
use std::sync::OnceLock;

/// Trait for an enum that represents the categories for an enumerated
/// histogram.
///
/// Use `#[derive(UmaEnum)]` to automatically implement this for
/// a fieldless enum.
///
/// # Example
/// ```
/// chromium::import! {
///     "//base:histogram";
/// }
/// use histogram::UmaEnum;
///
/// #[derive(Copy, Clone, UmaEnum)]
/// #[repr(i32)]
/// enum MyEnum {
///     First = 0,
///     Second = 1,
/// }
///
/// histogram::record_enum("My.Enumeration", MyEnum::Second);
/// ```
pub trait UmaEnum: Copy {
    /// The maximum valid value of the enum (corresponds to `kMaxValue` in C++).
    const MAX_VALUE: i32;

    /// Converts the enum variant to its `i32` sample representation.
    fn to_sample(self) -> i32;
}

/// Records the enum `sample` to enumerated histogram `name`.
///
/// (`sample` must be an enum type implementing [`UmaEnum`]. Use
/// `#[derive(UmaEnum)]` to implement this for your enum.)
pub fn record_enum<T: UmaEnum>(name: &str, sample: T) {
    // Enumerated histograms are exact linear histograms "under the hood".
    ffi::record_exact_linear(name, enum_sample(sample), T::MAX_VALUE + 1);
}

fn enum_sample<T: UmaEnum>(sample: T) -> i32 {
    let sample_val = sample.to_sample();
    debug_assert!(sample_val >= 0, "Histogram sample {} must be non-negative", sample_val);
    debug_assert!(
        sample_val <= T::MAX_VALUE,
        "Histogram sample {} exceeds MAX_VALUE {}",
        sample_val,
        T::MAX_VALUE
    );
    sample_val
}

fn duration_to_us(duration: core::time::Duration) -> i64 {
    i64::try_from(duration.as_micros()).unwrap_or(i64::MAX)
}

/// Records the elapsed time `sample` to time histogram `name` using custom
/// bucket parameters (millisecond resolution).
pub fn record_custom_times(
    name: &str,
    sample: core::time::Duration,
    min: core::time::Duration,
    max: core::time::Duration,
    buckets: usize,
) {
    ffi::record_custom_times(
        name,
        duration_to_us(sample),
        duration_to_us(min),
        duration_to_us(max),
        buckets,
    );
}

/// Records the elapsed time `sample` to time histogram `name` for short
/// timings up to 10 seconds (50 buckets, millisecond resolution).
pub fn record_short_times(name: &str, sample: core::time::Duration) {
    ffi::record_short_times(name, duration_to_us(sample));
}

/// Records the elapsed time `sample` to time histogram `name` for medium
/// timings up to 3 minutes (50 buckets, millisecond resolution).
pub fn record_medium_times(name: &str, sample: core::time::Duration) {
    ffi::record_medium_times(name, duration_to_us(sample));
}

/// Records the elapsed time `sample` to time histogram `name` for long
/// timings up to 1 hour (50 buckets, millisecond resolution).
pub fn record_long_times(name: &str, sample: core::time::Duration) {
    ffi::record_long_times(name, duration_to_us(sample));
}

/// Records the elapsed time `sample` to time histogram `name` for long
/// timings up to 1 hour (100 buckets, millisecond resolution).
pub fn record_long_times_100(name: &str, sample: core::time::Duration) {
    ffi::record_long_times_100(name, duration_to_us(sample));
}

/// Records the elapsed time `sample` to time histogram `name` using custom
/// bucket parameters (microsecond resolution).
pub fn record_custom_microseconds_times(
    name: &str,
    sample: core::time::Duration,
    min: core::time::Duration,
    max: core::time::Duration,
    buckets: usize,
) {
    ffi::record_custom_microseconds_times(
        name,
        duration_to_us(sample),
        duration_to_us(min),
        duration_to_us(max),
        buckets,
    );
}

/// Records the elapsed time `sample` to high-resolution time histogram `name`
/// from 1 microsecond up to 10 seconds (50 buckets, microsecond resolution).
pub fn record_microseconds_times(name: &str, sample: core::time::Duration) {
    ffi::record_microseconds_times(name, duration_to_us(sample));
}

/// Scoped RAII timer that records the elapsed time of a scope to a
/// histogram upon being dropped.
///
/// Defaults to using [`record_short_times`] (1ms – 10s, 50 buckets), but a
/// custom reporting function or closure can be supplied via
/// [`ScopedHistogramTimer::new_with_reporter`].
///
/// For any given timer, values recorded *outside* the given range get clamped
/// to the underflow/overflow buckets respectively.
///
/// # Examples
/// ```
/// chromium::import! {
///     "//base:histogram";
/// }
///
/// fn do_work() {
///     let _timer = histogram::ScopedHistogramTimer::new("My.FunctionTime");
///     // ... do stuff ...
/// } // Elapsed time is automatically recorded with `record_short_times` when `_timer` drops.
///
/// fn do_microsecond_work() {
///     let _timer = histogram::ScopedHistogramTimer::new_with_reporter(
///         "My.MicrosecondTime",
///         histogram::record_microseconds_times,
///     );
///     // ... do stuff ...
/// }
/// ```
#[must_use = "ScopedHistogramTimer records time when dropped; assign it to a variable or it will drop immediately"]
pub struct ScopedHistogramTimer<'a, F = fn(&str, core::time::Duration)>
where
    F: FnOnce(&str, core::time::Duration),
{
    name: &'a str,
    reporter: Option<F>,
    start_ticks_microseconds: i64,
}

impl<'a> ScopedHistogramTimer<'a, fn(&str, core::time::Duration)> {
    /// Constructs a scoped timer that records elapsed time using
    /// [`record_short_times`].
    pub fn new(name: &'a str) -> Self {
        Self::new_with_reporter(name, record_short_times)
    }
}

impl<'a, F> ScopedHistogramTimer<'a, F>
where
    F: FnOnce(&str, core::time::Duration),
{
    /// Constructs a scoped timer with a custom recording function or closure.
    pub fn new_with_reporter(name: &'a str, reporter: F) -> Self {
        debug_assert!(!name.is_empty(), "Histogram name must not be empty");
        Self {
            name,
            reporter: Some(reporter),
            start_ticks_microseconds: ffi::time_ticks_now_microseconds(),
        }
    }

    /// Returns the elapsed duration since the timer was created.
    pub fn elapsed(&self) -> core::time::Duration {
        let elapsed_microseconds =
            ffi::time_ticks_now_microseconds().saturating_sub(self.start_ticks_microseconds);
        core::time::Duration::from_micros(elapsed_microseconds as u64)
    }

    /// Cancels the timer so that no sample is recorded when it is dropped.
    ///
    /// (This is equivalent to calling mem::forget; doing so is both safe and
    /// will not result in memory leaks.)
    pub fn cancel(mut self) {
        self.reporter = None;
    }
}

impl<'a, F> Drop for ScopedHistogramTimer<'a, F>
where
    F: FnOnce(&str, core::time::Duration),
{
    fn drop(&mut self) {
        if let Some(reporter) = self.reporter.take() {
            let elapsed_microseconds =
                ffi::time_ticks_now_microseconds().saturating_sub(self.start_ticks_microseconds);
            let duration = core::time::Duration::from_micros(elapsed_microseconds as u64);
            reporter(self.name, duration);
        }
    }
}

// SAFETY: Histograms are never freed (see `ffi::HistogramBase`), and recording
// samples is thread-safe: the C++ `UMA_HISTOGRAM_*` macros cache one pointer
// per call site and record to it from any thread (see the comment at the top of
// base/metrics/histogram.h). Every bridge function that takes a
// `&HistogramBase` must stay safe to call concurrently from any thread; today
// those are the `histogram_add*()` functions. `Send` is not needed because Rust
// never owns a `HistogramBase`.
unsafe impl Sync for ffi::HistogramBase {}

/// A C++ histogram that is looked up once and then reused, like the
/// `static std::atomic_uintptr_t` that the C++ `UMA_HISTOGRAM_*` macros keep
/// (see `STATIC_HISTOGRAM_POINTER_BLOCK` in
/// base/metrics/histogram_macros_internal.h).
struct CachedHistogram(OnceLock<&'static ffi::HistogramBase>);

impl CachedHistogram {
    const fn new() -> Self {
        Self(OnceLock::new())
    }

    fn get(
        &self,
        lookup: impl FnOnce() -> &'static ffi::HistogramBase,
    ) -> &'static ffi::HistogramBase {
        self.0.get_or_init(lookup)
    }

    fn record(&self, sample: i32, lookup: impl FnOnce() -> &'static ffi::HistogramBase) {
        ffi::histogram_add(self.get(lookup), sample);
    }
}

// Construction checks. The handle constructors are `const fn`s, so when a
// handle is a `static` these fail at compile time instead of the C++ side
// quietly falling back to a dummy histogram that drops every sample (see
// `Histogram::InspectConstructionArguments()` in base/metrics/histogram.cc).

/// `HistogramBase::kMaxNameLength`.
// TODO(https://crbug.com/597832051): Stop duplicating the C++ constant after
// switching to Crubit.
const MAX_NAME_LENGTH: usize = u16::MAX as usize - 1;

/// `Histogram::kBucketCount_MAX`.
// TODO(https://crbug.com/597832051): Stop duplicating the C++ constant after
// switching to Crubit.
const MAX_BUCKET_COUNT: usize = 1002;

const fn check_name(name: &str) {
    assert!(!name.is_empty(), "histogram name must not be empty");
    assert!(name.len() <= MAX_NAME_LENGTH, "histogram name is longer than kMaxNameLength");
}

/// Checks the range of an exponential histogram. `min` and `max` are in the
/// histogram's sample units.
const fn check_range(min: u128, max: u128, buckets: usize) {
    assert!(min >= 1, "histogram minimum must be at least 1");
    assert!(min < max, "histogram minimum must be less than its maximum");
    assert!(max < i32::MAX as u128, "histogram maximum must be less than i32::MAX");
    assert!(buckets >= 3 && buckets <= MAX_BUCKET_COUNT, "histogram must have 3 to 1002 buckets");
    assert!(buckets as u128 <= max - min + 2, "histogram has more buckets than its range allows");
}

/// Checks the size of an exact linear or enumerated histogram.
const fn check_exclusive_max(exclusive_max: i32) {
    assert!(
        exclusive_max >= 1 && (exclusive_max as usize) < MAX_BUCKET_COUNT,
        "exact linear histogram exclusive_max must be in 1..=1001"
    );
}

/// A boolean histogram that caches its lookup. Records to the same histogram
/// as [`record_bool()`].
///
/// Declare handles as `static`s (see the module docs). A temporary handle
/// repeats the lookup every time it is created, so it saves nothing.
pub struct BooleanHistogram {
    name: &'static str,
    cache: CachedHistogram,
}

impl BooleanHistogram {
    /// Creates a handle for boolean histogram `name`.
    pub const fn new(name: &'static str) -> Self {
        check_name(name);
        Self { name, cache: CachedHistogram::new() }
    }

    /// Records `sample`.
    pub fn record(&self, sample: bool) {
        self.cache.record(i32::from(sample), || ffi::get_boolean_histogram(self.name));
    }
}

/// An exact linear histogram that caches its lookup. Records to the same
/// histogram as [`record_exact_linear()`] or [`record_percentage()`].
///
/// Declare handles as `static`s (see the module docs). A temporary handle
/// repeats the lookup every time it is created, so it saves nothing.
pub struct ExactLinearHistogram {
    name: &'static str,
    exclusive_max: i32,
    cache: CachedHistogram,
}

impl ExactLinearHistogram {
    /// Same buckets as [`record_exact_linear()`]: one bucket per value from 0
    /// to `exclusive_max - 1`, plus an overflow bucket. `exclusive_max` must be
    /// at most 1001.
    pub const fn new(name: &'static str, exclusive_max: i32) -> Self {
        check_name(name);
        check_exclusive_max(exclusive_max);
        Self { name, exclusive_max, cache: CachedHistogram::new() }
    }

    /// Same buckets as [`record_percentage()`].
    pub const fn percentage(name: &'static str) -> Self {
        Self::new(name, 101)
    }

    /// Records `sample`. Values outside the histogram's range go to its
    /// underflow or overflow bucket.
    pub fn record(&self, sample: i32) {
        self.cache
            .record(sample, || ffi::get_exact_linear_histogram(self.name, self.exclusive_max));
    }
}

/// An enumerated histogram that caches its lookup. Records to the same
/// histogram as [`record_enum()`].
///
/// Declare handles as `static`s (see the module docs). A temporary handle
/// repeats the lookup every time it is created, so it saves nothing.
pub struct EnumHistogram<T: UmaEnum> {
    name: &'static str,
    cache: CachedHistogram,
    // `fn(T)` keeps the handle `Send` and `Sync` whatever `T` is.
    _sample: PhantomData<fn(T)>,
}

impl<T: UmaEnum> EnumHistogram<T> {
    /// Creates a handle for enumerated histogram `name`.
    pub const fn new(name: &'static str) -> Self {
        check_name(name);
        // Same limit as `#[derive(UmaEnum)]` and C++
        // `UmaHistogramEnumeration()`.
        // TODO(https://crbug.com/597832051): Avoid hard-coding `1000` and
        // instead reuse `HistogramBase::kBucketCount_MAX` after switching to
        // Crubit.
        assert!(
            T::MAX_VALUE >= 0 && T::MAX_VALUE <= 1000,
            "UmaEnum::MAX_VALUE must be between 0 and 1000 inclusive"
        );
        Self { name, cache: CachedHistogram::new(), _sample: PhantomData }
    }

    /// Records `sample`.
    pub fn record(&self, sample: T) {
        self.cache.record(enum_sample(sample), || {
            ffi::get_exact_linear_histogram(self.name, T::MAX_VALUE + 1)
        });
    }
}

/// A sparse histogram that caches its lookup. Records to the same histogram
/// as [`record_sparse()`], like the C++ `UMA_HISTOGRAM_SPARSE` macro.
///
/// Declare handles as `static`s (see the module docs). A temporary handle
/// repeats the lookup every time it is created, so it saves nothing.
pub struct SparseHistogram {
    name: &'static str,
    cache: CachedHistogram,
}

impl SparseHistogram {
    /// Creates a handle for sparse histogram `name`.
    pub const fn new(name: &'static str) -> Self {
        check_name(name);
        Self { name, cache: CachedHistogram::new() }
    }

    /// Records `sample`.
    pub fn record(&self, sample: i32) {
        self.cache.record(sample, || ffi::get_sparse_histogram(self.name));
    }
}

/// A count histogram that caches its lookup. Records to the same histogram as
/// the matching `record_counts_*()` function or [`record_custom_counts()`].
///
/// Declare handles as `static`s (see the module docs). A temporary handle
/// repeats the lookup every time it is created, so it saves nothing.
pub struct CountsHistogram {
    name: &'static str,
    min: i32,
    exclusive_max: i32,
    buckets: usize,
    cache: CachedHistogram,
}

impl CountsHistogram {
    /// Same buckets as [`record_custom_counts()`]. `min` must be at least 1.
    pub const fn custom(name: &'static str, min: i32, exclusive_max: i32, buckets: usize) -> Self {
        check_name(name);
        assert!(min >= 1, "histogram minimum must be at least 1");
        check_range(min as u128, exclusive_max as u128, buckets);
        Self { name, min, exclusive_max, buckets, cache: CachedHistogram::new() }
    }

    /// Same buckets as [`record_counts_100()`].
    pub const fn counts_100(name: &'static str) -> Self {
        Self::custom(name, 1, 100, 50)
    }

    /// Same buckets as [`record_counts_1000()`].
    pub const fn counts_1000(name: &'static str) -> Self {
        Self::custom(name, 1, 1000, 50)
    }

    /// Same buckets as [`record_counts_10000()`].
    pub const fn counts_10000(name: &'static str) -> Self {
        Self::custom(name, 1, 10_000, 50)
    }

    /// Same buckets as [`record_counts_100000()`].
    pub const fn counts_100000(name: &'static str) -> Self {
        Self::custom(name, 1, 100_000, 50)
    }

    /// Same buckets as [`record_counts_1m()`].
    pub const fn counts_1m(name: &'static str) -> Self {
        Self::custom(name, 1, 1_000_000, 50)
    }

    /// Same buckets as [`record_counts_10m()`].
    pub const fn counts_10m(name: &'static str) -> Self {
        Self::custom(name, 1, 10_000_000, 50)
    }

    /// Records `sample`. Values outside the histogram's range go to its
    /// underflow or overflow bucket.
    pub fn record(&self, sample: i32) {
        self.cache.record(sample, || {
            ffi::get_custom_counts_histogram(self.name, self.min, self.exclusive_max, self.buckets)
        });
    }
}

/// A time histogram with millisecond resolution that caches its lookup.
/// Records to the same histogram as the matching `record_*_times()` function.
///
/// Declare handles as `static`s (see the module docs). A temporary handle
/// repeats the lookup every time it is created, so it saves nothing.
pub struct TimesHistogram {
    name: &'static str,
    min: Duration,
    max: Duration,
    buckets: usize,
    cache: CachedHistogram,
}

impl TimesHistogram {
    /// Same buckets as [`record_custom_times()`]. `min` must be at least 1 ms,
    /// and `max` must be under about 24.8 days (`i32::MAX` milliseconds).
    pub const fn custom(name: &'static str, min: Duration, max: Duration, buckets: usize) -> Self {
        check_name(name);
        check_range(min.as_millis(), max.as_millis(), buckets);
        Self { name, min, max, buckets, cache: CachedHistogram::new() }
    }

    /// Same buckets as [`record_short_times()`]: 1 ms to 10 s.
    pub const fn short_times(name: &'static str) -> Self {
        Self::custom(name, Duration::from_millis(1), Duration::from_secs(10), 50)
    }

    /// Same buckets as [`record_medium_times()`]: 1 ms to 3 minutes.
    pub const fn medium_times(name: &'static str) -> Self {
        Self::custom(name, Duration::from_millis(1), Duration::from_secs(3 * 60), 50)
    }

    /// Same buckets as [`record_long_times()`]: 1 ms to 1 hour.
    pub const fn long_times(name: &'static str) -> Self {
        Self::custom(name, Duration::from_millis(1), Duration::from_secs(60 * 60), 50)
    }

    /// Same buckets as [`record_long_times_100()`]: 1 ms to 1 hour.
    pub const fn long_times_100(name: &'static str) -> Self {
        Self::custom(name, Duration::from_millis(1), Duration::from_secs(60 * 60), 100)
    }

    /// Records `sample`. Values outside the histogram's range go to its
    /// underflow or overflow bucket.
    pub fn record(&self, sample: Duration) {
        let histogram = self.cache.get(|| {
            ffi::get_custom_times_histogram(
                self.name,
                duration_to_us(self.min),
                duration_to_us(self.max),
                self.buckets,
            )
        });
        ffi::histogram_add_time_milliseconds(histogram, duration_to_us(sample));
    }
}

/// A time histogram with microsecond resolution that caches its lookup.
/// Records to the same histogram as [`record_microseconds_times()`] or
/// [`record_custom_microseconds_times()`].
///
/// Declare handles as `static`s (see the module docs). A temporary handle
/// repeats the lookup every time it is created, so it saves nothing.
pub struct MicrosecondsTimesHistogram {
    name: &'static str,
    min: Duration,
    max: Duration,
    buckets: usize,
    cache: CachedHistogram,
}

impl MicrosecondsTimesHistogram {
    /// Same buckets as [`record_microseconds_times()`]: 1 µs to 10 s.
    pub const fn new(name: &'static str) -> Self {
        Self::custom(name, Duration::from_micros(1), Duration::from_secs(10), 50)
    }

    /// Same buckets as [`record_custom_microseconds_times()`]. `min` must be at
    /// least 1 µs, and `max` must be under about 35.8 minutes (`i32::MAX`
    /// microseconds).
    pub const fn custom(name: &'static str, min: Duration, max: Duration, buckets: usize) -> Self {
        check_name(name);
        check_range(min.as_micros(), max.as_micros(), buckets);
        Self { name, min, max, buckets, cache: CachedHistogram::new() }
    }

    /// Records `sample`. Values outside the histogram's range go to its
    /// underflow or overflow bucket.
    pub fn record(&self, sample: Duration) {
        let histogram = self.cache.get(|| {
            ffi::get_custom_microseconds_times_histogram(
                self.name,
                duration_to_us(self.min),
                duration_to_us(self.max),
                self.buckets,
            )
        });
        ffi::histogram_add_time_microseconds(histogram, duration_to_us(sample));
    }
}
