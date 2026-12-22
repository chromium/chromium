//! This module implements the Temporal `TimeZone` and components.

use alloc::string::String;

use ixdtf::records::{MinutePrecisionOffset, TimeZoneRecord, UtcOffsetRecord};
use num_traits::ToPrimitive;

use crate::Sign;
use crate::error::ErrorMessage;
use crate::parsers::{
    FormattableOffset, FormattableTime, Precision, TemporalEncoding, TemporalParser, Utf8, Utf16,
};
use crate::provider::{CandidateEpochNanoseconds, TimeZoneId, TimeZoneProvider};
use crate::{
    TemporalError, TemporalResult, TemporalUnwrap, ZonedDateTime,
    builtins::core::{Instant, duration::normalized::TimeDuration},
    iso::{IsoDate, IsoDateTime, IsoTime},
    options::Disambiguation,
};

use crate::provider::EpochNanosecondsAndOffset;

const NS_IN_S: i64 = 1_000_000_000;
const NS_IN_MIN: i64 = 60_000_000_000;

/// A UTC time zone offset stored in nanoseconds
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct UtcOffset(i64);

impl From<timezone_provider::provider::UtcOffsetSeconds> for UtcOffset {
    fn from(other: timezone_provider::provider::UtcOffsetSeconds) -> Self {
        Self::from_seconds(other.0)
    }
}

impl From<UtcOffset> for timezone_provider::provider::UtcOffsetSeconds {
    fn from(other: UtcOffset) -> Self {
        Self(other.seconds())
    }
}

impl UtcOffset {
    pub(crate) fn from_ixdtf_minute_record(record: MinutePrecisionOffset) -> Self {
        // NOTE: ixdtf parser restricts minute/second to 0..=60
        let minutes = i16::from(record.hour) * 60 + record.minute as i16;
        let minutes = minutes * i16::from(record.sign as i8);
        Self::from_minutes(minutes)
    }
    pub(crate) fn from_ixdtf_record(record: UtcOffsetRecord) -> TemporalResult<Self> {
        let hours = i64::from(record.hour());
        let minutes = 60 * hours + i64::from(record.minute());
        let sign = record.sign() as i64;

        if let Some(second) = record.second() {
            let seconds = 60 * minutes + i64::from(second);

            let mut ns = seconds * NS_IN_S;

            if let Some(frac) = record.fraction() {
                ns += i64::from(
                    frac.to_nanoseconds().ok_or(
                        TemporalError::range()
                            .with_enum(ErrorMessage::FractionalTimeMoreThanNineDigits),
                    )?,
                );
            }

            Ok(Self(ns * sign))
        } else {
            Ok(Self(minutes * sign * NS_IN_MIN))
        }
    }

    /// Converts a UTF-8 encoded string into a `UtcOffset`.
    pub fn from_utf8(source: &[u8]) -> TemporalResult<Self> {
        TemporalParser::<Utf8>::from_utf8(source).parse_utc_offset()
    }

    /// Converts a UTF-16 encoded string into a `UtcOffset`.
    pub fn from_utf16(source: &[u16]) -> TemporalResult<Self> {
        TemporalParser::<Utf16>::from_utf16(source).parse_utc_offset()
    }

    #[allow(clippy::inherent_to_string)]
    pub fn to_string(&self) -> String {
        let sign = if self.0 < 0 {
            Sign::Negative
        } else {
            Sign::Positive
        };
        let nanoseconds_total = self.0.abs();

        let nanosecond = u32::try_from(nanoseconds_total % NS_IN_S).unwrap_or(0);
        let seconds_left = nanoseconds_total / NS_IN_S;

        let second = u8::try_from(seconds_left % 60).unwrap_or(0);
        let minutes_left = seconds_left / 60;

        let minute = u8::try_from(minutes_left % 60).unwrap_or(0);
        let hour = u8::try_from(minutes_left / 60).unwrap_or(0);

        let precision = if nanosecond == 0 && second == 0 {
            Precision::Minute
        } else {
            Precision::Auto
        };
        let formattable_offset = FormattableOffset {
            sign,
            time: FormattableTime {
                hour,
                minute,
                second,
                nanosecond,
                precision,
                include_sep: true,
            },
        };
        formattable_offset.to_string()
    }

    pub fn from_minutes(minutes: i16) -> Self {
        Self(i64::from(minutes) * NS_IN_MIN)
    }

    pub(crate) fn from_seconds(seconds: i64) -> Self {
        Self(seconds * crate::builtins::core::instant::NANOSECONDS_PER_SECOND)
    }

    pub fn minutes(&self) -> i16 {
        i16::try_from(self.0 / NS_IN_MIN).unwrap_or(0)
    }

    pub fn seconds(&self) -> i64 {
        self.0 / NS_IN_S
    }

    pub fn nanoseconds(&self) -> i64 {
        self.0
    }

    pub fn is_sub_minute(&self) -> bool {
        self.0 % NS_IN_MIN != 0
    }

    /// Partial implementation of GetISODateTimeFor for a cached offset
    pub(crate) fn get_iso_datetime_for(&self, instant: &Instant) -> IsoDateTime {
        // 2. Let result be GetISOPartsFromEpoch(ℝ(epochNs)).
        // 3. Return BalanceISODateTime(result.[[ISODate]].[[Year]], result.[[ISODate]].[[Month]], result.[[ISODate]].[[Day]],
        // result.[[Time]].[[Hour]], result.[[Time]].[[Minute]], result.[[Time]].[[Second]], result.[[Time]].[[Millisecond]],
        // result.[[Time]].[[Microsecond]], result.[[Time]].[[Nanosecond]] + offsetNanoseconds).
        IsoDateTime::from_epoch_nanos(instant.epoch_nanoseconds(), self.nanoseconds())
    }
}

impl core::str::FromStr for UtcOffset {
    type Err = TemporalError;
    fn from_str(s: &str) -> Result<Self, Self::Err> {
        Self::from_utf8(s.as_bytes())
    }
}

// TODO: Potentially migrate to Cow<'a, str>
// TODO: There may be an argument to have Offset minutes be a (Cow<'a, str>,, i16) to
// prevent allocations / writing, TBD
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TimeZone {
    IanaIdentifier(TimeZoneId),
    UtcOffset(UtcOffset),
}

impl TimeZone {
    // Create a `TimeZone` from an ixdtf `TimeZoneRecord`.
    #[inline]
    pub(crate) fn from_time_zone_record<T: TemporalEncoding>(
        record: TimeZoneRecord<T>,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<Self> {
        let timezone = match record {
            TimeZoneRecord::Name(name) => {
                let ascii = T::ascii_identifier(name)?;
                TimeZone::IanaIdentifier(provider.get(&ascii)?)
            }
            TimeZoneRecord::Offset(offset_record) => {
                let offset = UtcOffset::from_ixdtf_minute_record(offset_record);
                TimeZone::UtcOffset(offset)
            }
            // TimeZoneRecord is non_exhaustive, but all current branches are matching.
            _ => return Err(TemporalError::assert()),
        };

        Ok(timezone)
    }

    /// Parses a `TimeZone` from a provided `&str`.
    pub fn try_from_identifier_str_with_provider(
        identifier: &str,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<Self> {
        Self::try_from_identifier_encoded::<Utf8>(identifier.as_bytes(), provider)
    }

    /// Parses a `TimeZone` from a provided UTF-16 identifier.
    pub fn try_from_identifier_utf16_with_provider(
        identifier: &[u16],
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<Self> {
        Self::try_from_identifier_encoded::<Utf16>(identifier, provider)
    }

    fn try_from_identifier_encoded<T: TemporalEncoding>(
        identifier: &[T::CodeUnit],
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<Self> {
        TemporalParser::<T>::from_encoded(identifier)
            .parse_time_zone_identifier_with_provider(provider)
    }

    #[cfg(feature = "compiled_data")]
    pub fn try_from_identifier_str(src: &str) -> TemporalResult<Self> {
        Self::try_from_identifier_str_with_provider(src, &*crate::builtins::TZ_PROVIDER)
    }
    /// Parse a `TimeZone` from a `&str`
    ///
    /// This is the equivalent to [`ParseTemporalTimeZoneString`](https://tc39.es/proposal-temporal/#sec-temporal-parsetemporaltimezonestring)
    pub fn try_from_str_with_provider(
        src: &str,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<Self> {
        Self::try_from_encoded::<Utf8>(src.as_bytes(), provider)
    }

    /// Parse a `TimeZone` from a UTF-16 encoded string.
    ///
    /// This is the equivalent to [`ParseTemporalTimeZoneString`](https://tc39.es/proposal-temporal/#sec-temporal-parsetemporaltimezonestring)
    pub fn try_from_utf16_with_provider(
        src: &[u16],
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<Self> {
        Self::try_from_encoded::<Utf16>(src, provider)
    }

    fn try_from_encoded<T: TemporalEncoding>(
        src: &[T::CodeUnit],
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<Self> {
        TemporalParser::<T>::from_encoded(src).parse_time_zone_with_provider(provider)
    }

    #[cfg(feature = "compiled_data")]
    pub fn try_from_str(src: &str) -> TemporalResult<Self> {
        Self::try_from_str_with_provider(src, &*crate::builtins::TZ_PROVIDER)
    }

    #[cfg(feature = "compiled_data")]
    pub fn try_from_utf16(src: &[u16]) -> TemporalResult<Self> {
        Self::try_from_utf16_with_provider(src, &*crate::builtins::TZ_PROVIDER)
    }

    /// Returns the current `TimeZoneSlot`'s identifier.
    pub fn identifier_with_provider(
        &self,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<String> {
        Ok(match self {
            TimeZone::IanaIdentifier(s) => provider.identifier(*s)?.into(),
            TimeZone::UtcOffset(offset) => offset.to_string(),
        })
    }

    /// Returns the current `TimeZoneSlot`'s identifier.
    #[cfg(feature = "compiled_data")]
    pub fn identifier(&self) -> TemporalResult<String> {
        self.identifier_with_provider(&*crate::builtins::TZ_PROVIDER)
    }

    /// Get the primary identifier for this timezone
    pub fn primary_identifier_with_provider(
        &self,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<Self> {
        Ok(match self {
            TimeZone::IanaIdentifier(s) => TimeZone::IanaIdentifier(provider.canonicalized(*s)?),
            TimeZone::UtcOffset(offset) => TimeZone::UtcOffset(*offset),
        })
    }

    /// Get the primary identifier for this timezone
    #[cfg(feature = "compiled_data")]
    pub fn primary_identifier(&self) -> TemporalResult<Self> {
        self.primary_identifier_with_provider(&*crate::builtins::TZ_PROVIDER)
    }

    // TimeZoneEquals, which compares primary identifiers
    pub(crate) fn time_zone_equals_with_provider(
        &self,
        other: &Self,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<bool> {
        Ok(match (self, other) {
            (TimeZone::IanaIdentifier(one), TimeZone::IanaIdentifier(two)) => {
                let one = provider.canonicalized(*one)?;
                let two = provider.canonicalized(*two)?;
                one.normalized == two.normalized
            }
            (&TimeZone::UtcOffset(one), &TimeZone::UtcOffset(two)) => one == two,
            _ => false,
        })
    }

    /// Return an identifier representing `utc`
    #[cfg(feature = "compiled_data")]
    pub fn utc() -> Self {
        Self::utc_with_provider(&*crate::builtins::TZ_PROVIDER)
    }

    /// Get the primary identifier for this timezone
    pub fn utc_with_provider(provider: &(impl TimeZoneProvider + ?Sized)) -> Self {
        Self::IanaIdentifier(provider.get(b"UTC").unwrap_or_default())
    }
}

impl From<&ZonedDateTime> for TimeZone {
    fn from(value: &ZonedDateTime) -> Self {
        *value.time_zone()
    }
}

impl From<UtcOffset> for TimeZone {
    fn from(value: UtcOffset) -> Self {
        Self::UtcOffset(value)
    }
}

impl TimeZone {
    pub(crate) fn get_iso_datetime_for(
        &self,
        instant: &Instant,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<IsoDateTime> {
        // 1. Let offsetNanoseconds be GetOffsetNanosecondsFor(timeZone, epochNs).
        let nanos = self.get_offset_nanos_for(instant.as_i128(), provider)?;
        // 2. Let result be GetISOPartsFromEpoch(ℝ(epochNs)).
        // 3. Return BalanceISODateTime(result.[[ISODate]].[[Year]], result.[[ISODate]].[[Month]], result.[[ISODate]].[[Day]],
        // result.[[Time]].[[Hour]], result.[[Time]].[[Minute]], result.[[Time]].[[Second]], result.[[Time]].[[Millisecond]],
        // result.[[Time]].[[Microsecond]], result.[[Time]].[[Nanosecond]] + offsetNanoseconds).
        Ok(IsoDateTime::from_epoch_nanos(
            instant.epoch_nanoseconds(),
            nanos.to_i64().unwrap_or(0),
        ))
    }

    /// Get the offset for this current `TimeZoneSlot`.
    pub(crate) fn get_offset_nanos_for(
        &self,
        utc_epoch: i128,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<i128> {
        // 1. Let parseResult be ! ParseTimeZoneIdentifier(timeZone).
        match self {
            // 2. If parseResult.[[OffsetMinutes]] is not empty, return parseResult.[[OffsetMinutes]] × (60 × 10**9).
            Self::UtcOffset(offset) => Ok(i128::from(offset.nanoseconds())),
            // 3. Return GetNamedTimeZoneOffsetNanoseconds(parseResult.[[Name]], epochNs).
            Self::IanaIdentifier(identifier) => {
                let offset = provider
                    .transition_nanoseconds_for_utc_epoch_nanoseconds(*identifier, utc_epoch)?;
                Ok(i128::from(offset.0) * 1_000_000_000)
            }
        }
    }

    /// Get the offset for this current `TimeZoneSlot` as a `UtcOffset`
    pub(crate) fn get_utc_offset_for(
        &self,
        utc_epoch: i128,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<UtcOffset> {
        let offset = self.get_offset_nanos_for(utc_epoch, provider)?;
        let offset = i64::try_from(offset).ok().temporal_unwrap()?;
        Ok(UtcOffset(offset))
    }

    pub(crate) fn get_epoch_nanoseconds_for(
        &self,
        local_iso: IsoDateTime,
        disambiguation: Disambiguation,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<EpochNanosecondsAndOffset> {
        // 1. Let possibleEpochNs be ? GetPossibleEpochNanoseconds(timeZone, isoDateTime).
        let possible_nanos = self.get_possible_epoch_ns_for(local_iso, provider)?;
        // 2. Return ? DisambiguatePossibleEpochNanoseconds(possibleEpochNs, timeZone, isoDateTime, disambiguation).
        self.disambiguate_possible_epoch_nanos(possible_nanos, local_iso, disambiguation, provider)
    }

    /// Get the possible `Instant`s for this `TimeZoneSlot`.
    pub(crate) fn get_possible_epoch_ns_for(
        &self,
        local_iso: IsoDateTime,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<CandidateEpochNanoseconds> {
        // 1.Let parseResult be ! ParseTimeZoneIdentifier(timeZone).
        let possible_nanoseconds = match self {
            // 2. If parseResult.[[OffsetMinutes]] is not empty, then
            Self::UtcOffset(offset) => {
                // This routine should not be hit with sub-minute offsets
                //
                // > ...takes arguments timeZone (an available time zone identifier)
                // >
                // > An available time zone identifier is either an available named time zone identifier or an
                // > offset time zone identifier.
                // >
                // > Offset time zone identifiers are compared using the number of minutes represented (not as a String),
                // > and are accepted as input in any the formats specified by UTCOffset[~SubMinutePrecision]
                debug_assert!(
                    !offset.is_sub_minute(),
                    "Called get_possible_epoch_ns_for on a sub-minute-precision offset"
                );
                // a. Let balanced be
                // BalanceISODateTime(isoDateTime.[[ISODate]].[[Year]],
                // isoDateTime.[[ISODate]].[[Month]],
                // isoDateTime.[[ISODate]].[[Day]],
                // isoDateTime.[[Time]].[[Hour]],
                // isoDateTime.[[Time]].[[Minute]] -
                // parseResult.[[OffsetMinutes]],
                // isoDateTime.[[Time]].[[Second]],
                // isoDateTime.[[Time]].[[Millisecond]],
                // isoDateTime.[[Time]].[[Microsecond]],
                // isoDateTime.[[Time]].[[Nanosecond]]).
                let balanced = IsoDateTime::balance(
                    local_iso.date.year,
                    local_iso.date.month.into(),
                    local_iso.date.day.into(),
                    local_iso.time.hour.into(),
                    (i16::from(local_iso.time.minute) - offset.minutes()).into(),
                    local_iso.time.second.into(),
                    local_iso.time.millisecond.into(),
                    local_iso.time.microsecond.into(),
                    local_iso.time.nanosecond.into(),
                );
                // b. Perform ? CheckISODaysRange(balanced.[[ISODate]]).
                balanced.date.is_valid_day_range()?;
                // c. Let epochNanoseconds be GetUTCEpochNanoseconds(balanced).
                let epoch_ns = balanced.as_nanoseconds();
                // d. Let possibleEpochNanoseconds be « epochNanoseconds ».
                CandidateEpochNanoseconds::One(EpochNanosecondsAndOffset {
                    offset: (*offset).into(),
                    ns: epoch_ns,
                })
            }
            // 3. Else,
            Self::IanaIdentifier(identifier) => {
                // a. Let possibleEpochNanoseconds be
                // GetNamedTimeZoneEpochNanoseconds(parseResult.[[Name]],
                // isoDateTime).
                provider.candidate_nanoseconds_for_local_epoch_nanoseconds(
                    *identifier,
                    local_iso.into(),
                )?
            }
        };
        // 4. For each value epochNanoseconds in possibleEpochNanoseconds, do
        // a . If IsValidEpochNanoseconds(epochNanoseconds) is false, throw a RangeError exception.
        for ns in possible_nanoseconds.as_slice() {
            ns.ns.check_validity()?;
        }
        // 5. Return possibleEpochNanoseconds.
        Ok(possible_nanoseconds)
    }
}

impl TimeZone {
    // TODO: This can be optimized by just not using a vec.
    pub(crate) fn disambiguate_possible_epoch_nanos(
        &self,
        nanos: CandidateEpochNanoseconds,
        iso: IsoDateTime,
        disambiguation: Disambiguation,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<EpochNanosecondsAndOffset> {
        // 1. Let n be possibleEpochNs's length.
        let valid_bounds = match nanos {
            // 2. If n = 1, then
            CandidateEpochNanoseconds::One(ns) => {
                // a. Return possibleEpochNs[0].
                return Ok(ns);
            }
            // 3. If n ≠ 0, then
            CandidateEpochNanoseconds::Two([one, two]) => {
                match disambiguation {
                    // a. If disambiguation is earlier or compatible, then
                    // i. Return possibleEpochNs[0].
                    Disambiguation::Compatible | Disambiguation::Earlier => return Ok(one),
                    // b. If disambiguation is later, then
                    // i. Return possibleEpochNs[n - 1].
                    Disambiguation::Later => return Ok(two),
                    // c. Assert: disambiguation is reject.
                    // d. Throw a RangeError exception.
                    Disambiguation::Reject => {
                        return Err(
                            TemporalError::range().with_message("Rejecting ambiguous time zones.")
                        );
                    }
                }
            }
            CandidateEpochNanoseconds::Zero(vb) => vb,
        };

        // 4. Assert: n = 0.
        // 5. If disambiguation is reject, then
        if disambiguation == Disambiguation::Reject {
            // a. Throw a RangeError exception.
            return Err(TemporalError::range().with_message("Rejecting ambiguous time zones."));
        }

        // Instead of calculating the latest/earliest possible ISO datetime record,
        // the GapEntryOffsets from CandidateEpochNanoseconds::Zero already has
        // the offsets before and after the gap transition. We can use that directly,
        // instead of doing a bunch of additional work.
        //
        // 6. Let before be the latest possible ISO Date-Time Record for
        //    which CompareISODateTime(before, isoDateTime) = -1 and !
        //    GetPossibleEpochNanoseconds(timeZone, before) is not
        //    empty.
        // 7. Let after be the earliest possible ISO Date-Time Record
        //    for which CompareISODateTime(after, isoDateTime) = 1 and !
        // 8. Let beforePossible be !
        //    GetPossibleEpochNanoseconds(timeZone, before).
        // 9. Assert: beforePossible's length is 1.
        // 10. Let afterPossible be !
        //     GetPossibleEpochNanoseconds(timeZone, after).
        // 11. Assert: afterPossible's length is 1.

        // 12. Let offsetBefore be GetOffsetNanosecondsFor(timeZone,
        //     beforePossible[0]).
        let offset_before = valid_bounds.offset_before;
        // 13. Let offsetAfter be GetOffsetNanosecondsFor(timeZone,
        //     afterPossible[0]).
        let offset_after = valid_bounds.offset_after;
        // 14. Let nanoseconds be offsetAfter - offsetBefore.
        let seconds = offset_after.0 - offset_before.0;
        let nanoseconds = seconds as i128 * 1_000_000_000;
        // 15. Assert: abs(nanoseconds) ≤ nsPerDay.
        // 16. If disambiguation is earlier, then
        if disambiguation == Disambiguation::Earlier {
            // a. Let timeDuration be TimeDurationFromComponents(0, 0, 0, 0, 0, -nanoseconds).
            let time_duration = TimeDuration(-nanoseconds);
            // b. Let earlierTime be AddTime(isoDateTime.[[Time]], timeDuration).
            let earlier_time = iso.time.add(time_duration);
            // c. Let earlierDate be BalanceISODate(isoDateTime.[[ISODate]].[[Year]],
            // isoDateTime.[[ISODate]].[[Month]],
            // isoDateTime.[[ISODate]].[[Day]] + earlierTime.[[Days]]).
            let earlier_date = IsoDate::try_balance(
                iso.date.year,
                iso.date.month.into(),
                i64::from(iso.date.day) + earlier_time.0,
            )?;

            // d. Let earlierDateTime be
            // CombineISODateAndTimeRecord(earlierDate, earlierTime).
            let earlier = IsoDateTime::new_unchecked(earlier_date, earlier_time.1);
            // e. Set possibleEpochNs to ? GetPossibleEpochNanoseconds(timeZone, earlierDateTime).
            let possible = self.get_possible_epoch_ns_for(earlier, provider)?;
            // f. Assert: possibleEpochNs is not empty.
            // g. Return possibleEpochNs[0].
            return possible.first().temporal_unwrap();
        }
        // 17. Assert: disambiguation is compatible or later.
        // 18. Let timeDuration be TimeDurationFromComponents(0, 0, 0, 0, 0, nanoseconds).
        let time_duration = TimeDuration(nanoseconds);
        // 19. Let laterTime be AddTime(isoDateTime.[[Time]], timeDuration).
        let later_time = iso.time.add(time_duration);
        // 20. Let laterDate be BalanceISODate(isoDateTime.[[ISODate]].[[Year]],
        // isoDateTime.[[ISODate]].[[Month]], isoDateTime.[[ISODate]].[[Day]] + laterTime.[[Days]]).
        let later_date = IsoDate::try_balance(
            iso.date.year,
            iso.date.month.into(),
            i64::from(iso.date.day) + later_time.0,
        )?;
        // 21. Let laterDateTime be CombineISODateAndTimeRecord(laterDate, laterTime).
        let later = IsoDateTime::new_unchecked(later_date, later_time.1);
        // 22. Set possibleEpochNs to ? GetPossibleEpochNanoseconds(timeZone, laterDateTime).
        let possible = self.get_possible_epoch_ns_for(later, provider)?;
        // 23. Set n to possibleEpochNs's length.
        // 24. Assert: n ≠ 0.
        // 25. Return possibleEpochNs[n - 1].
        possible.last().temporal_unwrap()
    }

    pub(crate) fn get_start_of_day(
        &self,
        iso_date: &IsoDate,
        provider: &(impl TimeZoneProvider + ?Sized),
    ) -> TemporalResult<EpochNanosecondsAndOffset> {
        // 1. Let isoDateTime be CombineISODateAndTimeRecord(isoDate, MidnightTimeRecord()).
        let iso = IsoDateTime::new_unchecked(*iso_date, IsoTime::default());
        // 2. Let possibleEpochNs be ? GetPossibleEpochNanoseconds(timeZone, isoDateTime).
        let possible_nanos = self.get_possible_epoch_ns_for(iso, provider)?;
        // 3. If possibleEpochNs is not empty, return possibleEpochNs[0].
        let gap = match possible_nanos {
            CandidateEpochNanoseconds::One(first) | CandidateEpochNanoseconds::Two([first, _]) => {
                return Ok(first);
            }
            CandidateEpochNanoseconds::Zero(gap) => gap,
        };
        // 5. Let possibleEpochNsAfter be GetNamedTimeZoneEpochNanoseconds(timeZone, isoDateTimeAfter), where
        // isoDateTimeAfter is the ISO Date-Time Record for which ! DifferenceISODateTime(isoDateTime,
        // isoDateTimeAfter, "iso8601", hour).[[Time]] is the smallest possible value > 0 for which
        // possibleEpochNsAfter is not empty (i.e., isoDateTimeAfter represents the first local time
        // after the transition).

        // For a gap entry, possibleEpochNsAfter will just be the transition time. We don't
        // actually need to calculate an isoDateTimeAfter and do all that rigmarole; we already
        // know the transition time.

        // 6. Assert: possibleEpochNsAfter's length = 1.
        // 7. Return possibleEpochNsAfter[0].

        Ok(EpochNanosecondsAndOffset {
            offset: gap.offset_after,
            ns: gap.transition_epoch,
        })
    }
}

#[cfg(test)]
mod tests {
    #[cfg(feature = "compiled_data")]
    use super::TimeZone;

    #[test]
    #[cfg(feature = "compiled_data")]
    fn from_and_to_string() {
        let src = "+09:30";
        let tz = TimeZone::try_from_identifier_str(src).unwrap();
        assert_eq!(tz.identifier().unwrap(), src);

        let src = "-09:30";
        let tz = TimeZone::try_from_identifier_str(src).unwrap();
        assert_eq!(tz.identifier().unwrap(), src);

        let src = "-12:30";
        let tz = TimeZone::try_from_identifier_str(src).unwrap();
        assert_eq!(tz.identifier().unwrap(), src);

        let src = "America/New_York";
        let tz = TimeZone::try_from_identifier_str(src).unwrap();
        assert_eq!(tz.identifier().unwrap(), src);
    }

    #[test]
    #[cfg(feature = "compiled_data")]
    fn from_utf16_matches_from_str() {
        for src in ["+09:30", "America/New_York", "Asia/Kolkata"] {
            let utf16: alloc::vec::Vec<u16> = src.encode_utf16().collect();
            assert_eq!(
                TimeZone::try_from_str(src),
                TimeZone::try_from_utf16(&utf16)
            );
        }
    }

    #[test]
    #[cfg(feature = "compiled_data")]
    fn nonexistent_iana_identifier_not_reparsed_as_time() {
        use crate::parsers::{TemporalParser, Utf8, Utf16};

        for src in [
            "T0959-1918",
            "t0959-1918",
            "T09+01",
            "T095900.123-0500",
            "T1200Z",
        ] {
            let utf16: alloc::vec::Vec<u16> = src.encode_utf16().collect();
            assert!(TimeZone::try_from_str(src).is_err(), "{src}");
            assert!(TimeZone::try_from_utf16(&utf16).is_err(), "{src}");
            assert!(
                TemporalParser::<Utf8>::from_utf8(src.as_bytes())
                    .parse_time_zone()
                    .is_err(),
                "{src}"
            );
            assert!(
                TemporalParser::<Utf16>::from_utf16(&utf16)
                    .parse_time_zone()
                    .is_err(),
                "{src}"
            );
        }

        for src in ["T09:59-19:18", "0959-1918", "2020-01-01T09:59-19:18"] {
            let utf16: alloc::vec::Vec<u16> = src.encode_utf16().collect();
            assert_eq!(
                TimeZone::try_from_str(src).unwrap().identifier().unwrap(),
                "-19:18",
                "{src}"
            );
            assert_eq!(
                TimeZone::try_from_utf16(&utf16)
                    .unwrap()
                    .identifier()
                    .unwrap(),
                "-19:18",
                "{src}"
            );
        }
    }

    #[test]
    #[cfg(feature = "compiled_data")]
    fn annotated_time_rejects_utc_designator_in_time_zone_parsing() {
        for src in [
            "12:00Z",
            "T12:00Z",
            "12:00Z[UTC]",
            "T12:00Z[America/New_York]",
        ] {
            let utf16: alloc::vec::Vec<u16> = src.encode_utf16().collect();
            assert!(TimeZone::try_from_str(src).is_err(), "{src}");
            assert!(TimeZone::try_from_utf16(&utf16).is_err(), "{src}");
        }

        for (src, expected) in [
            ("2020-01-01T12:00Z", "UTC"),
            ("2020-01-01T12:00Z[America/New_York]", "America/New_York"),
            ("T12:00+02:00", "+02:00"),
        ] {
            let utf16: alloc::vec::Vec<u16> = src.encode_utf16().collect();
            assert_eq!(
                TimeZone::try_from_str(src).unwrap().identifier().unwrap(),
                expected,
                "{src}"
            );
            assert_eq!(
                TimeZone::try_from_utf16(&utf16)
                    .unwrap()
                    .identifier()
                    .unwrap(),
                expected,
                "{src}"
            );
        }
    }

    #[test]
    #[cfg(feature = "compiled_data")]
    fn canonicalize_equals() {
        let calcutta = TimeZone::try_from_identifier_str("Asia/Calcutta").unwrap();
        let kolkata = TimeZone::try_from_identifier_str("Asia/Kolkata").unwrap();
        assert!(
            calcutta
                .time_zone_equals_with_provider(&kolkata, &*crate::builtins::TZ_PROVIDER)
                .unwrap()
        );
    }

    #[cfg(feature = "compiled_data")]
    fn test_possible_epoch_ns_at_limits_helper(
        time_zone_identifier: &str,
        offset_sec_at_min: i64,
        offset_sec_at_max: i64,
    ) {
        use crate::iso::IsoDateTime;
        use crate::provider::{
            CandidateEpochNanoseconds, EpochNanosecondsAndOffset, UtcOffsetSeconds,
        };
        use crate::unix_time::EpochNanoseconds;
        use crate::{NS_MAX_INSTANT, NS_MIN_INSTANT};

        let provider = &*crate::builtins::TZ_PROVIDER;

        let time_zone = TimeZone::try_from_identifier_str(time_zone_identifier).unwrap();

        let min = IsoDateTime::balance(-271821, 4, 20, 0, 0, offset_sec_at_min, 0, 0, 0);
        let min_result = time_zone.get_possible_epoch_ns_for(min, provider).unwrap();
        assert_eq!(
            min_result,
            CandidateEpochNanoseconds::One(EpochNanosecondsAndOffset {
                ns: EpochNanoseconds(NS_MIN_INSTANT),
                offset: UtcOffsetSeconds(offset_sec_at_min)
            })
        );

        let max = IsoDateTime::balance(275760, 9, 13, 0, 0, offset_sec_at_max, 0, 0, 0);
        let max_result = time_zone.get_possible_epoch_ns_for(max, provider).unwrap();
        assert_eq!(
            max_result,
            CandidateEpochNanoseconds::One(EpochNanosecondsAndOffset {
                ns: EpochNanoseconds(NS_MAX_INSTANT),
                offset: UtcOffsetSeconds(offset_sec_at_max)
            })
        );

        let too_early = IsoDateTime::balance(-271821, 4, 20, 0, 0, offset_sec_at_min, 0, 0, -1);
        assert!(
            time_zone
                .get_possible_epoch_ns_for(too_early, provider)
                .is_err()
        );

        let too_late = IsoDateTime::balance(275760, 9, 13, 0, 0, offset_sec_at_max, 0, 0, 1);
        assert!(
            time_zone
                .get_possible_epoch_ns_for(too_late, provider)
                .is_err()
        );
    }

    #[test]
    #[cfg(feature = "compiled_data")]
    fn test_possible_epoch_ns_at_limits() {
        test_possible_epoch_ns_at_limits_helper("UTC", 0, 0);
        test_possible_epoch_ns_at_limits_helper("+02:00", 7200, 7200);
        test_possible_epoch_ns_at_limits_helper("-07:00", -25200, -25200);
        test_possible_epoch_ns_at_limits_helper("Europe/Amsterdam", 1050, 7200);
        test_possible_epoch_ns_at_limits_helper("America/Vancouver", -29548, -25200);
        test_possible_epoch_ns_at_limits_helper("Australia/Sydney", 36292, 36000);
    }

    #[test]
    #[cfg(feature = "compiled_data")]
    fn reject_fractional_seconds_exceeding_nine_digits() {
        for src in [
            "1970-01-01T00:00:00.1234567891Z[UTC]",
            "1970-01-01T00:00:00.1234567890Z[UTC]",
            "1970-01-01T00:00:00,1234567891Z[UTC]",
            "1970-01-01T00:00:00.1234567891+00:00",
            "00:00:00.1234567891+00:00",
            "T00:00:00.1234567891[UTC]",
        ] {
            let utf16: alloc::vec::Vec<u16> = src.encode_utf16().collect();
            assert!(TimeZone::try_from_str(src).is_err(), "{src}");
            assert!(TimeZone::try_from_utf16(&utf16).is_err(), "{src}");
        }

        for (src, expected) in [
            ("1970-01-01T00:00:00.123456789Z[UTC]", "UTC"),
            ("1970-01-01T00:00:00,123456789Z[UTC]", "UTC"),
            ("00:00:00.123456789+00:00", "+00:00"),
            ("T00:00:00.123456789[UTC]", "UTC"),
        ] {
            let utf16: alloc::vec::Vec<u16> = src.encode_utf16().collect();
            assert_eq!(
                TimeZone::try_from_str(src).unwrap().identifier().unwrap(),
                expected,
                "{src}"
            );
            assert_eq!(
                TimeZone::try_from_utf16(&utf16)
                    .unwrap()
                    .identifier()
                    .unwrap(),
                expected,
                "{src}"
            );
        }
    }
}
