// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"

#include <cmath>
#include <limits>
#include <numeric>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/stack_allocated.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest-death-test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/numeric/int128.h"
#include "third_party/blink/renderer/bindings/core/v8/async_sequence.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl_bigint.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_internals.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_test_sequence_callback.h"
#include "third_party/blink/renderer/core/testing/internals.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/to_blink_string.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8-callbacks.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-persistent-handle.h"
#include "v8/include/v8-primitive.h"

namespace blink {

namespace {

v8::Local<v8::Object> EvaluateScriptForObject(V8TestingScope& scope,
                                              const char* source) {
  v8::Local<v8::Script> script =
      v8::Script::Compile(scope.GetContext(),
                          V8String(scope.GetIsolate(), source))
          .ToLocalChecked();
  return script->Run(scope.GetContext()).ToLocalChecked().As<v8::Object>();
}

v8::Local<v8::Array> EvaluateScriptForArray(V8TestingScope& scope,
                                            const char* source) {
  return EvaluateScriptForObject(scope, source).As<v8::Array>();
}

TEST(NativeValueTraitsImplTest, IDLInterface) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  DummyExceptionStateForTesting exception_state;
  Internals* internals = NativeValueTraits<Internals>::NativeValue(
      scope.GetIsolate(), v8::Number::New(scope.GetIsolate(), 42),
      exception_state);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ("Failed to convert value to 'Internals'.",
            exception_state.Message());
  EXPECT_EQ(nullptr, internals);
}

TEST(NativeValueTraitsImplTest, IDLRecord) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  {
    v8::Local<v8::Object> v8_object = v8::Object::New(scope.GetIsolate());
    NonThrowableExceptionState exception_state;
    const auto& record =
        NativeValueTraits<IDLRecord<IDLString, IDLOctet>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_TRUE(record.empty());
  }
  {
    v8::Local<v8::Object> v8_object =
        EvaluateScriptForObject(scope, "({ foo: 42, bar: -1024 })");

    NonThrowableExceptionState exception_state;
    const auto& record =
        NativeValueTraits<IDLRecord<IDLByteString, IDLLong>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_EQ(2U, record.size());
    EXPECT_EQ(std::make_pair(String("foo"), int32_t(42)), record[0]);
    EXPECT_EQ(std::make_pair(String("bar"), int32_t(-1024)), record[1]);
  }
  {
    v8::Local<v8::Object> v8_object =
        EvaluateScriptForObject(scope,
                                "Object.defineProperties({}, {"
                                "  foo: {value: 34, enumerable: true},"
                                "  bar: {value: -1024, enumerable: false},"
                                "  baz: {value: 42, enumerable: true},"
                                "})");

    NonThrowableExceptionState exception_state;
    const auto& record =
        NativeValueTraits<IDLRecord<IDLByteString, IDLLong>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_EQ(2U, record.size());
    EXPECT_EQ(std::make_pair(String("foo"), int32_t(34)), record[0]);
    EXPECT_EQ(std::make_pair(String("baz"), int32_t(42)), record[1]);
  }
  {
    // Exceptions are being thrown in this test, so we need another scope.
    V8TestingScope scope2;
    v8::Local<v8::Object> original_object = EvaluateScriptForObject(
        scope, "(self.originalObject = {foo: 34, bar: 42})");

    NonThrowableExceptionState exception_state;
    const auto& record =
        NativeValueTraits<IDLRecord<IDLString, IDLLong>>::NativeValue(
            scope.GetIsolate(), original_object, exception_state);
    EXPECT_EQ(2U, record.size());

    v8::Local<v8::Proxy> proxy =
        EvaluateScriptForObject(scope,
                                "new Proxy(self.originalObject, {"
                                "  getOwnPropertyDescriptor() {"
                                "    return {"
                                "      configurable: true,"
                                "      get enumerable() { throw 'bogus!'; },"
                                "    };"
                                "  }"
                                "})")
            .As<v8::Proxy>();

    v8::TryCatch try_catch(scope.GetIsolate());
    const auto& record_from_proxy =
        NativeValueTraits<IDLRecord<IDLString, IDLLong>>::NativeValue(
            scope.GetIsolate(), proxy,
            PassThroughException(scope.GetIsolate()));
    EXPECT_EQ(0U, record_from_proxy.size());
    EXPECT_TRUE(try_catch.HasCaught());
    v8::Local<v8::Value> v8_exception = try_catch.Exception();
    EXPECT_TRUE(v8_exception->IsString());
    EXPECT_TRUE(
        V8String(scope.GetIsolate(), "bogus!")
            ->Equals(
                scope.GetContext(),
                v8_exception->ToString(scope.GetContext()).ToLocalChecked())
            .ToChecked());
  }
  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(
        scope, "({foo: 42, bar: 0, xx: true, abcd: false})");

    NonThrowableExceptionState exception_state;
    const auto& record =
        NativeValueTraits<IDLRecord<IDLByteString, IDLBoolean>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_EQ(4U, record.size());
    EXPECT_EQ(std::make_pair(String("foo"), true), record[0]);
    EXPECT_EQ(std::make_pair(String("bar"), false), record[1]);
    EXPECT_EQ(std::make_pair(String("xx"), true), record[2]);
    EXPECT_EQ(std::make_pair(String("abcd"), false), record[3]);
  }
  {
    v8::Local<v8::Array> v8_string_array = EvaluateScriptForArray(
        scope, "Object.assign(['Hello, World!', 'Hi, Mom!'], {foo: 'Ohai'})");

    NonThrowableExceptionState exception_state;
    const auto& record =
        NativeValueTraits<IDLRecord<IDLUSVString, IDLString>>::NativeValue(
            scope.GetIsolate(), v8_string_array, exception_state);
    EXPECT_EQ(3U, record.size());
    EXPECT_EQ(std::make_pair(String("0"), String("Hello, World!")), record[0]);
    EXPECT_EQ(std::make_pair(String("1"), String("Hi, Mom!")), record[1]);
    EXPECT_EQ(std::make_pair(String("foo"), String("Ohai")), record[2]);
  }
  {
    v8::Local<v8::Object> v8_object =
        EvaluateScriptForObject(scope, "({[Symbol.toStringTag]: 34, foo: 42})");

    // The presence of symbols should throw a TypeError when the conversion to
    // the record's key type is attempted.
    DummyExceptionStateForTesting exception_state;
    const auto& record =
        NativeValueTraits<IDLRecord<IDLString, IDLShort>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_TRUE(record.empty());
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_TRUE(exception_state.Message().empty());
  }
  {
    v8::Local<v8::Object> v8_object =
        EvaluateScriptForObject(scope, "Object.create({foo: 34, bar: 512})");

    NonThrowableExceptionState exception_state;
    auto record =
        NativeValueTraits<IDLRecord<IDLString, IDLUnsignedLong>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_TRUE(record.empty());

    v8_object =
        EvaluateScriptForObject(scope,
                                "Object.assign("
                                "    Object.create({foo: 34, bar: 512}),"
                                "    {quux: 42, foo: 1024})");
    record =
        NativeValueTraits<IDLRecord<IDLString, IDLUnsignedLong>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_EQ(2U, record.size());
    EXPECT_EQ(std::make_pair(String("quux"), uint32_t(42)), record[0]);
    EXPECT_EQ(std::make_pair(String("foo"), uint32_t(1024)), record[1]);
  }
  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(
        scope, "({foo: ['Hello, World!', 'Hi, Mom!']})");

    NonThrowableExceptionState exception_state;
    const auto& record =
        NativeValueTraits<IDLRecord<IDLString, IDLSequence<IDLString>>>::
            NativeValue(scope.GetIsolate(), v8_object, exception_state);
    EXPECT_EQ(1U, record.size());
    EXPECT_EQ("foo", record[0].first);
    EXPECT_EQ("Hello, World!", record[0].second[0]);
    EXPECT_EQ("Hi, Mom!", record[0].second[1]);
  }
}

TEST(NativeValueTraitsImplTest, IDLAsyncSequence) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  {
    // 1. If Type(V) is not Object, throw a TypeError.
    DummyExceptionStateForTesting exception_state;
    EXPECT_FALSE(NativeValueTraits<IDLAsyncSequence<IDLString>>::NativeValue(
        scope.GetIsolate(), V8String(scope.GetIsolate(), "not an object"),
        exception_state));
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
  }
  {
    // An object with neither iteration method is step 3.2's TypeError.
    DummyExceptionStateForTesting exception_state;
    EXPECT_FALSE(NativeValueTraits<IDLAsyncSequence<IDLString>>::NativeValue(
        scope.GetIsolate(), v8::Object::New(scope.GetIsolate()),
        exception_state));
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
  }
  {
    NonThrowableExceptionState exception_state;
    EXPECT_TRUE(NativeValueTraits<IDLAsyncSequence<IDLString>>::NativeValue(
        scope.GetIsolate(), v8::Array::New(scope.GetIsolate()),
        exception_state));
  }
}

TEST(NativeValueTraitsImplTest, IDLAsyncSequenceNullable) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  {
    NonThrowableExceptionState exception_state;
    EXPECT_FALSE(
        NativeValueTraits<IDLNullable<IDLAsyncSequence<IDLString>>>::
            NativeValue(scope.GetIsolate(), v8::Null(scope.GetIsolate()),
                        exception_state));
  }
  {
    NonThrowableExceptionState exception_state;
    EXPECT_TRUE(
        NativeValueTraits<IDLNullable<IDLAsyncSequence<IDLString>>>::
            NativeValue(scope.GetIsolate(), v8::Array::New(scope.GetIsolate()),
                        exception_state));
  }
}

TEST(NativeValueTraitsImplTest, IDLSequence) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  {
    v8::Local<v8::Array> v8_array = v8::Array::New(scope.GetIsolate());
    NonThrowableExceptionState exception_state;
    const auto& sequence =
        NativeValueTraits<IDLSequence<IDLOctet>>::NativeValue(
            scope.GetIsolate(), v8_array, exception_state);
    EXPECT_TRUE(sequence.empty());
  }
  {
    v8::Local<v8::Array> v8_array =
        EvaluateScriptForArray(scope, "[0, 1, 2, 3, 4]");
    NonThrowableExceptionState exception_state;
    const auto& sequence = NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
        scope.GetIsolate(), v8_array, exception_state);
    EXPECT_EQ(Vector<int32_t>({0, 1, 2, 3, 4}), sequence);
  }
  {
    const double double_pi = 3.141592653589793238;
    const float float_pi = double_pi;
    v8::Local<v8::Array> v8_real_array =
        EvaluateScriptForArray(scope, "[3.141592653589793238]");

    NonThrowableExceptionState exception_state;
    Vector<double> double_vector =
        NativeValueTraits<IDLSequence<IDLDouble>>::NativeValue(
            scope.GetIsolate(), v8_real_array, exception_state);
    EXPECT_EQ(1U, double_vector.size());
    EXPECT_EQ(double_pi, double_vector[0]);

    Vector<float> float_vector =
        NativeValueTraits<IDLSequence<IDLFloat>>::NativeValue(
            scope.GetIsolate(), v8_real_array, exception_state);
    EXPECT_EQ(1U, float_vector.size());
    EXPECT_EQ(float_pi, float_vector[0]);
  }
  {
    v8::Local<v8::Array> v8_array =
        EvaluateScriptForArray(scope, "['Vini, vidi, vici.', 65535, 0.125]");

    NonThrowableExceptionState exception_state;
    HeapVector<ScriptValue> script_value_vector =
        NativeValueTraits<IDLSequence<IDLAny>>::NativeValue(
            scope.GetIsolate(), v8_array, exception_state);
    EXPECT_EQ(3U, script_value_vector.size());
    String report_on_zela;
    EXPECT_TRUE(script_value_vector[0].ToString(report_on_zela));
    EXPECT_EQ("Vini, vidi, vici.", report_on_zela);
    EXPECT_EQ(65535U,
              ToUInt32(scope.GetIsolate(), script_value_vector[1].V8Value(),
                       kNormalConversion, exception_state));
  }
  {
    v8::Local<v8::Array> v8_string_array_array =
        EvaluateScriptForArray(scope, "[['foo', 'bar'], ['x', 'y', 'z']]");

    NonThrowableExceptionState exception_state;
    Vector<Vector<String>> string_vector_vector =
        NativeValueTraits<IDLSequence<IDLSequence<IDLString>>>::NativeValue(
            scope.GetIsolate(), v8_string_array_array, exception_state);
    EXPECT_EQ(2U, string_vector_vector.size());
    EXPECT_EQ(2U, string_vector_vector[0].size());
    EXPECT_EQ("foo", string_vector_vector[0][0]);
    EXPECT_EQ("bar", string_vector_vector[0][1]);
    EXPECT_EQ(3U, string_vector_vector[1].size());
    EXPECT_EQ("x", string_vector_vector[1][0]);
    EXPECT_EQ("y", string_vector_vector[1][1]);
    EXPECT_EQ("z", string_vector_vector[1][2]);
  }
  {
    v8::Local<v8::Array> v8_array =
        EvaluateScriptForArray(scope,
                               "let arr = [1, 2, 3];"
                               "let iterations = ["
                               "  {done: false, value: 8},"
                               "  {done: false, value: 5},"
                               "  {done: true}"
                               "];"
                               "arr[Symbol.iterator] = function() {"
                               "  let i = 0;"
                               "  return {next: () => iterations[i++]};"
                               "}; arr");

    NonThrowableExceptionState exception_state;
    const auto& sequence = NativeValueTraits<IDLSequence<IDLByte>>::NativeValue(
        scope.GetIsolate(), v8_array, exception_state);
    EXPECT_EQ(Vector<int8_t>({1, 2, 3}), sequence);
  }
  {
    v8::Local<v8::Object> v8_object =
        EvaluateScriptForObject(scope,
                                "let obj = {"
                                "  iterations: ["
                                "    {done: false, value: 55},"
                                "    {done: false, value: 0},"
                                "    {done: true, value: 99}"
                                "  ],"
                                "  [Symbol.iterator]() {"
                                "    let i = 0;"
                                "    return {next: () => this.iterations[i++]};"
                                "  }"
                                "}; obj");

    NonThrowableExceptionState exception_state;
    const auto& byte_sequence =
        NativeValueTraits<IDLSequence<IDLByte>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_EQ(Vector<int8_t>({55, 0}), byte_sequence);
    const auto& boolean_sequence =
        NativeValueTraits<IDLSequence<IDLBoolean>>::NativeValue(
            scope.GetIsolate(), v8_object, exception_state);
    EXPECT_EQ(Vector<bool>({true, false}), boolean_sequence);
  }
}

TEST(NativeValueTraitsImplTest, NumericIDLSequenceFastPath) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  NonThrowableExceptionState exception_state;

  // Packed Smi array.
  {
    v8::Local<v8::Array> v8_array =
        EvaluateScriptForArray(scope, "[0, 1, -1, 42]");
    EXPECT_EQ(Vector<int32_t>({0, 1, -1, 42}),
              NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
                  isolate, v8_array, exception_state));
    EXPECT_EQ(Vector<uint32_t>({0u, 1u, 0xFFFFFFFFu, 42u}),
              NativeValueTraits<IDLSequence<IDLUnsignedLong>>::NativeValue(
                  isolate, v8_array, exception_state));
    EXPECT_EQ(Vector<float>({0.0f, 1.0f, -1.0f, 42.0f}),
              NativeValueTraits<IDLSequence<IDLUnrestrictedFloat>>::NativeValue(
                  isolate, v8_array, exception_state));
    EXPECT_EQ(
        Vector<double>({0.0, 1.0, -1.0, 42.0}),
        NativeValueTraits<IDLSequence<IDLUnrestrictedDouble>>::NativeValue(
            isolate, v8_array, exception_state));
  }

  // Packed double array including wrap-around and non-finite values.
  {
    v8::Local<v8::Array> v8_array = EvaluateScriptForArray(
        scope, "[1.5, -2.5, 2147483648.0, Infinity, -Infinity, NaN]");
    EXPECT_EQ(
        Vector<int32_t>({1, -2, std::numeric_limits<int32_t>::min(), 0, 0, 0}),
        NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(isolate, v8_array,
                                                             exception_state));
    EXPECT_EQ(Vector<uint32_t>({1u, 0xFFFFFFFEu, 0x80000000u, 0u, 0u, 0u}),
              NativeValueTraits<IDLSequence<IDLUnsignedLong>>::NativeValue(
                  isolate, v8_array, exception_state));

    Vector<float> float_seq =
        NativeValueTraits<IDLSequence<IDLUnrestrictedFloat>>::NativeValue(
            isolate, v8_array, exception_state);
    ASSERT_EQ(6u, float_seq.size());
    EXPECT_EQ(1.5f, float_seq[0]);
    EXPECT_EQ(-2.5f, float_seq[1]);
    EXPECT_EQ(2147483648.0f, float_seq[2]);
    EXPECT_TRUE(std::isinf(float_seq[3]) && float_seq[3] > 0);
    EXPECT_TRUE(std::isinf(float_seq[4]) && float_seq[4] < 0);
    EXPECT_TRUE(std::isnan(float_seq[5]));

    Vector<double> double_seq =
        NativeValueTraits<IDLSequence<IDLUnrestrictedDouble>>::NativeValue(
            isolate, v8_array, exception_state);
    ASSERT_EQ(6u, double_seq.size());
    EXPECT_EQ(1.5, double_seq[0]);
    EXPECT_EQ(-2.5, double_seq[1]);
    EXPECT_EQ(2147483648.0, double_seq[2]);
    EXPECT_TRUE(std::isinf(double_seq[3]) && double_seq[3] > 0);
    EXPECT_TRUE(std::isinf(double_seq[4]) && double_seq[4] < 0);
    EXPECT_TRUE(std::isnan(double_seq[5]));
  }

  // Holey Smi and holey double arrays (holes convert as undefined: 0 / NaN).
  {
    v8::Local<v8::Array> holey_smi =
        EvaluateScriptForArray(scope, "[10, , -3]");
    EXPECT_EQ(Vector<int32_t>({10, 0, -3}),
              NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
                  isolate, holey_smi, exception_state));
    EXPECT_EQ(Vector<uint32_t>({10u, 0u, static_cast<uint32_t>(-3)}),
              NativeValueTraits<IDLSequence<IDLUnsignedLong>>::NativeValue(
                  isolate, holey_smi, exception_state));
    Vector<float> holey_smi_f32 =
        NativeValueTraits<IDLSequence<IDLUnrestrictedFloat>>::NativeValue(
            isolate, holey_smi, exception_state);
    ASSERT_EQ(3u, holey_smi_f32.size());
    EXPECT_EQ(10.0f, holey_smi_f32[0]);
    EXPECT_TRUE(std::isnan(holey_smi_f32[1]));
    EXPECT_EQ(-3.0f, holey_smi_f32[2]);

    v8::Local<v8::Array> holey_double =
        EvaluateScriptForArray(scope, "[1.5, , -3.5]");
    EXPECT_EQ(Vector<int32_t>({1, 0, -3}),
              NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
                  isolate, holey_double, exception_state));
    Vector<double> holey_double_f64 =
        NativeValueTraits<IDLSequence<IDLUnrestrictedDouble>>::NativeValue(
            isolate, holey_double, exception_state);
    ASSERT_EQ(3u, holey_double_f64.size());
    EXPECT_EQ(1.5, holey_double_f64[0]);
    EXPECT_TRUE(std::isnan(holey_double_f64[1]));
    EXPECT_EQ(-3.5, holey_double_f64[2]);
  }

  // Fallback path for mixed element types and prototype elements on holes.
  {
    v8::Local<v8::Array> mixed =
        EvaluateScriptForArray(scope, "[1, '2.5', null]");
    EXPECT_EQ(Vector<int32_t>({1, 2, 0}),
              NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
                  isolate, mixed, exception_state));
    EXPECT_EQ(Vector<float>({1.0f, 2.5f, 0.0f}),
              NativeValueTraits<IDLSequence<IDLUnrestrictedFloat>>::NativeValue(
                  isolate, mixed, exception_state));
    EXPECT_EQ(
        Vector<double>({1.0, 2.5, 0.0}),
        NativeValueTraits<IDLSequence<IDLUnrestrictedDouble>>::NativeValue(
            isolate, mixed, exception_state));
  }
  // Fallback path when array length changes or element conversion throws.
  {
    v8::Local<v8::Array> shrinking = EvaluateScriptForArray(
        scope, "let s = [1, {valueOf() { s.length = 2; return 2; }}, 3, 4]; s");
    EXPECT_EQ(Vector<int32_t>({1, 2}),
              NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
                  isolate, shrinking, exception_state));

    v8::Local<v8::Array> growing = EvaluateScriptForArray(
        scope, "let g = [1, {valueOf() { g.push(4); return 2; }}, 3]; g");
    EXPECT_EQ(Vector<int32_t>({1, 2, 3, 4}),
              NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
                  isolate, growing, exception_state));

    v8::Local<v8::Array> throwing = EvaluateScriptForArray(
        scope, "[1, {valueOf() { throw new Error('boom'); }}, 3]");
    DummyExceptionStateForTesting throwing_exception_state;
    std::ignore = NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
        isolate, throwing, throwing_exception_state);
    EXPECT_TRUE(throwing_exception_state.HadException());
  }
  {
    v8::Local<v8::Array> holey =
        EvaluateScriptForArray(scope, "Array.prototype[1] = 99; [1.5, , 3.5]");
    EXPECT_EQ(Vector<int32_t>({1, 99, 3}),
              NativeValueTraits<IDLSequence<IDLLong>>::NativeValue(
                  isolate, holey, exception_state));
    EXPECT_EQ(Vector<float>({1.5f, 99.0f, 3.5f}),
              NativeValueTraits<IDLSequence<IDLUnrestrictedFloat>>::NativeValue(
                  isolate, holey, exception_state));
  }
}

TEST(NativeValueTraitsImplTest, IDLBigint) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  {
    v8::Local<v8::BigInt> v8_bigint = v8::BigInt::New(scope.GetIsolate(), 123);
    NonThrowableExceptionState exception_state;
    const blink::BigInt& bigint = NativeValueTraits<IDLBigint>::NativeValue(
        scope.GetIsolate(), v8_bigint, exception_state);
    std::optional<absl::uint128> val = bigint.ToUInt128();
    ASSERT_TRUE(val.has_value());
    EXPECT_EQ(*val, 123u);
  }
  {
    // Numbers don't convert to BigInt.
    v8::Local<v8::Number> v8_number = v8::Number::New(scope.GetIsolate(), 123);
    DummyExceptionStateForTesting exception_state;
    const blink::BigInt& bigint = NativeValueTraits<IDLBigint>::NativeValue(
        scope.GetIsolate(), v8_number, exception_state);
    EXPECT_TRUE(exception_state.HadException());
  }
  {
    // Strings do convert to BigInt.
    v8::Local<v8::String> v8_string =
        v8::String::NewFromUtf8Literal(scope.GetIsolate(), "123");
    NonThrowableExceptionState exception_state;
    const blink::BigInt& bigint = NativeValueTraits<IDLBigint>::NativeValue(
        scope.GetIsolate(), v8_string, exception_state);
    std::optional<absl::uint128> val = bigint.ToUInt128();
    ASSERT_TRUE(val.has_value());
    EXPECT_EQ(*val, 123u);
  }
  {
    // Can also go via valueOf.
    const char kScript[] = R"(
      let obj = {
        valueOf: () => BigInt(123)
      }; obj
    )";
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(scope, kScript);
    NonThrowableExceptionState exception_state;
    const blink::BigInt& bigint = NativeValueTraits<IDLBigint>::NativeValue(
        scope.GetIsolate(), v8_object, exception_state);
    std::optional<absl::uint128> val = bigint.ToUInt128();
    ASSERT_TRUE(val.has_value());
    EXPECT_EQ(*val, 123u);
  }
  {
    // Test legacy behavior.
    ScopedWebIDLBigIntUsesToBigIntForTest disable_to_bigint(false);
    v8::Local<v8::String> v8_string =
        v8::String::NewFromUtf8Literal(scope.GetIsolate(), "123");
    DummyExceptionStateForTesting exception_state;
    const blink::BigInt& bigint = NativeValueTraits<IDLBigint>::NativeValue(
        scope.GetIsolate(), v8_string, exception_state);
    EXPECT_TRUE(exception_state.HadException());
  }
  {
    // Construction from uint128 works
    const absl::uint128 bigint_absl = absl::Uint128Max();
    const auto bigint_absl_converted_around =
        blink::BigInt(bigint_absl).ToUInt128();
    EXPECT_TRUE(bigint_absl_converted_around.has_value());
    EXPECT_EQ(bigint_absl, bigint_absl_converted_around.value());
  }
}

template <typename Arr>
v8::Local<Arr> MakeArray(v8::Isolate* isolate, size_t size) {
  auto arr = Arr::New(isolate, size);
  // SAFETY: `v8::[Shared]ArrayBuffer::New` ensures that using `arr->Data()`
  // and `arr->ByteLength()` below is safe.
  auto span = UNSAFE_BUFFERS(base::span<uint8_t>(
      static_cast<uint8_t*>(arr->Data()), arr->ByteLength()));
  std::iota(span.begin(), span.end(), 0);
  return arr;
}

using PassAsSpanShared = PassAsSpan<PassAsSpanMarkerBase::Flags::kAllowShared>;
using PassAsSpanNoShared = PassAsSpan<PassAsSpanMarkerBase::Flags::kNone>;

TEST(NativeValueTraitsImplTest, PassAsSpanBasic) {
  constexpr size_t kBufferSize = 4;
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;
  auto v8_arraybuffer =
      MakeArray<v8::ArrayBuffer>(scope.GetIsolate(), kBufferSize);
  EXPECT_THAT(NativeValueTraits<PassAsSpanShared>::ArgumentValue(
                  scope.GetIsolate(), 0, v8_arraybuffer, exception_state)
                  .as_span(),
              testing::ElementsAre(0, 1, 2, 3));
  EXPECT_THAT(NativeValueTraits<PassAsSpanNoShared>::ArgumentValue(
                  scope.GetIsolate(), 0, v8_arraybuffer, exception_state)
                  .as_span(),
              testing::ElementsAre(0, 1, 2, 3));
}

TEST(NativeValueTraitsImplTest, PassAsSpanShared) {
  constexpr size_t kBufferSize = 4;
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  auto v8_arraybuffer =
      MakeArray<v8::SharedArrayBuffer>(scope.GetIsolate(), kBufferSize);
  {
    NonThrowableExceptionState exception_state;

    auto res = NativeValueTraits<PassAsSpanShared>::ArgumentValue(
        scope.GetIsolate(), 0, v8_arraybuffer, exception_state);
    EXPECT_THAT(res.as_span(), testing::ElementsAre(0, 1, 2, 3));
  }
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_THAT(NativeValueTraits<PassAsSpanNoShared>::ArgumentValue(
                    scope.GetIsolate(), 0, v8::Undefined(scope.GetIsolate()),
                    exception_state)
                    .as_span(),
                testing::IsEmpty());
    EXPECT_TRUE(exception_state.HadException());
  }
}

TEST(NativeValueTraitsImplTest, PassAsSpanDetached) {
  constexpr size_t kBufferSize = 4;

  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;

  auto v8_arraybuffer =
      MakeArray<v8::ArrayBuffer>(scope.GetIsolate(), kBufferSize);
  CHECK(v8_arraybuffer->Detach(v8::Local<v8::Value>()).ToChecked());
  auto res = NativeValueTraits<PassAsSpanShared>::ArgumentValue(
      scope.GetIsolate(), 0, v8_arraybuffer, exception_state);
  EXPECT_THAT(res.as_span(), testing::IsEmpty());
}

TEST(NativeValueTraitsImplTest, PassAsSpanDataView) {
  constexpr size_t kBufferSize = 4;

  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;

  auto v8_arraybuffer =
      MakeArray<v8::ArrayBuffer>(scope.GetIsolate(), kBufferSize);
  auto subarray = v8::DataView::New(v8_arraybuffer, 1, 2);
  EXPECT_THAT(NativeValueTraits<PassAsSpanShared>::ArgumentValue(
                  scope.GetIsolate(), 0, subarray, exception_state)
                  .as_span(),
              testing::ElementsAre(1, 2));

  CHECK(v8_arraybuffer->Detach(v8::Local<v8::Value>()).ToChecked());
  EXPECT_THAT(NativeValueTraits<PassAsSpanShared>::ArgumentValue(
                  scope.GetIsolate(), 0, subarray, exception_state)
                  .as_span(),
              testing::IsEmpty());
}

TEST(NativeValueTraitsImplTest, PassAsSpanResizable) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(scope, R"(
        new ArrayBuffer(8, {maxByteLength: 8});
    )");

    ASSERT_TRUE(v8_object->IsArrayBuffer());
    EXPECT_TRUE(v8_object.As<v8::ArrayBuffer>()->IsResizableByUserJavaScript());
    DummyExceptionStateForTesting exception_state;
    std::ignore = NativeValueTraits<PassAsSpanShared>::ArgumentValue(
        scope.GetIsolate(), 0, v8_object, exception_state);
    EXPECT_TRUE(exception_state.HadException());
  }
  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(scope, R"(
        new Uint8Array(new ArrayBuffer(8, {maxByteLength: 8}));
    )");

    ASSERT_TRUE(v8_object->IsArrayBufferView());
    EXPECT_TRUE(v8_object.As<v8::ArrayBufferView>()
                    ->GetBuffer()
                    ->IsResizableByUserJavaScript());
    DummyExceptionStateForTesting exception_state;
    std::ignore = NativeValueTraits<PassAsSpanShared>::ArgumentValue(
        scope.GetIsolate(), 0, v8_object, exception_state);
    EXPECT_TRUE(exception_state.HadException());
  }
  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(scope, R"(
        new SharedArrayBuffer(8, {maxByteLength: 8});
    )");

    ASSERT_TRUE(v8_object->IsSharedArrayBuffer());
    EXPECT_TRUE(v8_object.As<v8::SharedArrayBuffer>()
                    ->IsResizableByUserJavaScript());
    DummyExceptionStateForTesting exception_state;
    std::ignore = NativeValueTraits<PassAsSpanShared>::ArgumentValue(
        scope.GetIsolate(), 0, v8_object, exception_state);
    EXPECT_TRUE(exception_state.HadException());
  }
}

TEST(NativeValueTraitsImplTest, PassAsSpanInlineStorage) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;

  v8::Local<v8::Object> v8_object =
      EvaluateScriptForObject(scope, "new Uint8Array([0, 1, 2, 3])");
  ASSERT_TRUE(v8_object->IsArrayBufferView());
  v8::Local<v8::ArrayBufferView> v8_array_view =
      v8_object.As<v8::ArrayBufferView>();
  ASSERT_TRUE(!v8_array_view->HasBuffer());
  auto result = NativeValueTraits<PassAsSpanShared>::ArgumentValue(
      scope.GetIsolate(), 0, v8_object, exception_state);
  EXPECT_THAT(result.as_span(), testing::ElementsAre(0, 1, 2, 3));

  // Assure conversion of small data does not force buffer allocation.
  EXPECT_TRUE(!v8_array_view->HasBuffer());
}

TEST(NativeValueTraitsImplTest, PassAsSpanBadType) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  DummyExceptionStateForTesting exception_state;
  auto v8_array = v8::Array::New(scope.GetIsolate(), 10);

  EXPECT_THAT(NativeValueTraits<PassAsSpanShared>::ArgumentValue(
                  scope.GetIsolate(), 0, v8_array, exception_state)
                  .as_span(),
              testing::IsEmpty());
  EXPECT_TRUE(exception_state.HadException());
}

TEST(NativeValueTraitsImplTest, PassAsSpanMissingOpt) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_THAT(NativeValueTraits<PassAsSpanShared>::ArgumentValue(
                    scope.GetIsolate(), 0, v8::Undefined(scope.GetIsolate()),
                    exception_state)
                    .as_span(),
                testing::IsEmpty());
    EXPECT_TRUE(exception_state.HadException());
  }
  {
    NonThrowableExceptionState exception_state;
    EXPECT_THAT(NativeValueTraits<IDLOptional<PassAsSpanShared>>::ArgumentValue(
                    scope.GetIsolate(), 0, v8::Undefined(scope.GetIsolate()),
                    exception_state),
                testing::Eq(std::nullopt));
  }
}

TEST(NativeValueTraitsImplTest, IDLOptionalObject) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  {
    NonThrowableExceptionState exception_state;
    ScriptObject result =
        NativeValueTraits<IDLOptional<IDLObject>>::ArgumentValue(
            isolate, 0, v8::Undefined(isolate), exception_state);
    EXPECT_TRUE(result.IsEmpty());
  }
  {
    NonThrowableExceptionState exception_state;
    v8::Local<v8::Object> object = v8::Object::New(isolate);
    ScriptObject result =
        NativeValueTraits<IDLOptional<IDLObject>>::ArgumentValue(
            isolate, 0, object, exception_state);
    ASSERT_FALSE(result.IsEmpty());
    EXPECT_EQ(result.V8Object(), object);
  }
  {
    DummyExceptionStateForTesting exception_state;
    ScriptObject result =
        NativeValueTraits<IDLOptional<IDLObject>>::ArgumentValue(
            isolate, 0, v8::Null(isolate), exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_TRUE(result.IsEmpty());
  }
  {
    DummyExceptionStateForTesting exception_state;
    NativeValueTraits<IDLOptional<IDLObject>>::ArgumentValue(
        isolate, 0, v8::Number::New(isolate, 42), exception_state);
    EXPECT_TRUE(exception_state.HadException());
  }
}

TEST(NativeValueTraitsImplTest, PassAsSpanCopy) {
  test::TaskEnvironment task_environment;
  NonThrowableExceptionState exception_state;
  V8TestingScope scope;
  v8::Local<v8::Object> v8_object1 =
      EvaluateScriptForObject(scope, "new Uint8Array([0, 1, 2, 3])");
  v8::Local<v8::Object> v8_object2 =
      EvaluateScriptForObject(scope, "new Uint8Array([5, 6, 7, 8])");

  auto result = NativeValueTraits<PassAsSpanShared>::ArgumentValue(
      scope.GetIsolate(), 0, v8_object1, exception_state);
  EXPECT_THAT(result.as_span(), testing::ElementsAre(0, 1, 2, 3));
  auto result2 = result;
  EXPECT_THAT(result2.as_span(), testing::ElementsAre(0, 1, 2, 3));
  result = NativeValueTraits<PassAsSpanShared>::ArgumentValue(
      scope.GetIsolate(), 0, v8_object2, exception_state);
  EXPECT_THAT(result2.as_span(), testing::ElementsAre(0, 1, 2, 3));
}

template <typename T>
using TypedPassAsSpanShared =
    PassAsSpan<PassAsSpanMarkerBase::Flags::kAllowShared, T>;
template <typename T>
using TypedPassAsSpanNoShared =
    PassAsSpan<PassAsSpanMarkerBase::Flags::kNone, T>;

TEST(NativeValueTraitsImplTest, TypedPassAsSpanBasic) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;
  v8::Local<v8::Object> v8_object =
      EvaluateScriptForObject(scope, "new Uint16Array([0, 1, 2, 3])");

  EXPECT_THAT(NativeValueTraits<TypedPassAsSpanShared<uint16_t>>::ArgumentValue(
                  scope.GetIsolate(), 0, v8_object, exception_state)
                  .as_span(),
              testing::ElementsAre(0, 1, 2, 3));
}

TEST(NativeValueTraitsImplTest, TypedPassAsSpanSubarray) {
  static const int32_t kRawData[] = {-1, -2, -3, -4};

  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;

  auto v8_arraybuffer =
      MakeArray<v8::ArrayBuffer>(scope.GetIsolate(), sizeof kRawData);
  UNSAFE_TODO(memcpy(v8_arraybuffer->Data(), kRawData, sizeof kRawData));
  v8::Local<v8::Int32Array> int32_array = v8::Int32Array::New(
      v8_arraybuffer, /* byte_offset=*/1 * sizeof(int32_t), /* length=*/2);

  EXPECT_THAT(NativeValueTraits<TypedPassAsSpanShared<int32_t>>::ArgumentValue(
                  scope.GetIsolate(), 0, int32_array, exception_state)
                  .as_span(),
              testing::ElementsAre(-2, -3));
}

TEST(NativeValueTraitsImplTest, TypedPassAsSpanBadType) {
  static const int32_t kRawData[] = {-1, -2, -3, -4};

  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  auto v8_arraybuffer =
      MakeArray<v8::ArrayBuffer>(scope.GetIsolate(), sizeof kRawData);
  UNSAFE_TODO(memcpy(v8_arraybuffer->Data(), kRawData, sizeof kRawData));

  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_THAT(
        NativeValueTraits<TypedPassAsSpanShared<int32_t>>::ArgumentValue(
            scope.GetIsolate(), 0, v8_arraybuffer, exception_state)
            .as_span(),
        testing::IsEmpty());
    EXPECT_TRUE(exception_state.HadException());
  }

  v8::Local<v8::Int32Array> int32_array = v8::Int32Array::New(
      v8_arraybuffer, /* byte_offset=*/0, /* length=*/std::size(kRawData));

  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_THAT(
        NativeValueTraits<TypedPassAsSpanShared<uint32_t>>::ArgumentValue(
            scope.GetIsolate(), 0, int32_array, exception_state)
            .as_span(),
        testing::IsEmpty());
    EXPECT_TRUE(exception_state.HadException());
  }
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_THAT(NativeValueTraits<TypedPassAsSpanShared<int8_t>>::ArgumentValue(
                    scope.GetIsolate(), 0, int32_array, exception_state)
                    .as_span(),
                testing::IsEmpty());
    EXPECT_TRUE(exception_state.HadException());
  }
}

// Uint8 arrays get their own coverage because of ClampedUint8Array :-/
TEST(NativeValueTraitsImplTest, TypedPassAsSpanUint8) {
  test::TaskEnvironment task_environment;
  NonThrowableExceptionState exception_state;
  V8TestingScope scope;
  {
    v8::Local<v8::Object> v8_object =
        EvaluateScriptForObject(scope, "new Uint8Array([0, 1, 256, 257])");

    EXPECT_THAT(
        NativeValueTraits<TypedPassAsSpanShared<uint8_t>>::ArgumentValue(
            scope.GetIsolate(), 0, v8_object, exception_state)
            .as_span(),
        testing::ElementsAre(0, 1, 0, 1));
  }
  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(
        scope, "new Uint8ClampedArray([0, 1, 256, 257])");
    EXPECT_THAT(
        NativeValueTraits<TypedPassAsSpanShared<uint8_t>>::ArgumentValue(
            scope.GetIsolate(), 0, v8_object, exception_state)
            .as_span(),
        testing::ElementsAre(0, 1, 255, 255));

    DummyExceptionStateForTesting thrown_exception;
    EXPECT_THAT(
        NativeValueTraits<TypedPassAsSpanShared<uint16_t>>::ArgumentValue(
            scope.GetIsolate(), 0, v8_object, thrown_exception)
            .as_span(),
        testing::IsEmpty());
    EXPECT_TRUE(thrown_exception.HadException());
  }
}

template <typename T>
using PassAsSpanSequence =
    PassAsSpan<PassAsSpanMarkerBase::Flags::kAllowSequence, T>;

TEST(NativeValueTraitsImplTest, PassAsSpanAllowSequence) {
  test::TaskEnvironment task_environment;
  NonThrowableExceptionState exception_state;
  V8TestingScope scope;
  {
    v8::Local<v8::Object> v8_object =
        EvaluateScriptForObject(scope, "[1, 2, 3, 4]");

    EXPECT_THAT(NativeValueTraits<PassAsSpanSequence<uint8_t>>::ArgumentValue(
                    scope.GetIsolate(), 0, v8_object, exception_state)
                    .as_span(),
                testing::ElementsAre(1, 2, 3, 4));
    EXPECT_THAT(NativeValueTraits<PassAsSpanSequence<double>>::ArgumentValue(
                    scope.GetIsolate(), 0, v8_object, exception_state)
                    .as_span(),
                testing::ElementsAre(1.0, 2.0, 3.0, 4.0));

    DummyExceptionStateForTesting thrown_exception;
    EXPECT_THAT(
        NativeValueTraits<TypedPassAsSpanShared<uint16_t>>::ArgumentValue(
            scope.GetIsolate(), 0, v8_object, thrown_exception)
            .as_span(),
        testing::IsEmpty());
    EXPECT_TRUE(thrown_exception.HadException());
  }
  {
    v8::Local<v8::Object> v8_iterable = EvaluateScriptForObject(scope, R"(
        (function*() {
            yield 1;
            yield 2;
            yield 3;
        })())");
    EXPECT_THAT(NativeValueTraits<PassAsSpanSequence<uint8_t>>::ArgumentValue(
                    scope.GetIsolate(), 0, v8_iterable, exception_state)
                    .as_span(),
                testing::ElementsAre(1, 2, 3));
  }
}

TEST(NativeValueTraitsImplTest, PassAsSpanSequenceOfUnrestricted) {
  test::TaskEnvironment task_environment;
  NonThrowableExceptionState exception_state;
  V8TestingScope scope;

  v8::Local<v8::Object> v8_object =
      EvaluateScriptForObject(scope, "[1, -Infinity, NaN, Infinity, 42]");

  using testing::Eq;
  using testing::IsNan;
  EXPECT_THAT(
      NativeValueTraits<PassAsSpanSequence<float>>::ArgumentValue(
          scope.GetIsolate(), 0, v8_object, exception_state)
          .as_span(),
      testing::ElementsAre(1, -std::numeric_limits<float>::infinity(), IsNan(),
                           std::numeric_limits<float>::infinity(), 42));
  EXPECT_THAT(
      NativeValueTraits<PassAsSpanSequence<double>>::ArgumentValue(
          scope.GetIsolate(), 0, v8_object, exception_state)
          .as_span(),
      testing::ElementsAre(1, -std::numeric_limits<double>::infinity(), IsNan(),
                           std::numeric_limits<double>::infinity(), 42));
}

using PassAsSpanWithDetachCheck =
    PassAsSpan<PassAsSpanMarkerBase::Flags::kPerformDetachCheck, void>;

template <typename T>
using TypedPassAsSpanWithDetachCheck =
    PassAsSpan<PassAsSpanMarkerBase::Flags::kPerformDetachCheck, T>;

TEST(NativeValueTraitsImplTest, TypedPassAsSpanDetach) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;

  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(scope, R"(
        self.arrbuf = new Uint8Array(10000).fill(42).buffer;
    )");
    auto converted =
        NativeValueTraits<PassAsSpanWithDetachCheck>::ArgumentValue(
            scope.GetIsolate(), 0, v8_object, exception_state);

    EvaluateScriptForObject(scope, "self.arrbuf.transfer(0)");
    EXPECT_THAT(converted.as_span(), testing::IsEmpty());
  }
  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(scope, R"(
        self.arr1 = new Uint8Array(10000).fill(42);
    )");
    auto converted =
        NativeValueTraits<PassAsSpanWithDetachCheck>::ArgumentValue(
            scope.GetIsolate(), 0, v8_object, exception_state);

    EvaluateScriptForObject(scope, "self.arr1.buffer.transfer(0)");
    EXPECT_THAT(converted.as_span(), testing::IsEmpty());
  }
  {
    v8::Local<v8::Object> v8_object = EvaluateScriptForObject(scope, R"(
        self.arr2 = new Uint16Array(10000).fill(42);
    )");
    auto converted =
        NativeValueTraits<TypedPassAsSpanWithDetachCheck<uint16_t>>::
            ArgumentValue(scope.GetIsolate(), 0, v8_object, exception_state);

    EvaluateScriptForObject(scope, "self.arr2.buffer.transfer(0)");
    EXPECT_THAT(converted.as_span(), testing::IsEmpty());
  }
}

template <typename T>
void CheckTryEnforceRangeBoundaries(T expected_min, T expected_max) {
  using Traits = bindings::EnforceRangeTraits<T>;
  constexpr double kInf = std::numeric_limits<double>::infinity();
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

  T out = T{42};
  EXPECT_TRUE(TryEnforceRange<T>(0.0, out));
  EXPECT_EQ(out, T{0});
  EXPECT_TRUE(TryEnforceRange<T>(-0.0, out));
  EXPECT_EQ(out, T{0});

  // Values arbitrarily close to the open-interval endpoints must succeed and
  // truncate toward zero to [expected_min, expected_max].
  EXPECT_TRUE(TryEnforceRange<T>(
      std::nextafter(Traits::kExclusiveLowerBound, 0.0), out));
  EXPECT_EQ(out, expected_min);
  EXPECT_TRUE(TryEnforceRange<T>(
      std::nextafter(Traits::kExclusiveUpperBound, 0.0), out));
  EXPECT_EQ(out, expected_max);

  // Open-interval endpoints, values beyond them, and non-finite values must
  // fail.
  EXPECT_FALSE(TryEnforceRange<T>(Traits::kExclusiveLowerBound, out));
  EXPECT_FALSE(TryEnforceRange<T>(Traits::kExclusiveUpperBound, out));
  EXPECT_FALSE(TryEnforceRange<T>(Traits::kExclusiveLowerBound - 1024.0, out));
  EXPECT_FALSE(TryEnforceRange<T>(Traits::kExclusiveUpperBound + 1024.0, out));
  EXPECT_FALSE(TryEnforceRange<T>(kNan, out));
  EXPECT_FALSE(TryEnforceRange<T>(kInf, out));
  EXPECT_FALSE(TryEnforceRange<T>(-kInf, out));
}

TEST(NativeValueTraitsImplTest, TryEnforceRangeBoundaries) {
  CheckTryEnforceRangeBoundaries<int8_t>(std::numeric_limits<int8_t>::min(),
                                         std::numeric_limits<int8_t>::max());
  CheckTryEnforceRangeBoundaries<uint8_t>(0,
                                          std::numeric_limits<uint8_t>::max());
  CheckTryEnforceRangeBoundaries<int16_t>(std::numeric_limits<int16_t>::min(),
                                          std::numeric_limits<int16_t>::max());
  CheckTryEnforceRangeBoundaries<uint16_t>(
      0, std::numeric_limits<uint16_t>::max());
  CheckTryEnforceRangeBoundaries<int32_t>(std::numeric_limits<int32_t>::min(),
                                          std::numeric_limits<int32_t>::max());
  CheckTryEnforceRangeBoundaries<uint32_t>(
      0, std::numeric_limits<uint32_t>::max());
  CheckTryEnforceRangeBoundaries<int64_t>(-(int64_t{1} << 53) + 1,
                                          (int64_t{1} << 53) - 1);
  CheckTryEnforceRangeBoundaries<uint64_t>(0, (uint64_t{1} << 53) - 1);
}

template <typename IDLType, typename T>
void CheckIDLIntegerEnforceRange(V8TestingScope& scope,
                                 T expected_min,
                                 T expected_max,
                                 const char* type_name) {
  using Traits = bindings::EnforceRangeTraits<T>;
  v8::Isolate* isolate = scope.GetIsolate();
  constexpr double kInf = std::numeric_limits<double>::infinity();
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

  {
    NonThrowableExceptionState exception_state;
    EXPECT_EQ(
        expected_min,
        NativeValueTraits<IDLType>::NativeValue(
            isolate,
            v8::Number::New(isolate,
                            std::nextafter(Traits::kExclusiveLowerBound, 0.0)),
            exception_state));
    EXPECT_EQ(
        expected_max,
        NativeValueTraits<IDLType>::NativeValue(
            isolate,
            v8::Number::New(isolate,
                            std::nextafter(Traits::kExclusiveUpperBound, 0.0)),
            exception_state));
  }
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(T{0}, NativeValueTraits<IDLType>::NativeValue(
                        isolate,
                        v8::Number::New(isolate, Traits::kExclusiveLowerBound),
                        exception_state));
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(String("Value is outside the '") + type_name + "' value range.",
              exception_state.Message());
  }
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(T{0}, NativeValueTraits<IDLType>::NativeValue(
                        isolate,
                        v8::Number::New(isolate, Traits::kExclusiveUpperBound),
                        exception_state));
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(String("Value is outside the '") + type_name + "' value range.",
              exception_state.Message());
  }
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(T{0},
              NativeValueTraits<IDLType>::NativeValue(
                  isolate, v8::Number::New(isolate, kNan), exception_state));
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(String("Value is not of type '") + type_name + "'.",
              exception_state.Message());
  }
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(T{0},
              NativeValueTraits<IDLType>::NativeValue(
                  isolate, v8::Number::New(isolate, kInf), exception_state));
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(String("Value is infinite and not of type '") + type_name + "'.",
              exception_state.Message());
  }
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(T{0},
              NativeValueTraits<IDLType>::NativeValue(
                  isolate, v8::Number::New(isolate, -kInf), exception_state));
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(String("Value is infinite and not of type '") + type_name + "'.",
              exception_state.Message());
  }
}

TEST(NativeValueTraitsImplTest, IDLIntegerEnforceRange) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  CheckIDLIntegerEnforceRange<IDLByteEnforceRange, int8_t>(
      scope, std::numeric_limits<int8_t>::min(),
      std::numeric_limits<int8_t>::max(), "byte");
  CheckIDLIntegerEnforceRange<IDLOctetEnforceRange, uint8_t>(
      scope, 0, std::numeric_limits<uint8_t>::max(), "octet");
  CheckIDLIntegerEnforceRange<IDLShortEnforceRange, int16_t>(
      scope, std::numeric_limits<int16_t>::min(),
      std::numeric_limits<int16_t>::max(), "short");
  CheckIDLIntegerEnforceRange<IDLUnsignedShortEnforceRange, uint16_t>(
      scope, 0, std::numeric_limits<uint16_t>::max(), "unsigned short");
  CheckIDLIntegerEnforceRange<IDLLongEnforceRange, int32_t>(
      scope, std::numeric_limits<int32_t>::min(),
      std::numeric_limits<int32_t>::max(), "long");
  CheckIDLIntegerEnforceRange<IDLUnsignedLongEnforceRange, uint32_t>(
      scope, 0, std::numeric_limits<uint32_t>::max(), "unsigned long");
  CheckIDLIntegerEnforceRange<IDLLongLongEnforceRange, int64_t>(
      scope, -(int64_t{1} << 53) + 1, (int64_t{1} << 53) - 1, "long long");
  CheckIDLIntegerEnforceRange<IDLUnsignedLongLongEnforceRange, uint64_t>(
      scope, 0, (uint64_t{1} << 53) - 1, "unsigned long long");
}

String ExtractCaughtExceptionMessage(V8TestingScope& scope,
                                     v8::TryCatch& try_catch) {
  EXPECT_TRUE(try_catch.HasCaught());
  v8::Local<v8::Value> exception = try_catch.Exception();
  EXPECT_FALSE(exception.IsEmpty());
  EXPECT_TRUE(exception->IsNativeError());
  v8::Local<v8::Value> message_val =
      exception.As<v8::Object>()
          ->Get(scope.GetContext(), V8String(scope.GetIsolate(), "message"))
          .ToLocalChecked();
  EXPECT_TRUE(message_val->IsString());
  return ToCoreString(scope.GetIsolate(), message_val.As<v8::String>());
}

TEST(NativeValueTraitsImplTest,
     NoAllocDirectCallRangeAndRestrictedFloatChecks) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  constexpr double kInf = std::numeric_limits<double>::infinity();
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

  {
    v8::TryCatch try_catch(isolate);
    uint32_t out = 123;
    EXPECT_TRUE(EnforceRangeForNoAllocDirectCall(
        isolate, -0.75, v8::ExceptionContext::kOperation, "TestInterface",
        "testOp", out));
    EXPECT_EQ(out, 0u);
    EXPECT_FALSE(try_catch.HasCaught());
  }
  {
    v8::TryCatch try_catch(isolate);
    uint32_t out = 0;
    EXPECT_FALSE(EnforceRangeForNoAllocDirectCall(
        isolate, -1.0, v8::ExceptionContext::kOperation, "TestInterface",
        "testOp", out));
    EXPECT_EQ(
        "Failed to execute 'testOp' on 'TestInterface': Value is outside the "
        "'unsigned long' value range.",
        ExtractCaughtExceptionMessage(scope, try_catch));
  }
  {
    v8::TryCatch try_catch(isolate);
    int32_t out = 0;
    EXPECT_FALSE(EnforceRangeForNoAllocDirectCall(
        isolate, kNan, v8::ExceptionContext::kOperation, "TestInterface",
        "testOp", out));
    EXPECT_EQ(
        "Failed to execute 'testOp' on 'TestInterface': Value is not of type "
        "'long'.",
        ExtractCaughtExceptionMessage(scope, try_catch));
  }
  {
    v8::TryCatch try_catch(isolate);
    uint64_t out = 0;
    EXPECT_FALSE(EnforceRangeForNoAllocDirectCall(
        isolate, kInf, v8::ExceptionContext::kOperation, "TestInterface",
        "testOp", out));
    EXPECT_EQ(
        "Failed to execute 'testOp' on 'TestInterface': Value is infinite and "
        "not of type 'unsigned long long'.",
        ExtractCaughtExceptionMessage(scope, try_catch));
  }
  {
    v8::TryCatch try_catch(isolate);
    uint8_t out = 0;
    EXPECT_FALSE(EnforceRangeForNoAllocDirectCall(
        isolate, 256.0, v8::ExceptionContext::kAttributeSet, "TestInterface",
        "testProp", out));
    EXPECT_EQ(
        "Failed to set the 'testProp' property on 'TestInterface': Value is "
        "outside the 'octet' value range.",
        ExtractCaughtExceptionMessage(scope, try_catch));
  }
  {
    v8::TryCatch try_catch(isolate);
    EXPECT_TRUE(CheckRestrictedFloatingPointForNoAllocDirectCall(
        isolate, 1.5f, v8::ExceptionContext::kOperation, "TestInterface",
        "testOp"));
    EXPECT_TRUE(CheckRestrictedFloatingPointForNoAllocDirectCall(
        isolate, -0.0, v8::ExceptionContext::kAttributeSet, "TestInterface",
        "testProp"));
    EXPECT_FALSE(try_catch.HasCaught());
  }
  {
    v8::TryCatch try_catch(isolate);
    EXPECT_FALSE(CheckRestrictedFloatingPointForNoAllocDirectCall(
        isolate, std::numeric_limits<float>::infinity(),
        v8::ExceptionContext::kOperation, "TestInterface", "testOp"));
    EXPECT_EQ(
        "Failed to execute 'testOp' on 'TestInterface': The provided float "
        "value is non-finite.",
        ExtractCaughtExceptionMessage(scope, try_catch));
  }
  {
    v8::TryCatch try_catch(isolate);
    EXPECT_FALSE(CheckRestrictedFloatingPointForNoAllocDirectCall(
        isolate, kNan, v8::ExceptionContext::kAttributeSet, "TestInterface",
        "testProp"));
    EXPECT_EQ(
        "Failed to set the 'testProp' property on 'TestInterface': The "
        "provided double value is non-finite.",
        ExtractCaughtExceptionMessage(scope, try_catch));
  }
}

TEST(NativeValueTraitsImplTest,
     StringAdapterToStringViewReentrantExternalization) {
  // Though triggering re-entrant externalization from a GC epilogue callback
  // is contrived, real Blink paths such as LazySourceLocation::Url() can
  // externalize strings at surprising times during GC/sweeping.
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  NonThrowableExceptionState exception_state;

  struct CallbackState {
    STACK_ALLOCATED();

   public:
    v8::Local<v8::String> target;
    String reentrant_string;
  } state;

  // When armed during ToStringView(), externalize the target v8::String first
  // with a separate String so the outer externalization attempt fails.
  auto gc_epilogue = [](v8::Isolate* isolate, v8::GCType, v8::GCCallbackFlags,
                        void* data) {
    auto* s = static_cast<CallbackState*>(data);
    v8::Local<v8::String> target = std::exchange(s->target, {});
    if (!target.IsEmpty() && !target->IsExternal()) {
      s->reentrant_string =
          ToBlinkString<String>(isolate, target, kExternalize);
    }
  };
  isolate->AddGCEpilogueCallback(gc_epilogue, &state);
  base::ScopedClosureRunner remove_callback(base::BindOnce(
      [](v8::Isolate* isolate, v8::Isolate::GCCallbackWithData cb, void* data) {
        isolate->RemoveGCEpilogueCallback(cb, data);
      },
      isolate, gc_epilogue, &state));

  // Pre-allocate distinct 512 KB ConsStrings sharing one 4 KB leaf, then
  // promote them to old space so ToStringView() can externalize them and cross
  // V8's external-memory GC threshold with minimal V8 heap growth.
  Vector<v8::Global<v8::String>> candidates;
  {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::String> tail =
        v8::String::NewFromUtf8(isolate, std::string(4096, 'a').c_str())
            .ToLocalChecked();
    for (int i = 0; i < 7; ++i) {  // 4 KB * 2^7 = 512 KB.
      tail = v8::String::Concat(isolate, tail, tail);
    }
    for (int i = 0; i < 256; ++i) {
      v8::Local<v8::String> prefix = V8String(isolate, String::Number(i));
      candidates.emplace_back(isolate,
                              v8::String::Concat(isolate, prefix, tail));
    }
  }
  ThreadState::Current()->CollectAllGarbageForTesting();

  // Convert candidates until V8's external-memory accounting triggers the GC
  // callback inside ToStringView(), then verify the returned view stays valid.
  for (const auto& candidate : candidates) {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::String> v8_string = candidate.Get(isolate);

    auto adapter = NativeValueTraits<IDLString>::NativeValue(isolate, v8_string,
                                                             exception_state);
    StringView view;
    {
      base::AutoReset<v8::Local<v8::String>> arm(&state.target, v8_string);
      view = adapter;
    }
    if (!state.reentrant_string.IsNull()) {
      EXPECT_EQ(view, state.reentrant_string);
      break;
    }
  }
  EXPECT_FALSE(state.reentrant_string.IsNull());

  // Release the large externalized strings before subsequent tests run.
  candidates.clear();
  ThreadState::Current()->CollectAllGarbageForTesting();
}

TEST(NativeValueTraitsImplTest,
     StringAdapterToStringViewSurvivesInternalizationAndGC) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  NonThrowableExceptionState exception_state;

  // Pre-externalize an internalized string-table entry with a separate String
  // so internalizing `v8_string` below may detach its external resource and
  // redirect it to a different one.
  String expected(std::string(128, 'b'));
  v8::Local<v8::String> existing_internalized =
      V8AtomicString(isolate, expected);
  ToBlinkString<String>(isolate, existing_internalized, kExternalize);

  // Create a separate non-internalized string with the same content and
  // promote it to old space so ToStringView() can externalize it.
  v8::Local<v8::String> v8_string =
      v8::String::NewFromOneByte(isolate, expected.Span8().data(),
                                 v8::NewStringType::kNormal, expected.length())
          .ToLocalChecked();
  ThreadState::Current()->CollectAllGarbageForTesting();

  auto adapter = NativeValueTraits<IDLString>::NativeValue(isolate, v8_string,
                                                           exception_state);
  StringView view = adapter;

  // Internalizing may turn `v8_string` into a ThinString pointing to
  // `existing_internalized`, allowing GC to dispose `v8_string`'s external
  // resource while `view` is still live.
  v8_string->InternalizeString(isolate);
  ThreadState::Current()->CollectAllGarbageForTesting();

  EXPECT_EQ(view, expected);

  // A repeated conversion must reuse the same backing StringImpl rather than
  // overwriting `wtf_string_` and freeing `view`.
  StringView second_view = adapter;
  EXPECT_EQ(second_view.SharedImpl(), view.SharedImpl());
  EXPECT_EQ(second_view, expected);
  EXPECT_EQ(view, expected);
}

}  // namespace
}  // namespace blink
