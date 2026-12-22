use crate::{Key, KeyRef};

/// An owned structured field value [token].
///
/// Tokens must match the following regular expression:
///
/// ```re
/// ^[A-Za-z*][A-Za-z*0-9!#$%&'+\-.^_`|~:/]*$
/// ```
///
/// [token]: <https://httpwg.org/specs/rfc9651.html#token>
#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct Token(String);

/// A borrowed structured field value [token].
///
/// Tokens must match the following regular expression:
///
/// ```re
/// ^[A-Za-z*][A-Za-z*0-9!#$%&'+\-.^_`|~:/]*$
/// ```
///
/// This type is to [`Token`] as [`str`] is to [`String`].
///
/// [token]: <https://httpwg.org/specs/rfc9651.html#token>
#[derive(Debug, PartialEq, Eq, PartialOrd, Ord, Hash, ref_cast::RefCastCustom)]
#[repr(transparent)]
pub struct TokenRef(str);

impl_string_types!(
    owned: Token,
    ref: TokenRef,
    const_fn: token_ref,
    desc: "token",
    is_allowed_start_char: TokenRef::is_allowed_start_char,
    is_allowed_inner_char: TokenRef::is_allowed_inner_char,
);

// Verify at compile time that every valid `Key` / `KeyRef` is also a valid
// `Token` / `TokenRef` (both require a start char and validate each inner char
// independently via `impl_string_types!`).
const _: () = {
    let mut c = 0u8;
    loop {
        assert!(!KeyRef::is_allowed_start_char(c) || TokenRef::is_allowed_start_char(c));
        assert!(!KeyRef::is_allowed_inner_char(c) || TokenRef::is_allowed_inner_char(c));
        if c == u8::MAX {
            break;
        }
        c += 1;
    }
};

impl From<Key> for Token {
    fn from(v: Key) -> Self {
        Self::from_validated_string(v.into())
    }
}

impl<'a> From<&'a KeyRef> for &'a TokenRef {
    fn from(v: &'a KeyRef) -> Self {
        TokenRef::from_validated_str(v.as_str())
    }
}
