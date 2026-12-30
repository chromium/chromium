// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/formats/mp4/avc.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/checked_math.h"
#include "base/types/to_address.h"
#include "media/base/decrypt_config.h"
#include "media/base/media_switches.h"
#include "media/formats/mp4/box_definitions.h"
#include "media/formats/mp4/box_reader.h"
#include "media/parsers/h264_parser.h"

namespace media::mp4 {

static constexpr auto kAnnexBStartCode = std::to_array<uint8_t>({0, 0, 0, 1});

// static
bool AVC::ConvertAVCToAnnexBInPlaceForLengthSize4(std::vector<uint8_t>* buf) {
  const size_t kLengthSize = 4;
  size_t pos = 0;
  while (buf->size() > kLengthSize && buf->size() - kLengthSize > pos) {
    uint32_t nal_length =
        base::U32FromBigEndian(base::span(*buf).subspan(pos).first<4u>());
    if (nal_length == 0) {
      DVLOG(3) << "nal_length is 0";
      return false;
    }

    std::ranges::copy(kAnnexBStartCode, buf->begin() + pos);
    pos += kLengthSize + nal_length;
  }
  return pos == buf->size();
}

int FindSubsampleIndex(base::span<const SubsampleEntry> subsamples,
                       size_t byte_offset) {
  if (subsamples.empty()) {
    return 0;
  }

  size_t index = 0;
  size_t total_bytes = 0;
  for (const auto& subsample : subsamples) {
    total_bytes += subsample.clear_bytes + subsample.cypher_bytes;
    if (total_bytes > byte_offset) [[unlikely]] {
      return index;
    }
    ++index;
  }
  NOTREACHED();
}

// static
int AVC::FindSubsampleIndexForTesting(
    base::span<const SubsampleEntry> subsamples,
    size_t byte_offset) {
  return FindSubsampleIndex(subsamples, byte_offset);
}

bool ShouldSkipDummyNALU(VideoCodec codec, base::span<const uint8_t> nalu) {
  if (nalu.empty()) {
    return true;
  }
  if (codec == VideoCodec::kHEVC) {
    return nalu.size() < 2;
  }
  if (codec == VideoCodec::kH264) {
    return nalu.size() == 1 && (nalu[0] & 0x1F) == 0;
  }
  NOTREACHED();
}

// Works around platform decoders that fail on H.264 NALUs of unspecified type
// 31, e.g. the cros-codecs H.264 decoder (b/567236166). Per H.264 Section
// 7.4.1, these NALUs do not affect decoding, and FFmpeg and H264Decoder
// already ignore them.
bool ShouldSkipUnspecifiedNALU(VideoCodec codec,
                               base::span<const uint8_t> nalu) {
  constexpr uint8_t kNalUnitTypeUnspecified31 = 31;
  return codec == VideoCodec::kH264 && !nalu.empty() &&
         (nalu[0] & 0x1F) == kNalUnitTypeUnspecified31 &&
         base::FeatureList::IsEnabled(kH264SkipUnspecifiedNalus);
}

// Keep in sync with `ShouldSkipNalUnit()` in
// media/filters/h264_to_annex_b_bitstream_converter.cc.
bool ShouldSkipNALU(VideoCodec codec, base::span<const uint8_t> nalu) {
  return ShouldSkipDummyNALU(codec, nalu) ||
         ShouldSkipUnspecifiedNALU(codec, nalu);
}

bool IsRangeClear(const std::vector<SubsampleEntry>* subsamples,
                  size_t offset,
                  size_t size) {
  if (!subsamples || subsamples->empty()) {
    return true;
  }
  size_t cur = 0;
  for (const auto& s : *subsamples) {
    // `SampleEncryptionEntry::GetTotalSizeOfSubsamples` is called before any of
    // the entry points into the avc helpers here, which validates that the
    // arithmetic below isn't able to overflow. Additionally,
    // `ContainsSkippableNalu` and `ConvertFrameToAnnexB` both have bounds
    // checking to ensure that `offset + size` is not able to overflow.
    size_t clear_end = cur + s.clear_bytes;
    size_t cypher_end = clear_end + s.cypher_bytes;
    if (s.cypher_bytes > 0) {
      size_t overlap_start = std::max(offset, clear_end);
      size_t overlap_end = std::min(offset + size, cypher_end);
      if (overlap_start < overlap_end) {
        return false;
      }
    }
    cur = cypher_end;
  }
  return offset + size <= cur;
}

void RemoveClearRange(std::vector<SubsampleEntry>* subsamples,
                      size_t offset,
                      size_t size) {
  if (!subsamples || subsamples->empty()) {
    return;
  }
  size_t cur = 0;
  for (auto& s : *subsamples) {
    size_t clear_start = cur;
    size_t clear_end = cur + s.clear_bytes;
    size_t next_cur = clear_end + s.cypher_bytes;

    size_t overlap_start = std::max(offset, clear_start);
    size_t overlap_end = std::min(offset + size, clear_end);
    if (overlap_start < overlap_end) {
      s.clear_bytes -= (overlap_end - overlap_start);
    }
    cur = next_cur;
  }
}

bool ContainsSkippableNalu(VideoCodec codec,
                           const std::vector<uint8_t>& buf,
                           const std::vector<SubsampleEntry>* subsamples) {
  const size_t kLengthSize = 4;
  size_t pos = 0;
  while (buf.size() > kLengthSize && buf.size() - kLengthSize > pos) {
    uint32_t nal_length =
        base::U32FromBigEndian(base::span(buf).subspan(pos).first<4u>());

    if (nal_length == 0 || buf.size() < nal_length ||
        buf.size() - nal_length < pos + kLengthSize) {
      return false;
    }

    auto nalu = base::span(buf).subspan(pos + kLengthSize, nal_length);
    if (ShouldSkipNALU(codec, nalu) &&
        IsRangeClear(subsamples, pos, kLengthSize + nal_length)) {
      return true;
    }
    pos += kLengthSize + nal_length;
  }
  return false;
}

// static
bool AVC::ConvertFrameToAnnexB(size_t length_size,
                               VideoCodec codec,
                               std::vector<uint8_t>* buffer,
                               std::vector<SubsampleEntry>* subsamples) {
  RCHECK(length_size == 1 || length_size == 2 || length_size == 4);
  DVLOG(5) << __func__ << " length_size=" << length_size
           << " buffer->size()=" << buffer->size()
           << " subsamples=" << (subsamples ? subsamples->size() : 0);

  if (length_size == 4 && !ContainsSkippableNalu(codec, *buffer, subsamples)) {
    return ConvertAVCToAnnexBInPlaceForLengthSize4(buffer);
  }

  std::vector<uint8_t> temp;
  temp.swap(*buffer);
  buffer->reserve(temp.size() + 32);

  size_t pos = 0;
  while (temp.size() > length_size && temp.size() - length_size > pos) {
    size_t nal_length = 0;
    for (size_t i = 0; i < length_size; ++i) {
      nal_length = (nal_length << 8) + temp[pos + i];
    }
    pos += length_size;

    if (nal_length == 0) {
      DVLOG(3) << "nal_length is 0";
      return false;
    }

    RCHECK(temp.size() >= nal_length && temp.size() - nal_length >= pos);

    auto nalu = base::span(temp).subspan(pos, nal_length);
    const size_t bytes_to_remove = length_size + nal_length;
    const size_t output_offset = buffer->size();
    if (ShouldSkipNALU(codec, nalu) &&
        IsRangeClear(subsamples, output_offset, bytes_to_remove)) {
      RemoveClearRange(subsamples, output_offset, bytes_to_remove);
      pos += nal_length;
      continue;
    }

    buffer->insert(buffer->end(), kAnnexBStartCode.begin(),
                   kAnnexBStartCode.end());
    if (subsamples && !subsamples->empty()) {
      int subsample_index = FindSubsampleIndex(*subsamples, output_offset);
      // We've replaced NALU size value with an AnnexB start code.
      int size_adjustment = kAnnexBStartCode.size() - length_size;
      (*subsamples)[subsample_index].clear_bytes += size_adjustment;
    }
    buffer->insert(buffer->end(), temp.begin() + pos,
                   temp.begin() + pos + nal_length);
    pos += nal_length;
  }
  return pos == temp.size() && (temp.empty() || !buffer->empty());
}

// static
void AVC::InsertParamSetsIntoBuffer(std::vector<uint8_t>* buffer,
                                    std::vector<SubsampleEntry>* subsamples,
                                    base::span<const uint8_t> param_sets,
                                    size_t byte_offset) {
  DCHECK_LE(byte_offset, buffer->size());
  if (subsamples && !subsamples->empty()) {
    if (byte_offset < buffer->size()) {
      int subsample_index = FindSubsampleIndex(*subsamples, byte_offset);
      // Update the size of the subsample where param sets are to be inserted.
      (*subsamples)[subsample_index].clear_bytes += param_sets.size();
    } else {
      int subsample_index = subsamples->size() - 1;
      if ((*subsamples)[subsample_index].cypher_bytes == 0) {
        // Extend the last clear range to include the inserted param sets.
        (*subsamples)[subsample_index].clear_bytes += param_sets.size();
      } else {
        // Append a new subsample to cover the inserted param sets.
        subsamples->emplace_back(param_sets.size(), 0);
      }
    }
  }

  // Reserve exact capacity to avoid ~2x std::vector growth (retained by
  // buffered MSE frames).
  buffer->reserve(
      base::CheckAdd(buffer->size(), param_sets.size()).ValueOrDie());
  buffer->insert(buffer->begin() + byte_offset, param_sets.begin(),
                 param_sets.end());
}

// static
bool AVC::InsertParamSetsAnnexB(const AVCDecoderConfigurationRecord& avc_config,
                                std::vector<uint8_t>* buffer,
                                std::vector<SubsampleEntry>* subsamples) {
  std::unique_ptr<H264Parser> parser = std::make_unique<H264Parser>();
  parser->SetEncryptedStream(*buffer, *subsamples);

  H264NALU nalu;
  if (parser->AdvanceToNextNALU(&nalu) != H264Parser::kOk) {
    return false;
  }

  size_t config_insert_offset = 0;
  if (nalu.nal_unit_type == H264NALU::kAUD) {
    // Move insert point to just after the AUD.
    config_insert_offset = base::to_address(nalu.data.end()) - buffer->data();
  }

  // Clear |parser| since it isn't needed anymore and will hold stale pointers
  // once the insert happens.
  parser.reset();

  std::vector<uint8_t> param_sets;
  RCHECK(AVC::ConvertConfigToAnnexB(avc_config, &param_sets));

  InsertParamSetsIntoBuffer(buffer, subsamples, param_sets,
                            config_insert_offset);
  return true;
}

// static
bool AVC::ConvertConfigToAnnexB(const AVCDecoderConfigurationRecord& avc_config,
                                std::vector<uint8_t>* buffer) {
  DCHECK(buffer->empty());
  buffer->clear();
  int total_size = 0;
  for (const auto& i : avc_config.sps_list) {
    total_size += i.size() + kAnnexBStartCode.size();
  }
  for (const auto& i : avc_config.pps_list) {
    total_size += i.size() + kAnnexBStartCode.size();
  }
  buffer->reserve(total_size);

  for (const auto& i : avc_config.sps_list) {
    buffer->insert(buffer->end(), kAnnexBStartCode.begin(),
                   kAnnexBStartCode.end());
    buffer->insert(buffer->end(), i.begin(), i.end());
  }

  for (const auto& i : avc_config.pps_list) {
    buffer->insert(buffer->end(), kAnnexBStartCode.begin(),
                   kAnnexBStartCode.end());
    buffer->insert(buffer->end(), i.begin(), i.end());
  }
  return true;
}

// static
BitstreamConverter::AnalysisResult AVC::AnalyzeAnnexB(
    base::span<const uint8_t> buffer,
    const std::vector<SubsampleEntry>& subsamples,
    bool allow_bare_idr) {
  DVLOG(3) << __func__;

  BitstreamConverter::AnalysisResult result;
  result.is_conformant = false;  // Will change if needed before return.

  if (buffer.empty()) {
    result.is_conformant = true;
    return result;
  }

  // Track whether SPS/PPS exist
  bool has_sps = false;
  bool has_pps = false;

  H264Parser parser;
  parser.SetEncryptedStream(buffer, subsamples);

  typedef enum {
    kAUDAllowed,
    kBeforeFirstVCL,  // VCL == nal_unit_types 1-5
    kAfterFirstVCL,
    kEOStreamAllowed,
    kNoMoreDataAllowed,
  } NALUOrderState;

  H264NALU nalu;
  NALUOrderState order_state = kAUDAllowed;
  int last_nalu_type = H264NALU::kUnspecified;
  bool done = false;
  bool had_unexpected_nalu = false;
  while (!done) {
    switch (parser.AdvanceToNextNALU(&nalu)) {
      case H264Parser::kOk:
        DVLOG(3) << "nal_unit_type " << nalu.nal_unit_type;

        switch (nalu.nal_unit_type) {
          case H264NALU::kAUD:
            if (order_state > kAUDAllowed) {
              DVLOG(1) << "Unexpected AUD in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            if (order_state < kBeforeFirstVCL) {
              order_state = kBeforeFirstVCL;
            }
            break;

          case H264NALU::kSEIMessage: {
            if (order_state > kBeforeFirstVCL) {
              DVLOG(1) << "Unexpected NALU type " << nalu.nal_unit_type
                       << " in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            if (order_state < kBeforeFirstVCL) {
              order_state = kBeforeFirstVCL;
            }

            if (base::FeatureList::IsEnabled(kParseSEIRecoveryPoints)) {
              H264SEI sei;
              if (parser.ParseSEI(&sei) != H264Parser::kOk) {
                // This is non-fatal for historical compliance.
                break;
              }

              const bool is_sei_recovery_point =
                  std::ranges::any_of(sei.msgs, [](const auto& msg) {
                    auto sei_recovery_msg =
                        std::get_if<H264SEIRecoveryPoint>(&msg);
                    return sei_recovery_msg &&
                           sei_recovery_msg->recovery_frame_cnt == 0;
                  });

              // SEI recovery points generally function as key frames. However
              // we don't mark them as such since `is_keyframe` is used to
              // insert parameter sets -- which can cause decoding errors when
              // done to non-IDR frames. See https://crbug.com/464062740.
              if (is_sei_recovery_point) {
                result.is_sei_recovery_point = true;
              }
            }

            break;
          }

          case H264NALU::kPrefix:
          case H264NALU::kSubsetSPS:
          case H264NALU::kDPS:
          case H264NALU::kReserved17:
          case H264NALU::kReserved18:
            if (order_state > kBeforeFirstVCL) {
              DVLOG(1) << "Unexpected NALU type " << nalu.nal_unit_type
                       << " in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            if (order_state < kBeforeFirstVCL) {
              order_state = kBeforeFirstVCL;
            }
            break;

          case H264NALU::kPPS:
            if (order_state > kBeforeFirstVCL) {
              DVLOG(1) << "Unexpected PPS in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            if (order_state < kBeforeFirstVCL) {
              order_state = kBeforeFirstVCL;
            }
            has_pps = true;
            break;

          case H264NALU::kSPS:
            if (order_state > kBeforeFirstVCL) {
              DVLOG(1) << "Unexpected SPS in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            if (order_state < kBeforeFirstVCL) {
              order_state = kBeforeFirstVCL;
            }
            has_sps = true;
            break;

          case H264NALU::kSPSExt:
            if (last_nalu_type != H264NALU::kSPS) {
              DVLOG(1) << "SPS extension does not follow an SPS.";
              had_unexpected_nalu = true;
            }
            break;

          case H264NALU::kNonIDRSlice:
          case H264NALU::kSliceDataA:
          case H264NALU::kSliceDataB:
          case H264NALU::kSliceDataC:
          case H264NALU::kIDRSlice:
            if (order_state > kAfterFirstVCL) {
              DVLOG(1) << "Unexpected VCL in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            if (!result.is_keyframe.has_value()) {
              result.is_keyframe = nalu.nal_unit_type == H264NALU::kIDRSlice &&
                                   (allow_bare_idr || (has_sps && has_pps));
            }
            if (order_state < kAfterFirstVCL) {
              order_state = kAfterFirstVCL;
            }
            break;

          case H264NALU::kCodedSliceAux:
            if (order_state != kAfterFirstVCL) {
              DVLOG(1) << "Unexpected extension in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            break;

          case H264NALU::kEOSeq:
            if (order_state != kAfterFirstVCL) {
              DVLOG(1) << "Unexpected EOSeq in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            if (order_state < kEOStreamAllowed) {
              order_state = kEOStreamAllowed;
            }
            break;

          case H264NALU::kEOStream:
            if (order_state < kAfterFirstVCL) {
              DVLOG(1) << "Unexpected EOStream in order_state " << order_state;
              had_unexpected_nalu = true;
            }
            if (order_state < kNoMoreDataAllowed) {
              order_state = kNoMoreDataAllowed;
            }
            break;

          case H264NALU::kFiller:
          case H264NALU::kUnspecified:
            // These syntax elements are to simply be ignored according to H264
            // Annex B 7.4.2.7
            break;

          default:
            DCHECK_GE(nalu.nal_unit_type, 20);
            if (nalu.nal_unit_type >= 20 && nalu.nal_unit_type <= 31 &&
                order_state != kAfterFirstVCL) {
              DVLOG(1) << "Unexpected NALU type " << nalu.nal_unit_type
                       << " in order_state " << order_state;
              had_unexpected_nalu = true;
            }
        }
        last_nalu_type = nalu.nal_unit_type;
        break;

      case H264Parser::kInvalidStream:
        return result;

      case H264Parser::kUnsupportedStream:
        NOTREACHED() << "AdvanceToNextNALU() returned kUnsupportedStream!";

      case H264Parser::kEOStream:
        done = true;
    }
  }

  if (!result.is_keyframe.has_value()) {
    return result;
  }

  result.is_conformant = !had_unexpected_nalu;
  return result;
}

AVCBitstreamConverter::AVCBitstreamConverter(
    std::unique_ptr<AVCDecoderConfigurationRecord> avc_config)
    : avc_config_(std::move(avc_config)) {
  DCHECK(avc_config_);
}

AVCBitstreamConverter::~AVCBitstreamConverter() = default;

bool AVCBitstreamConverter::ConvertAndAnalyzeFrame(
    std::vector<uint8_t>* frame_buf,
    bool is_keyframe,
    std::vector<SubsampleEntry>* subsamples,
    AnalysisResult* analysis_result) const {
  // Convert the AVC NALU length fields to Annex B headers, as expected by
  // decoding libraries. Since this may enlarge the size of the buffer, we also
  // update the clear byte count for each subsample if encryption is used to
  // account for the difference in size between the length prefix and Annex B
  // start code.
  RCHECK(AVC::ConvertFrameToAnnexB(avc_config_->length_size, VideoCodec::kH264,
                                   frame_buf, subsamples));

  // |is_keyframe| may be incorrect. Analyze the frame to see if it is a
  // keyframe. |is_keyframe| will be used if the analysis is inconclusive.
  // Also, provide the analysis result to the caller via out parameter
  // |analysis_result|.
  *analysis_result = Analyze(*frame_buf, subsamples);

  // See https://crbug.com/451536366.
  const bool encrypted = subsamples && !subsamples->empty();
  const bool inject_for_sei_recovery_point =
      analysis_result->is_sei_recovery_point.value_or(false) && !encrypted &&
      base::FeatureList::IsEnabled(kMediaSourceSeiRecoveryPointKeyframe);
  if (analysis_result->is_keyframe.value_or(is_keyframe) ||
      inject_for_sei_recovery_point) {
    // (Re-)inject SPS and PPS headers for keyframes and SEI recovery point
    // frames. Recovery point frames need parameter sets so the hardware decoder
    // can initialize after a seek/reset, even though they are not IDR frames.
    RCHECK(AVC::InsertParamSetsAnnexB(*avc_config_, frame_buf, subsamples));
  }

  return true;
}

BitstreamConverter::AnalysisResult AVCBitstreamConverter::Analyze(
    base::span<const uint8_t> frame_buf,
    std::vector<SubsampleEntry>* subsamples) const {
  const bool allow_bare_idr =
      !base::FeatureList::IsEnabled(kH264IDRKeyframeRequiresParameterSets) ||
      (!avc_config_->sps_list.empty() && !avc_config_->pps_list.empty());

  return AVC::AnalyzeAnnexB(frame_buf, *subsamples, allow_bare_idr);
}

}  // namespace media::mp4
