use core::marker::PhantomData;
#[cfg(feature = "zoneinfo64_with_icu4x_normalizer")]
use timezone_provider::zoneinfo64::ZoneInfo64Icu4xTzdbProvider;
#[cfg(all(
    feature = "zoneinfo64",
    not(feature = "zoneinfo64_with_icu4x_normalizer")
))]
use timezone_provider::zoneinfo64::ZoneInfo64TzdbProvider;

/// We use a macro to avoid dynamic dispatch: a given codebase will
/// typically only be compiled with a single provider.
macro_rules! with_provider(
    ($provider:ident, |$p:ident| $code:expr) => {
        match $provider.0 {
            #[cfg(all(
                feature = "zoneinfo64",
                not(feature = "zoneinfo64_with_icu4x_normalizer")
            ))]
            crate::provider::ProviderInner::ZoneInfo64(ref zi) => {
                let $p = zi;
                $code
            }
            #[cfg(feature = "zoneinfo64_with_icu4x_normalizer")]
            crate::provider::ProviderInner::ZoneInfo64Icu4x(ref zi) => {
                let $p = zi;
                $code
            }
            #[cfg(feature = "compiled_data")]
            crate::provider::ProviderInner::Compiled => {
                let $p = &*temporal::provider::COMPILED_TZ_PROVIDER;
                $code
            }
            crate::provider::ProviderInner::Empty(..) => {
                return Err(TemporalError::assert("Failed to load timezone info"));
                // This ensures that type inference still works with --no-default-features
                #[allow(dead_code)] {
                    let $p = &timezone_provider::provider::NeverProvider::default();
                    $code
                }
            }
        }
    };
);

#[diplomat::bridge]
#[diplomat::abi_rename = "temporal_{0}"]
pub mod ffi {
    use super::ProviderInner;
    use alloc::boxed::Box;

    use core::marker::PhantomData;

    #[cfg(feature = "zoneinfo64")]
    use zoneinfo64::ZoneInfo64;

    /// A time zone data provider
    #[diplomat::opaque]
    pub struct Provider<'a>(pub(crate) ProviderInner<'a>);

    impl<'a> Provider<'a> {
        #[cfg(feature = "zoneinfo64")]
        /// Construct a provider backed by a zoneinfo64.res file
        ///
        /// This failing to construct is not a Temporal error, so it just returns ()
        #[allow(
            clippy::result_unit_err,
            reason = "Diplomat distinguishes between Result and Option"
        )]
        pub fn new_zoneinfo64(data: &'a [u32]) -> Result<Box<Provider<'a>>, ()> {
            let zi64 = ZoneInfo64::try_from_u32s(data).map_err(|_| ())?;
            #[cfg(not(feature = "zoneinfo64_with_icu4x_normalizer"))]
            let data = ProviderInner::ZoneInfo64(super::ZoneInfo64TzdbProvider::new(zi64));
            #[cfg(feature = "zoneinfo64_with_icu4x_normalizer")]
            let data = ProviderInner::ZoneInfo64Icu4x(super::ZoneInfo64Icu4xTzdbProvider::new(
                icu_time::zone::iana::IanaParserExtended::new().into(),
                zi64,
            ));

            Ok(Box::new(Self(data)))
        }

        #[cfg(feature = "compiled_data")]
        pub fn new_compiled() -> Box<Self> {
            Box::new(Self(ProviderInner::Compiled))
        }

        /// For internal use
        #[cfg(feature = "compiled_data")]
        pub(crate) fn compiled() -> Self {
            Self(ProviderInner::Compiled)
        }

        /// Fallback type in case construction does not work.
        pub fn empty() -> Box<Self> {
            Box::new(Self(ProviderInner::Empty(PhantomData)))
        }
    }
}

pub(crate) enum ProviderInner<'a> {
    #[cfg(all(
        feature = "zoneinfo64",
        not(feature = "zoneinfo64_with_icu4x_normalizer")
    ))]
    ZoneInfo64(ZoneInfo64TzdbProvider<'a>),

    #[cfg(feature = "zoneinfo64_with_icu4x_normalizer")]
    ZoneInfo64Icu4x(ZoneInfo64Icu4xTzdbProvider<'a>),

    #[cfg(feature = "compiled_data")]
    Compiled,

    /// This avoids unused lifetime errors when the feature is disabled
    Empty(PhantomData<&'a u8>),
}

#[cfg(all(test, feature = "zoneinfo64_with_icu4x_normalizer"))]
mod tests {
    use super::ffi::Provider;
    use crate::error::ffi::TemporalError;
    use crate::time_zone::ffi::TimeZone;
    use timezone_provider::zoneinfo64::ZONEINFO64_RES_FOR_TESTING;

    fn tz_identifier(
        tz: TimeZone,
        provider: &Provider<'_>,
    ) -> Result<alloc::string::String, TemporalError> {
        with_provider!(provider, |p| tz.tz().identifier_with_provider(p)).map_err(Into::into)
    }

    #[test]
    fn zoneinfo64_with_icu4x_normalizer_capi() {
        let provider = Provider::new_zoneinfo64(ZONEINFO64_RES_FOR_TESTING).unwrap();

        let Ok(calcutta) =
            TimeZone::try_from_identifier_str_with_provider(b"asia/calcutta", &provider)
        else {
            panic!("failed to parse asia/calcutta");
        };
        let Ok(name) = tz_identifier(calcutta, &provider) else {
            panic!("failed to get identifier");
        };
        assert_eq!(name, "Asia/Calcutta");

        let Ok(primary_calcutta) = calcutta.primary_identifier_with_provider(&provider) else {
            panic!("failed to canonicalize asia/calcutta");
        };
        let Ok(primary_name) = tz_identifier(primary_calcutta, &provider) else {
            panic!("failed to get primary identifier");
        };
        assert_eq!(primary_name, "Asia/Kolkata");

        let Ok(gmt) = TimeZone::try_from_identifier_str_with_provider(b"gmt", &provider) else {
            panic!("failed to parse gmt");
        };
        let Ok(gmt_name) = tz_identifier(gmt, &provider) else {
            panic!("failed to get gmt identifier");
        };
        assert_eq!(gmt_name, "GMT");

        let Ok(primary_gmt) = gmt.primary_identifier_with_provider(&provider) else {
            panic!("failed to canonicalize gmt");
        };
        let Ok(primary_gmt_name) = tz_identifier(primary_gmt, &provider) else {
            panic!("failed to get primary gmt identifier");
        };
        assert_eq!(primary_gmt_name, "UTC");
    }
}
