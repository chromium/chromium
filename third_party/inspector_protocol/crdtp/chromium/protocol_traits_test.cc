// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/inspector_protocol/crdtp/chromium/protocol_traits.h"

#include <cstdint>
#include <vector>

#include "base/json/json_reader.h"
#include "base/test/values_test_util.h"
#include "third_party/inspector_protocol/crdtp/cbor.h"
#include "third_party/inspector_protocol/crdtp/json.h"
#include "third_party/inspector_protocol/crdtp/status_test_support.h"
#include "third_party/inspector_protocol/crdtp/test_platform.h"

namespace crdtp {

namespace {

using base::test::IsJson;
using testing::Eq;

template <typename T, typename F>
T ConvertTo(const F& from) {
  std::vector<uint8_t> bytes;
  ProtocolTypeTraits<F>::Serialize(from, &bytes);
  DeserializerState deserializer(std::move(bytes));
  T to;
  bool rc = ProtocolTypeTraits<T>::Deserialize(&deserializer, &to);
  EXPECT_TRUE(rc) << deserializer.ErrorMessage(
      crdtp::MakeSpan("Error deserializing"));
  return to;
}

template <typename T>
T RoundTrip(const T& from) {
  return ConvertTo<T>(from);
}

TEST(ProtocolTraits, String) {
  const std::string kEmpty = "";
  EXPECT_THAT(RoundTrip(kEmpty), Eq(kEmpty));

  const std::string kHelloWorld = "Hello, world!";
  EXPECT_THAT(RoundTrip(kHelloWorld), Eq(kHelloWorld));

  std::string all_values(256, ' ');
  for (size_t i = 0; i < all_values.size(); ++i)
    all_values[i] = i;
  EXPECT_THAT(RoundTrip(all_values), Eq(all_values));
}

template <typename T>
class String16ProtocolTraitsTest : public testing::Test {};

using String16ProtocolTraitsTypes = testing::Types<std::string, base::Value>;
TYPED_TEST_SUITE(String16ProtocolTraitsTest, String16ProtocolTraitsTypes);

TYPED_TEST(String16ProtocolTraitsTest, MisalignedString) {
  // The one-byte CBOR header leaves the UTF-16LE payload misaligned in the
  // underlying buffer.
  alignas(char16_t) const uint8_t bytes[] = {0x42, 0xe9, 0x00};
  ASSERT_NE(reinterpret_cast<uintptr_t>(bytes + 1) % alignof(char16_t), 0u);
  DeserializerState deserializer(nullptr, bytes);
  ASSERT_EQ(deserializer.tokenizer()->TokenTag(), cbor::CBORTokenTag::STRING16);
  const auto payload = deserializer.tokenizer()->GetString16View();
  ASSERT_EQ(reinterpret_cast<uintptr_t>(payload.data()) % alignof(char16_t), 0u);

  TypeParam value;
  ASSERT_TRUE(ProtocolTypeTraits<TypeParam>::Deserialize(&deserializer, &value))
      << deserializer.ErrorMessage(MakeSpan("string"));
  EXPECT_EQ(value, TypeParam("\xc3\xa9"));
}

TYPED_TEST(String16ProtocolTraitsTest, MisalignedSurrogatePair) {
  // U+1F600 encoded as the UTF-16LE surrogate pair D83D DE00.
  alignas(char16_t) const uint8_t bytes[] = {0x44, 0x3d, 0xd8, 0x00, 0xde};
  ASSERT_NE(reinterpret_cast<uintptr_t>(bytes + 1) % alignof(char16_t), 0u);
  DeserializerState deserializer(nullptr, bytes);
  ASSERT_EQ(deserializer.tokenizer()->TokenTag(), cbor::CBORTokenTag::STRING16);
  const auto payload = deserializer.tokenizer()->GetString16View();
  ASSERT_EQ(reinterpret_cast<uintptr_t>(payload.data()) % alignof(char16_t), 0u);

  TypeParam value;
  ASSERT_TRUE(ProtocolTypeTraits<TypeParam>::Deserialize(&deserializer, &value))
      << deserializer.ErrorMessage(MakeSpan("string"));
  EXPECT_EQ(value, TypeParam("\xf0\x9f\x98\x80"));
}

TYPED_TEST(String16ProtocolTraitsTest, AlignedString) {
  // Start at an odd offset so the one-byte CBOR header aligns the UTF-16LE
  // payload to a 2-byte boundary.
  alignas(char16_t) const uint8_t storage[] = {0x00, 0x44, 0x3d, 0xd8, 0x00,
                                               0xde};
  span<uint8_t> bytes = span<uint8_t>(storage).subspan(1);
  ASSERT_EQ(reinterpret_cast<uintptr_t>(bytes.data() + 1) % alignof(char16_t),
            0u);
  DeserializerState deserializer(nullptr, bytes);
  ASSERT_EQ(deserializer.tokenizer()->TokenTag(), cbor::CBORTokenTag::STRING16);
  const auto payload = deserializer.tokenizer()->GetString16View();
  ASSERT_EQ(reinterpret_cast<uintptr_t>(payload.data()) % alignof(char16_t), 0u);

  TypeParam value;
  ASSERT_TRUE(ProtocolTypeTraits<TypeParam>::Deserialize(&deserializer, &value))
      << deserializer.ErrorMessage(MakeSpan("string"));
  EXPECT_EQ(value, TypeParam("\xf0\x9f\x98\x80"));
}

TYPED_TEST(String16ProtocolTraitsTest, EmptyString) {
  alignas(char16_t) const uint8_t bytes[] = {0x40};
  DeserializerState deserializer(nullptr, bytes);
  ASSERT_EQ(deserializer.tokenizer()->TokenTag(), cbor::CBORTokenTag::STRING16);

  TypeParam value;
  ASSERT_TRUE(ProtocolTypeTraits<TypeParam>::Deserialize(&deserializer, &value))
      << deserializer.ErrorMessage(MakeSpan("string"));
  EXPECT_EQ(value, TypeParam(""));
}

std::vector<uint8_t> MakeVector(const Binary& b) {
  return std::vector<uint8_t>(b.data(), b.data() + b.size());
}

TEST(ProtocolTraits, BinaryBasic) {
  const Binary empty;
  EXPECT_THAT(empty.size(), Eq(0UL));

  constexpr uint8_t data[] = {'H', 'e', 'l', 'l', 'o', ',', 0,
                              'w', 'o', 'r', 'l', 'd', '!', 0x80};
  const std::vector<uint8_t> data_vec(std::cbegin(data), std::cend(data));
  Binary binary = Binary::fromSpan(data);
  EXPECT_THAT(binary.toBase64(), Eq("SGVsbG8sAHdvcmxkIYA="));
  EXPECT_THAT(MakeVector(binary), Eq(data_vec));
  EXPECT_THAT(MakeVector(Binary::fromVector(data_vec)), Eq(data_vec));
  EXPECT_THAT(MakeVector(Binary::fromString(std::string(
                  reinterpret_cast<const char*>(data), sizeof data))),
              Eq(data_vec));
  bool success = false;
  EXPECT_THAT(MakeVector(Binary::fromBase64("SGVsbG8sAHdvcmxkIYA=", &success)),
              Eq(data_vec));
  Binary::fromBase64("SGVsbG8sAHdvcmxkIYA", &success);
  EXPECT_FALSE(success);
}

TEST(ProtocolTraits, BinarySerialization) {
  constexpr uint8_t data[] = {'H', 'e', 'l', 'l', 'o', ',', 0,
                              'w', 'o', 'r', 'l', 'd', '!', 0x80};
  Binary binary = Binary::fromSpan(data);

  EXPECT_THAT(MakeVector(RoundTrip(binary)), Eq(MakeVector(binary)));
}

TEST(ProtocolTraits, BinaryInvalidBase64) {
  std::vector<uint8_t> bytes;
  ProtocolTypeTraits<std::string>::Serialize("@#%&", &bytes);
  DeserializerState deserializer(std::move(bytes));
  Binary binary;
  bool rc = ProtocolTypeTraits<Binary>::Deserialize(&deserializer, &binary);
  EXPECT_THAT(rc, Eq(false));
  EXPECT_THAT(deserializer.status().ok(), Eq(false));
  EXPECT_THAT(deserializer.ErrorMessage(MakeSpan("error")),
              Eq("Failed to deserialize error - BINDINGS: invalid base64 "
                 "string at position 0"));
}

TEST(ProtocolTraits, PrimitiveValueSerialization) {
  EXPECT_THAT(RoundTrip(base::Value()), IsJson(base::Value()));

  EXPECT_THAT(ConvertTo<bool>(base::Value(false)), Eq(false));
  EXPECT_THAT(ConvertTo<bool>(base::Value(true)), Eq(true));
  EXPECT_THAT(RoundTrip(base::Value(false)), IsJson(base::Value(false)));
  EXPECT_THAT(RoundTrip(base::Value(true)), IsJson(base::Value(true)));

  EXPECT_THAT(ConvertTo<int>(base::Value(42)), 42);
  EXPECT_THAT(RoundTrip(base::Value(42)), IsJson(base::Value(42)));

  constexpr char kMessage[] = "We apologise for the inconvenience";
  EXPECT_THAT(ConvertTo<std::string>(base::Value(kMessage)), Eq(kMessage));
  EXPECT_THAT(RoundTrip(base::Value(kMessage)), IsJson(base::Value(kMessage)));

  EXPECT_THAT(ConvertTo<double>(base::Value(6.62607015e-34)),
              Eq(6.62607015e-34));
  EXPECT_THAT(RoundTrip(base::Value(6.62607015e-34)),
              IsJson(base::Value(6.62607015e-34)));
}

template <typename... Args>
base::ListValue MakeList(Args&&... args) {
  base::ListValue res;
  (res.Append(std::forward<Args>(args)), ...);
  return res;
}

TEST(ProtocolTraits, ListValueSerialization) {
  EXPECT_THAT(ConvertTo<std::vector<int>>(base::Value(base::ListValue())),
              Eq(std::vector<int>()));
  EXPECT_THAT(RoundTrip(base::Value(base::ListValue())),
              IsJson(base::Value(base::ListValue())));

  base::ListValue list = MakeList(2, 3, 5);
  base::Value list_value = base::Value(list.Clone());
  EXPECT_THAT(ConvertTo<std::vector<int>>(list_value),
              Eq(std::vector<int>{2, 3, 5}));
  EXPECT_THAT(ConvertTo<base::Value>(list), IsJson(list_value));
  EXPECT_THAT(RoundTrip(list_value), IsJson(list_value));

  base::Value list_of_lists_value =
      base::Value(MakeList(list_value.Clone(), MakeList("foo", "bar", "bazz"),
                           MakeList(base::Value())));
  EXPECT_THAT(RoundTrip(list_of_lists_value), IsJson(list_of_lists_value));
}

TEST(ProtocolTraits, DictValueSerialization) {
  base::DictValue dict;
  EXPECT_THAT(RoundTrip(base::Value(dict.Clone())),
              IsJson(base::Value(base::Value::Type::DICT)));
  dict.Set("int", 42);
  dict.Set("double", 2.718281828459045);
  dict.Set("string", "foo");
  dict.Set("list", base::Value(MakeList("bar", 42)));
  dict.Set("null", base::Value());
  dict.Set("dict", dict.Clone());
  EXPECT_THAT(ConvertTo<base::Value>(dict.Clone()),
              IsJson(base::Value(dict.Clone())));
  EXPECT_THAT(RoundTrip(base::Value(dict.Clone())),
              IsJson(base::Value(dict.Clone())));
}

TEST(ProtocolTraits, DictValueJSONConversion) {
  base::DictValue dict;

  dict.Set("int", 42);
  dict.Set("double", 2.718281828459045);
  dict.Set("string", "foo");
  dict.Set("list", base::Value(MakeList("bar", 42)));
  dict.Set("null", base::Value());
  dict.Set("dict", dict.Clone());

  std::vector<uint8_t> bytes;
  ProtocolTypeTraits<base::DictValue>::Serialize(dict, &bytes);

  std::string json;
  json::ConvertCBORToJSON(SpanFrom(bytes), &json);

  EXPECT_THAT(base::JSONReader::ReadDict(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS),
              testing::Optional(base::test::DictionaryHasValues(dict)));
}

// Appends an envelope with |contents| to |out|. The envelope header has
// |declared_size|, which can be different from the size of |contents|.
void AppendEnvelopeWithSize(uint32_t declared_size,
                            const std::vector<uint8_t>& contents,
                            std::vector<uint8_t>* out) {
  cbor::EnvelopeEncoder encoder;
  encoder.EncodeStart(out);
  // The header ends with the size: 4 bytes, most significant byte first.
  for (size_t i = 0; i < sizeof(uint32_t); ++i) {
    (*out)[out->size() - 1 - i] =
        static_cast<uint8_t>((declared_size >> (8 * i)) & 0xff);
  }
  out->insert(out->end(), contents.begin(), contents.end());
}

// Deserializes |bytes| as a T and returns the status of the deserializer.
template <typename T>
Status DeserializeStatus(std::vector<uint8_t> bytes) {
  DeserializerState deserializer(std::move(bytes));
  T value;
  const bool ok = ProtocolTypeTraits<T>::Deserialize(&deserializer, &value);
  EXPECT_EQ(ok, deserializer.status().ok());
  return deserializer.status();
}

TEST(ProtocolTraits, EnvelopeSizeEqualToContents) {
  // envelope({}) and envelope([]) with the correct size of 2.
  std::vector<uint8_t> map;
  AppendEnvelopeWithSize(
      2, {cbor::EncodeIndefiniteLengthMapStart(), cbor::EncodeStop()}, &map);
  EXPECT_THAT(DeserializeStatus<base::DictValue>(map), StatusIsOk());
  EXPECT_THAT(DeserializeStatus<base::Value>(map), StatusIsOk());

  std::vector<uint8_t> list;
  AppendEnvelopeWithSize(
      2, {cbor::EncodeIndefiniteLengthArrayStart(), cbor::EncodeStop()}, &list);
  EXPECT_THAT(DeserializeStatus<base::ListValue>(list), StatusIsOk());
  EXPECT_THAT(DeserializeStatus<base::Value>(list), StatusIsOk());
}

TEST(ProtocolTraits, DictEnvelopeSizeSmallerThanContents) {
  // envelope({}), and the envelope size is 1 instead of 2.
  std::vector<uint8_t> bytes;
  AppendEnvelopeWithSize(
      1, {cbor::EncodeIndefiniteLengthMapStart(), cbor::EncodeStop()}, &bytes);
  // The error position is the STOP token of the map.
  const size_t error_pos = bytes.size() - 1;
  EXPECT_THAT(
      DeserializeStatus<base::DictValue>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
  EXPECT_THAT(
      DeserializeStatus<base::Value>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
}

TEST(ProtocolTraits, DictEnvelopeSizeLargerThanContents) {
  // envelope({} <1 more byte>), and the envelope size is 3. The map has a
  // size of 2 bytes.
  std::vector<uint8_t> bytes;
  AppendEnvelopeWithSize(3,
                         {cbor::EncodeIndefiniteLengthMapStart(),
                          cbor::EncodeStop(), cbor::EncodeStop()},
                         &bytes);
  // The error position is the STOP token of the map.
  const size_t error_pos = bytes.size() - 2;
  EXPECT_THAT(
      DeserializeStatus<base::DictValue>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
  EXPECT_THAT(
      DeserializeStatus<base::Value>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
}

TEST(ProtocolTraits, ListEnvelopeSizeSmallerThanContents) {
  // envelope([]), and the envelope size is 1 instead of 2.
  std::vector<uint8_t> bytes;
  AppendEnvelopeWithSize(
      1, {cbor::EncodeIndefiniteLengthArrayStart(), cbor::EncodeStop()},
      &bytes);
  // The error position is the STOP token of the array.
  const size_t error_pos = bytes.size() - 1;
  EXPECT_THAT(
      DeserializeStatus<base::ListValue>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
  EXPECT_THAT(
      DeserializeStatus<base::Value>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
}

TEST(ProtocolTraits, ListEnvelopeSizeLargerThanContents) {
  // envelope([] <1 more byte>), and the envelope size is 3. The array has a
  // size of 2 bytes.
  std::vector<uint8_t> bytes;
  AppendEnvelopeWithSize(3,
                         {cbor::EncodeIndefiniteLengthArrayStart(),
                          cbor::EncodeStop(), cbor::EncodeStop()},
                         &bytes);
  // The error position is the STOP token of the array.
  const size_t error_pos = bytes.size() - 2;
  EXPECT_THAT(
      DeserializeStatus<base::ListValue>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
  EXPECT_THAT(
      DeserializeStatus<base::Value>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
}

TEST(ProtocolTraits, NestedListEnvelopeSizeSmallerThanContents) {
  // envelope({ "list": envelope([]) }). The size of the map envelope is
  // correct. The size of the array envelope is 1 instead of 2.
  std::vector<uint8_t> contents;
  contents.push_back(cbor::EncodeIndefiniteLengthMapStart());
  cbor::EncodeString8(SpanFrom("list"), &contents);
  AppendEnvelopeWithSize(
      1, {cbor::EncodeIndefiniteLengthArrayStart(), cbor::EncodeStop()},
      &contents);
  // The error position is the STOP token of the array.
  const size_t error_pos_in_contents = contents.size() - 1;
  contents.push_back(cbor::EncodeStop());

  std::vector<uint8_t> bytes;
  AppendEnvelopeWithSize(static_cast<uint32_t>(contents.size()), contents,
                         &bytes);
  const size_t header_size = bytes.size() - contents.size();
  const size_t error_pos = header_size + error_pos_in_contents;
  EXPECT_THAT(
      DeserializeStatus<base::DictValue>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
  EXPECT_THAT(
      DeserializeStatus<base::Value>(bytes),
      StatusIs(Error::CBOR_ENVELOPE_CONTENTS_LENGTH_MISMATCH, error_pos));
}

TEST(ProtocolTraits, TruncatedListValue) {
  // [ <EOF>
  std::vector<uint8_t> bytes = {cbor::EncodeIndefiniteLengthArrayStart()};
  EXPECT_THAT(DeserializeStatus<base::ListValue>(bytes),
              StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_ARRAY, bytes.size()));

  // [ 1 <EOF>
  cbor::EncodeInt32(1, &bytes);
  EXPECT_THAT(DeserializeStatus<base::ListValue>(bytes),
              StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_ARRAY, bytes.size()));

  // [ 1 <byte that the tokenizer rejects>
  const size_t error_pos = bytes.size();
  // Major type 7 (simple value), additional info 23 ("undefined").
  bytes.push_back(0xf7);
  EXPECT_THAT(DeserializeStatus<base::ListValue>(bytes),
              StatusIs(Error::CBOR_UNSUPPORTED_VALUE, error_pos));
}

TEST(ProtocolTraits, TruncatedDictValue) {
  // { <EOF>
  std::vector<uint8_t> bytes = {cbor::EncodeIndefiniteLengthMapStart()};
  EXPECT_THAT(DeserializeStatus<base::DictValue>(bytes),
              StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_MAP, bytes.size()));

  // { "key": 1 <EOF>
  cbor::EncodeString8(SpanFrom("key"), &bytes);
  cbor::EncodeInt32(1, &bytes);
  EXPECT_THAT(DeserializeStatus<base::DictValue>(bytes),
              StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_MAP, bytes.size()));

  // { "key": 1 <byte that the tokenizer rejects>
  const size_t error_pos = bytes.size();
  // Major type 7 (simple value), additional info 23 ("undefined").
  bytes.push_back(0xf7);
  EXPECT_THAT(DeserializeStatus<base::DictValue>(bytes),
              StatusIs(Error::CBOR_UNSUPPORTED_VALUE, error_pos));
}

TEST(ProtocolTraits, TruncatedValue) {
  // [ <EOF>
  const std::vector<uint8_t> list = {cbor::EncodeIndefiniteLengthArrayStart()};
  EXPECT_THAT(DeserializeStatus<base::Value>(list),
              StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_ARRAY, list.size()));

  // { <EOF>
  const std::vector<uint8_t> dict = {cbor::EncodeIndefiniteLengthMapStart()};
  EXPECT_THAT(DeserializeStatus<base::Value>(dict),
              StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_MAP, dict.size()));

  // envelope([ <EOF>, and the envelope size is correct for the contents.
  std::vector<uint8_t> list_in_envelope;
  AppendEnvelopeWithSize(1, list, &list_in_envelope);
  EXPECT_THAT(DeserializeStatus<base::Value>(list_in_envelope),
              StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_ARRAY,
                       list_in_envelope.size()));

  // envelope({ <EOF>, and the envelope size is correct for the contents.
  std::vector<uint8_t> dict_in_envelope;
  AppendEnvelopeWithSize(1, dict, &dict_in_envelope);
  EXPECT_THAT(
      DeserializeStatus<base::Value>(dict_in_envelope),
      StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_MAP, dict_in_envelope.size()));

  // { "list": [ <EOF>
  std::vector<uint8_t> nested = {cbor::EncodeIndefiniteLengthMapStart()};
  cbor::EncodeString8(SpanFrom("list"), &nested);
  nested.push_back(cbor::EncodeIndefiniteLengthArrayStart());
  EXPECT_THAT(DeserializeStatus<base::Value>(nested),
              StatusIs(Error::CBOR_UNEXPECTED_EOF_IN_ARRAY, nested.size()));
}

}  // namespace

}  // namespace crdtp
