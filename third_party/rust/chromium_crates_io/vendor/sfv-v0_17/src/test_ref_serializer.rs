use std::borrow::BorrowMut;

use crate::{
    Decimal, DictionarySerializer, ItemSerializer, ListSerializer, integer, key_ref, string_ref,
    token_ref,
};
#[cfg(feature = "parsed-types")]
use crate::{InnerList, Item, ListEntry, Parameters};

#[test]
fn test_fast_serialize_item() {
    fn check(mut ser: ItemSerializer<impl BorrowMut<String>>) {
        ser.parameter(key_ref("abc"), true);
        let output = ser.finish();
        assert_eq!("hello;abc", output.borrow());
    }

    check(ItemSerializer::new(token_ref("hello")));
    check(ItemSerializer::with_buffer(
        &mut String::new(),
        token_ref("hello"),
    ));

    let mut output = String::from(" ");
    ItemSerializer::with_buffer(&mut output, token_ref("hello"));
    assert_eq!(output, " hello");
}

#[test]
fn test_fast_serialize_list() {
    fn check(mut ser: ListSerializer<impl BorrowMut<String>>) {
        let mut params = ser.bare_item(token_ref("hello"));
        params.parameter(key_ref("key1"), true);
        params.parameter(key_ref("key2"), false);

        {
            let mut ser = ser.inner_list();
            ser.bare_item(string_ref("some_string"));
            ser.bare_item(12)
                .parameter(key_ref("inner-member-key"), true);
            ser.finish()
                .parameter(key_ref("inner-list-param"), token_ref("*"));
        }

        assert_eq!(
            Some(r#"hello;key1;key2=?0, ("some_string" 12;inner-member-key);inner-list-param=*"#),
            ser.finish().as_ref().map(|output| output.borrow().as_str()),
        );
    }

    check(ListSerializer::new());
    check(ListSerializer::with_buffer(&mut String::new()));
}

#[test]
fn test_fast_serialize_dict() {
    fn check(mut ser: DictionarySerializer<impl BorrowMut<String>>) {
        let mut params = ser.bare_item(key_ref("member1"), token_ref("hello"));
        params.parameter(key_ref("key1"), true);
        params.parameter(key_ref("key2"), false);

        let mut params = ser.bare_item(key_ref("member2"), true);
        params.parameter(
            key_ref("key3"),
            Decimal::from_integer_scaled_1000(integer(45_459)),
        );
        params.parameter(key_ref("key4"), string_ref("str"));

        {
            let mut ser = ser.inner_list(key_ref("key5"));
            ser.bare_item(45);
            ser.bare_item(0);
        }

        ser.bare_item(key_ref("key6"), string_ref("foo"));

        {
            let mut ser = ser.inner_list(key_ref("key7"));
            ser.bare_item(b"some_string");
            ser.bare_item(&b"other_string".to_vec());
            ser.finish().parameter(key_ref("lparam"), 10);
        }

        ser.bare_item(key_ref("key8"), true);

        assert_eq!(
            Some(
                r#"member1=hello;key1;key2=?0, member2;key3=45.459;key4="str", key5=(45 0), key6="foo", key7=(:c29tZV9zdHJpbmc=: :b3RoZXJfc3RyaW5n:);lparam=10, key8"#
            ),
            ser.finish().as_ref().map(|output| output.borrow().as_str()),
        );
    }

    check(DictionarySerializer::new());
    check(DictionarySerializer::with_buffer(&mut String::new()));
}

#[test]
fn test_serialize_empty() {
    assert_eq!(None, ListSerializer::new().finish());
    assert_eq!(None, DictionarySerializer::new().finish());

    let mut output = String::from(" ");
    assert_eq!(None, ListSerializer::with_buffer(&mut output).finish());

    let mut output = String::from(" ");
    assert_eq!(
        None,
        DictionarySerializer::with_buffer(&mut output).finish()
    );
}

// Regression test for https://github.com/undef1nd/sfv/issues/131.
#[test]
fn test_with_buffer_separator() {
    let mut output = String::from(" ");
    ListSerializer::with_buffer(&mut output).bare_item(1);
    assert_eq!(output, " 1");

    let mut output = String::from(" ");
    DictionarySerializer::with_buffer(&mut output).bare_item(key_ref("key1"), 1);
    assert_eq!(output, " key1=1");
}

#[test]
#[cfg(feature = "parsed-types")]
fn test_serialize_parsed_components() {
    let item = Item::with_params(
        token_ref("tok").to_owned(),
        Parameters::from_iter([(key_ref("a").to_owned(), true.into())]),
    );
    let inner_entry = ListEntry::InnerList(InnerList::with_params(
        vec![Item::new(1)],
        Parameters::from_iter([(key_ref("p").to_owned(), 2.into())]),
    ));

    let mut list_ser = ListSerializer::new();
    list_ser.item(&item);
    list_ser.member(&inner_entry);
    {
        let mut inner = list_ser.inner_list();
        inner.item(&item);
    }
    assert_eq!(
        list_ser.finish().as_deref(),
        Some("tok;a, (1);p=2, (tok;a)"),
    );

    let mut dict_ser = DictionarySerializer::new();
    dict_ser.item(key_ref("k1"), &item);
    dict_ser.member(key_ref("k2"), &inner_entry);
    assert_eq!(dict_ser.finish().as_deref(), Some("k1=tok;a, k2=(1);p=2"));
}
