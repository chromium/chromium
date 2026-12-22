use icu_time::zone::iana::{IanaParserExtended, TimeZoneAndCanonicalAndNormalized};

use super::CompiledNormalizer;
use crate::provider::TimeZoneNormalizer;

/// This tests against CLDR through ICU4X.
#[test]
fn test_cldr_timezones() {
    for TimeZoneAndCanonicalAndNormalized {
        canonical,
        normalized,
        ..
    } in IanaParserExtended::new().iter_all()
    {
        if canonical.starts_with("Etc") {
            // These are handled elsewhere
            continue;
        }
        if matches!(normalized, "Canada/East-Saskatchewan" | "US/Pacific-New") {
            // These are present in CLDR but not tzdb. Special case as known exceptions.
            continue;
        }
        if matches!(normalized, "CST6CDT" | "EST5EDT" | "MST7MDT" | "PST8PDT") {
            // tzdb 2026e turned these from links into independent zones using US
            // federal rules, so they are primary identifiers here. CLDR still
            // lists them as aliases. Skip until CLDR catches up.
            continue;
        }

        let primary_id = CompiledNormalizer
            .normalized(canonical.as_bytes())
            .expect(canonical);

        let normalized_id = CompiledNormalizer
            .normalized(normalized.as_bytes())
            .expect(normalized);

        let canonicalized_id = CompiledNormalizer
            .canonicalized(normalized_id)
            .expect(normalized);

        assert_eq!(
            canonicalized_id, primary_id,
            "{normalized} should canonicalize to the same thing as {canonical}"
        );
    }
}

#[cfg(feature = "icu4x_normalizer")]
#[test]
fn test_compiled_vs_icu4x_normalizer_parity() {
    use crate::provider::StrTimeZoneNormalizer;
    use crate::{Icu4xNormalizer, SINGLETON_IANA_NORMALIZER};

    let icu4x = Icu4xNormalizer::from(IanaParserExtended::new());

    // Every entry in ICU4X's IanaParserExtended should match CompiledNormalizer
    // (including Etc/* and UTC/GMT) except known CLDR/TZDB divergence allowlist items.
    for TimeZoneAndCanonicalAndNormalized { normalized, .. } in IanaParserExtended::new().iter_all()
    {
        if matches!(normalized, "Canada/East-Saskatchewan" | "US/Pacific-New") {
            // Present in CLDR, removed from tzdb.
            assert!(
                CompiledNormalizer
                    .normalized(normalized.as_bytes())
                    .is_err()
            );
            continue;
        }

        let lower = normalized.to_ascii_lowercase();
        let compiled_norm_id = CompiledNormalizer
            .normalized(lower.as_bytes())
            .expect(normalized);
        let compiled_norm = CompiledNormalizer.identifier(compiled_norm_id).unwrap();
        let compiled_canon_id = CompiledNormalizer.canonicalized(compiled_norm_id).unwrap();
        let compiled_canon = CompiledNormalizer.identifier(compiled_canon_id).unwrap();

        let icu4x_norm = icu4x.normalized(lower.as_bytes()).expect(normalized);
        let icu4x_canon = icu4x
            .canonicalized(icu4x_norm.as_bytes())
            .expect(normalized);

        assert_eq!(
            icu4x_norm.as_ref(),
            compiled_norm,
            "normalized mismatch for {normalized}"
        );

        if matches!(normalized, "CST6CDT" | "EST5EDT" | "MST7MDT" | "PST8PDT") {
            // tzdb 2026e made these independent primary zones; icu_time 2.2.0 (CLDR 48)
            // still maps them to US regional zones (updated in CLDR 49 / ICU4X 2.4).
            continue;
        }

        assert_eq!(
            icu4x_canon.as_ref(),
            compiled_canon,
            "canonicalized mismatch for {normalized}"
        );
    }

    // Reverse check: every entry in CompiledNormalizer must match CompiledIcu4xNormalizer.
    for entry in SINGLETON_IANA_NORMALIZER.normalized_identifiers.iter() {
        if entry == "Asia/Hanoi" {
            // Present in tzdb backzone, not in CLDR.
            assert!(icu4x.normalized(entry.as_bytes()).is_err());
            continue;
        }

        let upper = entry.to_ascii_uppercase();
        let compiled_norm_id = CompiledNormalizer
            .normalized(upper.as_bytes())
            .expect(entry);
        let compiled_norm = CompiledNormalizer.identifier(compiled_norm_id).unwrap();
        let compiled_canon_id = CompiledNormalizer.canonicalized(compiled_norm_id).unwrap();
        let compiled_canon = CompiledNormalizer.identifier(compiled_canon_id).unwrap();

        let icu4x_norm = icu4x.normalized(upper.as_bytes()).expect(entry);
        let icu4x_canon = icu4x.canonicalized(icu4x_norm.as_bytes()).expect(entry);

        assert_eq!(
            icu4x_norm.as_ref(),
            compiled_norm,
            "reverse normalized mismatch for {entry}"
        );

        if matches!(entry, "CST6CDT" | "EST5EDT" | "MST7MDT" | "PST8PDT") {
            continue;
        }

        assert_eq!(
            icu4x_canon.as_ref(),
            compiled_canon,
            "reverse canonicalized mismatch for {entry}"
        );
    }
}
