#[diplomat::bridge]
#[diplomat::abi_rename = "temporal_{0}"]
pub mod ffi {
    use diplomat_runtime::{DiplomatOption, DiplomatValidUtf8Slice};

    #[diplomat::enum_convert(temporal::error::ErrorKind)]
    pub enum ErrorKind {
        Generic,
        Type,
        Range,
        Syntax,
        Assert,
    }

    // In the future we might turn this into an opaque type with a msg() field
    pub struct TemporalError {
        pub kind: ErrorKind,
        pub msg: DiplomatOption<DiplomatValidUtf8Slice<'static>>,
    }

    impl TemporalError {
        pub(crate) fn range(msg: &'static str) -> Self {
            TemporalError {
                kind: ErrorKind::Range,
                msg: Some(DiplomatValidUtf8Slice::from(msg)).into(),
            }
        }
        pub(crate) fn assert(msg: &'static str) -> Self {
            TemporalError {
                kind: ErrorKind::Assert,
                msg: Some(DiplomatValidUtf8Slice::from(msg)).into(),
            }
        }
    }
}

impl From<temporal::TemporalError> for ffi::TemporalError {
    fn from(other: temporal::TemporalError) -> Self {
        let kind = other.kind().into();
        let msg = other.into_message();
        Self {
            kind,
            msg: Some(msg.into()).into(),
        }
    }
}
