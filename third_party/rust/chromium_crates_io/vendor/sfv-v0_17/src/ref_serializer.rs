use std::borrow::BorrowMut;

#[cfg(feature = "parsed-types")]
use crate::{Item, ListEntry};
use crate::{KeyRef, RefBareItem, serializer};

/// Serializes `Item` field value components incrementally.
///
/// Note: The serialization conforms to [RFC 9651], meaning that
/// [`Dates`][crate::Date] and [`Display Strings`][RefBareItem::DisplayString],
/// which cause parsing errors under [RFC 8941], will be serialized
/// unconditionally. The consumer of this API is responsible for determining
/// whether it is valid to serialize these bare items for any specific field.
///
/// [RFC 8941]: <https://httpwg.org/specs/rfc8941.html>
/// [RFC 9651]: <https://httpwg.org/specs/rfc9651.html>
/// ```
/// use sfv::{ItemSerializer, key_ref};
///
/// # fn main() {
/// let mut ser = ItemSerializer::new(11);
/// ser.parameter(key_ref("foo"), true);
///
/// assert_eq!(ser.finish(), "11;foo");
/// # }
/// ```
// https://httpwg.org/specs/rfc9651.html#ser-item
#[derive(Debug)]
pub struct ItemSerializer<W> {
    buffer: W,
}

impl ItemSerializer<String> {
    /// Creates a serializer that writes the given bare item into a new string.
    #[must_use]
    pub fn new<'b>(bare_item: impl Into<RefBareItem<'b>>) -> Self {
        let mut buffer = String::new();
        serializer::serialize_bare_item(bare_item, &mut buffer);
        Self { buffer }
    }
}

impl<'a> ItemSerializer<&'a mut String> {
    /// Creates a serializer that appends the given bare item to the given string.
    pub fn with_buffer<'b>(buffer: &'a mut String, bare_item: impl Into<RefBareItem<'b>>) -> Self {
        serializer::serialize_bare_item(bare_item, buffer);
        Self { buffer }
    }
}

impl<W: BorrowMut<String>> ItemSerializer<W> {
    /// Serializes a parameter with the given name and value.
    pub fn parameter<'b>(&mut self, name: &KeyRef, value: impl Into<RefBareItem<'b>>) {
        serializer::serialize_parameter(name, value, self.buffer.borrow_mut());
    }

    /// Serializes the given parameters.
    pub fn parameters<'b>(
        &mut self,
        params: impl IntoIterator<Item = (impl AsRef<KeyRef>, impl Into<RefBareItem<'b>>)>,
    ) {
        ParameterSerializer {
            buffer: self.buffer.borrow_mut(),
        }
        .parameters(params);
    }

    /// Finishes item serialization and returns the serializer's output.
    #[must_use]
    pub fn finish(self) -> W {
        self.buffer
    }
}

/// Serializes parameters incrementally.
///
/// Note: This serializer does not check for or remove duplicate parameter keys.
/// Duplicate keys are allowed in serialized input, though per
/// [RFC 9651 Section 4.2.3.2], parsers overwrite earlier values in place so
/// that only the last value for a given key takes effect (at the position of
/// its first occurrence).
///
/// [RFC 9651 Section 4.2.3.2]: <https://httpwg.org/specs/rfc9651.html#parse-param>
#[derive(Debug)]
pub struct ParameterSerializer<'a> {
    buffer: &'a mut String,
}

impl ParameterSerializer<'_> {
    /// Serializes a parameter with the given name and value.
    pub fn parameter<'b>(&mut self, name: &KeyRef, value: impl Into<RefBareItem<'b>>) {
        serializer::serialize_parameter(name, value, self.buffer);
    }

    /// Serializes the given parameters.
    pub fn parameters<'b>(
        &mut self,
        params: impl IntoIterator<Item = (impl AsRef<KeyRef>, impl Into<RefBareItem<'b>>)>,
    ) {
        for (name, value) in params {
            serializer::serialize_parameter(name.as_ref(), value, self.buffer);
        }
    }
}

fn maybe_write_separator(buffer: &mut String, first: &mut bool) {
    if *first {
        *first = false;
    } else {
        buffer.push_str(", ");
    }
}

/// Serializes `List` field value components incrementally.
///
/// Note: The serialization conforms to [RFC 9651], meaning that
/// [`Dates`][crate::Date] and [`Display Strings`][RefBareItem::DisplayString],
/// which cause parsing errors under [RFC 8941], will be serialized
/// unconditionally. The consumer of this API is responsible for determining
/// whether it is valid to serialize these bare items for any specific field.
///
/// [RFC 8941]: <https://httpwg.org/specs/rfc8941.html>
/// [RFC 9651]: <https://httpwg.org/specs/rfc9651.html>
/// ```
/// use sfv::{ListSerializer, key_ref, string_ref, token_ref};
///
/// # fn main() {
/// let mut ser = ListSerializer::new();
///
/// ser.bare_item(11)
///     .parameter(key_ref("foo"), true);
///
/// {
///     let mut ser = ser.inner_list();
///
///     ser.bare_item(token_ref("abc"))
///         .parameter(key_ref("abc_param"), false);
///
///     ser.bare_item(token_ref("def"));
///
///     ser.finish()
///         .parameter(key_ref("bar"), string_ref("val"));
/// }
///
/// assert_eq!(
///     ser.finish().as_deref(),
///     Some(r#"11;foo, (abc;abc_param=?0 def);bar="val""#),
/// );
/// # }
/// ```
// https://httpwg.org/specs/rfc9651.html#ser-list
#[derive(Debug)]
#[must_use]
pub struct ListSerializer<W> {
    buffer: W,
    first: bool,
}

impl Default for ListSerializer<String> {
    fn default() -> Self {
        Self::new()
    }
}

impl ListSerializer<String> {
    /// Creates a serializer that writes into a new string.
    pub fn new() -> Self {
        Self {
            buffer: String::new(),
            first: true,
        }
    }
}

impl<'a> ListSerializer<&'a mut String> {
    /// Creates a serializer that appends to the given string.
    pub fn with_buffer(buffer: &'a mut String) -> Self {
        Self {
            buffer,
            first: true,
        }
    }
}

impl<W: BorrowMut<String>> ListSerializer<W> {
    /// Serializes the given bare item as a member of the list.
    ///
    /// Returns a serializer for the item's parameters.
    pub fn bare_item<'b>(
        &mut self,
        bare_item: impl Into<RefBareItem<'b>>,
    ) -> ParameterSerializer<'_> {
        let buffer = self.buffer.borrow_mut();
        maybe_write_separator(buffer, &mut self.first);
        serializer::serialize_bare_item(bare_item, buffer);
        ParameterSerializer { buffer }
    }

    /// Opens an inner list, returning a serializer to be used for its items and
    /// parameters.
    pub fn inner_list(&mut self) -> InnerListSerializer<'_> {
        let buffer = self.buffer.borrow_mut();
        maybe_write_separator(buffer, &mut self.first);
        buffer.push('(');
        InnerListSerializer::new(buffer)
    }

    /// Serializes the given item as a member of the list.
    #[cfg(feature = "parsed-types")]
    pub fn item(&mut self, item: &Item) {
        self.bare_item(&item.bare_item).parameters(&item.params);
    }

    /// Serializes the given member of the list.
    #[cfg(feature = "parsed-types")]
    pub fn member(&mut self, member: &ListEntry) {
        match member {
            ListEntry::Item(value) => self.item(value),
            ListEntry::InnerList(value) => {
                let mut ser = self.inner_list();
                ser.items(&value.items);
                ser.finish().parameters(&value.params);
            }
        }
    }

    /// Serializes the given members of the list.
    #[cfg(feature = "parsed-types")]
    pub fn members<'b>(&mut self, members: impl IntoIterator<Item = &'b ListEntry>) {
        for value in members {
            self.member(value);
        }
    }

    /// Finishes serialization of the list and returns the underlying output.
    ///
    /// Returns `None` if and only if no members were serialized, as [empty
    /// lists are not meant to be serialized at
    /// all](https://httpwg.org/specs/rfc9651.html#text-serialize).
    #[must_use]
    pub fn finish(self) -> Option<W> {
        if self.first { None } else { Some(self.buffer) }
    }
}

/// Serializes `Dictionary` field value components incrementally.
///
/// Note: The serialization conforms to [RFC 9651], meaning that
/// [`Dates`][crate::Date] and [`Display Strings`][RefBareItem::DisplayString],
/// which cause parsing errors under [RFC 8941], will be serialized
/// unconditionally. The consumer of this API is responsible for determining
/// whether it is valid to serialize these bare items for any specific field.
///
/// This serializer does not check for or remove duplicate member keys.
/// Duplicate keys are allowed in serialized input, though per
/// [RFC 9651 Section 4.2.2], parsers overwrite earlier values in place so that
/// only the last value for a given key takes effect (at the position of its
/// first occurrence).
///
/// [RFC 8941]: <https://httpwg.org/specs/rfc8941.html>
/// [RFC 9651]: <https://httpwg.org/specs/rfc9651.html>
/// [RFC 9651 Section 4.2.2]: <https://httpwg.org/specs/rfc9651.html#parse-dictionary>
///
/// ```
/// use sfv::{DictionarySerializer, Decimal, integer, key_ref, string_ref, token_ref};
///
/// # fn main() {
/// let mut ser = DictionarySerializer::new();
///
/// ser.bare_item(key_ref("member1"), 11)
///     .parameter(key_ref("foo"), true);
///
/// {
///   let mut ser = ser.inner_list(key_ref("member2"));
///
///   ser.bare_item(token_ref("abc"))
///       .parameter(key_ref("abc_param"), false);
///
///   ser.bare_item(token_ref("def"));
///
///   ser.finish()
///      .parameter(key_ref("bar"), string_ref("val"));
/// }
///
/// ser.bare_item(key_ref("member3"), Decimal::from_integer_scaled_1000(integer(12_346)));
///
/// assert_eq!(
///     ser.finish().as_deref(),
///     Some(r#"member1=11;foo, member2=(abc;abc_param=?0 def);bar="val", member3=12.346"#),
/// );
/// # }
/// ```
// https://httpwg.org/specs/rfc9651.html#ser-dictionary
#[derive(Debug)]
#[must_use]
pub struct DictionarySerializer<W> {
    buffer: W,
    first: bool,
}

impl Default for DictionarySerializer<String> {
    fn default() -> Self {
        Self::new()
    }
}

impl DictionarySerializer<String> {
    /// Creates a serializer that writes into a new string.
    pub fn new() -> Self {
        Self {
            buffer: String::new(),
            first: true,
        }
    }
}

impl<'a> DictionarySerializer<&'a mut String> {
    /// Creates a serializer that appends to the given string.
    pub fn with_buffer(buffer: &'a mut String) -> Self {
        Self {
            buffer,
            first: true,
        }
    }
}

impl<W: BorrowMut<String>> DictionarySerializer<W> {
    /// Serializes the given bare item as a member of the dictionary with the
    /// given key.
    ///
    /// Returns a serializer for the item's parameters.
    pub fn bare_item<'b>(
        &mut self,
        name: &KeyRef,
        value: impl Into<RefBareItem<'b>>,
    ) -> ParameterSerializer<'_> {
        let buffer = self.buffer.borrow_mut();
        maybe_write_separator(buffer, &mut self.first);
        serializer::serialize_key(name, buffer);
        let value = value.into();
        if value != RefBareItem::Boolean(true) {
            buffer.push('=');
            serializer::serialize_bare_item(value, buffer);
        }
        ParameterSerializer { buffer }
    }

    /// Opens an inner list with the given key, returning a serializer to be
    /// used for its items and parameters.
    pub fn inner_list<'a>(&'a mut self, name: &KeyRef) -> InnerListSerializer<'a> {
        let buffer = self.buffer.borrow_mut();
        maybe_write_separator(buffer, &mut self.first);
        serializer::serialize_key(name, buffer);
        buffer.push_str("=(");
        InnerListSerializer::new(buffer)
    }

    /// Serializes the given item as a member of the dictionary with the given
    /// key.
    #[cfg(feature = "parsed-types")]
    pub fn item(&mut self, name: &KeyRef, item: &Item) {
        self.bare_item(name, &item.bare_item)
            .parameters(&item.params);
    }

    /// Serializes the given member of the dictionary with the given key.
    #[cfg(feature = "parsed-types")]
    pub fn member(&mut self, name: &KeyRef, member: &ListEntry) {
        match member {
            ListEntry::Item(value) => self.item(name, value),
            ListEntry::InnerList(value) => {
                let mut ser = self.inner_list(name);
                ser.items(&value.items);
                ser.finish().parameters(&value.params);
            }
        }
    }

    /// Serializes the given members of the dictionary.
    #[cfg(feature = "parsed-types")]
    pub fn members<'b>(
        &mut self,
        members: impl IntoIterator<Item = (impl AsRef<KeyRef>, &'b ListEntry)>,
    ) {
        for (name, value) in members {
            self.member(name.as_ref(), value);
        }
    }

    /// Finishes serialization of the dictionary and returns the underlying output.
    ///
    /// Returns `None` if and only if no members were serialized, as [empty
    /// dictionaries are not meant to be serialized at
    /// all](https://httpwg.org/specs/rfc9651.html#text-serialize).
    #[must_use]
    pub fn finish(self) -> Option<W> {
        if self.first { None } else { Some(self.buffer) }
    }
}

/// Serializes inner lists incrementally.
///
/// The inner list will be closed automatically when the serializer is dropped.
/// To set the inner list's parameters, call [`InnerListSerializer::finish`].
///
/// Failing to drop the serializer or call its `finish` method will result in
/// an invalid serialization that lacks a closing `)` character.
// https://httpwg.org/specs/rfc9651.html#ser-innerlist
#[derive(Debug)]
#[must_use]
pub struct InnerListSerializer<'a> {
    buffer: Option<&'a mut String>,
}

impl Drop for InnerListSerializer<'_> {
    fn drop(&mut self) {
        if let Some(ref mut buffer) = self.buffer {
            buffer.push(')');
        }
    }
}

impl<'a> InnerListSerializer<'a> {
    fn new(buffer: &'a mut String) -> Self {
        debug_assert!(buffer.ends_with('('));
        Self {
            buffer: Some(buffer),
        }
    }

    /// Serializes the given bare item as a member of the inner list.
    ///
    /// Returns a serializer for the item's parameters.
    #[allow(clippy::missing_panics_doc)] // The unwrap is safe by construction.
    pub fn bare_item<'b>(
        &mut self,
        bare_item: impl Into<RefBareItem<'b>>,
    ) -> ParameterSerializer<'_> {
        let buffer = self.buffer.as_mut().unwrap();
        if !buffer.ends_with('(') {
            buffer.push(' ');
        }
        serializer::serialize_bare_item(bare_item, buffer);
        ParameterSerializer { buffer }
    }

    /// Serializes the given item as a member of the inner list.
    #[cfg(feature = "parsed-types")]
    pub fn item(&mut self, item: &Item) {
        self.bare_item(&item.bare_item).parameters(&item.params);
    }

    /// Serializes the given items as members of the inner list.
    #[cfg(feature = "parsed-types")]
    pub fn items<'b>(&mut self, items: impl IntoIterator<Item = &'b Item>) {
        for item in items {
            self.item(item);
        }
    }

    /// Closes the inner list and returns a serializer for its parameters.
    #[must_use]
    #[allow(clippy::missing_panics_doc)]
    pub fn finish(mut self) -> ParameterSerializer<'a> {
        let buffer = self.buffer.take().unwrap();
        buffer.push(')');
        ParameterSerializer { buffer }
    }
}
