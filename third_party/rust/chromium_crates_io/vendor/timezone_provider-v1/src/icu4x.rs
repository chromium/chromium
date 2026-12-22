//! ICU4X-backed IANA time zone identifier normalizer.

use alloc::borrow::Cow;
use icu_time::TimeZone;
use icu_time::zone::iana::{IanaParser, IanaParserExtended, IanaParserExtendedBorrowed};

use crate::TimeZoneProviderError;
use crate::provider::{StrTimeZoneNormalizer, TimeZoneProviderResult};

/// A [`StrTimeZoneNormalizer`] backed by ICU4X's [`IanaParserExtended`].
#[derive(Clone, Debug)]
pub struct Icu4xNormalizer<I = IanaParser>(IanaParserExtended<I>);

impl<I> Icu4xNormalizer<I> {
    /// Creates a new [`Icu4xNormalizer`] from an [`IanaParserExtended`].
    pub fn new(parser: IanaParserExtended<I>) -> Self {
        Self(parser)
    }
}

impl<I> From<IanaParserExtended<I>> for Icu4xNormalizer<I> {
    fn from(parser: IanaParserExtended<I>) -> Self {
        Self(parser)
    }
}

impl From<IanaParserExtendedBorrowed<'static>> for Icu4xNormalizer<IanaParser> {
    fn from(parser: IanaParserExtendedBorrowed<'static>) -> Self {
        Self(parser.static_to_owned())
    }
}

impl<I: AsRef<IanaParser>> StrTimeZoneNormalizer for Icu4xNormalizer<I> {
    fn normalized(&self, ident: &[u8]) -> TimeZoneProviderResult<Cow<'_, str>> {
        let parsed = self.0.as_borrowed().parse_from_utf8(ident);
        if parsed.time_zone == TimeZone::UNKNOWN {
            return Err(TimeZoneProviderError::Range("Unknown time zone identifier"));
        }
        Ok(Cow::Borrowed(parsed.normalized))
    }

    fn canonicalized(&self, normalized: &[u8]) -> TimeZoneProviderResult<Cow<'_, str>> {
        let parsed = self.0.as_borrowed().parse_from_utf8(normalized);
        if parsed.time_zone == TimeZone::UNKNOWN {
            return Err(TimeZoneProviderError::Range("Unknown time zone identifier"));
        }
        // Per ECMA-402, "UTC" is the primary identifier for UTC, whereas CLDR uses
        // "Etc/UTC" (for `utc`) and "Etc/GMT" (for `gmt`).
        let canonical = match parsed.canonical {
            "Etc/UTC" | "Etc/GMT" => "UTC",
            other => other,
        };
        Ok(Cow::Borrowed(canonical))
    }
}

#[cfg(test)]
mod tests {
    use super::Icu4xNormalizer;
    use crate::provider::StrTimeZoneNormalizer;
    use icu_time::zone::iana::IanaParserExtended;

    #[test]
    fn basic_normalization_and_canonicalization() {
        let norm = Icu4xNormalizer::new(IanaParserExtended::new().static_to_owned());

        assert_eq!(
            norm.normalized(b"america/chicago").unwrap(),
            "America/Chicago"
        );
        assert_eq!(norm.normalized(b"uTc").unwrap(), "UTC");
        assert_eq!(norm.normalized(b"eTC/uTc").unwrap(), "Etc/UTC");

        assert_eq!(
            norm.canonicalized(b"Asia/Calcutta").unwrap(),
            "Asia/Kolkata"
        );
        assert_eq!(norm.canonicalized(b"Europe/Kiev").unwrap(), "Europe/Kyiv");
        assert_eq!(
            norm.canonicalized(b"Atlantic/Jan_Mayen").unwrap(),
            "Arctic/Longyearbyen"
        );

        for utc_alias in [
            "UTC",
            "Etc/UTC",
            "UCT",
            "Etc/UCT",
            "Universal",
            "Etc/Universal",
            "Zulu",
            "Etc/Zulu",
            "GMT",
            "Etc/GMT",
            "GMT+0",
            "GMT-0",
            "GMT0",
            "Etc/GMT+0",
            "Etc/GMT-0",
            "Etc/GMT0",
            "Greenwich",
            "Etc/Greenwich",
        ] {
            assert_eq!(
                norm.canonicalized(utc_alias.as_bytes()).unwrap(),
                "UTC",
                "{utc_alias} should canonicalize to UTC"
            );
        }

        assert_eq!(norm.canonicalized(b"Etc/GMT+1").unwrap(), "Etc/GMT+1");
        assert_eq!(norm.canonicalized(b"Etc/GMT-14").unwrap(), "Etc/GMT-14");

        assert!(norm.normalized(b"Mars/Olympus_Mons").is_err());
        assert!(norm.normalized(b"Etc/Unknown").is_err());
        assert!(norm.canonicalized(b"Etc/Unknown").is_err());
    }

    #[cfg(feature = "zoneinfo64")]
    #[test]
    fn zoneinfo64_icu4x_provider_distinguishes_aliases() {
        use crate::provider::TimeZoneProvider;
        use crate::zoneinfo64::{ZONEINFO64_RES_FOR_TESTING, ZoneInfo64Icu4xTzdbProvider};

        let zi_data = zoneinfo64::ZoneInfo64::try_from_u32s(ZONEINFO64_RES_FOR_TESTING).unwrap();
        let provider = ZoneInfo64Icu4xTzdbProvider::new(
            Icu4xNormalizer::from(IanaParserExtended::new()),
            zi_data,
        );

        let calcutta = provider.get(b"asia/calcutta").unwrap();
        let kolkata = provider.get(b"Asia/Kolkata").unwrap();
        assert_eq!(provider.identifier(calcutta).unwrap(), "Asia/Calcutta");
        assert_eq!(provider.identifier(kolkata).unwrap(), "Asia/Kolkata");
        assert_ne!(calcutta.normalized, kolkata.normalized);

        let calcutta_primary = provider.canonicalized(calcutta).unwrap();
        let kolkata_primary = provider.canonicalized(kolkata).unwrap();
        assert_eq!(calcutta_primary.normalized, kolkata_primary.normalized);
        assert_eq!(
            provider.identifier(calcutta_primary).unwrap(),
            "Asia/Kolkata"
        );

        let gmt = provider.get(b"gmt").unwrap();
        let etc_utc = provider.get(b"etc/utc").unwrap();
        let utc = provider.get(b"UTC").unwrap();
        assert_eq!(provider.identifier(gmt).unwrap(), "GMT");
        assert_eq!(provider.identifier(etc_utc).unwrap(), "Etc/UTC");
        assert_eq!(provider.identifier(utc).unwrap(), "UTC");

        let gmt_primary = provider.canonicalized(gmt).unwrap();
        let etc_utc_primary = provider.canonicalized(etc_utc).unwrap();
        let utc_primary = provider.canonicalized(utc).unwrap();
        assert_eq!(gmt_primary.normalized, utc_primary.normalized);
        assert_eq!(etc_utc_primary.normalized, utc_primary.normalized);
        assert_eq!(provider.identifier(gmt_primary).unwrap(), "UTC");

        let gmt_plus_1 = provider.get(b"Etc/GMT+1").unwrap();
        let gmt_plus_1_primary = provider.canonicalized(gmt_plus_1).unwrap();
        assert_ne!(gmt_plus_1_primary.normalized, utc_primary.normalized);
        assert_eq!(
            provider.identifier(gmt_plus_1_primary).unwrap(),
            "Etc/GMT+1"
        );
    }
}
