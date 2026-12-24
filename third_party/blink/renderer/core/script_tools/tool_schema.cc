// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/tool_schema.h"

#include <unicode/utf16.h>

#include <cmath>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/notreached.h"
#include "third_party/blink/renderer/core/script_tools/json_helpers.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/bindings/script_regexp.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/json/json_values.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/dtoa.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/text/code_point_iterator.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-value.h"

namespace blink {

namespace {

// The only JSON Schema dialect that WebMCP supports, as "$schema" names it.
constexpr char kJSONSchemaDialect[] =
    "https://json-schema.org/draft/2020-12/schema";

// WebMCP's limits on schemas, and on validating values against them. Exceeding
// any of them fails compilation or validation. (The limit on how deeply values
// nest is `ConvertJSONDerivedValue()`'s; see json_helpers.cc.)
//
// The maximum nesting of subschemas within a schema.
constexpr int kMaxSchemaDepth = 64;
// The maximum number of (sub)schemas within a schema.
constexpr wtf_size_t kMaxSchemaNodes = 5000;
// The maximum number of `pattern` evaluations per validation. Each evaluation
// is additionally bounded by `ScriptRegexp`'s backtrack limit.
constexpr wtf_size_t kMaxPatternEvaluations = 1000;

// The JSON types that the "type" keyword can name.
enum JSONTypeBit : uint8_t {
  kNullBit = 1 << 0,
  kBooleanBit = 1 << 1,
  kObjectBit = 1 << 2,
  kArrayBit = 1 << 3,
  kNumberBit = 1 << 4,
  kIntegerBit = 1 << 5,
  kStringBit = 1 << 6,
};

struct JSONTypeName {
  const char* name;
  JSONTypeBit bit;
};

constexpr JSONTypeName kJSONTypeNames[] = {
    {"null", kNullBit},     {"boolean", kBooleanBit}, {"object", kObjectBit},
    {"array", kArrayBit},   {"number", kNumberBit},   {"integer", kIntegerBit},
    {"string", kStringBit},
};

}  // namespace

struct ToolSchema::Node {
  USING_FAST_MALLOC(Node);

 public:
  // Per JSON Schema 2020-12 §4.3.2, the boolean schema `true` is equivalent to
  // `{}`, and `false` to `{"not": {}}`. So `true` compiles to a Node with no
  // keywords, and `false` to a Node with only this set, which every instance
  // fails.
  bool rejects_everything = false;

  // Keywords that apply to every instance.
  struct AnyKeywords {
    // "type", as `JSONTypeBit`s.
    std::optional<uint8_t> types;
    // "enum".
    std::optional<Vector<std::unique_ptr<JSONValue>>> enum_values;
    // "const".
    std::unique_ptr<JSONValue> const_value;
  } any;

  // Keywords that only apply to numbers.
  struct NumberKeywords {
    std::optional<double> minimum;
    std::optional<double> maximum;
    std::optional<double> exclusive_minimum;
    std::optional<double> exclusive_maximum;
    std::optional<double> multiple_of;
  } number;

  // Keywords that only apply to strings.
  struct StringKeywords {
    struct Pattern {
      // Index into `ToolSchema::regexps_`.
      wtf_size_t regexp_index;
      // The pattern as written, for error messages.
      String source;
    };
    // Counts are doubles because JSON Schema non-negative integers can exceed
    // any integer type (e.g., 1e300).
    std::optional<double> min_length;
    std::optional<double> max_length;
    std::optional<Pattern> pattern;
  } string;

  // Keywords that only apply to arrays.
  struct ArrayKeywords {
    std::unique_ptr<Node> items;
    // Doubles, like `StringKeywords`' counts.
    std::optional<double> min_items;
    std::optional<double> max_items;
  } array;

  // Keywords that only apply to objects.
  struct ObjectKeywords {
    HashMap<String, std::unique_ptr<Node>> properties;
    Vector<String> required;
    std::unique_ptr<Node> additional_properties;
  } object;

  // Keywords that apply subschemas to the instance itself.
  struct ApplicatorKeywords {
    Vector<std::unique_ptr<Node>> all_of;
    Vector<std::unique_ptr<Node>> any_of;
    Vector<std::unique_ptr<Node>> one_of;
    std::unique_ptr<Node> not_schema;
  } applicators;
};

namespace {

bool IsNumber(const JSONValue& value) {
  return value.GetType() == JSONValue::kTypeInteger ||
         value.GetType() == JSONValue::kTypeDouble;
}

double NumberValue(const JSONValue& value) {
  double number = 0;
  CHECK(value.AsDouble(&number));
  return number;
}

// Returns the `JSONTypeBit`s that `value` matches. Per JSON Schema, a number
// with a zero fractional part (like 1.0) is an integer.
uint8_t JSONTypeBitsOf(const JSONValue& value) {
  switch (value.GetType()) {
    case JSONValue::kTypeNull:
      return kNullBit;
    case JSONValue::kTypeBoolean:
      return kBooleanBit;
    case JSONValue::kTypeInteger:
    case JSONValue::kTypeDouble: {
      const double number = NumberValue(value);
      return std::trunc(number) == number
                 ? static_cast<uint8_t>(kNumberBit | kIntegerBit)
                 : static_cast<uint8_t>(kNumberBit);
    }
    case JSONValue::kTypeString:
      return kStringBit;
    case JSONValue::kTypeObject:
      return kObjectBit;
    case JSONValue::kTypeArray:
      return kArrayBit;
  }
  NOTREACHED();
}

// Whether `value` is a JSON Schema "non-negative integer", which includes
// numbers like 1.0.
bool AsNonNegativeInteger(const JSONValue& value, double& output) {
  if (!IsNumber(value)) {
    return false;
  }
  const double number = NumberValue(value);
  if (number < 0 || std::trunc(number) != number) {
    return false;
  }
  output = number;
  return true;
}

// Whether `a` and `b` are equal per JSON Schema, which compares numbers by
// mathematical value, and objects regardless of property order.
bool JSONEquals(const JSONValue& a, const JSONValue& b) {
  if (IsNumber(a) || IsNumber(b)) {
    return IsNumber(a) && IsNumber(b) && NumberValue(a) == NumberValue(b);
  }
  if (a.GetType() != b.GetType()) {
    return false;
  }
  switch (a.GetType()) {
    case JSONValue::kTypeNull:
      return true;
    case JSONValue::kTypeBoolean: {
      bool a_value = false;
      bool b_value = false;
      CHECK(a.AsBoolean(&a_value));
      CHECK(b.AsBoolean(&b_value));
      return a_value == b_value;
    }
    case JSONValue::kTypeString: {
      String a_value;
      String b_value;
      CHECK(a.AsString(&a_value));
      CHECK(b.AsString(&b_value));
      return a_value == b_value;
    }
    case JSONValue::kTypeArray: {
      const JSONArray* a_array = JSONArray::Cast(&a);
      const JSONArray* b_array = JSONArray::Cast(&b);
      if (a_array->size() != b_array->size()) {
        return false;
      }
      for (wtf_size_t i = 0; i < a_array->size(); ++i) {
        if (!JSONEquals(*a_array->at(i), *b_array->at(i))) {
          return false;
        }
      }
      return true;
    }
    case JSONValue::kTypeObject: {
      const JSONObject* a_object = JSONObject::Cast(&a);
      const JSONObject* b_object = JSONObject::Cast(&b);
      if (a_object->size() != b_object->size()) {
        return false;
      }
      for (wtf_size_t i = 0; i < a_object->size(); ++i) {
        const JSONObject::Entry entry = a_object->at(i);
        const JSONValue* b_value = b_object->Get(entry.first);
        if (!b_value || !JSONEquals(*entry.second, *b_value)) {
          return false;
        }
      }
      return true;
    }
    case JSONValue::kTypeInteger:
    case JSONValue::kTypeDouble:
      break;
  }
  NOTREACHED();
}

// JSON Schema measures string length in code points, not UTF-16 code units.
// Unpaired surrogates count as one code point each.
wtf_size_t CodePointLength(const String& string) {
  if (string.Is8Bit()) {
    return string.length();
  }
  wtf_size_t length = 0;
  for (UChar32 code_point : string) {
    static_cast<void>(code_point);
    ++length;
  }
  return length;
}

// A finite, non-negative number as an exact decimal, `digits` * 10^`exponent`,
// where `digits` has no trailing zeros. Not `blink::Decimal` (wtf/decimal.h),
// whose arithmetic rounds to 18 significant digits, so its `Remainder()` isn't
// exact enough for `multipleOf`.
struct ShortestDecimal {
  uint64_t digits = 0;
  int exponent = 0;
};

// Returns the absolute value of `number` as the decimal that ECMAScript's
// Number::toString() gives it: the shortest decimal that rounds to `number`
// (see https://tc39.es/ecma262/#sec-numeric-types-number-tostring).
ShortestDecimal ToShortestDecimal(double number) {
  DoubleToStringConverter converter;
  // E.g., "19.99", "1e-7", "1.5e+300", or "123456789012345680000".
  const base::span<const LChar> text = converter.ToString(std::fabs(number));
  ShortestDecimal decimal;
  // The significand's zeros that haven't been added to `digits` yet, since
  // they may turn out to be trailing zeros.
  int pending_zeros = 0;
  bool after_point = false;
  size_t i = 0;
  for (; i < text.size() && text[i] != 'e'; ++i) {
    if (text[i] == '.') {
      after_point = true;
      continue;
    }
    if (after_point) {
      --decimal.exponent;
    }
    if (text[i] == '0') {
      ++pending_zeros;
      continue;
    }
    // At most 17 significant digits, so this can't overflow.
    for (; pending_zeros; --pending_zeros) {
      decimal.digits *= 10;
    }
    decimal.digits = decimal.digits * 10 + (text[i] - '0');
  }
  decimal.exponent += pending_zeros;
  if (i < text.size()) {
    // An exponent, which always has a sign, e.g., "e-7" or "e+300".
    int exponent = 0;
    for (size_t j = i + 2; j < text.size(); ++j) {
      exponent = exponent * 10 + (text[j] - '0');
    }
    decimal.exponent += text[i + 1] == '-' ? -exponent : exponent;
  }
  return decimal;
}

// Returns `(a * b) % modulus`, for `a` and `b` less than `modulus`, which is
// less than 2^63, without overflowing.
uint64_t MultiplyModulo(uint64_t a, uint64_t b, uint64_t modulus) {
  uint64_t product = 0;
  for (; b; b >>= 1) {
    if (b & 1) {
      product = (product + a) % modulus;
    }
    a = (a + a) % modulus;
  }
  return product;
}

// Returns `10^exponent % modulus`, for `modulus` less than 2^63.
uint64_t PowerOfTenModulo(int exponent, uint64_t modulus) {
  uint64_t power = 1 % modulus;
  uint64_t base = 10 % modulus;
  for (; exponent; exponent >>= 1) {
    if (exponent & 1) {
      power = MultiplyModulo(power, base, modulus);
    }
    base = MultiplyModulo(base, base, modulus);
  }
  return power;
}

// Per JSON Schema, `number` is a multiple of `divisor` if dividing them gives
// an integer. Doubles can't represent most decimal fractions exactly, so
// dividing them often doesn't give an integer when dividing the decimals would
// (e.g., 19.99 / 0.01 gives 1998.9999999999998). So this divides the decimals
// that ECMAScript's Number::toString() gives `number` and `divisor`, exactly.
bool IsMultipleOf(double number, double divisor) {
  CHECK_GT(divisor, 0);
  if (number == 0) {
    return true;
  }
  const ShortestDecimal dividend = ToShortestDecimal(number);
  const ShortestDecimal decimal_divisor = ToShortestDecimal(divisor);
  // The quotient is `dividend.digits` / `decimal_divisor.digits` *
  // 10^`exponent`. If `exponent` is negative, that's only an integer if
  // `dividend.digits` is a multiple of 10, which it isn't, since it has no
  // trailing zeros.
  const int exponent = dividend.exponent - decimal_divisor.exponent;
  if (exponent < 0) {
    return false;
  }
  const uint64_t modulus = decimal_divisor.digits;
  return MultiplyModulo(dividend.digits % modulus,
                        PowerOfTenModulo(exponent, modulus), modulus) == 0;
}

// Text for error messages, which quote parts of schemas and of the values
// validated against them.
class ErrorText {
  STATIC_ONLY(ErrorText);

 public:
  // The maximum length of a property name or pattern quoted in an error
  // message, since they can be arbitrarily long.
  static constexpr wtf_size_t kMaxQuotedLength = 128;
  // The maximum length of `ToolSchema::FormatValidationErrors()`'s description.
  static constexpr wtf_size_t kMaxDescriptionLength = 4096;

  // Returns `text`, truncated to at most `max_length` UTF-16 code units (plus
  // an ellipsis), without splitting a surrogate pair.
  static String Truncated(const String& text,
                          wtf_size_t max_length = kMaxQuotedLength) {
    if (text.length() <= max_length) {
      return text;
    }
    wtf_size_t length = max_length;
    if (U16_IS_LEAD(text[length - 1])) {
      --length;
    }
    return StrCat({StringView(text, 0, length), "..."});
  }

  // Returns, e.g., "string" or "string or null".
  static String TypeNames(uint8_t bits) {
    StringBuilder builder;
    for (const JSONTypeName& type : kJSONTypeNames) {
      if (!(bits & type.bit)) {
        continue;
      }
      if (!builder.empty()) {
        builder.Append(" or ");
      }
      builder.Append(type.name);
    }
    return builder.ReleaseString();
  }

  static String Number(double number) {
    return JSONBasicValue(number).ToJSONString();
  }

  // The empty JSON Pointer refers to the whole value, which is unreadable in
  // error messages.
  static String Pointer(const String& pointer) {
    return pointer.empty() ? String("(root)") : pointer;
  }
};

// A JSON Pointer (RFC 6901) into a schema, or into a value being validated.
// It's kept as a list of reference tokens, and only turned into a string for
// an error message, so that compiling a valid schema, or validating a valid
// value, never builds one.
class JSONPointer {
  STACK_ALLOCATED();

 public:
  // Appends a reference token to a `JSONPointer` while in scope.
  class Token {
    STACK_ALLOCATED();

   public:
    Token(JSONPointer& pointer, const String& property) : pointer_(pointer) {
      pointer_.tokens_.push_back(ReferenceToken{property});
    }
    Token(JSONPointer& pointer, wtf_size_t index) : pointer_(pointer) {
      pointer_.tokens_.push_back(ReferenceToken{String(), index});
    }
    Token(const Token&) = delete;
    Token& operator=(const Token&) = delete;
    ~Token() { pointer_.tokens_.pop_back(); }

   private:
    JSONPointer& pointer_;
  };

  // Returns this pointer as a string, with long tokens truncated.
  String ToString() const {
    StringBuilder builder;
    for (const ReferenceToken& token : tokens_) {
      builder.Append('/');
      if (token.property.IsNull()) {
        builder.AppendNumber(token.index);
        continue;
      }
      const String property = ErrorText::Truncated(token.property);
      for (wtf_size_t i = 0; i < property.length(); ++i) {
        const UChar c = property[i];
        if (c == '~') {
          builder.Append("~0");
        } else if (c == '/') {
          builder.Append("~1");
        } else {
          builder.Append(c);
        }
      }
    }
    return builder.ReleaseString();
  }

 private:
  struct ReferenceToken {
    DISALLOW_NEW();

   public:
    // A property name, or null for an array index.
    String property;
    wtf_size_t index = 0;
  };

  Vector<ReferenceToken> tokens_;
};

using CompileResult = base::expected<void, ToolSchema::CompileError>;

// Checks a schema against WebMCP's supported subset of JSON Schema, and
// compiles it into a tree of `ToolSchema::Node`s.
class SchemaCompiler {
  STACK_ALLOCATED();

 public:
  using Node = ToolSchema::Node;

  explicit SchemaCompiler(v8::Isolate* isolate) : isolate_(isolate) {}

  // Compiles `schema`, the (sub)schema at `path_`, which is nested `depth`
  // subschemas deep.
  base::expected<std::unique_ptr<Node>, ToolSchema::CompileError>
  CompileSubschema(const JSONValue& schema, int depth);

  HeapVector<Member<ScriptRegexp>> TakeRegexps() { return std::move(regexps_); }

 private:
  // A keyword in a (sub)schema that is being compiled. `path_` points to it.
  struct KeywordUse {
    STACK_ALLOCATED();

   public:
    const String& name;
    const JSONValue& value;
    // The depth and compiled form of the subschema containing the keyword.
    int depth;
    Node& node;
  };

  // Checks a keyword's value, and records it in the compiled subschema.
  using KeywordCompiler = CompileResult (SchemaCompiler::*)(const KeywordUse&);
  struct Keyword {
    const char* name;
    KeywordCompiler compile;
  };

  // WebMCP's supported vocabulary. Every other keyword is rejected.
  static const Keyword* FindKeyword(const String& name);

  // Returns an error at `path_`.
  base::unexpected<ToolSchema::CompileError> Error(
      ToolSchema::CompileErrorType type,
      String message) const {
    return base::unexpected(
        ToolSchema::CompileError{type, path_.ToString(), std::move(message)});
  }
  base::unexpected<ToolSchema::CompileError> Malformed(String message) const {
    return Error(ToolSchema::CompileErrorType::kMalformed, std::move(message));
  }

  // Compiles `value`, the subschema at `path_`, which is (in) the value of
  // `use`.
  base::expected<std::unique_ptr<Node>, ToolSchema::CompileError> CompileChild(
      const KeywordUse& use,
      const JSONValue& value);

  CompileResult CompileType(const KeywordUse& use);
  CompileResult CompileEnum(const KeywordUse& use);
  CompileResult CompileConst(const KeywordUse& use);
  CompileResult CompileProperties(const KeywordUse& use);
  CompileResult CompileRequired(const KeywordUse& use);
  CompileResult CompileAdditionalProperties(const KeywordUse& use);
  CompileResult CompileItems(const KeywordUse& use);
  CompileResult CompileMinItems(const KeywordUse& use) {
    return CompileCount(use, use.node.array.min_items);
  }
  CompileResult CompileMaxItems(const KeywordUse& use) {
    return CompileCount(use, use.node.array.max_items);
  }
  CompileResult CompileMinLength(const KeywordUse& use) {
    return CompileCount(use, use.node.string.min_length);
  }
  CompileResult CompileMaxLength(const KeywordUse& use) {
    return CompileCount(use, use.node.string.max_length);
  }
  CompileResult CompilePattern(const KeywordUse& use);
  CompileResult CompileMinimum(const KeywordUse& use) {
    return CompileNumber(use, use.node.number.minimum);
  }
  CompileResult CompileMaximum(const KeywordUse& use) {
    return CompileNumber(use, use.node.number.maximum);
  }
  CompileResult CompileExclusiveMinimum(const KeywordUse& use) {
    return CompileNumber(use, use.node.number.exclusive_minimum);
  }
  CompileResult CompileExclusiveMaximum(const KeywordUse& use) {
    return CompileNumber(use, use.node.number.exclusive_maximum);
  }
  CompileResult CompileMultipleOf(const KeywordUse& use);
  CompileResult CompileAllOf(const KeywordUse& use) {
    return CompileSchemaArray(use, use.node.applicators.all_of);
  }
  CompileResult CompileAnyOf(const KeywordUse& use) {
    return CompileSchemaArray(use, use.node.applicators.any_of);
  }
  CompileResult CompileOneOf(const KeywordUse& use) {
    return CompileSchemaArray(use, use.node.applicators.one_of);
  }
  CompileResult CompileNot(const KeywordUse& use);
  // "$schema", which names the dialect that a schema is written in.
  CompileResult CompileDialect(const KeywordUse& use);
  // Annotation keywords, which have no effect on validation.
  CompileResult CompileStringAnnotation(const KeywordUse& use);
  CompileResult CompileAnyAnnotation(const KeywordUse& use);
  CompileResult CompileArrayAnnotation(const KeywordUse& use);

  // Compile keywords whose values are non-negative integers, numbers, and
  // arrays of schemas, respectively, into `output`.
  CompileResult CompileCount(const KeywordUse& use,
                             std::optional<double>& output);
  CompileResult CompileNumber(const KeywordUse& use,
                              std::optional<double>& output);
  CompileResult CompileSchemaArray(const KeywordUse& use,
                                   Vector<std::unique_ptr<Node>>& output);

  v8::Isolate* const isolate_;
  // Points to what's being compiled.
  JSONPointer path_;
  wtf_size_t node_count_ = 0;
  HeapVector<Member<ScriptRegexp>> regexps_;
};

// static
const SchemaCompiler::Keyword* SchemaCompiler::FindKeyword(const String& name) {
  static constexpr Keyword kKeywords[] = {
      {"$schema", &SchemaCompiler::CompileDialect},
      {"type", &SchemaCompiler::CompileType},
      {"enum", &SchemaCompiler::CompileEnum},
      {"const", &SchemaCompiler::CompileConst},
      {"properties", &SchemaCompiler::CompileProperties},
      {"required", &SchemaCompiler::CompileRequired},
      {"additionalProperties", &SchemaCompiler::CompileAdditionalProperties},
      {"items", &SchemaCompiler::CompileItems},
      {"minItems", &SchemaCompiler::CompileMinItems},
      {"maxItems", &SchemaCompiler::CompileMaxItems},
      {"minLength", &SchemaCompiler::CompileMinLength},
      {"maxLength", &SchemaCompiler::CompileMaxLength},
      {"pattern", &SchemaCompiler::CompilePattern},
      {"minimum", &SchemaCompiler::CompileMinimum},
      {"maximum", &SchemaCompiler::CompileMaximum},
      {"exclusiveMinimum", &SchemaCompiler::CompileExclusiveMinimum},
      {"exclusiveMaximum", &SchemaCompiler::CompileExclusiveMaximum},
      {"multipleOf", &SchemaCompiler::CompileMultipleOf},
      {"allOf", &SchemaCompiler::CompileAllOf},
      {"anyOf", &SchemaCompiler::CompileAnyOf},
      {"oneOf", &SchemaCompiler::CompileOneOf},
      {"not", &SchemaCompiler::CompileNot},
      {"title", &SchemaCompiler::CompileStringAnnotation},
      {"description", &SchemaCompiler::CompileStringAnnotation},
      // Only an annotation in JSON Schema 2020-12: values are not checked
      // against it.
      {"format", &SchemaCompiler::CompileStringAnnotation},
      {"default", &SchemaCompiler::CompileAnyAnnotation},
      {"examples", &SchemaCompiler::CompileArrayAnnotation},
  };
  for (const Keyword& keyword : kKeywords) {
    if (name == keyword.name) {
      return &keyword;
    }
  }
  return nullptr;
}

base::expected<std::unique_ptr<SchemaCompiler::Node>, ToolSchema::CompileError>
SchemaCompiler::CompileSubschema(const JSONValue& schema, int depth) {
  if (depth > kMaxSchemaDepth) {
    return Error(ToolSchema::CompileErrorType::kLimitExceeded,
                 "The schema is nested too deeply.");
  }
  if (++node_count_ > kMaxSchemaNodes) {
    return Error(ToolSchema::CompileErrorType::kLimitExceeded,
                 "The schema has too many subschemas.");
  }

  auto node = std::make_unique<Node>();
  bool boolean_schema = false;
  if (schema.AsBoolean(&boolean_schema)) {
    node->rejects_everything = !boolean_schema;
    return node;
  }

  const JSONObject* object = JSONObject::Cast(&schema);
  if (!object) {
    return Malformed("A schema must be an object or a boolean.");
  }

  for (wtf_size_t i = 0; i < object->size(); ++i) {
    const JSONObject::Entry entry = object->at(i);
    JSONPointer::Token token(path_, entry.first);
    const Keyword* keyword = FindKeyword(entry.first);
    if (!keyword) {
      return Error(ToolSchema::CompileErrorType::kUnsupported,
                   StrCat({"\"", ErrorText::Truncated(entry.first),
                           "\" is not a supported keyword."}));
    }
    CompileResult result = (this->*(keyword->compile))(
        KeywordUse{entry.first, *entry.second, depth, *node});
    if (!result.has_value()) {
      return base::unexpected(std::move(result).error());
    }
  }
  return node;
}

base::expected<std::unique_ptr<SchemaCompiler::Node>, ToolSchema::CompileError>
SchemaCompiler::CompileChild(const KeywordUse& use, const JSONValue& value) {
  return CompileSubschema(value, use.depth + 1);
}

CompileResult SchemaCompiler::CompileType(const KeywordUse& use) {
  uint8_t bits = 0;
  // Adds the type named by `type_name` to `bits`. Returns false if
  // `type_name` is not a string naming a type, or names a type twice.
  auto add_type = [&bits](const JSONValue& type_name) {
    String type_string;
    if (!type_name.AsString(&type_string)) {
      return false;
    }
    for (const JSONTypeName& type : kJSONTypeNames) {
      if (type_string == type.name) {
        if (bits & type.bit) {
          return false;
        }
        bits = static_cast<uint8_t>(bits | type.bit);
        return true;
      }
    }
    return false;
  };

  bool valid = false;
  if (use.value.GetType() == JSONValue::kTypeString) {
    valid = add_type(use.value);
  } else if (const JSONArray* array = JSONArray::Cast(&use.value);
             array && array->size()) {
    valid = true;
    for (const JSONValue& element : *array) {
      if (!add_type(element)) {
        valid = false;
        break;
      }
    }
  }
  if (!valid) {
    return Malformed(
        "\"type\" must be one of \"null\", \"boolean\", \"object\", "
        "\"array\", \"number\", \"integer\", or \"string\", or a non-empty "
        "array of distinct type names.");
  }
  use.node.any.types = bits;
  return {};
}

CompileResult SchemaCompiler::CompileEnum(const KeywordUse& use) {
  const JSONArray* array = JSONArray::Cast(&use.value);
  if (!array) {
    return Malformed("\"enum\" must be an array.");
  }
  Vector<std::unique_ptr<JSONValue>> enum_values;
  for (const JSONValue& element : *array) {
    enum_values.push_back(element.Clone());
  }
  use.node.any.enum_values = std::move(enum_values);
  return {};
}

CompileResult SchemaCompiler::CompileConst(const KeywordUse& use) {
  use.node.any.const_value = use.value.Clone();
  return {};
}

CompileResult SchemaCompiler::CompileProperties(const KeywordUse& use) {
  const JSONObject* object = JSONObject::Cast(&use.value);
  if (!object) {
    return Malformed(
        "\"properties\" must be an object whose values are schemas.");
  }
  for (wtf_size_t i = 0; i < object->size(); ++i) {
    const JSONObject::Entry entry = object->at(i);
    JSONPointer::Token token(path_, entry.first);
    auto subschema = CompileChild(use, *entry.second);
    if (!subschema.has_value()) {
      return base::unexpected(std::move(subschema).error());
    }
    use.node.object.properties.Set(entry.first, std::move(subschema).value());
  }
  return {};
}

CompileResult SchemaCompiler::CompileRequired(const KeywordUse& use) {
  const JSONArray* array = JSONArray::Cast(&use.value);
  bool valid = !!array;
  Vector<String> required;
  if (array) {
    HashSet<String> seen;
    for (const JSONValue& element : *array) {
      String property_name;
      if (!element.AsString(&property_name)) {
        valid = false;
        break;
      }
      if (property_name.IsNull()) {
        property_name = g_empty_string;
      }
      if (!seen.insert(property_name).is_new_entry) {
        valid = false;
        break;
      }
      required.push_back(property_name);
    }
  }
  if (!valid) {
    return Malformed("\"required\" must be an array of distinct strings.");
  }
  use.node.object.required = std::move(required);
  return {};
}

CompileResult SchemaCompiler::CompileAdditionalProperties(
    const KeywordUse& use) {
  auto subschema = CompileChild(use, use.value);
  if (!subschema.has_value()) {
    return base::unexpected(std::move(subschema).error());
  }
  use.node.object.additional_properties = std::move(subschema).value();
  return {};
}

CompileResult SchemaCompiler::CompileItems(const KeywordUse& use) {
  if (use.value.GetType() == JSONValue::kTypeArray) {
    return Malformed(
        "\"items\" must be a schema. Its array form is not supported in JSON "
        "Schema 2020-12.");
  }
  auto subschema = CompileChild(use, use.value);
  if (!subschema.has_value()) {
    return base::unexpected(std::move(subschema).error());
  }
  use.node.array.items = std::move(subschema).value();
  return {};
}

CompileResult SchemaCompiler::CompileCount(const KeywordUse& use,
                                           std::optional<double>& output) {
  double count = 0;
  if (!AsNonNegativeInteger(use.value, count)) {
    return Malformed(
        StrCat({"\"", use.name, "\" must be a non-negative integer."}));
  }
  output = count;
  return {};
}

CompileResult SchemaCompiler::CompilePattern(const KeywordUse& use) {
  String pattern;
  if (!use.value.AsString(&pattern)) {
    return Malformed("\"pattern\" must be a string.");
  }
  // JSON Schema patterns are ECMA-262 regular expressions, which should be
  // compiled with the "u" flag, and are not implicitly anchored.
  auto* regexp = MakeGarbageCollected<ScriptRegexp>(
      isolate_, pattern, kTextCaseSensitive, MultilineMode::kMultilineDisabled,
      UnicodeMode::kUnicode);
  if (!regexp->IsValid()) {
    return Malformed(StrCat({"\"pattern\" must be a valid regular expression: ",
                             regexp->ExceptionMessage()}));
  }
  use.node.string.pattern =
      Node::StringKeywords::Pattern{regexps_.size(), pattern};
  regexps_.push_back(regexp);
  return {};
}

CompileResult SchemaCompiler::CompileNumber(const KeywordUse& use,
                                            std::optional<double>& output) {
  if (!IsNumber(use.value)) {
    return Malformed(StrCat({"\"", use.name, "\" must be a number."}));
  }
  output = NumberValue(use.value);
  return {};
}

CompileResult SchemaCompiler::CompileMultipleOf(const KeywordUse& use) {
  if (!IsNumber(use.value) || NumberValue(use.value) <= 0) {
    return Malformed("\"multipleOf\" must be a number greater than 0.");
  }
  use.node.number.multiple_of = NumberValue(use.value);
  return {};
}

CompileResult SchemaCompiler::CompileSchemaArray(
    const KeywordUse& use,
    Vector<std::unique_ptr<Node>>& output) {
  const JSONArray* array = JSONArray::Cast(&use.value);
  if (!array || !array->size()) {
    return Malformed(
        StrCat({"\"", use.name, "\" must be a non-empty array of schemas."}));
  }
  for (wtf_size_t i = 0; i < array->size(); ++i) {
    JSONPointer::Token token(path_, i);
    auto subschema = CompileChild(use, *array->at(i));
    if (!subschema.has_value()) {
      return base::unexpected(std::move(subschema).error());
    }
    output.push_back(std::move(subschema).value());
  }
  return {};
}

CompileResult SchemaCompiler::CompileNot(const KeywordUse& use) {
  auto subschema = CompileChild(use, use.value);
  if (!subschema.has_value()) {
    return base::unexpected(std::move(subschema).error());
  }
  use.node.applicators.not_schema = std::move(subschema).value();
  return {};
}

CompileResult SchemaCompiler::CompileDialect(const KeywordUse& use) {
  // JSON Schema only allows "$schema" at the root of a schema resource, and
  // without "$id", which WebMCP doesn't support, the root schema is the only
  // resource.
  if (use.depth != 0) {
    return Malformed("\"$schema\" is only allowed in the root schema.");
  }
  String dialect;
  if (!use.value.AsString(&dialect)) {
    return Malformed("\"$schema\" must be a string.");
  }
  // Other dialects are valid JSON Schema, just not supported, like keywords
  // outside of the supported subset.
  if (dialect != kJSONSchemaDialect) {
    return Error(ToolSchema::CompileErrorType::kUnsupported,
                 StrCat({"\"$schema\" must be \"", kJSONSchemaDialect,
                         "\", since WebMCP only supports JSON Schema "
                         "2020-12."}));
  }
  return {};
}

CompileResult SchemaCompiler::CompileStringAnnotation(const KeywordUse& use) {
  if (use.value.GetType() != JSONValue::kTypeString) {
    return Malformed(StrCat({"\"", use.name, "\" must be a string."}));
  }
  return {};
}

CompileResult SchemaCompiler::CompileAnyAnnotation(const KeywordUse& use) {
  return {};
}

CompileResult SchemaCompiler::CompileArrayAnnotation(const KeywordUse& use) {
  if (use.value.GetType() != JSONValue::kTypeArray) {
    return Malformed(StrCat({"\"", use.name, "\" must be an array."}));
  }
  return {};
}

// Validates values against a compiled schema.
class SchemaValidator {
  STACK_ALLOCATED();

 public:
  using Node = ToolSchema::Node;
  using ValidationError = ToolSchema::ValidationError;

  explicit SchemaValidator(const HeapVector<Member<ScriptRegexp>>& regexps)
      : regexps_(regexps) {}

  // Returns whether `instance`, the value at `instance_path_`, is valid against
  // `node`. If `errors` is non-null, records why not in it. Otherwise, returns
  // as soon as any keyword fails.
  bool Validate(const Node& node,
                const JSONValue& instance,
                Vector<ValidationError>* errors);

  // Returns the error that made validation indeterminate, if any. Validation
  // is then invalid, whatever else it found.
  std::optional<ValidationError> TakeIndeterminateError() {
    return std::move(indeterminate_error_);
  }

 private:
  // Evaluates `pattern` against `string`. Returns null, after making
  // validation indeterminate, if too many patterns have been evaluated.
  std::optional<bool> MatchesPattern(
      const Node::StringKeywords::Pattern& pattern,
      const String& string);

  const HeapVector<Member<ScriptRegexp>>& regexps_;
  // Points to the value being validated.
  JSONPointer instance_path_;
  wtf_size_t pattern_evaluations_ = 0;
  // Set once some part of the value can't be validated. Validation then stops,
  // and fails: otherwise, e.g., "not" could turn the part that couldn't be
  // validated into a pass.
  std::optional<ValidationError> indeterminate_error_;
};

std::optional<bool> SchemaValidator::MatchesPattern(
    const Node::StringKeywords::Pattern& pattern,
    const String& string) {
  if (++pattern_evaluations_ > kMaxPatternEvaluations) {
    indeterminate_error_ = ValidationError{
        instance_path_.ToString(),
        "could not be checked against \"pattern\", because too many patterns "
        "were evaluated"};
    return std::nullopt;
  }
  // TODO(crbug.com/548055072): Make validation indeterminate if the pattern
  // exceeds `ScriptRegexp`'s backtrack limit or throws (e.g., Irregexp
  // backtrack stack overflow), once `ScriptRegexp` reports those differently
  // from a failed match.
  return regexps_[pattern.regexp_index]->Match(string) >= 0;
}

bool SchemaValidator::Validate(const Node& node,
                               const JSONValue& instance,
                               Vector<ValidationError>* errors) {
  if (indeterminate_error_) {
    return false;
  }
  bool valid = true;
  // Records that `instance` fails, and returns whether to stop validating it:
  // if errors aren't being recorded, one is enough, and otherwise, only so
  // many are reported.
  auto fail_and_should_stop = [&](String message) {
    valid = false;
    if (!errors) {
      return true;
    }
    if (errors->size() < ToolSchema::kMaxReportedErrors) {
      errors->push_back(
          ValidationError{instance_path_.ToString(), std::move(message)});
    }
    return errors->size() >= ToolSchema::kMaxReportedErrors;
  };
  // Validates `value` against `subschema`, recording why it fails, and returns
  // whether to stop validating `instance`.
  auto subschema_fails_and_should_stop = [&](const Node& subschema,
                                             const JSONValue& value) {
    if (Validate(subschema, value, errors)) {
      return false;
    }
    valid = false;
    return !errors || errors->size() >= ToolSchema::kMaxReportedErrors ||
           indeterminate_error_.has_value();
  };
  // Returns whether `instance` is valid against `subschema`, without recording
  // why not. The result is meaningless if validation became indeterminate.
  auto matches = [&](const Node& subschema) {
    return Validate(subschema, instance, /*errors=*/nullptr);
  };

  if (node.rejects_everything) {
    fail_and_should_stop("is not allowed by a false schema");
    return false;
  }

  const Node::AnyKeywords& any = node.any;
  if (any.types && !(*any.types & JSONTypeBitsOf(instance)) &&
      fail_and_should_stop(
          StrCat({"must be ", ErrorText::TypeNames(*any.types)}))) {
    return false;
  }
  if (any.enum_values) {
    bool found = false;
    for (const std::unique_ptr<JSONValue>& enum_value : *any.enum_values) {
      if (JSONEquals(instance, *enum_value)) {
        found = true;
        break;
      }
    }
    if (!found &&
        fail_and_should_stop("must be equal to one of the allowed values")) {
      return false;
    }
  }
  if (any.const_value && !JSONEquals(instance, *any.const_value) &&
      fail_and_should_stop("must be equal to the constant")) {
    return false;
  }

  if (IsNumber(instance)) {
    const Node::NumberKeywords& keywords = node.number;
    const double number = NumberValue(instance);
    if (keywords.minimum && !(number >= *keywords.minimum) &&
        fail_and_should_stop(
            StrCat({"must be >= ", ErrorText::Number(*keywords.minimum)}))) {
      return false;
    }
    if (keywords.maximum && !(number <= *keywords.maximum) &&
        fail_and_should_stop(
            StrCat({"must be <= ", ErrorText::Number(*keywords.maximum)}))) {
      return false;
    }
    if (keywords.exclusive_minimum && !(number > *keywords.exclusive_minimum) &&
        fail_and_should_stop(StrCat(
            {"must be > ", ErrorText::Number(*keywords.exclusive_minimum)}))) {
      return false;
    }
    if (keywords.exclusive_maximum && !(number < *keywords.exclusive_maximum) &&
        fail_and_should_stop(StrCat(
            {"must be < ", ErrorText::Number(*keywords.exclusive_maximum)}))) {
      return false;
    }
    if (keywords.multiple_of && !IsMultipleOf(number, *keywords.multiple_of) &&
        fail_and_should_stop(
            StrCat({"must be a multiple of ",
                    ErrorText::Number(*keywords.multiple_of)}))) {
      return false;
    }
  }

  String string;
  if (instance.AsString(&string)) {
    const Node::StringKeywords& keywords = node.string;
    if (keywords.min_length || keywords.max_length) {
      const double length = static_cast<double>(CodePointLength(string));
      if (keywords.min_length && length < *keywords.min_length &&
          fail_and_should_stop(StrCat({"must NOT have fewer than ",
                                       ErrorText::Number(*keywords.min_length),
                                       " characters"}))) {
        return false;
      }
      if (keywords.max_length && length > *keywords.max_length &&
          fail_and_should_stop(StrCat({"must NOT have more than ",
                                       ErrorText::Number(*keywords.max_length),
                                       " characters"}))) {
        return false;
      }
    }
    if (keywords.pattern) {
      const std::optional<bool> matches_pattern =
          MatchesPattern(*keywords.pattern, string);
      if (!matches_pattern) {
        return false;
      }
      if (!*matches_pattern &&
          fail_and_should_stop(
              StrCat({"must match pattern \"",
                      ErrorText::Truncated(keywords.pattern->source), "\""}))) {
        return false;
      }
    }
  }

  if (const JSONArray* array = JSONArray::Cast(&instance)) {
    const Node::ArrayKeywords& keywords = node.array;
    const double size = static_cast<double>(array->size());
    if (keywords.min_items && size < *keywords.min_items &&
        fail_and_should_stop(
            StrCat({"must NOT have fewer than ",
                    ErrorText::Number(*keywords.min_items), " items"}))) {
      return false;
    }
    if (keywords.max_items && size > *keywords.max_items &&
        fail_and_should_stop(
            StrCat({"must NOT have more than ",
                    ErrorText::Number(*keywords.max_items), " items"}))) {
      return false;
    }
    if (keywords.items) {
      for (wtf_size_t i = 0; i < array->size(); ++i) {
        JSONPointer::Token token(instance_path_, i);
        if (subschema_fails_and_should_stop(*keywords.items, *array->at(i))) {
          return false;
        }
      }
    }
  }

  if (const JSONObject* object = JSONObject::Cast(&instance)) {
    const Node::ObjectKeywords& keywords = node.object;
    for (const String& property_name : keywords.required) {
      if (!object->Get(property_name) &&
          fail_and_should_stop(
              StrCat({"must have required property '",
                      ErrorText::Truncated(property_name), "'"}))) {
        return false;
      }
    }
    for (wtf_size_t i = 0; i < object->size(); ++i) {
      const JSONObject::Entry entry = object->at(i);
      auto it = keywords.properties.find(entry.first);
      if (it != keywords.properties.end()) {
        JSONPointer::Token token(instance_path_, entry.first);
        if (subschema_fails_and_should_stop(*it->value, *entry.second)) {
          return false;
        }
        continue;
      }
      if (!keywords.additional_properties) {
        continue;
      }
      // `"additionalProperties": false` is common enough to deserve a clearer
      // message than the generic one for a false schema.
      if (keywords.additional_properties->rejects_everything) {
        if (fail_and_should_stop(
                StrCat({"must NOT have additional property '",
                        ErrorText::Truncated(entry.first), "'"}))) {
          return false;
        }
        continue;
      }
      JSONPointer::Token token(instance_path_, entry.first);
      if (subschema_fails_and_should_stop(*keywords.additional_properties,
                                          *entry.second)) {
        return false;
      }
    }
  }

  const Node::ApplicatorKeywords& applicators = node.applicators;
  for (const std::unique_ptr<Node>& subschema : applicators.all_of) {
    if (subschema_fails_and_should_stop(*subschema, instance)) {
      return false;
    }
  }

  if (!applicators.any_of.empty()) {
    bool matched = false;
    for (const std::unique_ptr<Node>& subschema : applicators.any_of) {
      matched = matches(*subschema);
      if (indeterminate_error_) {
        return false;
      }
      if (matched) {
        break;
      }
    }
    if (!matched &&
        fail_and_should_stop("must match at least one schema in \"anyOf\"")) {
      return false;
    }
  }

  if (!applicators.one_of.empty()) {
    wtf_size_t match_count = 0;
    for (const std::unique_ptr<Node>& subschema : applicators.one_of) {
      if (matches(*subschema)) {
        ++match_count;
      }
      if (indeterminate_error_) {
        return false;
      }
      if (match_count > 1) {
        break;
      }
    }
    if (match_count != 1 &&
        fail_and_should_stop(match_count
                                 ? "must match exactly one schema in "
                                   "\"oneOf\", but matches more than one"
                                 : "must match exactly one schema in "
                                   "\"oneOf\", but matches none")) {
      return false;
    }
  }

  if (applicators.not_schema) {
    const bool matched = matches(*applicators.not_schema);
    if (indeterminate_error_) {
      return false;
    }
    if (matched && fail_and_should_stop(
                       "must NOT be valid against the schema in \"not\"")) {
      return false;
    }
  }

  return valid;
}

}  // namespace

ToolSchema::ToolSchema(base::PassKey<ToolSchema>,
                       std::unique_ptr<const Node> root,
                       HeapVector<Member<ScriptRegexp>> regexps)
    : root_(std::move(root)), regexps_(std::move(regexps)) {
  CHECK(root_);
}

ToolSchema::~ToolSchema() = default;

// static
base::expected<ToolSchema*, ToolSchema::CompileError> ToolSchema::Compile(
    v8::Isolate* isolate,
    const JSONValue& schema,
    RootRequirement root_requirement) {
  ScriptForbiddenScope forbid_script;

  // Tool schemas are exposed to script as objects (see tool.idl), so their
  // roots can't be boolean schemas.
  const JSONObject* object = JSONObject::Cast(&schema);
  if (!object) {
    return base::unexpected(CompileError{CompileErrorType::kMalformed,
                                         g_empty_string,
                                         "The root schema must be an object."});
  }
  String type;
  if (root_requirement == RootRequirement::kObjectType &&
      !(object->GetString("type", &type) && type == "object")) {
    return base::unexpected(CompileError{
        CompileErrorType::kMalformed, g_empty_string,
        "The root schema must have \"type\": \"object\", since tool arguments "
        "are always objects."});
  }

  SchemaCompiler compiler(isolate);
  auto root = compiler.CompileSubschema(schema, /*depth=*/0);
  if (!root.has_value()) {
    return base::unexpected(std::move(root).error());
  }
  return MakeGarbageCollected<ToolSchema>(base::PassKey<ToolSchema>(),
                                          std::move(root).value(),
                                          compiler.TakeRegexps());
}

Vector<ToolSchema::ValidationError> ToolSchema::Validate(
    ScriptState* script_state,
    v8::Local<v8::Value> value) const {
  ScriptForbiddenScope forbid_script;
  std::unique_ptr<JSONValue> instance = ConvertJSONDerivedValue(
      script_state->GetIsolate(), script_state->GetContext(), value);
  if (!instance) {
    Vector<ValidationError> errors;
    errors.push_back(ValidationError{
        g_empty_string,
        "is nested too deeply, or contains a number that is too large"});
    return errors;
  }
  return ValidateJSON(*instance);
}

Vector<ToolSchema::ValidationError> ToolSchema::ValidateJSON(
    const JSONValue& instance) const {
  ScriptForbiddenScope forbid_script;
  Vector<ValidationError> errors;
  SchemaValidator validator(regexps_);
  const bool valid = validator.Validate(*root_, instance, &errors);
  if (std::optional<ValidationError> error =
          validator.TakeIndeterminateError()) {
    CHECK(!valid);
    errors.clear();
    errors.push_back(std::move(*error));
    return errors;
  }
  CHECK_EQ(valid, errors.empty());
  return errors;
}

// static
String ToolSchema::FormatCompileError(const char* schema_name,
                                      const CompileError& error) {
  if (error.schema_location.empty()) {
    return StrCat({"Invalid ", schema_name, ": ", error.message});
  }
  return StrCat({"Invalid ", schema_name, " at ", error.schema_location, ": ",
                 error.message});
}

// static
String ToolSchema::FormatValidationErrors(
    const Vector<ValidationError>& errors) {
  StringBuilder builder;
  for (wtf_size_t i = 0; i < errors.size(); ++i) {
    const String description =
        StrCat({ErrorText::Pointer(errors[i].instance_location), " ",
                errors[i].message});
    if (builder.empty()) {
      builder.Append(
          ErrorText::Truncated(description, ErrorText::kMaxDescriptionLength));
      continue;
    }
    if (builder.length() + 2 + description.length() >
        ErrorText::kMaxDescriptionLength) {
      builder.Append(
          StrCat({"; and ", String::Number(errors.size() - i), " more"}));
      break;
    }
    builder.Append("; ");
    builder.Append(description);
  }
  return builder.ReleaseString();
}

void ToolSchema::Trace(Visitor* visitor) const {
  visitor->Trace(regexps_);
}

}  // namespace blink
