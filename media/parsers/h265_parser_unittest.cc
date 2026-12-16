// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/parsers/h265_parser.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/files/memory_mapped_file.h"
#include "base/logging.h"
#include "base/test/scoped_feature_list.h"
#include "media/base/media_switches.h"
#include "media/base/test_data_util.h"
#include "media/filters/h26x_annex_b_bitstream_builder.h"
#include "media/gpu/h265_builder.h"
#include "media/parsers/h26x_parser.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace media {

namespace {
struct HevcTestData {
  std::string file_name;
  // Number of NALUs in the test stream to be parsed.
  int num_nalus;
};

}  // namespace

class H265ParserTest : public ::testing::Test {
 protected:
  void LoadParserFile(std::string file_name) {
    parser_.Reset();
    base::FilePath file_path = GetTestDataFilePath(file_name);

    stream_ = std::make_unique<base::MemoryMappedFile>();
    ASSERT_TRUE(stream_->Initialize(file_path))
        << "Couldn't open stream file: " << file_path.MaybeAsASCII();

    parser_.SetStream(stream_->bytes());
  }

  bool ParseNalusUntilNut(H265NALU* target_nalu, H265NALU::Type nalu_type) {
    while (true) {
      H265Parser::Result res = parser_.AdvanceToNextNALU(target_nalu);
      if (res == H265Parser::kEOStream) {
        return false;
      }
      EXPECT_EQ(res, H265Parser::kOk);
      if (target_nalu->nal_unit_type == nalu_type)
        return true;
    }
  }

  H265Parser parser_;
  std::unique_ptr<base::MemoryMappedFile> stream_;
};

TEST_F(H265ParserTest, RawHevcStreamFileParsing) {
  HevcTestData test_data[] = {
      {"bear.hevc", 35},
      {"bbb.hevc", 64},
  };

  for (const auto& data : test_data) {
    LoadParserFile(data.file_name);
    // Parse until the end of stream/unsupported stream/error in stream is
    // found.
    int num_parsed_nalus = 0;
    while (true) {
      H265NALU nalu;
      H265SEI sei;
      H265Parser::Result res = parser_.AdvanceToNextNALU(&nalu);
      if (res == H265Parser::kEOStream) {
        DVLOG(1) << "Number of successfully parsed NALUs before EOS: "
                 << num_parsed_nalus;
        EXPECT_EQ(data.num_nalus, num_parsed_nalus);
        break;
      }
      EXPECT_EQ(res, H265Parser::kOk);

      ++num_parsed_nalus;
      DVLOG(4) << "Found NALU " << nalu.nal_unit_type;

      H265SliceHeader shdr;
      switch (nalu.nal_unit_type) {
        case H265NALU::VPS_NUT:
          int vps_id;
          res = parser_.ParseVPS(&vps_id);
          EXPECT_TRUE(!!parser_.GetVPS(vps_id));
          break;
        case H265NALU::SPS_NUT:
          int sps_id;
          res = parser_.ParseSPS(&sps_id);
          EXPECT_TRUE(!!parser_.GetSPS(sps_id));
          break;
        case H265NALU::PPS_NUT:
          int pps_id;
          res = parser_.ParsePPS(nalu, &pps_id);
          EXPECT_TRUE(!!parser_.GetPPS(pps_id));
          break;
        case H265NALU::PREFIX_SEI_NUT:
          res = parser_.ParseSEI(&sei);
          EXPECT_EQ(res, H265Parser::kOk);
          break;
        case H265NALU::TRAIL_N:
        case H265NALU::TRAIL_R:
        case H265NALU::TSA_N:
        case H265NALU::TSA_R:
        case H265NALU::STSA_N:
        case H265NALU::STSA_R:
        case H265NALU::RADL_N:
        case H265NALU::RADL_R:
        case H265NALU::RASL_N:
        case H265NALU::RASL_R:
        case H265NALU::BLA_W_LP:
        case H265NALU::BLA_W_RADL:
        case H265NALU::BLA_N_LP:
        case H265NALU::IDR_W_RADL:
        case H265NALU::IDR_N_LP:
        case H265NALU::CRA_NUT:  // fallthrough
          res = parser_.ParseSliceHeader(nalu, &shdr, nullptr);
          break;
        default:
          break;
      }
      EXPECT_EQ(res, H265Parser::kOk);
    }
  }
}

TEST_F(H265ParserTest, VpsParsing) {
  LoadParserFile("bear.hevc");
  H265NALU target_nalu;
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::VPS_NUT));
  int vps_id;
  EXPECT_EQ(H265Parser::kOk, parser_.ParseVPS(&vps_id));
  const H265VPS* vps = parser_.GetVPS(vps_id);
  EXPECT_TRUE(!!vps);
  EXPECT_TRUE(vps->vps_base_layer_internal_flag);
  EXPECT_TRUE(vps->vps_base_layer_available_flag);
  EXPECT_EQ(vps->vps_max_layers_minus1, 0);
  EXPECT_EQ(vps->vps_max_sub_layers_minus1, 0);
  EXPECT_TRUE(vps->vps_temporal_id_nesting_flag);
  EXPECT_EQ(vps->profile_tier_level.general_profile_idc, 1);
  EXPECT_EQ(vps->profile_tier_level.general_level_idc, 60);
  EXPECT_EQ(vps->vps_max_dec_pic_buffering_minus1[0], 4);
  EXPECT_EQ(vps->vps_max_num_reorder_pics[0], 2);
  EXPECT_EQ(vps->vps_max_latency_increase_plus1[0], 0);
  for (int i = 1; i < kMaxSubLayers; ++i) {
    EXPECT_EQ(vps->vps_max_dec_pic_buffering_minus1[i], 0);
    EXPECT_EQ(vps->vps_max_num_reorder_pics[i], 0);
    EXPECT_EQ(vps->vps_max_latency_increase_plus1[i], 0);
  }
  EXPECT_EQ(vps->vps_max_layer_id, 0);
  EXPECT_EQ(vps->vps_num_layer_sets_minus1, 0);
}

TEST_F(H265ParserTest, VpsAlphaLayerId) {
  constexpr uint8_t kStream[] = {
      // Start code.
      0x00,
      0x00,
      0x00,
      0x01,
      // NALU type = 32 (VPS).
      0x40,
      0x01,
      0x0c,
      0x11,
      0xff,
      0xff,
      0x01,
      0x60,
      0x00,
      0x00,
      0x03,
      0x00,
      0xb0,
      0x00,
      0x00,
      0x03,
      0x00,
      0x00,
      0x03,
      0x00,
      0x3e,
      0x19,
      0x40,
      0xbf,
      0x3e,
      0x08,
      0x00,
      0x08,
      0x30,
      0x20,
      0xa4,
      0x00,
      0x00,
      0x03,
      0x00,
      0x00,
      0x03,
      0x00,
      0xc5,
      0x20,
  };

  H265Parser parser;
  parser.SetStream(kStream);

  H265NALU target_nalu;
  ASSERT_EQ(H265Parser::kOk, parser.AdvanceToNextNALU(&target_nalu));
  ASSERT_EQ(target_nalu.nal_unit_type, H265NALU::VPS_NUT);

  int vps_id;
  ASSERT_EQ(H265Parser::kOk, parser.ParseVPS(&vps_id));

  const H265VPS* vps = parser.GetVPS(vps_id);
  EXPECT_EQ(vps->aux_alpha_layer_id, 1);
}

TEST_F(H265ParserTest, SpsParsing) {
  LoadParserFile("bear.hevc");
  H265NALU target_nalu;
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::SPS_NUT));
  int sps_id;
  EXPECT_EQ(H265Parser::kOk, parser_.ParseSPS(&sps_id));
  const H265SPS* sps = parser_.GetSPS(sps_id);
  EXPECT_TRUE(!!sps);
  EXPECT_EQ(sps->sps_max_sub_layers_minus1, 0);
  EXPECT_EQ(sps->profile_tier_level.general_profile_idc, 1);
  EXPECT_EQ(sps->profile_tier_level.general_level_idc, 60);
  EXPECT_EQ(sps->sps_seq_parameter_set_id, 0);
  EXPECT_EQ(sps->chroma_format_idc, 1);
  EXPECT_FALSE(sps->separate_colour_plane_flag);
  EXPECT_EQ(sps->pic_width_in_luma_samples, 320);
  EXPECT_EQ(sps->pic_height_in_luma_samples, 184);
  EXPECT_EQ(sps->conf_win_left_offset, 0);
  EXPECT_EQ(sps->conf_win_right_offset, 0);
  EXPECT_EQ(sps->conf_win_top_offset, 0);
  EXPECT_EQ(sps->conf_win_bottom_offset, 2);
  EXPECT_EQ(sps->bit_depth_luma_minus8, 0);
  EXPECT_EQ(sps->bit_depth_chroma_minus8, 0);
  EXPECT_EQ(sps->log2_max_pic_order_cnt_lsb_minus4, 4);
  EXPECT_EQ(sps->sps_max_dec_pic_buffering_minus1[0], 4);
  EXPECT_EQ(sps->sps_max_num_reorder_pics[0], 2);
  EXPECT_EQ(sps->sps_max_latency_increase_plus1[0], 0u);
  for (int i = 1; i < kMaxSubLayers; ++i) {
    EXPECT_EQ(sps->sps_max_dec_pic_buffering_minus1[i], 0);
    EXPECT_EQ(sps->sps_max_num_reorder_pics[i], 0);
    EXPECT_EQ(sps->sps_max_latency_increase_plus1[i], 0u);
  }
  EXPECT_EQ(sps->log2_min_luma_coding_block_size_minus3, 0);
  EXPECT_EQ(sps->log2_diff_max_min_luma_coding_block_size, 3);
  EXPECT_EQ(sps->log2_min_luma_transform_block_size_minus2, 0);
  EXPECT_EQ(sps->log2_diff_max_min_luma_transform_block_size, 3);
  EXPECT_EQ(sps->max_transform_hierarchy_depth_inter, 0);
  EXPECT_EQ(sps->max_transform_hierarchy_depth_intra, 0);
  EXPECT_FALSE(sps->scaling_list_enabled_flag);
  EXPECT_FALSE(sps->sps_scaling_list_data_present_flag);
  EXPECT_FALSE(sps->amp_enabled_flag);
  EXPECT_TRUE(sps->sample_adaptive_offset_enabled_flag);
  EXPECT_FALSE(sps->pcm_enabled_flag);
  EXPECT_EQ(sps->pcm_sample_bit_depth_luma_minus1, 0);
  EXPECT_EQ(sps->pcm_sample_bit_depth_chroma_minus1, 0);
  EXPECT_EQ(sps->log2_min_pcm_luma_coding_block_size_minus3, 0);
  EXPECT_EQ(sps->log2_diff_max_min_pcm_luma_coding_block_size, 0);
  EXPECT_FALSE(sps->pcm_loop_filter_disabled_flag);
  EXPECT_EQ(sps->num_short_term_ref_pic_sets, 0);
  EXPECT_FALSE(sps->long_term_ref_pics_present_flag);
  EXPECT_EQ(sps->num_long_term_ref_pics_sps, 0);
  EXPECT_TRUE(sps->sps_temporal_mvp_enabled_flag);
  EXPECT_TRUE(sps->strong_intra_smoothing_enabled_flag);
  EXPECT_EQ(sps->vui_parameters.sar_width, 0);
  EXPECT_EQ(sps->vui_parameters.sar_height, 0);
  EXPECT_EQ(sps->vui_parameters.video_full_range_flag, 0);
  EXPECT_EQ(sps->vui_parameters.colour_description_present_flag, 0);
  EXPECT_EQ(sps->vui_parameters.colour_primaries, 0);
  EXPECT_EQ(sps->vui_parameters.transfer_characteristics, 0);
  EXPECT_EQ(sps->vui_parameters.matrix_coeffs, 0);
  EXPECT_EQ(sps->vui_parameters.def_disp_win_left_offset, 0);
  EXPECT_EQ(sps->vui_parameters.def_disp_win_right_offset, 0);
  EXPECT_EQ(sps->vui_parameters.def_disp_win_top_offset, 0);
  EXPECT_EQ(sps->vui_parameters.def_disp_win_bottom_offset, 0);
}

TEST_F(H265ParserTest, PpsParsing) {
  LoadParserFile("bear.hevc");
  H265NALU target_nalu;
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::SPS_NUT));
  int sps_id;
  // We need to parse the SPS so the PPS can find it.
  EXPECT_EQ(H265Parser::kOk, parser_.ParseSPS(&sps_id));
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::PPS_NUT));
  int pps_id;
  EXPECT_EQ(H265Parser::kOk, parser_.ParsePPS(target_nalu, &pps_id));
  const H265PPS* pps = parser_.GetPPS(pps_id);
  EXPECT_TRUE(!!pps);
  EXPECT_EQ(pps->pps_pic_parameter_set_id, 0);
  EXPECT_EQ(pps->pps_seq_parameter_set_id, 0);
  EXPECT_FALSE(pps->dependent_slice_segments_enabled_flag);
  EXPECT_FALSE(pps->output_flag_present_flag);
  EXPECT_EQ(pps->num_extra_slice_header_bits, 0);
  EXPECT_TRUE(pps->sign_data_hiding_enabled_flag);
  EXPECT_FALSE(pps->cabac_init_present_flag);
  EXPECT_EQ(pps->num_ref_idx_l0_default_active_minus1, 0);
  EXPECT_EQ(pps->num_ref_idx_l1_default_active_minus1, 0);
  EXPECT_EQ(pps->init_qp_minus26, 0);
  EXPECT_FALSE(pps->constrained_intra_pred_flag);
  EXPECT_FALSE(pps->transform_skip_enabled_flag);
  EXPECT_TRUE(pps->cu_qp_delta_enabled_flag);
  EXPECT_EQ(pps->diff_cu_qp_delta_depth, 0);
  EXPECT_EQ(pps->pps_cb_qp_offset, 0);
  EXPECT_EQ(pps->pps_cr_qp_offset, 0);
  EXPECT_FALSE(pps->pps_slice_chroma_qp_offsets_present_flag);
  EXPECT_TRUE(pps->weighted_pred_flag);
  EXPECT_FALSE(pps->weighted_bipred_flag);
  EXPECT_FALSE(pps->transquant_bypass_enabled_flag);
  EXPECT_FALSE(pps->tiles_enabled_flag);
  EXPECT_TRUE(pps->entropy_coding_sync_enabled_flag);
  EXPECT_TRUE(pps->loop_filter_across_tiles_enabled_flag);
  EXPECT_FALSE(pps->pps_scaling_list_data_present_flag);
  EXPECT_FALSE(pps->lists_modification_present_flag);
  EXPECT_EQ(pps->log2_parallel_merge_level_minus2, 0);
  EXPECT_FALSE(pps->slice_segment_header_extension_present_flag);
}

TEST_F(H265ParserTest, SliceHeaderParsing) {
  LoadParserFile("bear.hevc");
  H265NALU target_nalu;
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::VPS_NUT));
  int vps_id;
  // We need to parse the VPS/SPS/PPS so the slice header can find them.
  EXPECT_EQ(H265Parser::kOk, parser_.ParseVPS(&vps_id));
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::SPS_NUT));
  int sps_id;
  EXPECT_EQ(H265Parser::kOk, parser_.ParseSPS(&sps_id));
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::PPS_NUT));
  int pps_id;
  EXPECT_EQ(H265Parser::kOk, parser_.ParsePPS(target_nalu, &pps_id));

  // Do an IDR slice header first.
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::IDR_W_RADL));
  H265SliceHeader shdr;
  EXPECT_EQ(H265Parser::kOk,
            parser_.ParseSliceHeader(target_nalu, &shdr, nullptr));
  EXPECT_TRUE(shdr.first_slice_segment_in_pic_flag);
  EXPECT_FALSE(shdr.no_output_of_prior_pics_flag);
  EXPECT_EQ(shdr.slice_pic_parameter_set_id, 0);
  EXPECT_FALSE(shdr.dependent_slice_segment_flag);
  EXPECT_EQ(shdr.slice_type, H265SliceHeader::kSliceTypeI);
  EXPECT_TRUE(shdr.slice_sao_luma_flag);
  EXPECT_TRUE(shdr.slice_sao_chroma_flag);
  EXPECT_EQ(shdr.slice_qp_delta, 8);
  EXPECT_TRUE(shdr.slice_loop_filter_across_slices_enabled_flag);

  // Then do a non-IDR slice header.
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::TRAIL_R));
  EXPECT_EQ(H265Parser::kOk,
            parser_.ParseSliceHeader(target_nalu, &shdr, nullptr));
  EXPECT_TRUE(shdr.first_slice_segment_in_pic_flag);
  EXPECT_EQ(shdr.slice_pic_parameter_set_id, 0);
  EXPECT_FALSE(shdr.dependent_slice_segment_flag);
  EXPECT_EQ(shdr.slice_type, H265SliceHeader::kSliceTypeP);
  EXPECT_EQ(shdr.slice_pic_order_cnt_lsb, 4);
  EXPECT_FALSE(shdr.short_term_ref_pic_set_sps_flag);
  EXPECT_EQ(shdr.st_ref_pic_set.num_negative_pics, 1);
  EXPECT_EQ(shdr.st_ref_pic_set.num_positive_pics, 0);
  EXPECT_EQ(shdr.st_ref_pic_set.delta_poc_s0[0], -4);
  EXPECT_EQ(shdr.st_ref_pic_set.used_by_curr_pic_s0[0], 1);
  EXPECT_TRUE(shdr.slice_temporal_mvp_enabled_flag);
  EXPECT_TRUE(shdr.slice_sao_luma_flag);
  EXPECT_TRUE(shdr.slice_sao_chroma_flag);
  EXPECT_FALSE(shdr.num_ref_idx_active_override_flag);
  EXPECT_EQ(shdr.pred_weight_table.luma_log2_weight_denom, 0);
  EXPECT_EQ(shdr.pred_weight_table.delta_chroma_log2_weight_denom, 7);
  EXPECT_EQ(shdr.pred_weight_table.delta_luma_weight_l0[0], 0);
  EXPECT_EQ(shdr.pred_weight_table.luma_offset_l0[0], -2);
  EXPECT_EQ(shdr.pred_weight_table.delta_chroma_weight_l0[0][0], -9);
  EXPECT_EQ(shdr.pred_weight_table.delta_chroma_weight_l0[0][1], -9);
  EXPECT_EQ(shdr.pred_weight_table.delta_chroma_offset_l0[0][0], 0);
  EXPECT_EQ(shdr.pred_weight_table.delta_chroma_offset_l0[0][1], 0);
  EXPECT_EQ(shdr.five_minus_max_num_merge_cand, 3);
  EXPECT_EQ(shdr.slice_qp_delta, 8);
  EXPECT_TRUE(shdr.slice_loop_filter_across_slices_enabled_flag);
}

TEST_F(H265ParserTest, SliceHeaderParsingNoValidationOnFirstSliceInFrame) {
  LoadParserFile("bear.hevc");
  H265SliceHeader curr_slice_header;
  H265SliceHeader last_slice_header;

  while (true) {
    H265NALU nalu;
    H265Parser::Result result = parser_.AdvanceToNextNALU(&nalu);
    ASSERT_TRUE(result == H265Parser::kOk || result == H265Parser::kEOStream);
    if (result == H265Parser::kEOStream)
      break;

    switch (nalu.nal_unit_type) {
      case H265NALU::TRAIL_R:
        [[fallthrough]];
      case H265NALU::IDR_W_RADL:
        result = parser_.ParseSliceHeader(nalu, &curr_slice_header,
                                          &last_slice_header);
        EXPECT_EQ(result, H265Parser::kOk);
        last_slice_header = curr_slice_header;
        break;
      case H265NALU::SPS_NUT:
        int sps_id;
        EXPECT_EQ(parser_.ParseSPS(&sps_id), H265Parser::kOk);
        EXPECT_NE(parser_.GetSPS(sps_id), nullptr);
        break;
      case H265NALU::PPS_NUT:
        int pps_id;
        EXPECT_EQ(parser_.ParsePPS(nalu, &pps_id), H265Parser::kOk);
        EXPECT_NE(parser_.GetPPS(pps_id), nullptr);
        break;
      default:
        break;
    }
  }
}

TEST_F(H265ParserTest, HDRMetadataSEIParsing) {
  LoadParserFile("bear-1280x720-hevc-10bit-hdr10.hevc");
  H265NALU target_nalu;
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::VPS_NUT));
  int vps_id;
  EXPECT_EQ(H265Parser::kOk, parser_.ParseVPS(&vps_id));
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::SPS_NUT));
  int sps_id;
  EXPECT_EQ(H265Parser::kOk, parser_.ParseSPS(&sps_id));
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::PPS_NUT));
  int pps_id;
  EXPECT_EQ(H265Parser::kOk, parser_.ParsePPS(target_nalu, &pps_id));

  // Parse the next content light level info SEI
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::PREFIX_SEI_NUT));
  H265SEI clli_sei;
  EXPECT_EQ(H265Parser::kOk, parser_.ParseSEI(&clli_sei));
  EXPECT_EQ(clli_sei.msgs.size(), 1u);
  for (const auto& sei_msg : clli_sei.msgs) {
    const auto* content_light_level_info =
        std::get_if<H26xSEIContentLightLevelInfo>(&sei_msg);
    ASSERT_TRUE(content_light_level_info);
    EXPECT_EQ(content_light_level_info->max_content_light_level, 1000u);
    EXPECT_EQ(content_light_level_info->max_picture_average_light_level, 400u);
  }

  // Parse the next mastering display colour volume info SEI
  EXPECT_TRUE(ParseNalusUntilNut(&target_nalu, H265NALU::PREFIX_SEI_NUT));
  H265SEI mdcv_sei;
  EXPECT_EQ(H265Parser::kOk, parser_.ParseSEI(&mdcv_sei));
  EXPECT_EQ(mdcv_sei.msgs.size(), 1u);
  for (const auto& sei_msg : mdcv_sei.msgs) {
    const auto* mastering_display_info =
        std::get_if<H26xSEIMasteringDisplayInfo>(&sei_msg);
    ASSERT_TRUE(mastering_display_info);
    EXPECT_EQ(mastering_display_info->display_primaries[0][0], 13250u);
    EXPECT_EQ(mastering_display_info->display_primaries[0][1], 34500u);
    EXPECT_EQ(mastering_display_info->display_primaries[1][0], 7500u);
    EXPECT_EQ(mastering_display_info->display_primaries[1][1], 3000u);
    EXPECT_EQ(mastering_display_info->display_primaries[2][0], 34000u);
    EXPECT_EQ(mastering_display_info->display_primaries[2][1], 16000u);
    EXPECT_EQ(mastering_display_info->white_points[0], 15635u);
    EXPECT_EQ(mastering_display_info->white_points[1], 16450u);
    EXPECT_EQ(mastering_display_info->max_luminance, 10000000u);
    EXPECT_EQ(mastering_display_info->min_luminance, 500u);
  }
}

TEST_F(H265ParserTest, AlphaChannelInfoSEIParsing) {
  constexpr uint8_t kStream[] = {
      // Start code.
      0x00,
      0x00,
      0x01,
      // NALU type = 39 (PREFIX_SEI).
      0x4e,
      0x01,
      // SEI payload type = 137 (alpha_channel_info).
      0xa5,
      // SEI payload size = 4.
      0x04,
      // SEI payload.
      0x00,
      0x00,
      0x7f,
      0x90,
  };

  H265Parser parser;
  parser.SetStream(kStream);

  H265NALU target_nalu;
  ASSERT_EQ(H265Parser::kOk, parser.AdvanceToNextNALU(&target_nalu));
  EXPECT_EQ(target_nalu.nal_unit_type, H265NALU::PREFIX_SEI_NUT);

  // Recursively parse SEI.
  H265SEI alpha_sei;
  EXPECT_EQ(H265Parser::kOk, parser.ParseSEI(&alpha_sei));
  EXPECT_EQ(alpha_sei.msgs.size(), 1u);

  // Alpha channel info present.
  for (const auto& sei_msg : alpha_sei.msgs) {
    const auto* alpha_channel_info =
        std::get_if<H265SEIAlphaChannelInfo>(&sei_msg);
    ASSERT_TRUE(alpha_channel_info);
    EXPECT_EQ(alpha_channel_info->alpha_channel_cancel_flag, false);
    EXPECT_EQ(alpha_channel_info->alpha_channel_use_idc, false);
    EXPECT_EQ(alpha_channel_info->alpha_channel_bit_depth_minus8, 0);
    EXPECT_EQ(alpha_channel_info->alpha_transparent_value, 0);
    EXPECT_EQ(alpha_channel_info->alpha_opaque_value, 255);
    EXPECT_EQ(alpha_channel_info->alpha_channel_incr_flag, false);
    EXPECT_EQ(alpha_channel_info->alpha_channel_clip_flag, false);
    EXPECT_EQ(alpha_channel_info->alpha_channel_clip_type_flag, false);
  }
}

TEST_F(H265ParserTest, T35SEIParsing) {
  constexpr uint8_t kStream[] = {
      // Start code.
      0x00,
      0x00,
      0x01,
      // NALU type = 39 (PREFIX_SEI).
      0x4e,
      0x01,
      // SEI payload type = 4 (user_data_registered_itu_t_t35).
      0x04,
      // SEI payload size = 5.
      0x05,
      // Country code = 0xB5.
      0xB5,
      // Payload data (4 bytes).
      0x01,
      0x02,
      0x03,
      0x04,
  };

  H265Parser parser;
  parser.SetStream(kStream);

  H265NALU target_nalu;
  ASSERT_EQ(H265Parser::kOk, parser.AdvanceToNextNALU(&target_nalu));
  EXPECT_EQ(target_nalu.nal_unit_type, H265NALU::PREFIX_SEI_NUT);

  H265SEI sei;
  EXPECT_EQ(H265Parser::kOk, parser.ParseSEI(&sei));
  EXPECT_EQ(sei.msgs.size(), 1u);

  const auto* t35 = std::get_if<H26xSEIUserDataRegisteredT35>(&sei.msgs[0]);
  ASSERT_TRUE(t35);
  EXPECT_EQ(t35->country_code, 0xB5);
  ASSERT_EQ(t35->payload.size(), 4u);
  EXPECT_EQ(t35->payload[0], 0x01);
  EXPECT_EQ(t35->payload[1], 0x02);
  EXPECT_EQ(t35->payload[2], 0x03);
  EXPECT_EQ(t35->payload[3], 0x04);
}

TEST_F(H265ParserTest, RecursiveSEIParsing) {
  constexpr uint8_t kStream[] = {
      // Start code.
      0x00,
      0x00,
      0x01,
      // NALU type = 39 (PREFIX_SEI).
      0x4e,
      0x01,
      // SEI payload type = 137 (mastering_display_colour_volume).
      0x89,
      // SEI payload size = 24.
      0x18,
      // SEI payload.
      0x33,
      0xc1,
      0x86,
      0xc3,
      0x1d,
      0x4c,
      0x0b,
      0xb7,
      0x84,
      0xd0,
      0x3e,
      0x7f,
      0x3d,
      0x13,
      0x40,
      0x41,
      0x00,
      0x98,
      0x96,
      0x80,
      0x00,
      0x00,
      // Skipped `0x03`.
      0x03,
      0x00,
      0x32,
      // SEI payload type = 144 (content_light_level_info).
      0x90,
      // SEI payload size = 4.
      0x04,
      // SEI payload.
      0x03,
      0xe8,
      0x00,
      0xc8,
  };

  H265Parser parser;
  parser.SetStream(kStream);

  H265NALU target_nalu;
  ASSERT_EQ(H265Parser::kOk, parser.AdvanceToNextNALU(&target_nalu));
  EXPECT_EQ(target_nalu.nal_unit_type, H265NALU::PREFIX_SEI_NUT);

  // Recursively parse SEI.
  H265SEI clli_mdcv_sei;
  EXPECT_EQ(H265Parser::kOk, parser.ParseSEI(&clli_mdcv_sei));
  EXPECT_EQ(clli_mdcv_sei.msgs.size(), 2u);

  for (const auto& sei_msg : clli_mdcv_sei.msgs) {
    std::visit(
        absl::Overload{[](const H26xSEIContentLightLevelInfo& info) {
                         EXPECT_EQ(info.max_content_light_level, 1000u);
                         EXPECT_EQ(info.max_picture_average_light_level, 200u);
                       },
                       [](const H26xSEIMasteringDisplayInfo& info) {
                         EXPECT_EQ(info.display_primaries[0][0], 13249u);
                         EXPECT_EQ(info.display_primaries[0][1], 34499u);
                         EXPECT_EQ(info.display_primaries[1][0], 7500u);
                         EXPECT_EQ(info.display_primaries[1][1], 2999u);
                         EXPECT_EQ(info.display_primaries[2][0], 34000u);
                         EXPECT_EQ(info.display_primaries[2][1], 15999u);
                         EXPECT_EQ(info.white_points[0], 15635u);
                         EXPECT_EQ(info.white_points[1], 16449u);
                         EXPECT_EQ(info.max_luminance, 10000000u);
                         EXPECT_EQ(info.min_luminance, 50u);
                       },
                       [](const auto&) {
                         EXPECT_TRUE(false) << "Unexpected message type!";
                       }},
        sei_msg);
  }
}

TEST_F(H265ParserTest, ValidSubLayerCount) {
  constexpr auto kStream = std::to_array<unsigned char>(
      {0x00, 0x21, 0x21, 0x21, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x4e,
       0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x11, 0x00,
       0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x21, 0x21, 0x21, 0x21, 0x21,
       0x96, 0x03, 0x1c, 0x94, 0x0d, 0x24, 0xfd, 0x1f, 0x23, 0x45, 0x1b, 0x00,
       0x00, 0x23, 0x45, 0x1b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00,
       0x07, 0x40, 0x01, 0x40, 0x02, 0x00, 0x00, 0x00, 0x00, 0x21, 0x21, 0x21,
       0x21, 0x21, 0x21, 0x96, 0x03, 0x1c, 0x94, 0x0d, 0x24, 0xfd, 0x1f, 0x23,
       0x45, 0x1b, 0x00, 0x00, 0x23, 0x45, 0x00, 0x00, 0x21, 0x21, 0x21, 0x21,
       0x21, 0x21, 0x04, 0x96, 0x03, 0x1c, 0x94, 0x0d, 0xa4, 0xfe, 0x21, 0x21,
       0x21, 0x21, 0x21, 0x21, 0x96, 0x03, 0x1c, 0x94, 0x0d, 0x24, 0xfd, 0x1f,
       0x23, 0x45, 0x00, 0x23, 0x45, 0x1b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07,
       0x00, 0x00, 0x01, 0x40, 0x02, 0xff, 0xff});
  H265Parser parser;
  parser.SetStream(kStream);

  H265NALU target_nalu;
  ASSERT_EQ(H265Parser::kOk, parser.AdvanceToNextNALU(&target_nalu));
  EXPECT_EQ(target_nalu.nal_unit_type, H265NALU::PREFIX_SEI_NUT);
  ASSERT_EQ(H265Parser::kOk, parser.AdvanceToNextNALU(&target_nalu));
  EXPECT_EQ(target_nalu.nal_unit_type, H265NALU::VPS_NUT);

  int unused_vps_id;
  EXPECT_NE(H265Parser::kOk, parser.ParseVPS(&unused_vps_id));
}

TEST_F(H265ParserTest, SpsOverwritesInvalidatesPps) {
  H265SPS sps = {};
  sps.profile_tier_level.general_profile_idc = 1;
  sps.pic_width_in_luma_samples = 1280;
  sps.pic_height_in_luma_samples = 720;
  sps.log2_max_pic_order_cnt_lsb_minus4 = 4;
  sps.log2_diff_max_min_luma_coding_block_size = 3;
  sps.log2_diff_max_min_luma_transform_block_size = 3;

  H265PPS pps = {};
  pps.pps_pic_parameter_set_id = 0;
  pps.pps_seq_parameter_set_id = 0;

  H26xAnnexBBitstreamBuilder builder;
  BuildPackedH265SPS(builder, sps);
  BuildPackedH265PPS(builder, pps);

  // Re-append the SPS to simulate an overwrite.
  BuildPackedH265SPS(builder, sps);

  // Now change the SPS to simulate an overwrite with different parameters.
  sps.pic_width_in_luma_samples = 1920;
  BuildPackedH265SPS(builder, sps);
  builder.Flush();

  parser_.SetStream(builder.data());

  H265NALU nalu;
  EXPECT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  EXPECT_EQ(nalu.nal_unit_type, H265NALU::SPS_NUT);
  int sps_id;
  EXPECT_EQ(parser_.ParseSPS(&sps_id), H265Parser::kOk);

  EXPECT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  EXPECT_EQ(nalu.nal_unit_type, H265NALU::PPS_NUT);
  int pps_id;
  EXPECT_EQ(parser_.ParsePPS(nalu, &pps_id), H265Parser::kOk);

  EXPECT_NE(parser_.GetPPS(pps_id), nullptr);

  // Parse the second SPS (identical to the first).
  EXPECT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  EXPECT_EQ(nalu.nal_unit_type, H265NALU::SPS_NUT);
  int new_sps_id;
  EXPECT_EQ(parser_.ParseSPS(&new_sps_id), H265Parser::kOk);
  EXPECT_EQ(new_sps_id, sps_id);

  // The PPS should NOT be invalidated because the SPS hasn't changed.
  EXPECT_NE(parser_.GetPPS(pps_id), nullptr);

  // Parse the third SPS (different from the first).
  EXPECT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  EXPECT_EQ(nalu.nal_unit_type, H265NALU::SPS_NUT);
  EXPECT_EQ(parser_.ParseSPS(&new_sps_id), H265Parser::kOk);
  EXPECT_EQ(new_sps_id, sps_id);

  // The PPS should be invalidated because the SPS has changed.
  EXPECT_EQ(parser_.GetPPS(pps_id), nullptr);
}

TEST(H265ProfileTierLevelTest, GetMaxLumaPsMatchesTableA8) {
  H265ProfileTierLevel ptl;
  ptl.general_level_idc = 156;  // 5.2
  EXPECT_EQ(ptl.GetMaxLumaPs(), 8912896);
  ptl.general_level_idc = 186;  // 6.2
  EXPECT_EQ(ptl.GetMaxLumaPs(), 35651584);
  ptl.general_level_idc = 189;  // 6.3
  EXPECT_EQ(ptl.GetMaxLumaPs(), 80216064);
  ptl.general_level_idc = 210;  // 7
  EXPECT_EQ(ptl.GetMaxLumaPs(), 142606336);
  ptl.general_level_idc = 216;  // 7.2
  EXPECT_EQ(ptl.GetMaxLumaPs(), 142606336);
}

TEST_F(H265ParserTest, AcceptsFrameDimensionsAboveLevel62Cap) {
  H265SPS sps = {};
  sps.profile_tier_level.general_profile_idc = 1;
  sps.profile_tier_level.general_level_idc = 216;  // 7.2
  // 16888 is the level 6.2 per-dimension cap; 7.2 allows up to 33776.
  sps.pic_width_in_luma_samples = 20000;
  sps.pic_height_in_luma_samples = 64;
  sps.log2_max_pic_order_cnt_lsb_minus4 = 4;
  sps.log2_diff_max_min_luma_coding_block_size = 3;
  sps.log2_diff_max_min_luma_transform_block_size = 3;
  sps.sps_max_dec_pic_buffering_minus1[0] = 0;

  H26xAnnexBBitstreamBuilder builder;
  BuildPackedH265SPS(builder, sps);
  builder.Flush();

  parser_.SetStream(builder.data());
  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  int sps_id;
  ASSERT_EQ(parser_.ParseSPS(&sps_id), H265Parser::kOk);
  const H265SPS* parsed = parser_.GetSPS(sps_id);
  ASSERT_TRUE(parsed);
  EXPECT_EQ(parsed->pic_width_in_luma_samples, 20000);
}

TEST_F(H265ParserTest, Level63AllowsLargerDpbFor8k) {
  H265SPS sps = {};
  sps.profile_tier_level.general_profile_idc = 1;
  sps.profile_tier_level.general_level_idc = 189;  // 6.3
  sps.pic_width_in_luma_samples = 7680;
  sps.pic_height_in_luma_samples = 4320;
  sps.log2_max_pic_order_cnt_lsb_minus4 = 4;
  sps.log2_diff_max_min_luma_coding_block_size = 3;
  sps.log2_diff_max_min_luma_transform_block_size = 3;
  // Equation A-2 with MaxLumaPs of 6.3 yields max_dpb_size = 12, so
  // sps_max_dec_pic_buffering_minus1 may be 11. With the 6.2 MaxLumaPs this
  // same picture would only allow 5 and ParseSPS would reject the SPS.
  sps.sps_max_dec_pic_buffering_minus1[0] = 11;

  H26xAnnexBBitstreamBuilder builder;
  BuildPackedH265SPS(builder, sps);
  builder.Flush();

  parser_.SetStream(builder.data());
  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  int sps_id;
  ASSERT_EQ(parser_.ParseSPS(&sps_id), H265Parser::kOk);
  const H265SPS* parsed = parser_.GetSPS(sps_id);
  ASSERT_TRUE(parsed);
  EXPECT_EQ(parsed->max_dpb_size, 12u);
}

class H265CrossSliceTest : public H265ParserTest {
 protected:
  void BuildSpsAndPps(H26xAnnexBBitstreamBuilder& builder) {
    H265SPS sps = {};
    sps.profile_tier_level.general_profile_idc = 1;
    sps.profile_tier_level.general_level_idc = 120;
    sps.pic_width_in_luma_samples = 32;
    sps.pic_height_in_luma_samples = 16;
    sps.log2_max_pic_order_cnt_lsb_minus4 = 4;
    sps.log2_diff_max_min_luma_coding_block_size = 1;
    sps.sps_max_dec_pic_buffering_minus1[0] = 1;

    H265PPS pps = {};
    pps.pps_pic_parameter_set_id = 0;
    pps.pps_seq_parameter_set_id = 0;

    BuildPackedH265SPS(builder, sps);
    BuildPackedH265PPS(builder, pps);
  }

  // Appends an I slice that is the first slice segment of a picture.
  void AppendFirstSlice(H26xAnnexBBitstreamBuilder& builder,
                        H265NALU::Type nal_unit_type) {
    builder.BeginNALU(nal_unit_type);
    builder.AppendBool(true);   // first_slice_segment_in_pic_flag
    builder.AppendBool(false);  // no_output_of_prior_pics_flag
    builder.AppendUE(0);        // slice_pic_parameter_set_id
    builder.AppendUE(H265SliceHeader::kSliceTypeI);
    builder.AppendSE(0);  // slice_qp_delta
    builder.FinishNALU();
  }

  // Appends an I slice that is a subsequent slice segment of the same picture
  void AppendSecondSlice(H26xAnnexBBitstreamBuilder& builder,
                         H265NALU::Type nal_unit_type) {
    const bool is_irap = nal_unit_type >= H265NALU::BLA_W_LP &&
                         nal_unit_type <= H265NALU::RSV_IRAP_VCL23;
    const bool is_idr = nal_unit_type == H265NALU::IDR_W_RADL ||
                        nal_unit_type == H265NALU::IDR_N_LP;
    builder.BeginNALU(nal_unit_type);
    builder.AppendBool(false);  // first_slice_segment_in_pic_flag
    if (is_irap) {
      builder.AppendBool(false);  // no_output_of_prior_pics_flag
    }
    builder.AppendUE(0);       // slice_pic_parameter_set_id
    builder.AppendBits(1, 1);  // slice_segment_address (Log2Ceiling(2) == 1)
    builder.AppendUE(H265SliceHeader::kSliceTypeI);  // slice_type
    if (!is_idr) {
      builder.AppendBits(8, 0);   // slice_pic_order_cnt_lsb
      builder.AppendBool(false);  // short_term_ref_pic_set_sps_flag
      builder.AppendUE(0);        // num_negative_pics
      builder.AppendUE(0);        // num_positive_pics
    }
    builder.AppendSE(0);  // slice_qp_delta
    builder.FinishNALU();
  }

  // Appends a non-IRAP (TRAIL_R) I slice carrying an explicit short-term RPS
  // with |num_negative_pics| entries.
  // We use I-slice instead of P-slice to simplify the test and it is valid for
  // I-slice to declare RPS while not using it. Otherwise the construction of
  // RPS would be more complicated.
  void AppendTrailISliceWithRps(H26xAnnexBBitstreamBuilder& builder,
                                bool first_slice,
                                int num_negative_pics) {
    builder.BeginNALU(H265NALU::TRAIL_R);
    builder.AppendBool(first_slice);  // first_slice_segment_in_pic_flag
    builder.AppendUE(0);              // slice_pic_parameter_set_id
    if (!first_slice) {
      builder.AppendBits(1, 1);  // slice_segment_address
    }
    builder.AppendUE(H265SliceHeader::kSliceTypeI);
    builder.AppendBits(8, 0);   // slice_pic_order_cnt_lsb
    builder.AppendBool(false);  // short_term_ref_pic_set_sps_flag
    // Inline short_term_ref_pic_set(): num_short_term_ref_pic_sets == 0 in the
    // SPS, so inter_ref_pic_set_prediction_flag is not present.
    builder.AppendUE(num_negative_pics);
    builder.AppendUE(0);  // num_positive_pics
    for (int i = 0; i < num_negative_pics; ++i) {
      builder.AppendUE(0);       // delta_poc_s0_minus1 (delta = -1)
      builder.AppendBool(true);  // used_by_curr_pic_s0
    }
    builder.AppendSE(0);  // slice_qp_delta
    builder.FinishNALU();
  }

  // Parses the SPS/PPS and the first slice, leaving the parser positioned at
  // the second slice. Returns the parsed first slice header via |first_shdr|.
  void ParseUpToSecondSlice(H265SliceHeader* first_shdr) {
    H265NALU nalu;
    int sps_id;
    int pps_id;
    ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
    ASSERT_EQ(nalu.nal_unit_type, H265NALU::SPS_NUT);
    ASSERT_EQ(parser_.ParseSPS(&sps_id), H265Parser::kOk);
    ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
    ASSERT_EQ(nalu.nal_unit_type, H265NALU::PPS_NUT);
    ASSERT_EQ(parser_.ParsePPS(nalu, &pps_id), H265Parser::kOk);
    ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
    ASSERT_EQ(parser_.ParseSliceHeader(nalu, first_shdr, nullptr),
              H265Parser::kOk);
  }

  // Builds an SPS with two short-term reference picture sets:
  // RPS 0: ΔPOC = -1 (explicit)
  // RPS 1: ΔPOC = -201 (explicit)
  void BuildSpsWithTwoShortTermRefPicSets(H26xAnnexBBitstreamBuilder& builder) {
    builder.BeginNALU(H265NALU::SPS_NUT);
    builder.AppendBits(4, 0);  // sps_video_parameter_set_id
    builder.AppendBits(3, 0);  // sps_max_sub_layers_minus1
    builder.AppendBits(1, 1);  // sps_temporal_id_nesting_flag

    H265ProfileTierLevel ptl = {};
    ptl.general_profile_idc = 1;
    ptl.general_level_idc = 120;
    BuildPackedH265ProfileTierLevel(builder, ptl, true, 0);

    builder.AppendUE(0);       // sps_seq_parameter_set_id
    builder.AppendUE(1);       // chroma_format_idc = 1 (4:2:0)
    builder.AppendUE(32);      // pic_width_in_luma_samples
    builder.AppendUE(16);      // pic_height_in_luma_samples
    builder.AppendBits(1, 0);  // conformance_window_flag
    builder.AppendUE(0);       // bit_depth_luma_minus8
    builder.AppendUE(0);       // bit_depth_chroma_minus8
    builder.AppendUE(4);       // log2_max_pic_order_cnt_lsb_minus4
    builder.AppendBits(1, 0);  // sps_sub_layer_ordering_info_present_flag
    builder.AppendUE(1);       // sps_max_dec_pic_buffering_minus1
    builder.AppendUE(0);       // sps_max_num_reorder_pics
    builder.AppendUE(0);       // sps_max_latency_increase_plus1
    builder.AppendUE(0);       // log2_min_luma_coding_block_size_minus3
    builder.AppendUE(1);       // log2_diff_max_min_luma_coding_block_size
    builder.AppendUE(0);       // log2_min_transform_block_size_minus2
    builder.AppendUE(0);       // log2_diff_max_min_transform_block_size
    builder.AppendUE(0);       // max_transform_hierarchy_depth_inter
    builder.AppendUE(0);       // max_transform_hierarchy_depth_intra
    builder.AppendBits(1, 0);  // scaling_list_enabled_flag
    builder.AppendBits(1, 0);  // amp_enabled_flag
    builder.AppendBits(1, 0);  // sample_adaptive_offset_enabled_flag
    builder.AppendBits(1, 0);  // pcm_enabled_flag

    // num_short_term_ref_pic_sets = 2
    builder.AppendUE(2);

    // RPS 0: num_negative_pics = 1, num_positive_pics = 0, delta_poc_s0_minus1
    // = 0 (ΔPOC = -1), used = 1
    builder.AppendUE(1);
    builder.AppendUE(0);
    builder.AppendUE(0);
    builder.AppendBool(true);

    // RPS 1: inter_ref_pic_set_prediction_flag = 0
    builder.AppendBool(false);
    // num_negative_pics = 1, num_positive_pics = 0, delta_poc_s0_minus1 = 200
    // (ΔPOC = -201), used = 1
    builder.AppendUE(1);
    builder.AppendUE(0);
    builder.AppendUE(200);
    builder.AppendBool(true);

    builder.AppendBits(1, 0);  // long_term_ref_pics_present_flag
    builder.AppendBits(1, 0);  // sps_temporal_mvp_enabled_flag
    builder.AppendBits(1, 0);  // strong_intra_smoothing_enabled_flag
    builder.AppendBits(1, 0);  // vui_parameters_present_flag
    builder.AppendBits(1, 0);  // sps_extension_present_flag
    builder.FinishNALU();
  }
};

TEST_F(H265CrossSliceTest, RejectsMismatchedNalUnitType) {
  H26xAnnexBBitstreamBuilder builder;
  BuildSpsAndPps(builder);
  AppendFirstSlice(builder, H265NALU::IDR_W_RADL);
  AppendSecondSlice(builder, H265NALU::TRAIL_R);
  builder.Flush();
  parser_.SetStream(builder.data());

  H265SliceHeader first_shdr;
  ParseUpToSecondSlice(&first_shdr);

  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::TRAIL_R);
  H265SliceHeader second_shdr;
  EXPECT_EQ(parser_.ParseSliceHeader(nalu, &second_shdr, &first_shdr),
            H265Parser::kInvalidStream);
}

TEST_F(H265CrossSliceTest, AcceptsConsistentSlices) {
  H26xAnnexBBitstreamBuilder builder;
  BuildSpsAndPps(builder);
  AppendFirstSlice(builder, H265NALU::IDR_W_RADL);
  AppendSecondSlice(builder, H265NALU::IDR_W_RADL);
  builder.Flush();
  parser_.SetStream(builder.data());

  H265SliceHeader first_shdr;
  ParseUpToSecondSlice(&first_shdr);

  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::IDR_W_RADL);
  H265SliceHeader second_shdr;
  EXPECT_EQ(parser_.ParseSliceHeader(nalu, &second_shdr, &first_shdr),
            H265Parser::kOk);
}

TEST_F(H265CrossSliceTest, RejectsMismatchedShortTermRefPicSet) {
  H26xAnnexBBitstreamBuilder builder;
  BuildSpsAndPps(builder);
  AppendTrailISliceWithRps(builder, /*first_slice=*/true,
                           /*num_negative_pics=*/0);
  AppendTrailISliceWithRps(builder, /*first_slice=*/false,
                           /*num_negative_pics=*/1);
  builder.Flush();
  parser_.SetStream(builder.data());

  H265SliceHeader first_shdr;
  ParseUpToSecondSlice(&first_shdr);

  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::TRAIL_R);
  H265SliceHeader second_shdr;
  EXPECT_EQ(parser_.ParseSliceHeader(nalu, &second_shdr, &first_shdr),
            H265Parser::kInvalidStream);
}

TEST_F(H265CrossSliceTest, AcceptsMatchingShortTermRefPicSet) {
  H26xAnnexBBitstreamBuilder builder;
  BuildSpsAndPps(builder);
  AppendTrailISliceWithRps(builder, /*first_slice=*/true,
                           /*num_negative_pics=*/1);
  AppendTrailISliceWithRps(builder, /*first_slice=*/false,
                           /*num_negative_pics=*/1);
  builder.Flush();
  parser_.SetStream(builder.data());

  H265SliceHeader first_shdr;
  ParseUpToSecondSlice(&first_shdr);

  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::TRAIL_R);
  H265SliceHeader second_shdr;
  EXPECT_EQ(parser_.ParseSliceHeader(nalu, &second_shdr, &first_shdr),
            H265Parser::kOk);
}

TEST_F(H265CrossSliceTest, RejectsMismatchedShortTermRefPicSetBitLength) {
  H26xAnnexBBitstreamBuilder builder;
  BuildSpsWithTwoShortTermRefPicSets(builder);

  H265PPS pps = {};
  pps.pps_pic_parameter_set_id = 0;
  pps.pps_seq_parameter_set_id = 0;
  BuildPackedH265PPS(builder, pps);

  // Slice 1: references SPS RPS 0 via inter-prediction with delta_rps = -210.
  // Derived RPS: ΔPOC = -1 + (-210) = -211. Encoded length: 23 bits.
  builder.BeginNALU(H265NALU::TRAIL_R);
  builder.AppendBool(true);  // first_slice_segment_in_pic_flag
  builder.AppendUE(0);       // slice_pic_parameter_set_id
  builder.AppendUE(H265SliceHeader::kSliceTypeI);
  builder.AppendBits(8, 0);   // slice_pic_order_cnt_lsb
  builder.AppendBool(false);  // short_term_ref_pic_set_sps_flag
  // Inline st_ref_pic_set (st_rps_idx = 2):
  builder.AppendBool(true);   // inter_ref_pic_set_prediction_flag
  builder.AppendUE(1);        // delta_idx_minus1 = 1 -> ref_rps_idx = 0
  builder.AppendBool(true);   // delta_rps_sign = 1 (negative)
  builder.AppendUE(209);      // abs_delta_rps_minus1 = 209 -> delta_rps = -210
  builder.AppendBool(true);   // used_by_curr_pic_flag[0]
  builder.AppendBool(false);  // used_by_curr_pic_flag[1]
  builder.AppendBool(false);  // use_delta_flag[1]
  builder.AppendSE(0);        // slice_qp_delta
  builder.FinishNALU();

  // Slice 2: references SPS RPS 1 via inter-prediction with delta_rps = -10.
  // Derived RPS: ΔPOC = -201 + (-10) = -211. Encoded length: 13 bits.
  builder.BeginNALU(H265NALU::TRAIL_R);
  builder.AppendBool(false);  // first_slice_segment_in_pic_flag
  builder.AppendUE(0);        // slice_pic_parameter_set_id
  builder.AppendBits(1, 1);   // slice_segment_address
  builder.AppendUE(H265SliceHeader::kSliceTypeI);
  builder.AppendBits(8, 0);   // slice_pic_order_cnt_lsb
  builder.AppendBool(false);  // short_term_ref_pic_set_sps_flag
  // Inline st_ref_pic_set (st_rps_idx = 2):
  builder.AppendBool(true);   // inter_ref_pic_set_prediction_flag
  builder.AppendUE(0);        // delta_idx_minus1 = 0 -> ref_rps_idx = 1
  builder.AppendBool(true);   // delta_rps_sign = 1 (negative)
  builder.AppendUE(9);        // abs_delta_rps_minus1 = 9 -> delta_rps = -10
  builder.AppendBool(true);   // used_by_curr_pic_flag[0]
  builder.AppendBool(false);  // used_by_curr_pic_flag[1]
  builder.AppendBool(false);  // use_delta_flag[1]
  builder.AppendSE(0);        // slice_qp_delta
  builder.FinishNALU();

  builder.Flush();
  parser_.SetStream(builder.data());

  H265SliceHeader first_shdr;
  ParseUpToSecondSlice(&first_shdr);
  EXPECT_EQ(first_shdr.st_rps_bits, 23);

  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::TRAIL_R);
  H265SliceHeader second_shdr;
  // Slices 1 and 2 derive identical H265StRefPicSet values, but differ in
  // encoded RPS bit length (23 vs 13 bits). The parser must reject this
  // to avoid desyncing stateless hardware decoders.
  EXPECT_EQ(parser_.ParseSliceHeader(nalu, &second_shdr, &first_shdr),
            H265Parser::kInvalidStream);
}

TEST_F(H265CrossSliceTest, RejectsNonFirstSliceSegmentWithoutPriorSliceHeader) {
  H26xAnnexBBitstreamBuilder builder;
  BuildSpsAndPps(builder);
  AppendSecondSlice(builder, H265NALU::IDR_W_RADL);
  builder.Flush();
  parser_.SetStream(builder.data());

  H265NALU nalu;
  int sps_id;
  int pps_id;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::SPS_NUT);
  ASSERT_EQ(parser_.ParseSPS(&sps_id), H265Parser::kOk);
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::PPS_NUT);
  ASSERT_EQ(parser_.ParsePPS(nalu, &pps_id), H265Parser::kOk);

  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::IDR_W_RADL);
  H265SliceHeader shdr;
  EXPECT_EQ(parser_.ParseSliceHeader(nalu, &shdr, nullptr),
            H265Parser::kInvalidStream);
}

namespace {

struct TestVpsExtensionConfig {
  int max_layers_minus1 = 1;
  int max_layer_id = 1;
  std::vector<int> layer_set_1_ids;
  bool nuh_layer_id_present = true;
  std::vector<int> layer_id_in_nuh;  // length == max_layers_minus1 (i = 1..N)
  int alpha_layer_index = 1;         // 1-based layer index with AuxId = 1
  // Optional ViewOrderIdx (ScalabilityId[i][1]) for i = 1..max_layers_minus1.
  // When non-empty, enables scalability_mask_flag[1] (2-bit ViewOrderIdx).
  std::vector<int> view_order_idx;
  int view_id_len = 0;
  std::vector<int> view_id_vals;
  // Pairs of (i, j) with 1 <= i <= max_layers_minus1, 0 <= j < i where
  // direct_dependency_flag[i][j] = 1.
  std::vector<std::pair<int, int>> direct_dependencies;
  int num_add_layer_sets = 0;
  // Entries of (bit_width, value) for highest_layer_idx_plus1.
  std::vector<std::pair<int, int>> highest_layer_idx_plus1;
};

void BuildVpsWithExtension(H26xAnnexBBitstreamBuilder& builder,
                           const TestVpsExtensionConfig& cfg) {
  builder.BeginNALU(H265NALU::VPS_NUT);
  size_t rbsp_bits = 0;
  auto append_bits = [&](size_t n, uint64_t val) {
    builder.AppendBits(n, val);
    rbsp_bits += n;
  };
  auto append_bool = [&](bool val) {
    builder.AppendBool(val);
    rbsp_bits += 1;
  };
  auto append_ue = [&](unsigned int val) {
    builder.AppendUE(val);
    size_t num_zeros = 0;
    for (unsigned int v = val + 1; v > 1; v >>= 1) {
      ++num_zeros;
    }
    rbsp_bits += 2 * num_zeros + 1;
  };

  append_bits(4, 0);  // vps_video_parameter_set_id
  append_bool(true);  // vps_base_layer_internal_flag
  append_bool(true);  // vps_base_layer_available_flag
  append_bits(6, cfg.max_layers_minus1);
  append_bits(3, 0);        // vps_max_sub_layers_minus1
  append_bool(true);        // vps_temporal_id_nesting_flag
  append_bits(16, 0xffff);  // vps_reserved_0xffff_16bits
  // profile_tier_level(profilePresentFlag=true, maxNumSubLayersMinus1=0):
  // 12 bytes (Main profile, level 3.0).
  constexpr uint8_t kPtl[] = {0x01, 0x60, 0x00, 0x00, 0x00, 0xb0,
                              0x00, 0x00, 0x00, 0x00, 0x00, 0x5a};
  for (uint8_t b : kPtl) {
    append_bits(8, b);
  }
  append_bool(false);  // vps_sub_layer_ordering_info_present_flag
  append_ue(4);        // vps_max_dec_pic_buffering_minus1[0]
  append_ue(0);        // vps_max_num_reorder_pics[0]
  append_ue(0);        // vps_max_latency_increase_plus1[0]
  append_bits(6, cfg.max_layer_id);
  const bool has_layer_set_1 = !cfg.layer_set_1_ids.empty();
  append_ue(has_layer_set_1 ? 1 : 0);  // vps_num_layer_sets_minus1
  if (has_layer_set_1) {
    for (int j = 0; j <= cfg.max_layer_id; ++j) {
      bool included = std::ranges::contains(cfg.layer_set_1_ids, j);
      append_bool(included);
    }
  }
  append_bool(false);  // vps_timing_info_present_flag
  append_bool(true);   // vps_extension_flag
  // Byte-align with vps_extension_alignment_bit_equal_to_one.
  while (rbsp_bits % 8 != 0) {
    append_bool(true);
  }

  // vps_extension()
  if (cfg.max_layers_minus1 > 0) {
    append_bits(8, 93);  // profile_tier_level(0, 0): general_level_idc
  }
  const bool has_views = !cfg.view_order_idx.empty();
  append_bool(false);  // splitting_flag
  for (int i = 0; i < 16; ++i) {
    // scalability_mask_flag: ViewOrderIdx (1, optional) and AuxId (3).
    append_bool((has_views && i == 1) || i == 3);
  }
  if (has_views) {
    append_bits(3, 1);  // dimension_id_len_minus1[0]: 2 bits for ViewOrderIdx
  }
  append_bits(3, 0);  // dimension_id_len_minus1: 1 bit for AuxId
  append_bool(cfg.nuh_layer_id_present);
  for (int i = 1; i <= cfg.max_layers_minus1; ++i) {
    if (cfg.nuh_layer_id_present) {
      append_bits(6, cfg.layer_id_in_nuh[i - 1]);
    }
    if (has_views) {
      append_bits(2, cfg.view_order_idx[i - 1]);  // ViewOrderIdx
    }
    append_bits(1, i == cfg.alpha_layer_index ? 1 : 0);  // AuxId
  }
  append_bits(4, cfg.view_id_len);
  if (cfg.view_id_len > 0) {
    for (int val : cfg.view_id_vals) {
      append_bits(cfg.view_id_len, val);
    }
  }
  for (int i = 1; i <= cfg.max_layers_minus1; ++i) {
    for (int j = 0; j < i; ++j) {
      bool dep = std::ranges::contains(cfg.direct_dependencies,
                                       std::pair<int, int>{i, j});
      append_bool(dep);
    }
  }
  if (cfg.max_layers_minus1 > 0) {
    int num_independent = 1;
    for (int i = 1; i <= cfg.max_layers_minus1; ++i) {
      bool has_dep = false;
      for (int j = 0; j < i; ++j) {
        if (std::ranges::contains(cfg.direct_dependencies,
                                  std::pair<int, int>{i, j})) {
          has_dep = true;
          break;
        }
      }
      if (!has_dep) {
        ++num_independent;
      }
    }
    if (num_independent > 1) {
      append_ue(cfg.num_add_layer_sets);
      for (const auto& [bits, val] : cfg.highest_layer_idx_plus1) {
        append_bits(bits, val);
      }
    }
  }
  builder.FinishNALU();
  builder.Flush();
}

}  // namespace

TEST_F(H265ParserTest, VpsExtensionValidMultilayerWithAddLayerSets) {
  TestVpsExtensionConfig cfg;
  cfg.max_layers_minus1 = 2;
  cfg.max_layer_id = 3;
  cfg.layer_set_1_ids = {0, 1, 3};
  cfg.layer_id_in_nuh = {1, 3};
  cfg.alpha_layer_index = 1;
  // Layer 2 depends on layer 1 -> Tree 0 = {0} (size 1), Tree 1 = {1, 2} (size
  // 2, so highest_layer_idx_plus1 uses 2 bits with max valid value 2).
  cfg.direct_dependencies = {{2, 1}};
  cfg.num_add_layer_sets = 1;
  cfg.highest_layer_idx_plus1 = {{2, 2}};

  H26xAnnexBBitstreamBuilder builder(
      /*insert_emulation_prevention_bytes=*/true);
  BuildVpsWithExtension(builder, cfg);

  parser_.SetStream(builder.data());
  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  ASSERT_EQ(nalu.nal_unit_type, H265NALU::VPS_NUT);
  int vps_id = -1;
  ASSERT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kOk);
  const H265VPS* vps = parser_.GetVPS(vps_id);
  ASSERT_TRUE(vps);
  EXPECT_EQ(vps->aux_alpha_layer_id, 1);
}

TEST_F(H265ParserTest, VpsExtensionMultiviewWithViewIds) {
  // 4 layers with ViewOrderIdx = {0 (base), 1, 1 (duplicate), 2} -> NumViews =
  // 3, exercising view deduplication and skipping view_id_val[0..2].
  TestVpsExtensionConfig cfg;
  cfg.max_layers_minus1 = 3;
  cfg.max_layer_id = 3;
  cfg.layer_id_in_nuh = {1, 2, 3};
  cfg.alpha_layer_index = 1;
  cfg.view_order_idx = {1, 1, 2};
  cfg.view_id_len = 4;
  cfg.view_id_vals = {0xa, 0xb, 0xc};
  // Tree 0 = {0} (size 1), Tree 1 = {1, 2} (size 2, 2 bits), Tree 2 = {3}
  // (size 1, 1 bit).
  cfg.direct_dependencies = {{2, 1}};
  cfg.num_add_layer_sets = 1;
  cfg.highest_layer_idx_plus1 = {{2, 2}, {1, 1}};

  {
    H26xAnnexBBitstreamBuilder builder(
        /*insert_emulation_prevention_bytes=*/true);
    BuildVpsWithExtension(builder, cfg);

    parser_.SetStream(builder.data());
    H265NALU nalu;
    ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
    int vps_id = -1;
    ASSERT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kOk);
    const H265VPS* vps = parser_.GetVPS(vps_id);
    ASSERT_TRUE(vps);
    EXPECT_EQ(vps->aux_alpha_layer_id, 1);
  }

  // With the same multiview view_id_val prefix, an out-of-range
  // highest_layer_idx_plus1 (3 > Tree 1 size 2) must still be caught, proving
  // bit alignment after skipping NumViews * view_id_len bits.
  cfg.highest_layer_idx_plus1 = {{2, 3}, {1, 1}};
  {
    H26xAnnexBBitstreamBuilder builder(
        /*insert_emulation_prevention_bytes=*/true);
    BuildVpsWithExtension(builder, cfg);

    parser_.SetStream(builder.data());
    H265NALU nalu;
    ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
    int vps_id = -1;
    EXPECT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kInvalidStream);
  }
}

TEST_F(H265ParserTest, VpsExtensionRejectsNonIncreasingLayerIds) {
  // Duplicate layer_id_in_nuh values.
  {
    TestVpsExtensionConfig cfg;
    cfg.max_layers_minus1 = 2;
    cfg.max_layer_id = 4;
    cfg.layer_id_in_nuh = {2, 2};
    H26xAnnexBBitstreamBuilder builder(true);
    BuildVpsWithExtension(builder, cfg);

    parser_.SetStream(builder.data());
    H265NALU nalu;
    ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
    int vps_id = -1;
    EXPECT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kInvalidStream);
  }

  // Decreasing layer_id_in_nuh values.
  {
    TestVpsExtensionConfig cfg;
    cfg.max_layers_minus1 = 2;
    cfg.max_layer_id = 4;
    cfg.layer_id_in_nuh = {3, 2};
    H26xAnnexBBitstreamBuilder builder(true);
    BuildVpsWithExtension(builder, cfg);

    parser_.SetStream(builder.data());
    H265NALU nalu;
    ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
    int vps_id = -1;
    EXPECT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kInvalidStream);
  }
}

TEST_F(H265ParserTest, VpsExtensionRejectsReservedLayerId63) {
  TestVpsExtensionConfig cfg;
  cfg.max_layers_minus1 = 2;
  cfg.max_layer_id = 62;
  cfg.layer_id_in_nuh = {1, 63};  // 63 is reserved and out of range [0, 62].
  H26xAnnexBBitstreamBuilder builder(true);
  BuildVpsWithExtension(builder, cfg);

  parser_.SetStream(builder.data());
  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  int vps_id = -1;
  EXPECT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kInvalidStream);
}

TEST_F(H265ParserTest, VpsExtensionRejectsAddLayerSetExceedingMaxLayerIdWidth) {
  // Strictly increasing layer_id_in_nuh = {1, 2, 3} with vps_max_layer_id = 0
  // (row width = 1), but an additional layer set containing 3 layers (> 1).
  TestVpsExtensionConfig cfg;
  cfg.max_layers_minus1 = 3;
  cfg.max_layer_id = 0;
  cfg.layer_id_in_nuh = {1, 2, 3};
  cfg.num_add_layer_sets = 1;
  cfg.highest_layer_idx_plus1 = {{1, 1}, {1, 1}, {1, 1}};
  H26xAnnexBBitstreamBuilder builder(true);
  BuildVpsWithExtension(builder, cfg);

  parser_.SetStream(builder.data());
  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  int vps_id = -1;
  EXPECT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kInvalidStream);
}

TEST_F(H265ParserTest, VpsExtensionRejectsUndeclaredLayerInLayerSet) {
  TestVpsExtensionConfig cfg;
  cfg.max_layers_minus1 = 1;
  cfg.max_layer_id = 5;
  cfg.layer_set_1_ids = {5};  // Layer ID 5 is not in layer_id_in_nuh = {0, 1}.
  cfg.layer_id_in_nuh = {1};

  H26xAnnexBBitstreamBuilder builder(true);
  BuildVpsWithExtension(builder, cfg);

  parser_.SetStream(builder.data());
  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  int vps_id = -1;
  EXPECT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kInvalidStream);
}

TEST_F(H265ParserTest, VpsExtensionRejectsOutOfRangeHighestLayerIdxPlus1) {
  TestVpsExtensionConfig cfg;
  cfg.max_layers_minus1 = 2;
  cfg.max_layer_id = 2;
  cfg.layer_id_in_nuh = {1, 2};
  // Tree 0 = {0} (size 1), Tree 1 = {1, 2} (size 2). highest_layer_idx_plus1
  // uses Ceil(Log2(2 + 1)) = 2 bits, so 3 is encodable but out of range [0, 2].
  cfg.direct_dependencies = {{2, 1}};
  cfg.num_add_layer_sets = 1;
  cfg.highest_layer_idx_plus1 = {{2, 3}};

  H26xAnnexBBitstreamBuilder builder(true);
  BuildVpsWithExtension(builder, cfg);

  parser_.SetStream(builder.data());
  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  int vps_id = -1;
  EXPECT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kInvalidStream);
}

TEST_F(H265ParserTest, VpsExtensionRejectsCoreMediaOobLayerConfig) {
  // Regression test for crbug.com/597318467: 63 layers with vps_max_layer_id
  // = 60, layer set 1 = {60}, non-increasing layer_id_in_nuh with max 40, and
  // an additional layer set containing 62 layers.
  TestVpsExtensionConfig cfg;
  cfg.max_layers_minus1 = 62;
  cfg.max_layer_id = 60;
  cfg.layer_set_1_ids = {60};
  cfg.layer_id_in_nuh.assign(62, 1);
  cfg.layer_id_in_nuh[1] = 40;
  cfg.num_add_layer_sets = 1;
  cfg.highest_layer_idx_plus1.assign(62, {1, 1});

  H26xAnnexBBitstreamBuilder builder(true);
  BuildVpsWithExtension(builder, cfg);

  parser_.SetStream(builder.data());
  H265NALU nalu;
  ASSERT_EQ(parser_.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  int vps_id = -1;
  EXPECT_EQ(parser_.ParseVPS(&vps_id), H265Parser::kInvalidStream);

  // Verify the validation is gated behind kExtendedVideoBitstreamValidation.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kExtendedVideoBitstreamValidation);
  H265Parser unvalidated_parser;
  unvalidated_parser.SetStream(builder.data());
  ASSERT_EQ(unvalidated_parser.AdvanceToNextNALU(&nalu), H265Parser::kOk);
  EXPECT_EQ(unvalidated_parser.ParseVPS(&vps_id), H265Parser::kOk);
}

}  // namespace media
