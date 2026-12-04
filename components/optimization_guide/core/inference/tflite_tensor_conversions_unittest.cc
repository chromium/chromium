// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/tflite/src/tensorflow/lite/core/c/common.h"
#include "third_party/tflite/src/tensorflow/lite/string_util.h"
#include "third_party/tflite/src/tensorflow/lite/type_to_tflitetype.h"

namespace optimization_guide {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;
using testing::Optional;

template <typename T, size_t N>
TfLiteTensor MakeTensor(std::array<T, N>& storage) {
  TfLiteTensor tensor = {};
  tensor.type = tflite::typeToTfLiteType<T>();
  tensor.data.data = storage.data();
  tensor.bytes = sizeof(storage);
  return tensor;
}

using NumericTypes =
    testing::Types<float, double, int64_t, uint64_t, int32_t, int16_t, uint8_t>;
template <typename T>
class NumericTensorConversionsTest : public testing::Test {};
TYPED_TEST_SUITE(NumericTensorConversionsTest, NumericTypes);

TYPED_TEST(NumericTensorConversionsTest, CopiesSpanAndReadsEveryElement) {
  const std::array<TypeParam, 3> input = {1, 2, 3};
  std::array<TypeParam, 3> storage = {};
  TfLiteTensor tensor = MakeTensor(storage);
  ASSERT_TRUE(WriteToTensor<TypeParam>(input, &tensor));
  EXPECT_EQ(storage, input);
  ASSERT_TRUE(VectorFromTensor<TypeParam>(&tensor).has_value());
  EXPECT_EQ(VectorFromTensor<TypeParam>(&tensor),
            (std::vector<TypeParam>{1, 2, 3}));
}

TYPED_TEST(NumericTensorConversionsTest, CopiesScalar) {
  std::array<TypeParam, 1> storage = {};
  TfLiteTensor tensor = MakeTensor(storage);
  ASSERT_TRUE(WriteToTensor<TypeParam>(7, &tensor));
  EXPECT_EQ(storage[0], TypeParam{7});
}

TEST(TensorConversionsTest, CopiesBooleanScalar) {
  std::array<bool, 1> storage = {false};
  TfLiteTensor tensor = MakeTensor(storage);
  ASSERT_TRUE(WriteToTensor<bool>(true, &tensor));
  EXPECT_TRUE(storage[0]);
}

TEST(TensorConversionsTest, CopiesBooleanSpan) {
  const std::array<bool, 2> input = {true, false};
  std::array<bool, 2> storage = {false, true};
  TfLiteTensor tensor = MakeTensor(storage);
  ASSERT_TRUE(WriteToTensor<bool>(input, &tensor));
  EXPECT_EQ(storage, input);
}

using tflite_tensor_conversions_internal::SupportedNumericTensorType;
static_assert(SupportedNumericTensorType<float>);
static_assert(SupportedNumericTensorType<bool>);
static_assert(!SupportedNumericTensorType<const float>);
static_assert(!SupportedNumericTensorType<long double>);
static_assert(!SupportedNumericTensorType<char>);
static_assert(!SupportedNumericTensorType<void*>);

template <typename T>
concept CanDeduceWriteType =
    requires(T value, TfLiteTensor* tensor) { WriteToTensor(value, tensor); };
static_assert(!CanDeduceWriteType<float>);
static_assert(!CanDeduceWriteType<base::span<const float>>);

template <typename T>
concept CanReadVector =
    requires(const TfLiteTensor* tensor) { VectorFromTensor<T>(tensor); };
static_assert(!CanReadVector<bool>);

TYPED_TEST(NumericTensorConversionsTest, ViewsReferToTensorStorage) {
  std::array<TypeParam, 3> storage = {1, 2, 3};
  TfLiteTensor tensor = MakeTensor(storage);
  auto read = TensorData<TypeParam>(&tensor);
  auto write = MutableTensorData<TypeParam, 3>(&tensor);
  ASSERT_TRUE(read);
  ASSERT_TRUE(write);
  EXPECT_EQ(read->data(), storage.data());
  EXPECT_EQ(write->data(), storage.data());
  EXPECT_EQ(read->size(), 3u);
  (*write)[1] = TypeParam{7};
  EXPECT_EQ((*read)[1], TypeParam{7});
  EXPECT_EQ(storage[1], TypeParam{7});
  EXPECT_FALSE((TensorData<TypeParam, 2>(&tensor)));
  EXPECT_FALSE((MutableTensorData<TypeParam, 4>(&tensor)));
  EXPECT_FALSE(ValueFromTensor<TypeParam>(&tensor));
}

TYPED_TEST(NumericTensorConversionsTest, ReadsScalar) {
  std::array<TypeParam, 1> storage = {7};
  TfLiteTensor tensor = MakeTensor(storage);
  EXPECT_EQ(ValueFromTensor<TypeParam>(&tensor), TypeParam{7});
}

TEST(TensorConversionsTest, ReadsBooleanScalar) {
  std::array<bool, 1> storage = {true};
  TfLiteTensor tensor = MakeTensor(storage);
  EXPECT_EQ(ValueFromTensor<bool>(&tensor), true);
}

TEST(TensorConversionsTest, RejectsMisalignedStorageWithoutWriting) {
  alignas(float) std::array<char, 2 * sizeof(float)> storage = {};
  TfLiteTensor tensor = {};
  tensor.type = kTfLiteFloat32;
  tensor.data.raw = base::span(storage).subspan<1>().data();
  tensor.bytes = sizeof(float);
  EXPECT_FALSE(TensorData<float>(&tensor));
  EXPECT_FALSE(MutableTensorData<float>(&tensor));
  EXPECT_FALSE(ValueFromTensor<float>(&tensor));
  EXPECT_FALSE(VectorFromTensor<float>(&tensor));
  EXPECT_FALSE(WriteToTensor<float>(7.0f, &tensor));
  EXPECT_EQ(storage, (std::array<char, 2 * sizeof(float)>{}));
}

TEST(TensorConversionsTest, EmptyAllocatedTensorHasAnEmptyView) {
  std::array<float, 1> storage = {7.0f};
  TfLiteTensor tensor = MakeTensor(storage);
  tensor.bytes = 0;
  auto read = TensorData<float, 0>(&tensor);
  auto write = MutableTensorData<float, 0>(&tensor);
  ASSERT_TRUE(read);
  ASSERT_TRUE(write);
  EXPECT_TRUE(read->empty());
  EXPECT_TRUE(write->empty());
  EXPECT_EQ(VectorFromTensor<float>(&tensor), std::vector<float>());
  EXPECT_TRUE(WriteToTensor<float>(base::span<const float>(), &tensor));
  EXPECT_FALSE(ValueFromTensor<float>(&tensor));
  EXPECT_EQ(storage[0], 7.0f);
}

TEST(TensorConversionsTest, AcceptsVectorInput) {
  const std::vector<float> input = {1.0f, 2.0f};
  std::array<float, 2> storage = {};
  TfLiteTensor tensor = MakeTensor(storage);
  ASSERT_TRUE(WriteToTensor<float>(input, &tensor));
  EXPECT_EQ(storage, (std::array<float, 2>{1.0f, 2.0f}));
}

TEST(TensorConversionsTest, RejectsMismatchedInputTypeWithoutChangingTensor) {
  std::array<int32_t, 2> storage = {7, 8};
  TfLiteTensor tensor = MakeTensor(storage);
  const std::array<float, 2> input = {1.0f, 2.0f};
  EXPECT_FALSE(WriteToTensor<float>(input, &tensor));
  EXPECT_EQ(storage, (std::array<int32_t, 2>{7, 8}));
}

TEST(TensorConversionsTest, RejectsMismatchedInputSizeWithoutChangingTensor) {
  std::array<float, 2> storage = {7.0f, 8.0f};
  TfLiteTensor tensor = MakeTensor(storage);
  const std::array<float, 1> too_short = {1.0f};
  const std::array<float, 3> too_long = {1.0f, 2.0f, 3.0f};
  EXPECT_FALSE(WriteToTensor<float>(too_short, &tensor));
  EXPECT_FALSE(WriteToTensor<float>(too_long, &tensor));
  EXPECT_EQ(storage, (std::array<float, 2>{7.0f, 8.0f}));
}

TEST(TensorConversionsTest, RejectsScalarWithIncorrectStorageSize) {
  std::array<int64_t, 2> storage = {7, 8};
  TfLiteTensor tensor = MakeTensor(storage);
  EXPECT_FALSE(WriteToTensor<int64_t>(1, &tensor));
  tensor.bytes = sizeof(int64_t) - 1;
  EXPECT_FALSE(WriteToTensor<int64_t>(1, &tensor));
  tensor.bytes = 0;
  EXPECT_FALSE(WriteToTensor<int64_t>(1, &tensor));
  EXPECT_EQ(storage, (std::array<int64_t, 2>{7, 8}));
}

TEST(TensorConversionsTest, RejectsNullTensor) {
  const std::array<float, 1> input = {1.0f};
  EXPECT_FALSE(WriteToTensor<float>(input, nullptr));
  EXPECT_FALSE(WriteToTensor<float>(1.0f, nullptr));
  EXPECT_FALSE(VectorFromTensor<float>(nullptr).has_value());
  EXPECT_FALSE(TensorData<float>(nullptr));
  EXPECT_FALSE(MutableTensorData<float>(nullptr));
  EXPECT_FALSE(ValueFromTensor<float>(nullptr));
}

TEST(TensorConversionsTest, RejectsUnallocatedNumericStorage) {
  TfLiteTensor tensor = {};
  tensor.type = kTfLiteFloat32;
  tensor.bytes = sizeof(float);
  const std::array<float, 1> input = {1.0f};
  EXPECT_FALSE(WriteToTensor<float>(input, &tensor));
  EXPECT_FALSE(WriteToTensor<float>(1.0f, &tensor));
  EXPECT_FALSE(VectorFromTensor<float>(&tensor).has_value());
}

TEST(TensorConversionsTest, RejectsEmptyNumericTensorWithoutStorage) {
  TfLiteTensor tensor = {};
  tensor.type = kTfLiteFloat32;
  EXPECT_FALSE(WriteToTensor<float>(base::span<const float>(), &tensor));
  EXPECT_FALSE(VectorFromTensor<float>(&tensor).has_value());
}

TEST(TensorConversionsTest, RejectsPartialElement) {
  std::array<int64_t, 2> storage = {2, 3};
  TfLiteTensor tensor = MakeTensor(storage);
  tensor.bytes -= 1;
  EXPECT_FALSE(VectorFromTensor<int64_t>(&tensor).has_value());
  EXPECT_FALSE(MutableTensorData<int64_t>(&tensor));
}

TEST(TensorConversionsTest, RejectsMismatchedOutputType) {
  std::array<int32_t, 2> storage = {2, 3};
  TfLiteTensor tensor = MakeTensor(storage);
  EXPECT_FALSE(VectorFromTensor<float>(&tensor).has_value());
}

class StringTensorConversionsTest : public testing::Test {
 protected:
  void SetUp() override { tensor_.type = kTfLiteString; }
  void TearDown() override { TfLiteTensorFree(&tensor_); }
  TfLiteTensor tensor_ = {};
};

TEST_F(StringTensorConversionsTest, ReadsStringsIncludingEmptyAndEmbeddedNull) {
  const std::vector<std::string> input = {"hello", "", std::string("a\0b", 3)};
  tflite::DynamicBuffer buffer;
  for (const std::string& value : input) {
    ASSERT_EQ(buffer.AddString(value.data(), value.size()), kTfLiteOk);
  }
  buffer.WriteToTensorAsVector(&tensor_);
  EXPECT_EQ(StringVectorFromTensor(&tensor_), input);
}

TEST_F(StringTensorConversionsTest, ReadsEmptyStringList) {
  tflite::DynamicBuffer buffer;
  buffer.WriteToTensorAsVector(&tensor_);
  EXPECT_THAT(StringVectorFromTensor(&tensor_), Optional(IsEmpty()));
}

TEST_F(StringTensorConversionsTest, CopiesScalarStringView) {
  const std::string input("a\0b", 3);
  ASSERT_TRUE(WriteStringToTensor(std::string_view(input), &tensor_));
  ASSERT_NE(tensor_.dims, nullptr);
  ASSERT_EQ(tensor_.dims->size, 1);
  EXPECT_EQ(tensor_.dims->data[0], 1);
  EXPECT_THAT(StringVectorFromTensor(&tensor_), Optional(ElementsAre(input)));
}

TEST_F(StringTensorConversionsTest, ReplacesExistingStringsAndShape) {
  const std::string_view input = "old";
  ASSERT_TRUE(WriteStringToTensor(input, &tensor_));
  ASSERT_TRUE(WriteStringToTensor(std::string_view("new"), &tensor_));
  ASSERT_NE(tensor_.dims, nullptr);
  EXPECT_EQ(tensor_.dims->data[0], 1);
  EXPECT_THAT(StringVectorFromTensor(&tensor_), Optional(ElementsAre("new")));
}

TEST_F(StringTensorConversionsTest, CopiesEmptyString) {
  ASSERT_TRUE(WriteStringToTensor(std::string_view(), &tensor_));
  EXPECT_THAT(StringVectorFromTensor(&tensor_), Optional(ElementsAre("")));
}

TEST(TensorConversionsTest, RejectsStringTypeMismatchWithoutMutation) {
  std::array<int32_t, 1> storage = {7};
  TfLiteTensor tensor = MakeTensor(storage);
  EXPECT_FALSE(WriteStringToTensor(std::string_view("new"), &tensor));
  EXPECT_FALSE(StringVectorFromTensor(&tensor).has_value());
  EXPECT_EQ(storage[0], 7);
  EXPECT_EQ(tensor.type, kTfLiteInt32);
  EXPECT_EQ(tensor.dims, nullptr);
}

TEST(TensorConversionsTest, RejectsNullStringTensor) {
  EXPECT_FALSE(WriteStringToTensor(std::string_view("new"), nullptr));
  EXPECT_FALSE(StringVectorFromTensor(nullptr).has_value());
}

TEST_F(StringTensorConversionsTest, RejectsUnallocatedStringStorage) {
  EXPECT_FALSE(StringVectorFromTensor(&tensor_).has_value());
}

TEST(TensorConversionsTest, ReadsUnalignedStringBuffer) {
  alignas(int32_t) std::array<char, 13> storage = {};
  const std::array<int32_t, 3> header = {1, 12, 12};
  base::as_writable_byte_span(storage).subspan(1u).copy_from(
      base::as_byte_span(header));
  TfLiteTensor tensor = {};
  tensor.type = kTfLiteString;
  tensor.data.raw = base::span(storage).subspan(1u).data();
  tensor.bytes = storage.size() - 1;
  EXPECT_THAT(StringVectorFromTensor(&tensor), Optional(ElementsAre("")));
}

TEST(TensorConversionsTest, RejectsMalformedStringBuffer) {
  struct TestCase {
    std::string_view name;
    std::vector<int32_t> buffer;
  };
  const TestCase cases[] = {
      {"negative count", {-1, 8}},
      {"count exceeds offset table", {std::numeric_limits<int32_t>::max(), 8}},
      {"missing first offset", {1}},
      {"last offset past end", {1, 12, 20, 0}},
      {"first offset inside header", {1, 8, 16, 0}},
      {"negative first offset", {1, -1, 16, 0}},
      {"decreasing offsets", {2, 16, 12, 20, 0}},
      {"first offset past header", {1, 16, 16, 0}},
      {"trailing bytes after last offset", {1, 12, 12, 0}},
  };
  for (const auto& [name, buffer] : cases) {
    SCOPED_TRACE(name);
    TfLiteTensor tensor = {};
    tensor.type = kTfLiteString;
    tensor.data.raw_const = reinterpret_cast<const char*>(buffer.data());
    tensor.bytes = buffer.size() * sizeof(int32_t);
    EXPECT_FALSE(StringVectorFromTensor(&tensor).has_value());
  }
}

}  // namespace
}  // namespace optimization_guide
