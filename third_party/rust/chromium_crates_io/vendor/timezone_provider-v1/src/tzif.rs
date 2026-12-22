// Relevant operations:
//
//  - Time Zone Identifiers
//  - AvailableNamedTimeZoneIdentifiers
//  - SystemTimeZoneIdentifier
//  - IsTimeZoneOffsetString
//  - GetNamedTimeZoneEpochNanoseconds
//     - fn(id, isoDateTimeRecord) -> [epochNanoseconds]
//  - GetNamedTimeZoneOffsetNanoseconds
//     - fn(id, epochNanoseconds) -> [offset]

// TODO: Potentially implement a IsoDateTimeRecord type to decouple
// public facing APIs from IsoDateTime

// Could return type be something like [Option<i128>; 2]

// NOTE: tzif data is computed in glibc's `__tzfile_compute` in `tzfile.c`.
//
// Handling the logic here may be incredibly important for full tzif support.

// NOTES:
//
// Transitions to DST (in march) + 1. Empty list between 2:00-3:00.
// Transitions to Std (in nov) -1. Two elements 1:00-2:00 is repeated twice.

// Transition Seconds + (offset diff)
// where
// offset diff = is_dst { dst_off - std_off } else { std_off - dst_off }, i.e. to_offset - from_offset

use std::path::Path;
#[cfg(target_family = "unix")]
use std::path::PathBuf;

use crate::CompiledNormalizer;
use crate::{
    common::{
        DstTransitionInfoForYear, LocalTimeRecordResult, TimeZoneTransitionInfo, TransitionKind,
    },
    provider::EpochNanosecondsAndOffset,
};
use alloc::collections::BTreeMap;
use alloc::string::String;
use alloc::vec::Vec;
use core::cmp::Ordering;
use core::ops::Range;
use core::str;
use std::sync::{RwLock, RwLockReadGuard};

use combine::Parser;

use tzif::{
    self,
    data::{
        posix::PosixTzString,
        time::Seconds,
        tzif::{DataBlock, LocalTimeTypeRecord, TzifData, TzifHeader},
    },
};

use temporal_utils as utils;

use crate::provider::{
    CandidateEpochNanoseconds, GapEntryOffsets, IsoDateTime, NormalizerAndResolver, ResolvedId,
    TimeZoneProviderResult, TimeZoneResolver, TransitionDirection, UtcOffsetSeconds,
};
use crate::{
    TimeZoneProviderError,
    epoch_nanoseconds::{EpochNanoseconds, NS_IN_S, seconds_to_nanoseconds},
};

#[cfg(target_family = "unix")]
const ZONEINFO_DIR: &str = "/usr/share/zoneinfo/";

/// `TZif` stands for Time zone information format is laid out by [RFC 8536][rfc8536] and
/// laid out by the [tzdata manual][tzif-manual]
///
/// To be specific, this representation of `TZif` is solely to extend functionality
/// fo the parsed type from the `tzif` [rust crate][tzif-crate], which has further detail on the
/// layout in Rust.
///
/// `TZif` files are compiled via [`zic`][zic-manual], which offers a variety of options for changing the layout
/// and range of a `TZif`.
///
/// [rfc8536]: https://datatracker.ietf.org/doc/html/rfc8536
/// [tzif-manual]: https://man7.org/linux/man-pages/man5/tzfile.5.html
/// [tzif-crate]: https://docs.rs/tzif/latest/tzif/
/// [zic-manual]: https://man7.org/linux/man-pages/man8/zic.8.html
#[derive(Debug, Clone)]
pub struct Tzif {
    pub header1: TzifHeader,
    pub data_block1: DataBlock,
    pub header2: Option<TzifHeader>,
    pub data_block2: Option<DataBlock>,
    pub footer: Option<PosixTzString>,
}

impl From<TzifData> for Tzif {
    fn from(value: TzifData) -> Self {
        let TzifData {
            header1,
            data_block1,
            header2,
            data_block2,
            footer,
        } = value;

        Self {
            header1,
            data_block1,
            header2,
            data_block2,
            footer,
        }
    }
}

impl Tzif {
    pub fn from_bytes(data: &[u8]) -> TimeZoneProviderResult<Self> {
        let Ok((parse_result, _)) = tzif::parse::tzif::tzif().parse(data) else {
            return Err(TimeZoneProviderError::Assert("Illformed Tzif data."));
        };
        Ok(Self::from(parse_result))
    }

    #[cfg(target_family = "unix")]
    pub fn read_tzif(identifier: &str) -> TimeZoneProviderResult<Self> {
        // Protect from path traversal attacks
        if identifier.starts_with('/') || identifier.contains('.') {
            return Err(TimeZoneProviderError::Range(
                "Ill-formed timezone identifier",
            ));
        }
        let mut path = PathBuf::from(ZONEINFO_DIR);
        path.push(identifier);
        Self::from_path(&path)
    }

    pub fn from_path(path: &Path) -> TimeZoneProviderResult<Self> {
        if !path.exists() {
            return Err(TimeZoneProviderError::Range("Unknown timezone identifier"));
        }
        tzif::parse_tzif_file(path)
            .map(Into::into)
            .map_err(|_| TimeZoneProviderError::Assert("Tzif parsing error"))
    }

    pub fn posix_tz_string(&self) -> Option<&PosixTzString> {
        self.footer.as_ref()
    }

    pub fn get_data_block2(&self) -> TimeZoneProviderResult<&DataBlock> {
        self.data_block2
            .as_ref()
            .ok_or(TimeZoneProviderError::Assert("Only Tzif V2+ is supported."))
    }

    pub fn get(&self, epoch_seconds: &Seconds) -> TimeZoneProviderResult<TimeZoneTransitionInfo> {
        let db = self.get_data_block2()?;

        let result = db.transition_times.binary_search(epoch_seconds);

        match result {
            // The transition time was given. The transition entries *start* at their
            // transition time, so we use the same index
            Ok(idx) => Ok(get_timezone_offset(db, idx)),
            // <https://datatracker.ietf.org/doc/html/rfc8536#section-3.2>
            // If there are no transitions, local time for all timestamps is specified by the TZ
            // string in the footer if present and nonempty; otherwise, it is
            // specified by time type 0.
            Err(_) if db.transition_times.is_empty() => {
                if let Some(posix_tz_string) = self.posix_tz_string() {
                    resolve_posix_tz_string_for_epoch_seconds(posix_tz_string, epoch_seconds.0)
                } else {
                    Ok(TimeZoneTransitionInfo {
                        offset: db
                            .local_time_type_records
                            .first()
                            .copied()
                            .ok_or(TimeZoneProviderError::Assert("Out of transition range"))?
                            .into(),
                        transition_epoch: None,
                    })
                }
            }
            // Our time is before the first transition.
            // Get the first timezone offset
            Err(0) => Ok(get_first_timezone_offset(db)),
            // Our time is after some transition.
            Err(idx) => {
                if db.transition_times.len() <= idx {
                    // The transition time provided is beyond the length of
                    // the available transition time, so the time zone is
                    // resolved with the POSIX tz string.
                    let mut offset = resolve_posix_tz_string_for_epoch_seconds(
                        self.posix_tz_string().ok_or(TimeZoneProviderError::Assert(
                            "No POSIX tz string to resolve with.",
                        ))?,
                        epoch_seconds.0,
                    )?;
                    if offset.transition_epoch.is_none() {
                        offset.transition_epoch = Some(
                            db.transition_times
                                .get(idx - 1)
                                .ok_or(TimeZoneProviderError::Assert("Out of transition range"))?
                                .0,
                        )
                    }
                    return Ok(offset);
                }
                // binary_search returns the insertion index, which is one after the
                // index of the closest lower bound. Fetch that bound.
                Ok(get_timezone_offset(db, idx - 1))
            }
        }
    }

    fn transition_nanoseconds_for_utc_epoch_nanoseconds(
        &self,
        utc_epoch: i128,
    ) -> TimeZoneProviderResult<UtcOffsetSeconds> {
        // Transitions are on whole seconds; floor so that -1 ns falls in second -1, not 0.
        let seconds = utc_epoch.div_euclid(NS_IN_S) as i64;
        self.get(&Seconds(seconds)).map(|t| t.offset)
    }

    // Helper function to call resolve_posix_tz_string
    fn resolve_posix_tz_string(
        &self,
        local_seconds: &Seconds,
    ) -> TimeZoneProviderResult<LocalTimeRecordResult> {
        resolve_posix_tz_string(
            self.posix_tz_string().ok_or(TimeZoneProviderError::Assert(
                "Could not resolve time zone.",
            ))?,
            local_seconds.0,
        )
    }

    pub fn get_time_zone_transition(
        &self,
        epoch_nanoseconds: i128,
        direction: TransitionDirection,
    ) -> TimeZoneProviderResult<Option<EpochNanoseconds>> {
        // First search the tzif data

        let epoch_seconds = Seconds((epoch_nanoseconds / NS_IN_S) as i64);
        // When *exactly* on a transition the spec wants you to
        // get the next one, so it's important to know if we are
        // actually on epoch_seconds or a couple nanoseconds before/after it
        // to handle the exact match case
        let seconds_is_exact = (epoch_nanoseconds % NS_IN_S) == 0;
        let seconds_is_negative = epoch_nanoseconds < 0;
        let db = self.get_data_block2()?;

        let b_search_result = db.transition_times.binary_search(&epoch_seconds);

        let mut transition_idx = match b_search_result {
            Ok(idx) => {
                match (direction, seconds_is_exact, seconds_is_negative) {
                    // If we are N.001 for negative N, the next transition is idx
                    (TransitionDirection::Next, false, true) => idx,
                    // If we are exactly N, or N.001 for positive N, the next transition is idx + 1
                    (TransitionDirection::Next, true, _)
                    | (TransitionDirection::Next, false, false) => idx + 1,
                    // If we are N.001 for positive N, the previous transition the one at idx (= N)
                    (TransitionDirection::Previous, false, false) => idx,
                    // If we are exactly N, or N.0001 for negative N, the previous transition is idx - 1
                    (TransitionDirection::Previous, true, _)
                    | (TransitionDirection::Previous, false, true) => {
                        if let Some(idx) = idx.checked_sub(1) {
                            idx
                        } else {
                            // If we found the first transition, there is no previous one,
                            // return None
                            return Ok(None);
                        }
                    }
                }
            }
            // idx is insertion index here, so it is the index of the closest upper
            // transition
            Err(idx) => match direction {
                TransitionDirection::Next => idx,
                // Special case, we're after the end of the array, we want to make
                // sure we hit the POSIX tz handling and we should not subtract one.
                TransitionDirection::Previous if idx == db.transition_times.len() => idx,
                TransitionDirection::Previous => {
                    // Go one previous
                    if let Some(idx) = idx.checked_sub(1) {
                        idx
                    } else {
                        // If we found the first transition, there is no previous one,
                        // return None
                        return Ok(None);
                    }
                }
            },
        };

        while let Some(tzif_transition) = maybe_get_transition_info(db, transition_idx) {
            // This is not a real transition. Skip it.
            if tzif_transition.prev.utoff == tzif_transition.next.utoff {
                match direction {
                    TransitionDirection::Next => transition_idx += 1,
                    TransitionDirection::Previous if transition_idx == 0 => return Ok(None),
                    TransitionDirection::Previous => transition_idx -= 1,
                }
            } else {
                return Ok(Some(tzif_transition.transition_time.into()));
            }
        }

        // We went past the Tzif transitions. We need to handle the posix string instead.
        let posix_tz_string = self.posix_tz_string().ok_or(TimeZoneProviderError::Assert(
            "Could not resolve time zone.",
        ))?;

        // The last transition in the tzif tables.
        // We should not go back beyond this
        let last_tzif_transition = db.transition_times.last().copied();

        // We need to do a similar backwards iteration to find the last real transition.
        // Do it only when needed, this case will only show up when walking Previous for a date
        // just after the last tzif transition but before the first posix transition.
        let last_real_tzif_transition = || {
            debug_assert!(direction == TransitionDirection::Previous);
            for last_transition_idx in (0..db.transition_times.len()).rev() {
                if let Some(tzif_transition) = maybe_get_transition_info(db, last_transition_idx) {
                    if tzif_transition.prev.utoff == tzif_transition.next.utoff {
                        continue;
                    }
                    return Some(tzif_transition.transition_time);
                }
                break;
            }
            None
        };

        let Some(dst_variant) = &posix_tz_string.dst_info else {
            // There are no further transitions.
            match direction {
                TransitionDirection::Next => return Ok(None),
                TransitionDirection::Previous => {
                    // Go back to the last real tzif transition, if the table holds one.
                    return Ok(last_real_tzif_transition().map(Into::into));
                }
            }
        };

        // Calculate year, but clamp it to the last transition
        // We do not want to try and apply the posix string to earlier years!
        //
        // Antarctica/Troll is an example of a timezone that has a posix string
        // but no meaningful previous transitions.
        let mut epoch_seconds_for_year_calculation = epoch_seconds;
        if let Some(last_tzif_transition) = last_tzif_transition
            && epoch_seconds < last_tzif_transition
        {
            epoch_seconds_for_year_calculation = last_tzif_transition;
        }
        let year = utils::epoch_time_to_iso_year(epoch_seconds_for_year_calculation.0 * 1000);

        let transition_info = DstTransitionInfoForYear::compute(posix_tz_string, dst_variant, year);

        let range = transition_info.transition_range();

        let mut seconds = match direction {
            TransitionDirection::Next => {
                // Inexact seconds in the negative case means that (seconds == foo) is actually
                // seconds < foo
                //
                // This code will likely not actually be hit: the current Tzif database has no
                // entries with DST offset posix strings where the posix string starts
                // before the unix epoch.
                let seconds_is_inexact_for_negative = seconds_is_negative && !seconds_is_exact;
                // The posix string only governs times after the final tzif transition. If we
                // walked off the end of the table (every remaining transition was a no-op),
                // epoch_seconds may still precede it, so search from the later of the two.
                // Otherwise we would return a transition the tzif data already ruled out.
                let (search_from, from_is_inexact_negative) = match last_tzif_transition {
                    Some(last) if last.0 > epoch_seconds.0 => (last.0, false),
                    _ => (epoch_seconds.0, seconds_is_inexact_for_negative),
                };
                // We're before the first transition
                let next = if search_from < range.start
                    || (search_from == range.start && from_is_inexact_negative)
                {
                    range.start
                } else if search_from < range.end
                    || (search_from == range.end && from_is_inexact_negative)
                {
                    // We're between the first and second transition
                    range.end
                } else {
                    // We're after the second transition
                    let transition_info =
                        DstTransitionInfoForYear::compute(posix_tz_string, dst_variant, year + 1);

                    transition_info.transition_range().start
                };
                // The posix rules are only accurate after the final tzif transition, so
                // the first one they predict can restate the offset already in effect.
                // That is not a transition; take the one after it.
                let posix_before_next = if next == range.start {
                    DstTransitionInfoForYear::compute(posix_tz_string, dst_variant, year - 1)
                        .transition_range()
                        .end
                } else {
                    range.start
                };
                let is_first_posix_transition =
                    last_tzif_transition.is_none_or(|last| posix_before_next <= last.0);
                let offset_before = db
                    .transition_times
                    .len()
                    .checked_sub(1)
                    .and_then(|idx| maybe_get_transition_info(db, idx))
                    .map(|t| UtcOffsetSeconds(t.next.utoff.0));
                if is_first_posix_transition
                    && offset_before == Some(transition_info.offset_after(next))
                {
                    if next == range.start {
                        range.end
                    } else {
                        DstTransitionInfoForYear::compute(posix_tz_string, dst_variant, year + 1)
                            .transition_range()
                            .start
                    }
                } else {
                    next
                }
            }
            TransitionDirection::Previous => {
                // Inexact seconds in the positive case means that (seconds == foo) is actually
                // seconds > foo
                let seconds_is_ineexact_for_positive = !seconds_is_negative && !seconds_is_exact;
                // We're after the second transition
                // (note that seconds_is_exact means that epoch_seconds == range.end actually means equality)
                if epoch_seconds.0 > range.end
                    || (epoch_seconds.0 == range.end && seconds_is_ineexact_for_positive)
                {
                    range.end
                } else if epoch_seconds.0 > range.start
                    || (epoch_seconds.0 == range.start && seconds_is_ineexact_for_positive)
                {
                    // We're after the first transition
                    range.start
                } else {
                    // We're before the first transition
                    let transition_info =
                        DstTransitionInfoForYear::compute(posix_tz_string, dst_variant, year - 1);

                    transition_info.transition_range().end
                }
            }
        };

        // Walking Previous can land back inside the tzif range. Next never moves
        // backwards, so this does not apply there.
        let went_back_into_tzif = direction == TransitionDirection::Previous
            && last_tzif_transition.is_some_and(|last| seconds < last.0);
        if went_back_into_tzif {
            // Clamp to the last real transition, if the table holds one.
            let Some(last_real_tzif_transition) = last_real_tzif_transition() else {
                return Ok(None);
            };
            seconds = last_real_tzif_transition.0;
        }

        Ok(Some(EpochNanoseconds::from_seconds(seconds)))
    }

    // For more information, see /docs/TZDB.md
    /// This function determines the Time Zone output for a local epoch
    /// nanoseconds value without an offset.
    ///
    /// Basically, if someone provides a DateTime 2017-11-05T01:30:00,
    /// we have no way of knowing if this value is in DST or STD.
    /// Furthermore, for the above example, this should return 2 time
    /// zones due to there being two 2017-11-05T01:30:00. On the other
    /// side of the transition, the DateTime 2017-03-12T02:30:00 could
    /// be provided. This time does NOT exist due to the +1 jump from
    /// 02:00 -> 03:00 (but of course it does as a nanosecond value).
    pub fn v2_estimate_tz_pair(
        &self,
        local_seconds: &Seconds,
    ) -> TimeZoneProviderResult<LocalTimeRecordResult> {
        // We need to estimate a tz pair.
        // First search the ambiguous seconds.
        let db = self.get_data_block2()?;

        // Note that this search is *approximate*. transition_times
        // is in UTC epoch times, whereas we have a local time.
        //
        // An assumption we make is that this will at worst give us an off-by-one error;
        // transition times should not be less than a day apart.
        let b_search_result = db.transition_times.binary_search(local_seconds);

        let mut estimated_idx = match b_search_result {
            Ok(idx) => idx,
            Err(idx) => idx,
        };
        // If we're either out of bounds or at the last
        // entry, we need to check if we're after it, since if we
        // are we need to use posix_tz_string instead.
        //
        // This includes the last entry (hence `idx + 1`) since our search was approximate.
        if estimated_idx + 1 >= db.transition_times.len() {
            // If we are *well past* the last transition time, we want
            // to use the posix tz string
            let mut use_posix = true;
            if !db.transition_times.is_empty() {
                // In case idx was out of bounds, bring it back in
                estimated_idx = db.transition_times.len() - 1;
                let transition_info = get_transition_info(db, estimated_idx);

                // I'm not fully sure if this is correct.
                // Is the next_offset valid for the last transition time in its
                // vicinity? Probably? It does not seem pleasant to try and do this
                // math using half of the transition info and half of the posix info.
                //
                // TODO(manishearth, nekevss): https://github.com/boa-dev/temporal/issues/469
                if transition_info.transition_time_prev_epoch() > *local_seconds
                    || transition_info.transition_time_next_epoch() > *local_seconds
                {
                    // We're before the transition fully ends; we should resolve
                    // with the regular transition time instead of use_posix
                    use_posix = false;
                }
            }
            if use_posix {
                // The transition time provided is beyond the length of
                // the available transition time, so the time zone is
                // resolved with the POSIX tz string.
                return self.resolve_posix_tz_string(local_seconds);
            }
        }

        debug_assert!(estimated_idx < db.transition_times.len());

        let transition_info = get_transition_info(db, estimated_idx);

        let range = transition_info.offset_range_local();

        if range.contains(local_seconds) {
            return Ok(transition_info.record_for_contains());
        } else if *local_seconds < range.start {
            if estimated_idx == 0 {
                // We're at the beginning, there are no timezones before us
                // So we just return the first offset
                return Ok(LocalTimeRecordResult::Single(transition_info.prev.into()));
            }
            // Otherwise, try the previous offset
            estimated_idx -= 1;
        } else {
            if estimated_idx + 1 == db.transition_times.len() {
                // We're at the end, return posix instead
                return self.resolve_posix_tz_string(local_seconds);
            }
            // Otherwise, try the next offset
            estimated_idx += 1;
        }

        let transition_info = get_transition_info(db, estimated_idx);
        let range = transition_info.offset_range_local();

        if range.contains(local_seconds) {
            Ok(transition_info.record_for_contains())
        } else if *local_seconds < range.start {
            // Note that get_transition_info will correctly fetch the first offset
            // into .prev when working with the first transition.
            Ok(LocalTimeRecordResult::Single(transition_info.prev.into()))
        } else {
            // We're at the end, return posix instead
            if estimated_idx + 1 == db.transition_times.len() {
                return self.resolve_posix_tz_string(local_seconds);
            }
            Ok(LocalTimeRecordResult::Single(transition_info.next.into()))
        }
    }

    /// Given a *local* datetime, return all possible epoch nanosecond values for it
    fn candidate_nanoseconds_for_local_epoch_nanoseconds(
        &self,
        local_datetime: IsoDateTime,
    ) -> TimeZoneProviderResult<CandidateEpochNanoseconds> {
        let epoch_nanos = (local_datetime).as_nanoseconds();
        // Transitions are on whole seconds; floor so that -1 ns falls in second -1, not 0.
        let seconds = epoch_nanos.0.div_euclid(NS_IN_S) as i64;

        let local_time_record_result = self.v2_estimate_tz_pair(&Seconds(seconds))?;
        let result = match local_time_record_result {
            LocalTimeRecordResult::Empty(bounds) => CandidateEpochNanoseconds::Zero(bounds),
            LocalTimeRecordResult::Single(r) => {
                let epoch_ns = EpochNanoseconds::from(epoch_nanos.0 - seconds_to_nanoseconds(r.0));
                CandidateEpochNanoseconds::One(EpochNanosecondsAndOffset {
                    ns: epoch_ns,
                    offset: r,
                })
            }
            LocalTimeRecordResult::Ambiguous { first, second } => {
                let first_epoch_ns =
                    EpochNanoseconds::from(epoch_nanos.0 - seconds_to_nanoseconds(first.0));
                let second_epoch_ns =
                    EpochNanoseconds::from(epoch_nanos.0 - seconds_to_nanoseconds(second.0));
                CandidateEpochNanoseconds::Two([
                    EpochNanosecondsAndOffset {
                        ns: first_epoch_ns,
                        offset: first,
                    },
                    EpochNanosecondsAndOffset {
                        ns: second_epoch_ns,
                        offset: second,
                    },
                ])
            }
        };
        Ok(result)
    }
}

#[inline]
fn get_timezone_offset(db: &DataBlock, idx: usize) -> TimeZoneTransitionInfo {
    // NOTE: Transition type can be empty. If no transition_type exists,
    // then use 0 as the default index of local_time_type_records.
    let offset = db
        .local_time_type_records
        .get(db.transition_types.get(idx).copied().unwrap_or(0));
    debug_assert!(offset.is_some(), "tzif internal invariant violated");
    TimeZoneTransitionInfo {
        transition_epoch: db.transition_times.get(idx).map(|s| s.0),
        offset: offset.copied().unwrap_or_default().into(),
    }
}

#[inline]
fn get_first_timezone_offset(db: &DataBlock) -> TimeZoneTransitionInfo {
    let offset = db.local_time_type_records.first();
    debug_assert!(offset.is_some(), "tzif internal invariant violated");
    TimeZoneTransitionInfo {
        // There was no transition into the first timezone
        transition_epoch: None,
        offset: offset.copied().unwrap_or_default().into(),
    }
}

#[inline]
fn get_local_record(db: &DataBlock, idx: usize) -> LocalTimeTypeRecord {
    // NOTE: Transition type can be empty. If no transition_type exists,
    // then use 0 as the default index of local_time_type_records.
    let idx = db.transition_types.get(idx).copied().unwrap_or(0);

    let get = db.local_time_type_records.get(idx);
    debug_assert!(get.is_some(), "tzif internal invariant violated");
    get.copied().unwrap_or_default()
}

#[inline]
fn get_transition_info(db: &DataBlock, idx: usize) -> TzifTransitionInfo {
    let info = maybe_get_transition_info(db, idx);
    debug_assert!(info.is_some(), "tzif internal invariant violated");
    info.unwrap_or_default()
}

#[inline]
fn maybe_get_transition_info(db: &DataBlock, idx: usize) -> Option<TzifTransitionInfo> {
    let next = get_local_record(db, idx);
    let transition_time = *db.transition_times.get(idx)?;
    let prev = if idx == 0 {
        *db.local_time_type_records.first()?
    } else {
        get_local_record(db, idx - 1)
    };
    Some(TzifTransitionInfo {
        prev,
        next,
        transition_time,
    })
}

/// Information obtained from the tzif file about a transition.
#[derive(Debug, Default)]
struct TzifTransitionInfo {
    /// The time record from before this transition
    prev: LocalTimeTypeRecord,
    /// The time record corresponding to this transition and dates after it
    next: LocalTimeTypeRecord,
    /// The UTC epoch seconds for the transition
    transition_time: Seconds,
}

impl TzifTransitionInfo {
    /// Get the previous offset as a number of seconds from
    /// 1970-01-01 in local time as reckoned by the previous offset
    fn transition_time_prev_epoch(&self) -> Seconds {
        // You always add the UTC offset to get the local time;
        // so a local time in PST (-08:00) will be `utc - 8h`
        self.transition_time + self.prev.utoff
    }
    /// Get the previous offset as a number of seconds from
    /// 1970-01-01 in local time as reckoned by the next offset
    fn transition_time_next_epoch(&self) -> Seconds {
        // You always add the UTC offset to get the local time;
        // so a local time in PST (-08:00) will be `utc - 8h`
        self.transition_time + self.next.utoff
    }

    /// Gets the range of local times where this transition is active
    ///
    /// Note that this will always be start..end, NOT prev..next: if the next
    /// offset is before prev (e.g. for a TransitionKind::Overlap) year,
    /// it will be next..prev.
    ///
    /// You should use .kind() to understand how to interpret this
    fn offset_range_local(&self) -> Range<Seconds> {
        let prev = self.transition_time_prev_epoch();
        let next = self.transition_time_next_epoch();
        match self.kind() {
            TransitionKind::Overlap => next..prev,
            _ => prev..next,
        }
    }

    /// What is the kind of the transition?
    fn kind(&self) -> TransitionKind {
        match self.prev.utoff.cmp(&self.next.utoff) {
            Ordering::Less => TransitionKind::Gap,
            Ordering::Greater => TransitionKind::Overlap,
            Ordering::Equal => TransitionKind::Smooth,
        }
    }

    /// If a time is found to be within self.offset_range_local(),
    /// what is the corresponding LocalTimeRecordResult?
    fn record_for_contains(&self) -> LocalTimeRecordResult {
        match self.kind() {
            TransitionKind::Gap => LocalTimeRecordResult::Empty(GapEntryOffsets {
                offset_before: self.prev.into(),
                offset_after: self.next.into(),
                transition_epoch: self.transition_time.into(),
            }),
            TransitionKind::Overlap => LocalTimeRecordResult::Ambiguous {
                first: self.prev.into(),
                second: self.next.into(),
            },
            TransitionKind::Smooth => LocalTimeRecordResult::Single(self.prev.into()),
        }
    }
}

// NOTE: seconds here are epoch, so they are exact, not wall time.
#[inline]
fn resolve_posix_tz_string_for_epoch_seconds(
    posix_tz_string: &PosixTzString,
    seconds: i64,
) -> TimeZoneProviderResult<TimeZoneTransitionInfo> {
    let Some(dst_variant) = &posix_tz_string.dst_info else {
        // Regardless of the time, there is one variant and we can return it.
        return Ok(TimeZoneTransitionInfo {
            transition_epoch: None,
            offset: UtcOffsetSeconds::from(&posix_tz_string.std_info),
        });
    };

    DstTransitionInfoForYear::resolve_epoch_seconds(seconds, |year| {
        Ok(DstTransitionInfoForYear::compute(
            posix_tz_string,
            dst_variant,
            year,
        ))
    })
}

/// Resolve the footer of a tzif file.
///
/// Seconds are epoch seconds in local time.
#[inline]
fn resolve_posix_tz_string(
    posix_tz_string: &PosixTzString,
    seconds: i64,
) -> TimeZoneProviderResult<LocalTimeRecordResult> {
    let Some(dst) = &posix_tz_string.dst_info else {
        // Regardless of the time, there is one variant and we can return it.
        return Ok(UtcOffsetSeconds::from(&posix_tz_string.std_info).into());
    };

    DstTransitionInfoForYear::resolve_local_seconds(seconds, |year| {
        Ok(DstTransitionInfoForYear::compute(
            posix_tz_string,
            dst,
            year,
        ))
    })
}

/// Timezone provider that uses compiled data.
///
/// This provider includes raw tzdata in the application binary and parses that data into
/// a TZif format, which incurs a runtime cost; however, parsed TZifs are cached, which
/// offsets the runtime cost on repeated requests.
///
/// This will eventually use pure compiled data (<https://github.com/boa-dev/temporal/pull/264>)
pub type CompiledTzdbProvider =
    NormalizerAndResolver<CompiledNormalizer, TzdbResolver<CompiledTzdbResolver>>;

/// Timezone provider that uses filesystem based tzif data.
///
/// This provider parses tzdata into a TZif format, which incurs a runtime cost; however,
/// parsed TZifs are cached, which offsets the runtime cost on repeated requests.
///
/// Important note: the filesystem tzdb is not available on windows; as a result, this provider
/// will fallback to compiled data via `jiff_tzdb`.
///
/// Currently uses jiff_tzdb and performs parsing; will eventually
/// use pure compiled data (<https://github.com/boa-dev/temporal/pull/264>)
pub type FsTzdbProvider = NormalizerAndResolver<CompiledNormalizer, TzdbResolver<FsTzdbResolver>>;

#[derive(Debug, Default)]
struct TzdbCache {
    ids: BTreeMap<String, ResolvedId>,
    entries: Vec<Tzif>,
}

impl TzdbCache {
    fn get(&self, id: ResolvedId) -> TimeZoneProviderResult<&Tzif> {
        self.entries.get(id.0).ok_or(TimeZoneProviderError::Assert(
            "Time zone identifier does not exist.",
        ))
    }
}

/// [`TimeZoneResolver`] that uses compiled data.
///
/// Currently uses jiff_tzdb and performs parsing; will eventually
/// use pure compiled data (<https://github.com/boa-dev/temporal/pull/264>)
#[derive(Debug, Default)]
pub struct TzdbResolver<Kind> {
    cache: RwLock<TzdbCache>,
    kind: Kind,
}

mod sealed {
    pub trait Sealed {}
}
pub trait TzdbResolverBackend: sealed::Sealed {
    /// The intermediate unparsed Tzif data
    type IntermediateTzif<'a>;
    /// Looks up a normalized timezone identifier, returning the identifier as
    /// used in this timezone database and the Tzif bytes data
    fn get<'a, 'b>(
        &'a self,
        normalized_identifier: &'b [u8],
    ) -> TimeZoneProviderResult<(&'b str, Self::IntermediateTzif<'a>)>;

    fn load_tzif<'a>(
        &self,
        intermediate: Self::IntermediateTzif<'a>,
    ) -> TimeZoneProviderResult<Tzif>;
}

#[derive(Debug, Default)]
pub struct CompiledTzdbResolver;

impl sealed::Sealed for CompiledTzdbResolver {}
impl TzdbResolverBackend for CompiledTzdbResolver {
    type IntermediateTzif<'a> = &'a [u8];
    fn get<'a, 'b>(
        &'a self,
        normalized_identifier: &'b [u8],
    ) -> TimeZoneProviderResult<(&'b str, &'a [u8])> {
        let tzdb_val =
            jiff_tzdb::get(str::from_utf8(normalized_identifier).map_err(|_| {
                TimeZoneProviderError::Range("Time zone identifier does not exist.")
            })?);
        let Some((canonical_name, tzif_bytes)) = tzdb_val else {
            return Err(TimeZoneProviderError::Range(
                "Time zone identifier does not exist.",
            ));
        };
        Ok((canonical_name, tzif_bytes))
    }

    fn load_tzif<'a>(
        &self,
        intermediate: Self::IntermediateTzif<'a>,
    ) -> TimeZoneProviderResult<Tzif> {
        Tzif::from_bytes(intermediate)
    }
}

#[derive(Debug, Default)]
pub struct FsTzdbResolver;

impl sealed::Sealed for FsTzdbResolver {}
impl TzdbResolverBackend for FsTzdbResolver {
    #[cfg(target_family = "unix")]
    type IntermediateTzif<'a> = PathBuf;
    #[cfg(any(target_family = "windows", target_family = "wasm"))]
    type IntermediateTzif<'a> = &'a [u8];
    fn get<'a, 'b>(
        &'a self,
        normalized_identifier: &'b [u8],
    ) -> TimeZoneProviderResult<(&'b str, Self::IntermediateTzif<'a>)> {
        let normalized_identifier = str::from_utf8(normalized_identifier)
            .map_err(|_| TimeZoneProviderError::Range("Time zone identifier does not exist."))?;
        #[cfg(target_family = "unix")]
        {
            // Protect from path traversal attacks
            if normalized_identifier.starts_with('/') || normalized_identifier.contains('.') {
                return Err(TimeZoneProviderError::Range(
                    "Ill-formed timezone identifier",
                ));
            }

            let mut path = PathBuf::from(ZONEINFO_DIR);
            path.push(normalized_identifier);
            Ok((normalized_identifier, path))
        }

        #[cfg(any(target_family = "windows", target_family = "wasm"))]
        {
            let Some((canonical_name, data)) = jiff_tzdb::get(normalized_identifier) else {
                return Err(TimeZoneProviderError::Range(
                    "Time zone identifier does not exist.",
                ));
            };
            return Ok((canonical_name, data));
        };
    }

    fn load_tzif<'a>(
        &self,
        intermediate: Self::IntermediateTzif<'a>,
    ) -> TimeZoneProviderResult<Tzif> {
        #[cfg(target_family = "unix")]
        let bytes = std::fs::read(intermediate)
            .map_err(|_| TimeZoneProviderError::Range("Time zone identifier does not exist."))?;
        #[cfg(any(target_family = "windows", target_family = "wasm"))]
        let bytes = intermediate;
        Tzif::from_bytes(&bytes)
    }
}

impl<Kind> TzdbResolver<Kind> {
    fn read_cache(&self) -> TimeZoneProviderResult<RwLockReadGuard<'_, TzdbCache>> {
        self.cache
            .read()
            .map_err(|_| TimeZoneProviderError::Assert("poisoned RWLock"))
    }
}

impl<Kind: TzdbResolverBackend> TimeZoneResolver for TzdbResolver<Kind> {
    fn get_id(&self, normalized_identifier: &[u8]) -> TimeZoneProviderResult<ResolvedId> {
        let (identifier, tzif_intermediate) = self.kind.get(normalized_identifier)?;
        if let Some(&id) = self.read_cache()?.ids.get(identifier) {
            return Ok(id);
        }

        // Load outside the cache write lock, then re-check after acquiring it.
        let tzif = self.kind.load_tzif(tzif_intermediate)?;

        let mut cache = self
            .cache
            .write()
            .map_err(|_| TimeZoneProviderError::Assert("poisoned RWLock"))?;
        if let Some(&id) = cache.ids.get(identifier) {
            return Ok(id);
        }

        let id = ResolvedId(cache.entries.len());
        cache.entries.push(tzif);
        cache.ids.insert(identifier.into(), id);
        Ok(id)
    }

    fn candidate_nanoseconds_for_local_epoch_nanoseconds(
        &self,
        identifier: ResolvedId,
        local_datetime: IsoDateTime,
    ) -> TimeZoneProviderResult<CandidateEpochNanoseconds> {
        self.read_cache()?
            .get(identifier)?
            .candidate_nanoseconds_for_local_epoch_nanoseconds(local_datetime)
    }

    fn transition_nanoseconds_for_utc_epoch_nanoseconds(
        &self,
        identifier: ResolvedId,
        epoch_nanoseconds: i128,
    ) -> TimeZoneProviderResult<UtcOffsetSeconds> {
        self.read_cache()?
            .get(identifier)?
            .transition_nanoseconds_for_utc_epoch_nanoseconds(epoch_nanoseconds)
    }

    #[inline(always)]
    fn get_time_zone_transition(
        &self,
        identifier: ResolvedId,
        epoch_nanoseconds: i128,
        direction: TransitionDirection,
    ) -> TimeZoneProviderResult<Option<EpochNanoseconds>> {
        self.read_cache()?
            .get(identifier)?
            .get_time_zone_transition(epoch_nanoseconds, direction)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::SINGLETON_IANA_NORMALIZER;
    use crate::provider::TimeZoneProvider;
    use tzif::data::time::Seconds;

    fn get_singleton_identifier(id: &str) -> Option<&'static str> {
        let index = SINGLETON_IANA_NORMALIZER.available_id_index.get(id)?;
        SINGLETON_IANA_NORMALIZER.normalized_identifiers.get(index)
    }

    #[test]
    fn test_singleton() {
        let id = get_singleton_identifier("uTc");
        assert_eq!(id, Some("UTC"));
        let id = get_singleton_identifier("EURope/BeRlIn").unwrap();
        assert_eq!(id, "Europe/Berlin");
    }

    #[test]
    fn available_ids() {
        let provider = FsTzdbProvider::default();
        assert!(provider.get(b"uTC").is_ok());
        assert!(provider.get(b"Etc/uTc").is_ok());
        assert!(provider.get(b"AMERIca/CHIcago").is_ok());
    }

    #[test]
    fn exactly_transition_time_after_empty_edge_case() {
        let provider = FsTzdbProvider::default();
        let today = IsoDateTime {
            year: 2017,
            month: 3,
            day: 12,
            hour: 3,
            minute: 0,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };

        let ny = provider.get(b"America/New_York").unwrap();
        let local = provider
            .candidate_nanoseconds_for_local_epoch_nanoseconds(ny, today)
            .unwrap();
        assert_eq!(local.len(), 1);
    }

    #[test]
    fn one_second_before_empty_edge_case() {
        let provider = FsTzdbProvider::default();
        let today = IsoDateTime {
            year: 2017,
            month: 3,
            day: 12,
            hour: 2,
            minute: 59,
            second: 59,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };

        let ny = provider.get(b"America/New_York").unwrap();
        let local = provider
            .candidate_nanoseconds_for_local_epoch_nanoseconds(ny, today)
            .unwrap();
        assert!(local.is_empty());
    }

    #[test]
    fn new_york_empty_test_case() {
        let edge_case = IsoDateTime {
            year: 2017,
            month: 3,
            day: 12,
            hour: 2,
            minute: 30,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let edge_case_seconds = ((edge_case).as_nanoseconds().0 / 1_000_000_000) as i64;

        #[cfg(not(target_os = "windows"))]
        let new_york = Tzif::read_tzif("America/New_York");
        #[cfg(target_os = "windows")]
        let new_york = {
            let (_, data) = jiff_tzdb::get("America/New_York").unwrap();
            Tzif::from_bytes(data)
        };

        assert!(new_york.is_ok());
        let new_york = new_york.unwrap();

        let locals = new_york
            .v2_estimate_tz_pair(&Seconds(edge_case_seconds))
            .unwrap();
        assert!(matches!(locals, LocalTimeRecordResult::Empty(..)));
    }

    #[test]
    fn sydney_empty_test_case() {
        // Australia Daylight savings day
        let today = IsoDateTime {
            year: 2017,
            month: 10,
            day: 1,
            hour: 2,
            minute: 30,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let seconds = ((today).as_nanoseconds().0 / 1_000_000_000) as i64;

        #[cfg(not(target_os = "windows"))]
        let sydney = Tzif::read_tzif("Australia/Sydney");
        #[cfg(target_os = "windows")]
        let sydney = {
            let (_, data) = jiff_tzdb::get("Australia/Sydney").unwrap();
            Tzif::from_bytes(data)
        };

        assert!(sydney.is_ok());
        let sydney = sydney.unwrap();

        let locals = sydney.v2_estimate_tz_pair(&Seconds(seconds)).unwrap();
        assert!(matches!(locals, LocalTimeRecordResult::Empty(..)));
    }

    #[test]
    fn new_york_duplicate_case() {
        // Moves from DST to STD
        let edge_case = IsoDateTime {
            year: 2017,
            month: 11,
            day: 5,
            hour: 1,
            minute: 30,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let edge_case_seconds = ((edge_case).as_nanoseconds().0 / 1_000_000_000) as i64;

        #[cfg(not(target_os = "windows"))]
        let new_york = Tzif::read_tzif("America/New_York");
        #[cfg(target_os = "windows")]
        let new_york = {
            let (_, data) = jiff_tzdb::get("America/New_York").unwrap();
            Tzif::from_bytes(data)
        };

        assert!(new_york.is_ok());
        let new_york = new_york.unwrap();

        let locals = new_york
            .v2_estimate_tz_pair(&Seconds(edge_case_seconds))
            .unwrap();

        assert_eq!(
            locals,
            LocalTimeRecordResult::Ambiguous {
                // DST
                first: UtcOffsetSeconds(-14400),
                // STD
                second: UtcOffsetSeconds(-18000),
            }
        );
    }

    #[test]
    fn sydney_duplicate_case() {
        // Australia Daylight savings day
        // Moves from DST to STD
        let today = IsoDateTime {
            year: 2017,
            month: 4,
            day: 2,
            hour: 2,
            minute: 30,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let seconds = ((today).as_nanoseconds().0 / 1_000_000_000) as i64;

        #[cfg(not(target_os = "windows"))]
        let sydney = Tzif::read_tzif("Australia/Sydney");
        #[cfg(target_os = "windows")]
        let sydney = {
            let (_, data) = jiff_tzdb::get("Australia/Sydney").unwrap();
            Tzif::from_bytes(data)
        };

        assert!(sydney.is_ok());
        let sydney = sydney.unwrap();

        let locals = sydney.v2_estimate_tz_pair(&Seconds(seconds)).unwrap();

        assert_eq!(
            locals,
            LocalTimeRecordResult::Ambiguous {
                // DST
                first: UtcOffsetSeconds(39600),
                // STD
                second: UtcOffsetSeconds(36000),
            }
        );
    }

    #[test]
    fn new_york_duplicate_with_slim_format() {
        let (_, data) = jiff_tzdb::get("America/New_York").unwrap();
        let new_york = Tzif::from_bytes(data);
        assert!(new_york.is_ok());
        let new_york = new_york.unwrap();

        let edge_case = IsoDateTime {
            year: 2017,
            month: 11,
            day: 5,
            hour: 1,
            minute: 30,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let edge_case_seconds = ((edge_case).as_nanoseconds().0 / 1_000_000_000) as i64;

        let locals = new_york
            .v2_estimate_tz_pair(&Seconds(edge_case_seconds))
            .unwrap();

        assert_eq!(
            locals,
            LocalTimeRecordResult::Ambiguous {
                first: UtcOffsetSeconds(-14400),
                second: UtcOffsetSeconds(-18000),
            }
        );
    }

    #[test]
    fn sydney_duplicate_case_with_slim_format() {
        let (_, data) = jiff_tzdb::get("Australia/Sydney").unwrap();
        let sydney = Tzif::from_bytes(data);
        assert!(sydney.is_ok());
        let sydney = sydney.unwrap();

        // Australia Daylight savings day
        let today = IsoDateTime {
            year: 2017,
            month: 4,
            day: 2,
            hour: 2,
            minute: 30,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let seconds = ((today).as_nanoseconds().0 / 1_000_000_000) as i64;

        let locals = sydney.v2_estimate_tz_pair(&Seconds(seconds)).unwrap();

        assert_eq!(
            locals,
            LocalTimeRecordResult::Ambiguous {
                first: UtcOffsetSeconds(39600),
                second: UtcOffsetSeconds(36000),
            }
        );
    }

    // TODO: Determine the validity of this test. Primarily, this test
    // goes beyond the regularly historic limit of transition_times, so
    // even when on a DST boundary the first time zone is returned. The
    // question is whether this behavior is consistent with what would
    // be expected.
    #[test]
    fn before_epoch_northern_hemisphere() {
        let edge_case = IsoDateTime {
            year: 1880,
            month: 11,
            day: 5,
            hour: 1,
            minute: 30,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let edge_case_seconds = ((edge_case).as_nanoseconds().0 / 1_000_000_000) as i64;

        #[cfg(not(target_os = "windows"))]
        let new_york = Tzif::read_tzif("America/New_York");
        #[cfg(target_os = "windows")]
        let new_york = {
            let (_, data) = jiff_tzdb::get("America/New_York").unwrap();
            Tzif::from_bytes(data)
        };

        assert!(new_york.is_ok());
        let new_york = new_york.unwrap();

        let locals = new_york
            .v2_estimate_tz_pair(&Seconds(edge_case_seconds))
            .unwrap();

        assert!(matches!(locals, LocalTimeRecordResult::Single(_)));
    }

    // TODO: Determine the validity of this test. Primarily, this test
    // goes beyond the regularly historic limit of transition_times, so
    // even when on a DST boundary the first time zone is returned. The
    // question is whether this behavior is consistent with what would
    // be expected.
    #[test]
    fn before_epoch_southern_hemisphere() {
        // Australia Daylight savings day
        let today = IsoDateTime {
            year: 1880,
            month: 4,
            day: 2,
            hour: 2,
            minute: 30,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let seconds = ((today).as_nanoseconds().0 / 1_000_000_000) as i64;

        #[cfg(not(target_os = "windows"))]
        let sydney = Tzif::read_tzif("Australia/Sydney");
        #[cfg(target_os = "windows")]
        let sydney = {
            let (_, data) = jiff_tzdb::get("Australia/Sydney").unwrap();
            Tzif::from_bytes(data)
        };

        assert!(sydney.is_ok());
        let sydney = sydney.unwrap();

        let locals = sydney.v2_estimate_tz_pair(&Seconds(seconds)).unwrap();
        assert!(matches!(locals, LocalTimeRecordResult::Single(_)));
    }

    #[test]
    #[cfg(not(target_os = "windows"))]
    fn mwd_transition_epoch() {
        let tzif = Tzif::read_tzif("Europe/Berlin").unwrap();

        let start_dt = IsoDateTime {
            year: 2028,
            month: 3,
            day: 30,
            hour: 6,
            minute: 0,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let start_dt_secs = ((start_dt).as_nanoseconds().0 / 1_000_000_000) as i64;

        let start_seconds = &Seconds(start_dt_secs);

        assert_eq!(
            tzif.get(start_seconds).unwrap().transition_epoch.unwrap(),
            // Sun, Mar 26 at 2:00 am
            1837645200
        );

        let end_dt = IsoDateTime {
            year: 2028,
            month: 10,
            day: 29,
            hour: 6,
            minute: 0,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let end_dt_secs = ((end_dt).as_nanoseconds().0 / 1_000_000_000) as i64;

        let end_seconds = &Seconds(end_dt_secs);

        assert_eq!(
            tzif.get(end_seconds).unwrap().transition_epoch.unwrap(),
            // Sun, Oct 29 at 3:00 am
            1856394000
        );
    }

    #[test]
    fn compiled_mwd_transition_epoch() {
        let tzif = Tzif::from_bytes(CompiledTzdbResolver.get(b"Europe/Berlin").unwrap().1).unwrap();

        let start_dt = IsoDateTime {
            year: 2028,
            month: 3,
            day: 30,
            hour: 6,
            minute: 0,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let start_dt_secs = ((start_dt).as_nanoseconds().0 / 1_000_000_000) as i64;

        let start_seconds = &Seconds(start_dt_secs);

        assert_eq!(
            tzif.get(start_seconds).unwrap().transition_epoch.unwrap(),
            // Sun, Mar 26 at 2:00 am
            1837645200
        );

        let end_dt = IsoDateTime {
            year: 2028,
            month: 10,
            day: 29,
            hour: 6,
            minute: 0,
            second: 0,
            millisecond: 0,
            microsecond: 0,
            nanosecond: 0,
        };
        let end_dt_secs = ((end_dt).as_nanoseconds().0 / 1_000_000_000) as i64;

        let end_seconds = &Seconds(end_dt_secs);

        assert_eq!(
            tzif.get(end_seconds).unwrap().transition_epoch.unwrap(),
            // Sun, Oct 29 at 3:00 am
            1856394000
        );
    }

    // This test mimicks the operations present in `temporal`'s `disambiguate_possible_epoch_nanoseconds`
    #[test]
    fn disambiguate_ambiguous_posix_time() {
        let provider = CompiledTzdbProvider::default();

        fn run_disambiguation_logic(
            before: IsoDateTime,
            after: IsoDateTime,
            id: &str,
            before_offset: i64,
            after_offset: i64,
            provider: &(impl TimeZoneProvider + ?Sized),
        ) {
            let id = provider.get(id.as_bytes()).unwrap();
            let before_possible = provider
                .candidate_nanoseconds_for_local_epoch_nanoseconds(id, before)
                .unwrap();
            assert_eq!(before_possible.len(), 1);

            let after_possible = provider
                .candidate_nanoseconds_for_local_epoch_nanoseconds(id, after)
                .unwrap();
            assert_eq!(after_possible.len(), 1);
            let before_seconds = before_possible.first().unwrap();
            let after_seconds = after_possible.first().unwrap();

            let before_transition = provider
                .transition_nanoseconds_for_utc_epoch_nanoseconds(id, before_seconds.ns.0)
                .unwrap();
            let after_transition = provider
                .transition_nanoseconds_for_utc_epoch_nanoseconds(id, after_seconds.ns.0)
                .unwrap();
            assert_ne!(
                before_transition, after_transition,
                "Transition info must not be the same"
            );
            assert_eq!(after_transition.0, after_offset);
            assert_eq!(before_transition.0, before_offset);
        }

        // Test Northern hemisphere
        let before = IsoDateTime {
            year: 2020,
            month: 3,
            day: 7,
            hour: 23,
            minute: 30,
            second: 0,
            microsecond: 0,
            millisecond: 0,
            nanosecond: 0,
        };
        let after = IsoDateTime {
            year: 2020,
            month: 3,
            day: 8,
            hour: 5,
            minute: 30,
            second: 0,
            microsecond: 0,
            millisecond: 0,
            nanosecond: 0,
        };
        run_disambiguation_logic(
            before,
            after,
            "America/Los_Angeles",
            -28_800,
            -25_200,
            &provider,
        );

        // Test southern hemisphere

        let before = IsoDateTime {
            year: 2020,
            month: 4,
            day: 4,
            hour: 23,
            minute: 30,
            second: 0,
            microsecond: 0,
            millisecond: 0,
            nanosecond: 0,
        };
        let after = IsoDateTime {
            year: 2020,
            month: 4,
            day: 5,
            hour: 5,
            minute: 30,
            second: 0,
            microsecond: 0,
            millisecond: 0,
            nanosecond: 0,
        };
        run_disambiguation_logic(before, after, "Australia/Sydney", 39_600, 36_000, &provider);
    }

    #[test]
    fn concurrent_get_id_returns_consistent_resolved_id() {
        use std::sync::Barrier;

        let zones = [b"America/New_York".as_slice(), b"Asia/Kolkata", b"UTC"];
        for _ in 0..32 {
            let resolver = TzdbResolver::<CompiledTzdbResolver>::default();
            let num_threads = 8;
            let barrier = Barrier::new(num_threads);
            let ids = std::thread::scope(|s| {
                let handles: Vec<_> = (0..num_threads)
                    .map(|_| {
                        s.spawn(|| {
                            barrier.wait();
                            zones
                                .iter()
                                .map(|z| resolver.get_id(z).unwrap())
                                .collect::<Vec<_>>()
                        })
                    })
                    .collect();
                handles
                    .into_iter()
                    .map(|h| h.join().unwrap())
                    .collect::<Vec<_>>()
            });

            for thread_ids in &ids[1..] {
                assert_eq!(thread_ids, &ids[0]);
            }
            let cache = resolver.read_cache().unwrap();
            assert_eq!(cache.entries.len(), zones.len());
            assert_eq!(cache.ids.len(), zones.len());
        }
    }

    #[test]
    fn sub_second_before_epoch_floors_to_previous_second() {
        use alloc::vec;
        use tzif::data::tzif::{DataBlock, LocalTimeTypeRecord, TzifHeader};

        // One transition at epoch second 0: UTC+0 -> UTC+1.
        let header = TzifHeader {
            version: 2,
            isutcnt: 0,
            isstdcnt: 0,
            leapcnt: 0,
            timecnt: 1,
            typecnt: 2,
            charcnt: 0,
        };
        let utoff = |s| LocalTimeTypeRecord {
            utoff: Seconds(s),
            ..Default::default()
        };
        let tzif = Tzif {
            header1: header,
            data_block1: DataBlock::default(),
            header2: Some(header),
            data_block2: Some(DataBlock {
                transition_times: vec![Seconds(0)],
                transition_types: vec![1],
                local_time_type_records: vec![utoff(0), utoff(3600)],
                ..Default::default()
            }),
            footer: None,
        };

        let offset = |ns| {
            tzif.transition_nanoseconds_for_utc_epoch_nanoseconds(ns)
                .unwrap()
                .0
        };
        assert_eq!(offset(-1), 0);
        assert_eq!(offset(0), 3600);

        // Local 1969-12-31T23:59:59.999999999 precedes the [0 s, 3600 s) gap.
        let local = IsoDateTime {
            year: 1969,
            month: 12,
            day: 31,
            hour: 23,
            minute: 59,
            second: 59,
            millisecond: 999,
            microsecond: 999,
            nanosecond: 999,
        };
        let candidates = tzif
            .candidate_nanoseconds_for_local_epoch_nanoseconds(local)
            .unwrap();
        assert_eq!(candidates.len(), 1);
    }
}
