// Copyright 2017 The Chromium OS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "puffin/src/include/puffin/utils.h"

#include <inttypes.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "puffin/file_stream.h"
#include "puffin/memory_stream.h"
#include "puffin/src/bit_reader.h"
#include "puffin/src/include/puffin/common.h"
#include "puffin/src/include/puffin/puffer.h"
#include "puffin/src/include/puffin/stream.h"
#include "puffin/src/logging.h"
#include "puffin/src/puff_writer.h"

using std::set;
using std::string;
using std::vector;

namespace {
// Use memcpy to access the unaligned data of type |T|.
template <typename T>
inline T get_unaligned(const void* address) {
  T result;
  memcpy(&result, address, sizeof(T));
  return result;
}

struct ExtentData {
  puffin::BitExtent extent;
  uint64_t byte_offset;
  uint64_t byte_length;
  const puffin::Buffer& data;

  ExtentData(const puffin::BitExtent& in_extent, const puffin::Buffer& in_data)
      : extent(in_extent), data(in_data) {
    // Round start offset up and end offset down to exclude bits not in this
    // extent. We simply ignore the bits at start and end that's not on byte
    // boundary because as long as the majority of the bytes are the same,
    // bsdiff will be able to reference it.
    byte_offset = (extent.offset + 7) / 8;
    uint64_t byte_end_offset = (extent.offset + extent.length) / 8;
    CHECK(byte_end_offset <= data.size());
    if (byte_end_offset > byte_offset) {
      byte_length = byte_end_offset - byte_offset;
    } else {
      byte_length = 0;
    }
  }

  int Compare(const ExtentData& other) const {
    if (extent.length != other.extent.length) {
      return extent.length < other.extent.length ? -1 : 1;
    }
    return memcmp(data.data() + byte_offset,
                  other.data.data() + other.byte_offset,
                  std::min(byte_length, other.byte_length));
  }
  bool operator<(const ExtentData& other) const { return Compare(other) < 0; }
  bool operator==(const ExtentData& other) const { return Compare(other) == 0; }
};

uint64_t CeilDiv8(uint64_t bits) {
  return bits / 8 + (bits % 8 != 0 ? 1 : 0);
}

bool CheckedAdd(uint64_t a, uint64_t b, uint64_t* out) {
  if (a > std::numeric_limits<uint64_t>::max() - b) {
    return false;
  }
  *out = a + b;
  return true;
}

// Maximum compressed byte span a valid deflate extent can occupy for a given
// puff-size budget. Every token in `Puffer::PuffDeflate` consumes at most 47
// bits per 3 puff bytes (under 2x), plus at most 2 partial boundary bytes.
uint64_t MaxReadSizeForPuffBudget(uint64_t puff_budget) {
  constexpr uint64_t kMaxUnoverflowed =
      (std::numeric_limits<uint64_t>::max() - 2) / 2;
  if (puff_budget > kMaxUnoverflowed) {
    return std::numeric_limits<uint64_t>::max();
  }
  return puff_budget * 2 + 2;
}

}  // namespace

namespace puffin {

bool LocateDeflatesInDeflateStream(const uint8_t* data,
                                   uint64_t size,
                                   uint64_t virtual_offset,
                                   vector<BitExtent>* deflates,
                                   uint64_t* compressed_size) {
  Puffer puffer;
  BufferBitReader bit_reader(data, size);
  BufferPuffWriter puff_writer(nullptr, 0);
  vector<BitExtent> sub_deflates;
  TEST_AND_RETURN_FALSE(
      puffer.PuffDeflate(&bit_reader, &puff_writer, &sub_deflates));
  for (const auto& deflate : sub_deflates) {
    deflates->emplace_back(deflate.offset + virtual_offset * 8, deflate.length);
  }
  if (compressed_size) {
    *compressed_size = bit_reader.Offset();
  }
  return true;
}

// This function uses RFC1950 (https://www.ietf.org/rfc/rfc1950.txt) for the
// definition of a zlib stream.  For finding the deflate blocks, we relying on
// the proper size of the zlib stream in |data|. Basically the size of the zlib
// stream should be known before hand. Otherwise we need to parse the stream and
// find the location of compressed blocks using CalculateSizeOfDeflateBlock().
bool LocateDeflatesInZlib(const Buffer& data, vector<BitExtent>* deflates) {
  // A zlib stream has the following format:
  // 0           1     compression method and flag
  // 1           1     flag
  // 2           4     preset dictionary (optional)
  // 2 or 6      n     compressed data
  // n+(2 or 6)  4     Adler-32 checksum
  TEST_AND_RETURN_FALSE(data.size() >= 6 + 4);  // Header + Footer
  uint16_t cmf = data[0];
  auto compression_method = cmf & 0x0F;
  // For deflate compression_method should be 8.
  TEST_AND_RETURN_FALSE(compression_method == 8);

  auto cinfo = (cmf & 0xF0) >> 4;
  // Value greater than 7 is not allowed in deflate.
  TEST_AND_RETURN_FALSE(cinfo <= 7);

  auto flag = data[1];
  TEST_AND_RETURN_FALSE(((cmf << 8) + flag) % 31 == 0);

  uint64_t header_len = 2;
  if (flag & 0x20) {
    header_len += 4;  // 4 bytes for the preset dictionary.
  }

  // 4 is for ADLER32.
  TEST_AND_RETURN_FALSE(LocateDeflatesInDeflateStream(
      data.data() + header_len, data.size() - header_len - 4, header_len,
      deflates, nullptr));
  return true;
}

bool FindDeflateSubBlocks(const UniqueStreamPtr& src,
                          const vector<ByteExtent>& deflates,
                          vector<BitExtent>* subblock_deflates) {
  Puffer puffer;
  Buffer deflate_buffer;
  for (const auto& deflate : deflates) {
    TEST_AND_RETURN_FALSE(src->Seek(deflate.offset));
    // Read from src into deflate_buffer.
    deflate_buffer.resize(deflate.length);
    TEST_AND_RETURN_FALSE(src->Read(deflate_buffer.data(), deflate.length));

    // Find all the subblocks.
    BufferBitReader bit_reader(deflate_buffer.data(), deflate.length);
    // The uncompressed blocks will be ignored since we are passing a null
    // buffered puff writer and a valid deflate locations output array. This
    // should not happen in the puffdiff or anywhere else by default.
    BufferPuffWriter puff_writer(nullptr, 0);
    vector<BitExtent> subblocks;
    TEST_AND_RETURN_FALSE(
        puffer.PuffDeflate(&bit_reader, &puff_writer, &subblocks));
    TEST_AND_RETURN_FALSE(deflate.length == bit_reader.Offset());
    for (const auto& subblock : subblocks) {
      subblock_deflates->emplace_back(subblock.offset + deflate.offset * 8,
                                      subblock.length);
    }
  }
  return true;
}

bool LocateDeflatesInZlibBlocks(const string& file_path,
                                const vector<ByteExtent>& zlibs,
                                vector<BitExtent>* deflates) {
  auto src = FileStream::Open(file_path, true, false);
  TEST_AND_RETURN_FALSE(src);

  Buffer buffer;
  for (const auto& zlib : zlibs) {
    buffer.resize(zlib.length);
    TEST_AND_RETURN_FALSE(src->Seek(zlib.offset));
    TEST_AND_RETURN_FALSE(src->Read(buffer.data(), buffer.size()));
    vector<BitExtent> tmp_deflates;
    TEST_AND_RETURN_FALSE(LocateDeflatesInZlib(buffer, &tmp_deflates));
    for (const auto& deflate : tmp_deflates) {
      deflates->emplace_back(deflate.offset + zlib.offset * 8, deflate.length);
    }
  }
  return true;
}

namespace {
// For more information about gzip format, refer to RFC 1952 located at:
// https://www.ietf.org/rfc/rfc1952.txt
bool IsValidGzipHeader(const uint8_t* header, size_t size) {
  // Each gzip entry has the following format magic header:
  // 0      1     0x1F
  // 1      1     0x8B
  // 2      1     compression method (8 denotes deflate)
  static constexpr uint8_t magic[] = {0x1F, 0x8B, 8};
  return size >= 10 && std::equal(std::begin(magic), std::end(magic), header);
}
}  // namespace

bool LocateDeflatesInGzip(const Buffer& data, vector<BitExtent>* deflates) {
  TEST_AND_RETURN_FALSE(IsValidGzipHeader(data.data(), data.size()));
  uint64_t member_start = 0;
  do {
    // After the magic header, the gzip contains:
    // 3      1     set of flags
    // 4      4     modification time
    // 8      1     extra flags
    // 9      1     operating system

    uint64_t offset = member_start + 10;
    int flag = data[member_start + 3];
    // Extra field
    if (flag & 4) {
      TEST_AND_RETURN_FALSE(offset + 2 <= data.size());
      uint16_t extra_length = data[offset++];
      extra_length |= static_cast<uint16_t>(data[offset++]) << 8;
      TEST_AND_RETURN_FALSE(offset + extra_length <= data.size());
      offset += extra_length;
    }
    // File name field
    if (flag & 8) {
      while (true) {
        TEST_AND_RETURN_FALSE(offset + 1 <= data.size());
        if (data[offset++] == 0) {
          break;
        }
      }
    }
    // File comment field
    if (flag & 16) {
      while (true) {
        TEST_AND_RETURN_FALSE(offset + 1 <= data.size());
        if (data[offset++] == 0) {
          break;
        }
      }
    }
    // CRC16 field
    if (flag & 2) {
      offset += 2;
    }

    uint64_t compressed_size = 0;
    TEST_AND_RETURN_FALSE(LocateDeflatesInDeflateStream(
        data.data() + offset, data.size() - offset, offset, deflates,
        &compressed_size));
    offset += compressed_size;

    // Ignore CRC32 and uncompressed size.
    offset += 8;
    member_start = offset;
  } while (member_start < data.size() &&
           IsValidGzipHeader(&data[member_start], data.size() - member_start));
  return true;
}

// For more information about the zip format, refer to
// https://support.pkware.com/display/PKZIP/APPNOTE
bool LocateDeflatesInZipArchive(const Buffer& data,
                                vector<BitExtent>* deflates) {
  uint64_t pos = 0;
  while (pos + 30 <= data.size()) {
    // TODO(xunchang) add support for big endian system when searching for
    // magic numbers.
    if (get_unaligned<uint32_t>(data.data() + pos) != 0x04034b50) {
      pos++;
      continue;
    }

    // local file header format
    // 0      4     0x04034b50
    // 4      2     minimum version needed to extract
    // 6      2     general purpose bit flag
    // 8      2     compression method
    // 10     4     file last modification date & time
    // 14     4     CRC-32
    // 18     4     compressed size
    // 22     4     uncompressed size
    // 26     2     file name length
    // 28     2     extra field length
    // 30     n     file name
    // 30+n   m     extra field
    auto compression_method = get_unaligned<uint16_t>(data.data() + pos + 8);
    if (compression_method != 8) {  // non-deflate type
      pos += 4;
      continue;
    }

    auto compressed_size = get_unaligned<uint32_t>(data.data() + pos + 18);
    auto file_name_length = get_unaligned<uint16_t>(data.data() + pos + 26);
    auto extra_field_length = get_unaligned<uint16_t>(data.data() + pos + 28);
    uint64_t header_size = 30 + file_name_length + extra_field_length;

    // sanity check
    if (static_cast<uint64_t>(header_size) + compressed_size > data.size() ||
        pos > data.size() - header_size - compressed_size) {
      pos += 4;
      continue;
    }

    vector<BitExtent> tmp_deflates;
    uint64_t offset = pos + header_size;
    uint64_t calculated_compressed_size = 0;
    if (!LocateDeflatesInDeflateStream(
            data.data() + offset, data.size() - offset, offset, &tmp_deflates,
            &calculated_compressed_size)) {
      pos += 4;
      continue;
    }

    deflates->insert(deflates->end(), tmp_deflates.begin(), tmp_deflates.end());
    pos += header_size + calculated_compressed_size;
  }

  return true;
}

bool FindPuffLocations(const UniqueStreamPtr& src,
                       const vector<BitExtent>& deflates,
                       vector<ByteExtent>* puffs,
                       uint64_t* out_puff_size,
                       std::optional<uint64_t> max_puff_size) {
  TEST_AND_RETURN_FALSE(src && puffs && out_puff_size);

  uint64_t src_size = 0;
  TEST_AND_RETURN_FALSE(src->GetSize(&src_size));

  // Skip `Puffer` construction when there are no deflates and return the raw
  // size after checking `max_puff_size`.
  if (deflates.empty()) {
    TEST_AND_RETURN_FALSE(!max_puff_size.has_value() ||
                          src_size <= *max_puff_size);
    *out_puff_size = src_size;
    return true;
  }

  // Validate extent bounds/order and pre-compute raw bytes and read ranges
  // before puffing.
  struct DeflatePlan {
    uint64_t read_start_byte = 0;
    size_t read_size = 0;
    uint64_t raw_bytes_before = 0;
  };
  vector<DeflatePlan> plans;
  plans.reserve(deflates.size());
  uint64_t total_raw_bytes = 0;
  uint64_t max_plan_read_size = 0;
  uint64_t prev_end_bit = 0;
  uint64_t prev_end_byte_floor = 0;
  for (const BitExtent& deflate : deflates) {
    uint64_t end_bit = 0;
    TEST_AND_RETURN_FALSE(CheckedAdd(deflate.offset, deflate.length, &end_bit));
    const uint64_t read_start_byte = deflate.offset / 8;
    const uint64_t read_end_byte = CeilDiv8(end_bit);
    TEST_AND_RETURN_FALSE(read_end_byte <= src_size);
    const uint64_t read_size = read_end_byte - read_start_byte;
    TEST_AND_RETURN_FALSE(read_size <= std::numeric_limits<size_t>::max());
    TEST_AND_RETURN_FALSE(prev_end_bit <= deflate.offset);
    max_plan_read_size = std::max(max_plan_read_size, read_size);

    const uint64_t start_byte_ceil = CeilDiv8(deflate.offset);
    // When the next deflate starts at the exact bit where the previous one
    // ended (mid-byte), the shared byte has no leftover bits, so subtract 1
    // to avoid counting it as a raw byte.
    const uint64_t gap =
        (prev_end_bit == deflate.offset && deflate.offset % 8 != 0) ? 1 : 0;
    const uint64_t raw_before = start_byte_ceil - gap - prev_end_byte_floor;
    plans.push_back(
        {read_start_byte, static_cast<size_t>(read_size), raw_before});
    TEST_AND_RETURN_FALSE(
        CheckedAdd(total_raw_bytes, raw_before, &total_raw_bytes));

    prev_end_bit = end_bit;
    prev_end_byte_floor = end_bit / 8;
  }

  const uint64_t trailing_raw_bytes = src_size - prev_end_byte_floor;
  TEST_AND_RETURN_FALSE(
      CheckedAdd(total_raw_bytes, trailing_raw_bytes, &total_raw_bytes));
  if (max_puff_size.has_value()) {
    TEST_AND_RETURN_FALSE(total_raw_bytes <= *max_puff_size);
    const uint64_t total_puff_budget = *max_puff_size - total_raw_bytes;
    TEST_AND_RETURN_FALSE(max_plan_read_size <=
                          MaxReadSizeForPuffBudget(total_puff_budget));
  }

  Puffer puffer;
  Buffer deflate_buffer;
  vector<ByteExtent> local_puffs;
  local_puffs.reserve(deflates.size());
  uint64_t total_puff_bytes = 0;
  uint64_t cur_puff_offset = 0;

  for (size_t i = 0; i < deflates.size(); ++i) {
    const BitExtent& deflate = deflates[i];
    const DeflatePlan& plan = plans[i];
    std::optional<size_t> deflate_max_puff;
    if (max_puff_size.has_value()) {
      // `total_raw_bytes <= *max_puff_size` holds from the first pass, and each
      // writer is capped to the remaining budget.
      const uint64_t used = total_raw_bytes + total_puff_bytes;
      TEST_AND_RETURN_FALSE(used <= *max_puff_size);
      const uint64_t remaining = *max_puff_size - used;
      TEST_AND_RETURN_FALSE(plan.read_size <=
                            MaxReadSizeForPuffBudget(remaining));
      deflate_max_puff = static_cast<size_t>(
          std::min<uint64_t>(remaining, std::numeric_limits<size_t>::max()));
    }

    deflate_buffer.resize(plan.read_size);
    TEST_AND_RETURN_FALSE(src->Seek(plan.read_start_byte));
    TEST_AND_RETURN_FALSE(
        src->Read(deflate_buffer.data(), deflate_buffer.size()));

    BufferBitReader bit_reader(deflate_buffer.data(), deflate_buffer.size());
    uint64_t bits_to_skip = deflate.offset % 8;
    TEST_AND_RETURN_FALSE(bit_reader.CacheBits(bits_to_skip));
    bit_reader.DropBits(bits_to_skip);

    BufferPuffWriter puff_writer(nullptr, 0, deflate_max_puff);
    TEST_AND_RETURN_FALSE(
        puffer.PuffDeflate(&bit_reader, &puff_writer, nullptr));
    TEST_AND_RETURN_FALSE(deflate_buffer.size() == bit_reader.Offset());

    TEST_AND_RETURN_FALSE(
        CheckedAdd(cur_puff_offset, plan.raw_bytes_before, &cur_puff_offset));

    const uint64_t puff_size = puff_writer.Size();
    TEST_AND_RETURN_FALSE(
        CheckedAdd(total_puff_bytes, puff_size, &total_puff_bytes));

    local_puffs.emplace_back(cur_puff_offset, puff_size);

    TEST_AND_RETURN_FALSE(
        CheckedAdd(cur_puff_offset, puff_size, &cur_puff_offset));
  }

  uint64_t final_size = 0;
  TEST_AND_RETURN_FALSE(
      CheckedAdd(total_raw_bytes, total_puff_bytes, &final_size));
  // Defensive: per-deflate caps already enforce `final_size <= *max_puff_size`.
  TEST_AND_RETURN_FALSE(!max_puff_size.has_value() ||
                        final_size <= *max_puff_size);
  puffs->insert(puffs->end(), local_puffs.begin(), local_puffs.end());
  *out_puff_size = final_size;
  return true;
}

void RemoveEqualBitExtents(const Buffer& data1,
                           const Buffer& data2,
                           vector<BitExtent>* extents1,
                           vector<BitExtent>* extents2) {
  set<ExtentData> extent1_set, equal_extents;
  for (const BitExtent& ext : *extents1) {
    extent1_set.emplace(ext, data1);
  }

  auto new_extents2_end = extents2->begin();
  for (const BitExtent& ext : *extents2) {
    ExtentData extent_data(ext, data2);
    if (extent1_set.find(extent_data) != extent1_set.end()) {
      equal_extents.insert(extent_data);
    } else {
      *new_extents2_end++ = ext;
    }
  }
  extents2->erase(new_extents2_end, extents2->end());
  extents1->erase(
      std::remove_if(extents1->begin(), extents1->end(),
                     [&equal_extents, &data1](const BitExtent& ext) {
                       return equal_extents.find(ExtentData(ext, data1)) !=
                              equal_extents.end();
                     }),
      extents1->end());
}

bool RemoveDeflatesWithBadDistanceCaches(const Buffer& data,
                                         vector<BitExtent>* deflates) {
  Puffer puffer(true /* exclude_bad_distance_caches */);
  for (auto def = deflates->begin(); def != deflates->end();) {
    uint64_t offset = def->offset / 8;
    uint64_t length = (def->offset + def->length + 7) / 8 - offset;
    BufferBitReader br(&data[offset], length);
    BufferPuffWriter pw(nullptr, 0);

    // Drop the first few bits in the buffer so we start exactly where the
    // deflate starts.
    uint64_t bits_to_drop = def->offset % 8;
    TEST_AND_RETURN_FALSE(br.CacheBits(bits_to_drop));
    br.DropBits(bits_to_drop);

    vector<BitExtent> defs_out;
    TEST_AND_RETURN_FALSE(puffer.PuffDeflate(&br, &pw, &defs_out));

    TEST_AND_RETURN_FALSE(defs_out.size() <= 1);
    if (defs_out.size() == 0) {
      // This is a deflate we were looking for, remove it.
      def = deflates->erase(def);
    } else {
      ++def;
    }
  }
  return true;
}

}  // namespace puffin
