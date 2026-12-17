// Copyright 2017 The Chromium OS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "puffin/src/include/puffin/puffdiff.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/numerics/byte_conversions.h"
#include "zucchini/buffer_view.h"
#include "zucchini/image_utils.h"
#include "zucchini/patch_writer.h"
#include "zucchini/zucchini.h"

#include "puffin/file_stream.h"
#include "puffin/memory_stream.h"
#include "puffin/src/include/puffin/brotli_util.h"
#include "puffin/src/include/puffin/common.h"
#include "puffin/src/include/puffin/puffer.h"
#include "puffin/src/include/puffin/puffpatch.h"
#include "puffin/src/include/puffin/stream.h"
#include "puffin/src/include/puffin/utils.h"
#include "puffin/src/logging.h"
#include "puffin/src/puffin.pb.h"
#include "puffin/src/puffin_stream.h"

using std::string;
using std::vector;

namespace puffin {

namespace {

template <typename T>
void CopyVectorToRpf(
    const T& from,
    google::protobuf::RepeatedPtrField<metadata::BitExtent>* to,
    size_t coef) {
  to->Reserve(from.size());
  for (const auto& ext : from) {
    auto tmp = to->Add();
    tmp->set_offset(ext.offset * coef);
    tmp->set_length(ext.length * coef);
  }
}

// Structure of a Puffin patch
// +-------+------------------+-------------+--------------+
// |P|U|F|1| PatchHeader Size | PatchHeader | raw patch |
// +-------+------------------+-------------+--------------+
bool CreatePatch(const Buffer& raw_patch,
                 const vector<BitExtent>& src_deflates,
                 const vector<BitExtent>& dst_deflates,
                 const vector<ByteExtent>& src_puffs,
                 const vector<ByteExtent>& dst_puffs,
                 uint64_t src_puff_size,
                 uint64_t dst_puff_size,
                 PatchAlgorithm patchAlgorithm,
                 Buffer* patch) {
  metadata::PatchHeader header;
  header.set_version(1);

  CopyVectorToRpf(src_deflates, header.mutable_src()->mutable_deflates(), 1);
  CopyVectorToRpf(dst_deflates, header.mutable_dst()->mutable_deflates(), 1);
  CopyVectorToRpf(src_puffs, header.mutable_src()->mutable_puffs(), 8);
  CopyVectorToRpf(dst_puffs, header.mutable_dst()->mutable_puffs(), 8);

  header.mutable_src()->set_puff_length(src_puff_size);
  header.mutable_dst()->set_puff_length(dst_puff_size);
  header.set_type(static_cast<metadata::PatchHeader_PatchType>(patchAlgorithm));

  const size_t header_size_long = header.ByteSizeLong();
  TEST_AND_RETURN_FALSE(header_size_long <= UINT32_MAX);
  const uint32_t header_size = header_size_long;

  size_t offset = 0;
  patch->resize(kMagicLength + sizeof(header_size) + header_size +
                raw_patch.size());

  base::span(*patch).copy_prefix_from(base::as_bytes(
      // SAFETY: The kMagicLength is the number of non-null chars in the
      // kMagic string.
      UNSAFE_BUFFERS(base::span(kMagic, kMagicLength))));
  offset += kMagicLength;

  // Read header size from big-endian mode.
  base::span(*patch)
      .subspan(offset, 4u)
      .copy_from(base::U32ToBigEndian(header_size));
  offset += 4u;

  TEST_AND_RETURN_FALSE(
      header.SerializeToArray(patch->data() + offset, header_size));
  offset += header_size;

  base::span(*patch).subspan(offset).copy_from(raw_patch);
  return true;
}

// Returns a Zucchini patch writer from `src_puff` to `dst_puff`, or nullptr on
// failure.
std::unique_ptr<zucchini::EnsemblePatchWriter> CreateZucchiniPatchWriter(
    const Buffer& src_puff, const Buffer& dst_puff) {
  zucchini::ConstBufferView src_bytes(src_puff.data(), src_puff.size());
  zucchini::ConstBufferView dst_bytes(dst_puff.data(), dst_puff.size());
  auto patch_writer =
      std::make_unique<zucchini::EnsemblePatchWriter>(src_bytes, dst_bytes);
  TEST_AND_RETURN_VALUE(
      zucchini::GenerateBuffer(src_bytes, dst_bytes, patch_writer.get()) ==
          zucchini::status::kStatusSuccess,
      nullptr);
  return patch_writer;
}

// TODO(crbug.com/588465553): Refactor `SerializeZucchiniPatch` and
// `CompressZucchiniPatch` to return `Buffer` by value.

// Serializes `patch_writer` into `zucchini_patch`, or returns false on failure.
bool SerializeZucchiniPatch(
    std::unique_ptr<zucchini::EnsemblePatchWriter> patch_writer,
    Buffer* zucchini_patch) {
  zucchini_patch->resize(patch_writer->SerializedSize());
  return patch_writer->SerializeInto(
      {zucchini_patch->data(), zucchini_patch->size()});
}

// Compresses `zucchini_patch` with Brotli into `compressed_patch`, or returns
// false on failure. Pass `zucchini_patch` with `std::move` to free it on
// return.
bool CompressZucchiniPatch(Buffer zucchini_patch, Buffer* compressed_patch) {
  // TODO(197361113) respect the CompressorType parameter for zucchini.
  return BrotliEncode(zucchini_patch.data(), zucchini_patch.size(),
                      compressed_patch);
}

// Reads `stream` and appends any ZIP deflate extents to `deflates`.
// Returns `Status::P_UNABLE_TO_GENERATE_PUFFPATCH` if `stream` exceeds
// `zucchini::kOffsetBound`, `Status::P_STREAM_ERROR` on stream I/O failure,
// or `Status::P_OK` on success. Non-ZIP streams succeed with no extents added.
Status LocateDeflatesInZipStream(const UniqueStreamPtr& stream,
                                 const char* label,
                                 vector<BitExtent>* deflates) {
  uint64_t stream_size = 0;
  if (!stream->GetSize(&stream_size)) {
    return Status::P_STREAM_ERROR;
  }
  if (stream_size > zucchini::kOffsetBound) {
    VLOG(1) << label << " size " << stream_size
            << " exceeds zucchini::kOffsetBound (" << zucchini::kOffsetBound
            << ").";
    return Status::P_UNABLE_TO_GENERATE_PUFFPATCH;
  }
  Buffer data(stream_size);
  if (!stream->Read(data.data(), data.size())) {
    return Status::P_STREAM_ERROR;
  }
  return LocateDeflatesInZipArchive(data, deflates) ? Status::P_OK
                                                    : Status::P_STREAM_ERROR;
}

}  // namespace

bool PuffDiff(UniqueStreamPtr src,
              UniqueStreamPtr dst,
              const vector<BitExtent>& src_deflates,
              const vector<BitExtent>& dst_deflates,
              const vector<puffin::CompressorType>& compressors,
              PatchAlgorithm patchAlgorithm,
              const string& tmp_filepath,
              Buffer* patch) {
  auto close_streams = [&src, &dst]() {
    if (src) {
      src->Close();
    }
    if (dst) {
      dst->Close();
    }
  };
  if (!src || !dst || !patch || patchAlgorithm != PatchAlgorithm::kZucchini) {
    VLOG(1) << "Invalid arguments or unsupported patch algorithm in PuffDiff.";
    close_streams();
    return false;
  }
  uint64_t src_size = 0;
  uint64_t dst_size = 0;
  if (!src->GetSize(&src_size) || src_size > zucchini::kOffsetBound) {
    VLOG(1) << "Invalid or oversized src stream in PuffDiff: " << src_size;
    close_streams();
    return false;
  }
  if (!dst->GetSize(&dst_size) || dst_size > zucchini::kOffsetBound) {
    VLOG(1) << "Invalid or oversized dst stream in PuffDiff: " << dst_size;
    close_streams();
    return false;
  }
  auto puffer = std::make_shared<Puffer>();
  auto puff_deflate_stream = [&puffer](UniqueStreamPtr stream,
                                       const vector<BitExtent>& deflates,
                                       Buffer* puff_buffer,
                                       vector<ByteExtent>* puffs) {
    if (![&stream, &deflates, puff_buffer, puffs]() {
          uint64_t puff_size = 0;
          TEST_AND_RETURN_FALSE(stream->Seek(0));
          TEST_AND_RETURN_FALSE(FindPuffLocations(
              stream, deflates, puffs, &puff_size, zucchini::kOffsetBound));
          TEST_AND_RETURN_FALSE(stream->Seek(0));
          puff_buffer->resize(static_cast<size_t>(puff_size));
          return true;
        }()) {
      stream->Close();
      return false;
    }
    auto src_puffin_stream = PuffinStream::CreateForPuff(
        std::move(stream), puffer, puff_buffer->size(), deflates, *puffs);
    TEST_AND_RETURN_FALSE(src_puffin_stream);
    bool result =
        src_puffin_stream->Read(puff_buffer->data(), puff_buffer->size());
    src_puffin_stream->Close();
    return result;
  };

  uint64_t src_puff_size = 0;
  uint64_t dst_puff_size = 0;
  vector<ByteExtent> src_puffs, dst_puffs;
  Buffer zucchini_patch_buf;
  {
    Buffer src_puff_buffer;
    Buffer dst_puff_buffer;
    if (!puff_deflate_stream(std::move(src), src_deflates, &src_puff_buffer,
                             &src_puffs)) {
      close_streams();
      return false;
    }
    TEST_AND_RETURN_FALSE(puff_deflate_stream(std::move(dst), dst_deflates,
                                              &dst_puff_buffer, &dst_puffs));
    src_puff_size = src_puff_buffer.size();
    dst_puff_size = dst_puff_buffer.size();

    auto patch_writer =
        CreateZucchiniPatchWriter(src_puff_buffer, dst_puff_buffer);
    TEST_AND_RETURN_FALSE(patch_writer != nullptr);
    TEST_AND_RETURN_FALSE(
        SerializeZucchiniPatch(std::move(patch_writer), &zucchini_patch_buf));
  }

  Buffer compressed_patch;
  TEST_AND_RETURN_FALSE(
      CompressZucchiniPatch(std::move(zucchini_patch_buf), &compressed_patch));

  TEST_AND_RETURN_FALSE(CreatePatch(
      compressed_patch, src_deflates, dst_deflates, src_puffs, dst_puffs,
      src_puff_size, dst_puff_size, patchAlgorithm, patch));

  return true;
}

bool PuffDiff(UniqueStreamPtr src,
              UniqueStreamPtr dst,
              const std::vector<BitExtent>& src_deflates,
              const std::vector<BitExtent>& dst_deflates,
              const std::vector<puffin::CompressorType>& compressors,
              const std::string& tmp_filepath,
              Buffer* patch) {
  return PuffDiff(std::move(src), std::move(dst), src_deflates, dst_deflates,
                  compressors, PatchAlgorithm::kZucchini, tmp_filepath, patch);
}

bool PuffDiff(const Buffer& src,
              const Buffer& dst,
              const vector<BitExtent>& src_deflates,
              const vector<BitExtent>& dst_deflates,
              const vector<puffin::CompressorType>& compressors,
              const string& tmp_filepath,
              Buffer* patch) {
  return PuffDiff(MemoryStream::CreateForRead(src),
                  MemoryStream::CreateForRead(dst), src_deflates, dst_deflates,
                  compressors, PatchAlgorithm::kZucchini, tmp_filepath, patch);
}

bool PuffDiff(const Buffer& src,
              const Buffer& dst,
              const vector<BitExtent>& src_deflates,
              const vector<BitExtent>& dst_deflates,
              const string& tmp_filepath,
              Buffer* patch) {
  return PuffDiff(src, dst, src_deflates, dst_deflates,
                  {puffin::CompressorType::kBrotli}, tmp_filepath, patch);
}

Status PuffDiff(const string& src_file_path,
                const string& dest_file_path,
                const string& output_patch_path) {
  auto src_deflates_byte = vector<ByteExtent>();
  auto dst_deflates_byte = vector<ByteExtent>();
  auto src_deflates_bit = vector<BitExtent>();
  auto dst_deflates_bit = vector<BitExtent>();
  puffin::UniqueStreamPtr src_stream =
      FileStream::Open(src_file_path, true, false);
  if (!src_stream) {
    return Status::P_READ_OPEN_ERROR;
  }
  puffin::UniqueStreamPtr dest_stream =
      FileStream::Open(dest_file_path, true, false);
  if (!dest_stream) {
    src_stream->Close();
    return Status::P_READ_OPEN_ERROR;
  }

  // Reject oversized inputs before `LocateDeflatesInZipStream()` reads each
  // whole file into memory. `PuffDiff()` below also caps the puffed size.
  Status status =
      LocateDeflatesInZipStream(src_stream, "src_stream", &src_deflates_bit);
  if (status != Status::P_OK) {
    src_stream->Close();
    dest_stream->Close();
    return status;
  }
  status =
      LocateDeflatesInZipStream(dest_stream, "dest_stream", &dst_deflates_bit);
  if (status != Status::P_OK) {
    src_stream->Close();
    dest_stream->Close();
    return status;
  }

  if (src_deflates_bit.empty()) {
    if (!FindDeflateSubBlocks(src_stream, src_deflates_byte,
                              &src_deflates_bit)) {
      return Status::P_STREAM_ERROR;
    }
  }

  if (dst_deflates_bit.empty()) {
    if (!FindDeflateSubBlocks(dest_stream, dst_deflates_byte,
                              &dst_deflates_bit)) {
      return Status::P_STREAM_ERROR;
    }
  }

  Buffer puffdiff_delta;
  if (!puffin::PuffDiff(std::move(src_stream), std::move(dest_stream),
                        src_deflates_bit, dst_deflates_bit,
                        {puffin::CompressorType::kBrotli},
                        // TODO(crbug.com/1321247): we are currently just ALWAYS
                        // doing zucchini with brotli, we might come back and
                        // support bsdiff and/or bzip2.
                        puffin::PatchAlgorithm::kZucchini, "/tmp/patch.tmp",
                        &puffdiff_delta)) {
    return Status::P_UNABLE_TO_GENERATE_PUFFPATCH;
  }
  puffin::UniqueStreamPtr patch_stream =
      FileStream::Open(output_patch_path, false, true);
  if (!patch_stream) {
    return Status::P_STREAM_ERROR;
  }
  if (!patch_stream->Write(puffdiff_delta.data(), puffdiff_delta.size())) {
    patch_stream->Close();
    return Status::P_WRITE_ERROR;
  }
  patch_stream->Close();
  return Status::P_OK;
}

}  // namespace puffin
