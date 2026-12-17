// Copyright 2017 The Chromium OS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "puffin/src/puff_writer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "puffin/src/include/puffin/common.h"
#include "puffin/src/logging.h"
#include "puffin/src/puff_data.h"

namespace puffin {

namespace {
// Writes a value to the buffer in big-endian mode. Experience showed that
// big-endian creates smaller payloads.
inline void WriteUint16ToByteArray(uint16_t value, uint8_t* buffer) {
  *buffer = value >> 8;
  *(buffer + 1) = value & 0x00FF;
}

constexpr size_t kLiteralsMaxLength = (1 << 16) + 127;  // 65663

// Keeps `extra_header + length` in `Insert()` from overflowing;
// `extra_header` is at most 3.
static_assert(kLiteralsMaxLength <= std::numeric_limits<size_t>::max() - 3);

size_t ComputeMaxSize(const uint8_t* puff_buf,
                      size_t puff_size,
                      std::optional<size_t> max_size) {
  if (puff_buf != nullptr) {
    return max_size ? std::min(puff_size, *max_size) : puff_size;
  }
  return max_size.value_or(std::numeric_limits<size_t>::max());
}
}  // namespace

BufferPuffWriter::BufferPuffWriter(uint8_t* puff_buf,
                                   size_t puff_size,
                                   std::optional<size_t> max_size)
    : puff_buf_out_(puff_buf),
      max_size_(ComputeMaxSize(puff_buf, puff_size, max_size)) {}

bool BufferPuffWriter::HasSpace(size_t needed) const {
  return index_ <= max_size_ && (max_size_ - index_) >= needed;
}

bool BufferPuffWriter::Insert(const PuffData& pd) {
  switch (pd.type) {
    case PuffData::Type::kLiterals:
      if (pd.length == 0) {
        return true;
      }
      TEST_AND_RETURN_FALSE(pd.read_fn);
      FALLTHROUGH_INTENDED;
    case PuffData::Type::kLiteral: {
      size_t length = pd.type == PuffData::Type::kLiteral ? 1 : pd.length;

      // Reject runs exceeding the 65663-byte literal header limit instead of
      // splitting. `Puffer` only emits bulk `kLiterals` immediately after a
      // block header (at most 65535 bytes), while single-byte `kLiteral` runs
      // flush once `cur_literals_length_` reaches `kLiteralsMaxLength`.
      TEST_AND_RETURN_FALSE(length <=
                            kLiteralsMaxLength - cur_literals_length_);
      size_t extra_header = 0;
      if (state_ == State::kWritingNonLiteral) {
        extra_header = 1;
      }
      if ((state_ == State::kWritingNonLiteral ||
           state_ == State::kWritingSmallLiteral) &&
          (cur_literals_length_ + length > 127)) {
        extra_header += 2;
      }
      TEST_AND_RETURN_FALSE(HasSpace(extra_header + length));

      if (puff_buf_out_ != nullptr) {
        if (pd.type == PuffData::Type::kLiteral) {
          puff_buf_out_[index_ + extra_header] = pd.byte;
        } else {
          TEST_AND_RETURN_FALSE(
              pd.read_fn(&puff_buf_out_[index_ + extra_header], length));
        }
      } else if (pd.type == PuffData::Type::kLiterals) {
        TEST_AND_RETURN_FALSE(pd.read_fn(nullptr, length));
      }

      if (state_ == State::kWritingNonLiteral) {
        len_index_ = index_;
        index_++;
        state_ = State::kWritingSmallLiteral;
      }
      if (state_ == State::kWritingSmallLiteral) {
        if ((cur_literals_length_ + length) > 127) {
          if (puff_buf_out_ != nullptr) {
            // Shift two bytes forward to open space for length value.
            memmove(&puff_buf_out_[len_index_ + 3],
                    &puff_buf_out_[len_index_ + 1], cur_literals_length_);
          }
          index_ += 2;
          state_ = State::kWritingLargeLiteral;
        }
      }

      index_ += length;
      cur_literals_length_ += length;

      // Technically with the current structure of the puff stream, we cannot
      // have total length of more than 65663 bytes for a series of literals. So
      // we have to cap it at 65663 and continue afterwards.
      if (cur_literals_length_ == kLiteralsMaxLength) {
        TEST_AND_RETURN_FALSE(FlushLiterals());
      }
      break;
    }
    case PuffData::Type::kLenDist: {
      TEST_AND_RETURN_FALSE(pd.length <= 258 && pd.length >= 3);
      TEST_AND_RETURN_FALSE(pd.distance <= 32768 && pd.distance >= 1);
      const size_t needed = pd.length < 130 ? 3 : 4;
      TEST_AND_RETURN_FALSE(HasSpace(needed));
      TEST_AND_RETURN_FALSE(FlushLiterals());
      if (pd.length < 130) {
        if (puff_buf_out_ != nullptr) {
          puff_buf_out_[index_++] =
              kLenDistHeader | static_cast<uint8_t>(pd.length - 3);
        } else {
          index_++;
        }
      } else {
        if (puff_buf_out_ != nullptr) {
          puff_buf_out_[index_++] = kLenDistHeader | 127;
          puff_buf_out_[index_++] = static_cast<uint8_t>(pd.length - 3 - 127);
        } else {
          index_ += 2;
        }
      }

      if (puff_buf_out_ != nullptr) {
        // Write the distance in the range [1..32768] zero-based.
        WriteUint16ToByteArray(pd.distance - 1, &puff_buf_out_[index_]);
      }
      index_ += 2;
      len_index_ = index_;
      state_ = State::kWritingNonLiteral;
      break;
    }

    case PuffData::Type::kBlockMetadata:
      TEST_AND_RETURN_FALSE(pd.length <= sizeof(pd.block_metadata) &&
                            pd.length > 0);
      TEST_AND_RETURN_FALSE(HasSpace(pd.length + 2));
      TEST_AND_RETURN_FALSE(FlushLiterals());
      if (puff_buf_out_ != nullptr) {
        WriteUint16ToByteArray(pd.length - 1, &puff_buf_out_[index_]);
      }
      index_ += 2;

      if (puff_buf_out_ != nullptr) {
        memcpy(&puff_buf_out_[index_], pd.block_metadata, pd.length);
      }
      index_ += pd.length;
      len_index_ = index_;
      state_ = State::kWritingNonLiteral;
      break;

    case PuffData::Type::kEndOfBlock:
      TEST_AND_RETURN_FALSE(HasSpace(2));
      TEST_AND_RETURN_FALSE(FlushLiterals());
      if (puff_buf_out_ != nullptr) {
        puff_buf_out_[index_++] = kLenDistHeader | 127;
        puff_buf_out_[index_++] = static_cast<uint8_t>(259 - 3 - 127);
      } else {
        index_ += 2;
      }

      len_index_ = index_;
      state_ = State::kWritingNonLiteral;
      break;

    default:
      return false;
  }
  return true;
}

bool BufferPuffWriter::FlushLiterals() {
  if (cur_literals_length_ == 0) {
    return true;
  }
  switch (state_) {
    case State::kWritingSmallLiteral:
      TEST_AND_RETURN_FALSE(cur_literals_length_ == (index_ - len_index_ - 1));
      if (puff_buf_out_ != nullptr) {
        puff_buf_out_[len_index_] =
            kLiteralsHeader | static_cast<uint8_t>(cur_literals_length_ - 1);
      }
      len_index_ = index_;
      state_ = State::kWritingNonLiteral;
      break;

    case State::kWritingLargeLiteral:
      TEST_AND_RETURN_FALSE(cur_literals_length_ == (index_ - len_index_ - 3));
      if (puff_buf_out_ != nullptr) {
        puff_buf_out_[len_index_++] = kLiteralsHeader | 127;
        WriteUint16ToByteArray(
            static_cast<uint16_t>(cur_literals_length_ - 127 - 1),
            &puff_buf_out_[len_index_]);
      }

      len_index_ = index_;
      state_ = State::kWritingNonLiteral;
      break;

    case State::kWritingNonLiteral:
      // Do nothing.
      break;

    default:
      return false;
  }
  cur_literals_length_ = 0;
  return true;
}

bool BufferPuffWriter::Flush() {
  TEST_AND_RETURN_FALSE(FlushLiterals());
  TEST_AND_RETURN_FALSE(index_ <= max_size_);
  return true;
}

size_t BufferPuffWriter::Size() {
  return index_;
}

}  // namespace puffin
