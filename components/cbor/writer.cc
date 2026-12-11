// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cbor/writer.h"

#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "components/cbor/constants.h"
#include "components/cbor/experiment_metrics.h"
#include "components/cbor/rust/wrapper/wrapper.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace cbor {

BASE_FEATURE(kUseRustCborWriter, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

// Records `CBOR.Write.*` metrics on destruction.
class [[nodiscard]] ScopedMetricsReporter {
 public:
  explicit ScopedMetricsReporter(
      const std::optional<size_t>& output_size LIFETIME_BOUND)
      : output_size_(output_size) {}
  explicit ScopedMetricsReporter(std::optional<size_t>&&) = delete;

  ScopedMetricsReporter(const ScopedMetricsReporter&) = delete;
  ScopedMetricsReporter& operator=(const ScopedMetricsReporter&) = delete;

  ~ScopedMetricsReporter() {
    const base::TimeDelta elapsed = timer_.Elapsed();

    UMA_HISTOGRAM_BOOLEAN("CBOR.Write.Success", output_size_->has_value());
    if (output_size_->has_value()) {
      UMA_HISTOGRAM_COUNTS_10M("CBOR.Write.Size",
                               base::saturated_cast<int>(**output_size_));
    }
    if (base::TimeTicks::IsHighResolution()) {
      UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES("CBOR.Write.Duration", elapsed,
                                              base::Microseconds(1),
                                              base::Milliseconds(100), 50);
    }
  }

 private:
  const base::raw_ref<const std::optional<size_t>> output_size_;
  const base::ElapsedTimer timer_;
};

// Resolves `Writer::Config::use_rust`, defaulting to `kUseRustCborWriter`.
bool ShouldUseRustWriter(std::optional<bool> use_rust) {
  return use_rust.has_value()
             ? *use_rust
             : base::FeatureList::IsEnabled(kUseRustCborWriter);
}

[[nodiscard]] bool EncodeCBORWithRust(ValueView node,
                                      int max_nesting_level,
                                      bool allow_invalid_utf8,
                                      rs::Vec<uint8_t>& out) {
  if (max_nesting_level < 0) {
    return false;
  }

  return node.Visit(absl::Overload{
      [&](const Value::InvalidUTF8& v) {
        if (!allow_invalid_utf8) {
          NOTREACHED() << constants::kUnsupportedMajorType;
        }
        cbor::rust::encode_invalid_utf8(out, v.bytes);
        return true;
      },
      [&](int64_t v) {
        cbor::rust::encode_int(out, v);
        return true;
      },
      [&](base::span<const uint8_t> bytes) {
        cbor::rust::encode_bytestring(out, bytes);
        return true;
      },
      [&](std::string_view string) {
        auto str_ref = rs::StrRef::FromUtf8(string);
        CHECK(str_ref.has_value());
        cbor::rust::encode_string(out, *str_ref);
        return true;
      },
      [&](base::span<const Value> array) {
        cbor::rust::encode_array_header(out, array.size());
        for (const Value& elem : array) {
          if (!EncodeCBORWithRust(elem, max_nesting_level - 1,
                                  allow_invalid_utf8, out)) {
            return false;
          }
        }
        return true;
      },
      [&](const Value::MapValue& map) {
        cbor::rust::encode_map_header(out, map.size());
        for (const auto& [key, value] : map) {
          if (!EncodeCBORWithRust(key, max_nesting_level - 1,
                                  allow_invalid_utf8, out) ||
              !EncodeCBORWithRust(value, max_nesting_level - 1,
                                  allow_invalid_utf8, out)) {
            return false;
          }
        }
        return true;
      },
      [&](bool v) {
        cbor::rust::encode_bool(out, v);
        return true;
      },
      [&](Value::Null) {
        cbor::rust::encode_null(out);
        return true;
      },
      [&](Value::Undefined) {
        cbor::rust::encode_undefined(out);
        return true;
      },
  });
}

}  // namespace

Writer::~Writer() = default;

// static
std::optional<std::vector<uint8_t>> Writer::Write(ValueView node,
                                                  const Config& config) {
  const bool use_rust = ShouldUseRustWriter(config.use_rust);

  // Declared before `reporter` so it outlives the destructor that reads it.
  std::optional<size_t> output_size;
  std::optional<ScopedMetricsReporter> reporter;
  if (internal::ShouldRecordMetrics(config.use_rust)) {
    reporter.emplace(output_size);
  }

  if (use_rust) {
    rs::Vec<uint8_t> cbor;
    if (!EncodeCBORWithRust(node, config.max_nesting_level,
                            config.allow_invalid_utf8_for_testing, cbor)) {
      return std::nullopt;
    }
    output_size = cbor.size();
    return std::vector<uint8_t>(std::from_range, cbor);
  }

  std::vector<uint8_t> cbor;
  Writer writer(&cbor);
  if (!writer.EncodeCBOR(node, config.max_nesting_level,
                         config.allow_invalid_utf8_for_testing)) {
    return std::nullopt;
  }
  output_size = cbor.size();
  return cbor;
}

// static
std::optional<std::vector<uint8_t>> Writer::Write(ValueView node,
                                                  size_t max_nesting_level) {
  Config config;
  config.max_nesting_level = base::checked_cast<int>(max_nesting_level);
  return Write(node, config);
}

Writer::Writer(std::vector<uint8_t>* cbor) : encoded_cbor_(cbor) {}

bool Writer::EncodeCBOR(ValueView node,
                        const int max_nesting_level,
                        const bool allow_invalid_utf8) {
  if (max_nesting_level < 0)
    return false;

  return node.Visit(absl::Overload{
      [&](const Value::InvalidUTF8& v) {
        if (!allow_invalid_utf8) {
          NOTREACHED() << constants::kUnsupportedMajorType;
        }
        // Encode a CBOR string with invalid UTF-8 data. This may produce
        // invalid CBOR and is reachable in tests only. See
        // |allow_invalid_utf8_for_testing| in Config.
        const Value::BinaryValue& bytes = v.bytes;
        StartItem(Value::Type::STRING,
                  base::strict_cast<uint64_t>(bytes.size()));
        encoded_cbor_->insert(encoded_cbor_->end(), bytes.begin(), bytes.end());
        return true;
      },
      [&](int64_t v) {
        if (v >= 0) {
          StartItem(Value::Type::UNSIGNED, static_cast<uint64_t>(v));
        } else {
          StartItem(Value::Type::NEGATIVE, static_cast<uint64_t>(-(v + 1)));
        }
        return true;
      },
      [&](base::span<const uint8_t> bytes) {
        StartItem(Value::Type::BYTE_STRING,
                  base::strict_cast<uint64_t>(bytes.size()));
        // Add the bytes.
        encoded_cbor_->insert(encoded_cbor_->end(), bytes.begin(), bytes.end());
        return true;
      },
      [&](std::string_view string) {
        StartItem(Value::Type::STRING,
                  base::strict_cast<uint64_t>(string.size()));

        // Add the characters.
        encoded_cbor_->insert(encoded_cbor_->end(), string.begin(),
                              string.end());
        return true;
      },
      [&](base::span<const Value> array) {
        StartItem(Value::Type::ARRAY, array.size());
        for (const auto& value : array) {
          if (!EncodeCBOR(value, max_nesting_level - 1, allow_invalid_utf8)) {
            return false;
          }
        }
        return true;
      },
      [&](const Value::MapValue& map) {
        StartItem(Value::Type::MAP, map.size());

        for (const auto& value : map) {
          if (!EncodeCBOR(value.first, max_nesting_level - 1,
                          allow_invalid_utf8)) {
            return false;
          }
          if (!EncodeCBOR(value.second, max_nesting_level - 1,
                          allow_invalid_utf8)) {
            return false;
          }
        }
        return true;
      },
      [&](bool v) {
        StartItem(
            Value::Type::SIMPLE_VALUE,
            base::checked_cast<uint64_t>(v ? constants::SimpleValue::kTrue
                                           : constants::SimpleValue::kFalse));
        return true;
      },
      [&](Value::Null) {
        StartItem(Value::Type::SIMPLE_VALUE,
                  base::checked_cast<uint64_t>(constants::SimpleValue::kNull));
        return true;
      },
      [&](Value::Undefined) {
        StartItem(
            Value::Type::SIMPLE_VALUE,
            base::checked_cast<uint64_t>(constants::SimpleValue::kUndefined));
        return true;
      },
  });
}

void Writer::StartItem(Value::Type type, uint64_t size) {
  encoded_cbor_->push_back(base::checked_cast<uint8_t>(
      static_cast<unsigned>(type) << constants::kMajorTypeBitShift));
  SetUint(size);
}

void Writer::SetAdditionalInformation(uint8_t additional_information) {
  DCHECK(!encoded_cbor_->empty());
  DCHECK_EQ(additional_information & constants::kAdditionalInformationMask,
            additional_information);
  encoded_cbor_->back() |=
      (additional_information & constants::kAdditionalInformationMask);
}

void Writer::SetUint(uint64_t value) {
  size_t count = GetNumUintBytes(value);
  int shift = -1;
  // Values under 24 are encoded directly in the initial byte.
  // Otherwise, the last 5 bits of the initial byte contains the length
  // of unsigned integer, which is encoded in following bytes.
  switch (count) {
    case 0:
      SetAdditionalInformation(base::checked_cast<uint8_t>(value));
      break;
    case 1:
      SetAdditionalInformation(constants::kAdditionalInformation1Byte);
      shift = 0;
      break;
    case 2:
      SetAdditionalInformation(constants::kAdditionalInformation2Bytes);
      shift = 1;
      break;
    case 4:
      SetAdditionalInformation(constants::kAdditionalInformation4Bytes);
      shift = 3;
      break;
    case 8:
      SetAdditionalInformation(constants::kAdditionalInformation8Bytes);
      shift = 7;
      break;
    default:
      NOTREACHED();
  }
  for (; shift >= 0; shift--) {
    encoded_cbor_->push_back(0xFF & (value >> (shift * 8)));
  }
}

size_t Writer::GetNumUintBytes(uint64_t value) {
  if (value < 24) {
    return 0;
  } else if (value <= 0xFF) {
    return 1;
  } else if (value <= 0xFFFF) {
    return 2;
  } else if (value <= 0xFFFFFFFF) {
    return 4;
  }
  return 8;
}

}  // namespace cbor
