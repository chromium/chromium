// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"

#include <array>
#include <cstdint>
#include <vector>

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/tflite/src/tensorflow/lite/core/c/common.h"
#include "third_party/tflite/src/tensorflow/lite/type_to_tflitetype.h"

namespace optimization_guide {
namespace {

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

}  // namespace
}  // namespace optimization_guide
