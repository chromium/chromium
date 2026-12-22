#[diplomat::bridge]
#[diplomat::abi_rename = "temporal_{0}"]
pub mod ffi {
    use crate::error::ffi::TemporalError;
    use alloc::boxed::Box;
    use diplomat_runtime::DiplomatUnvalidatedUtf8;

    #[diplomat::enum_convert(icu_calendar::AnyCalendarKind, needs_wildcard)]
    pub enum AnyCalendarKind {
        Iso,
        Buddhist,
        Chinese,
        Coptic,
        Dangi,
        Ethiopian,
        EthiopianAmeteAlem,
        Gregorian,
        Hebrew,
        Indian,
        HijriTabularTypeIIFriday,
        HijriTabularTypeIIThursday,
        HijriUmmAlQura,
        Japanese,
        JapaneseExtended,
        Persian,
        Roc,
    }

    impl AnyCalendarKind {
        pub fn get_for_str(s: &DiplomatUnvalidatedUtf8) -> Option<Self> {
            temporal::Calendar::try_from_utf8(s)
                .ok()
                .map(|c| c.kind().into())
        }

        // https://tc39.es/proposal-temporal/#sec-temporal-parsetemporalcalendarstring
        pub fn parse_temporal_calendar_string(s: &DiplomatUnvalidatedUtf8) -> Option<Self> {
            use temporal::parsers::{TemporalParser, Utf8};
            TemporalParser::<Utf8>::from_utf8(s)
                .parse_calendar()
                .ok()
                .map(|c| c.kind().into())
        }
    }

    #[diplomat::opaque]
    #[diplomat::transparent_convert]
    /// By and large one should not need to construct this type; it mostly exists
    /// to represent calendar data found on other Temporal types, obtained via `.calendar()`.
    pub struct Calendar(pub temporal::Calendar);

    impl Calendar {
        pub fn try_new_constrain(kind: AnyCalendarKind) -> Box<Self> {
            Box::new(Calendar(temporal::Calendar::new(kind.into())))
        }

        pub fn from_utf8(s: &DiplomatUnvalidatedUtf8) -> Result<Box<Self>, TemporalError> {
            temporal::Calendar::try_from_utf8(s)
                .map(|c| Box::new(Calendar(c)))
                .map_err(Into::into)
        }

        pub fn is_iso(&self) -> bool {
            self.0.is_iso()
        }

        pub fn identifier(&self) -> &'static str {
            self.0.identifier()
        }
        /// Returns the kind of this calendar
        #[inline]
        pub fn kind(&self) -> AnyCalendarKind {
            self.0.kind().into()
        }
    }
}

#[cfg(test)]
mod tests {
    use super::ffi::AnyCalendarKind;

    #[test]
    fn calendar_str_parsing_consistency() {
        for invalid in [
            b"islamic".as_slice(),
            b"ISLAMIC",
            b"islamic-rgsa",
            b"2024-01-01[u-ca=islamic]",
            b"2024-01-01[u-ca=islamic-rgsa]",
        ] {
            assert!(AnyCalendarKind::get_for_str(invalid).is_none());
            assert!(AnyCalendarKind::parse_temporal_calendar_string(invalid).is_none());
        }

        for (valid, expected) in [
            (
                b"islamic-civil".as_slice(),
                icu_calendar::AnyCalendarKind::HijriTabularTypeIIFriday,
            ),
            (
                b"ISLAMIC-CIVIL",
                icu_calendar::AnyCalendarKind::HijriTabularTypeIIFriday,
            ),
            (
                b"islamicc",
                icu_calendar::AnyCalendarKind::HijriTabularTypeIIFriday,
            ),
            (
                b"ethiopic-amete-alem",
                icu_calendar::AnyCalendarKind::EthiopianAmeteAlem,
            ),
        ] {
            assert_eq!(
                AnyCalendarKind::get_for_str(valid).map(icu_calendar::AnyCalendarKind::from),
                Some(expected)
            );
            assert_eq!(
                AnyCalendarKind::parse_temporal_calendar_string(valid)
                    .map(icu_calendar::AnyCalendarKind::from),
                Some(expected)
            );
        }

        assert_eq!(
            AnyCalendarKind::parse_temporal_calendar_string(b"2024-01-01[u-ca=islamicc]")
                .map(icu_calendar::AnyCalendarKind::from),
            Some(icu_calendar::AnyCalendarKind::HijriTabularTypeIIFriday)
        );
        assert_eq!(
            AnyCalendarKind::parse_temporal_calendar_string(b"2024-01-01")
                .map(icu_calendar::AnyCalendarKind::from),
            Some(icu_calendar::AnyCalendarKind::Iso)
        );
    }
}
