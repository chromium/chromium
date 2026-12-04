// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! GoogleTest integration test harness for `openh264rs`.
//!
//! Only high-level black-box integration and H.264 conformance suites are wired
//! into Chromium CI so rolls stay resilient to internal `openh264rs` changes.

#![allow(non_snake_case, non_camel_case_types, non_upper_case_globals)]

#[macro_use]
extern crate openh264rs_noop_test_attribute;

use rust_gtest_interop::prelude::*;

#[path = "src/tests"]
mod integration_tests {
    pub(crate) mod api_lifecycle_test;
    pub(crate) mod api_param_bounds_test;
    pub(crate) mod decoder_conformance_test;
    pub(crate) mod decoder_high_profile_conformance_test;
    pub(crate) mod encode_options_test;
    pub(crate) mod encoder_ext_test;
    pub(crate) mod encoder_force_idr_ltr_test;
    pub(crate) mod encoder_output_sha1_test;
    pub(crate) mod encoder_preprocess_plugins_test;
    pub(crate) mod loopback_sha1_test;
    pub(crate) mod multithread_encoder_test;
}

macro_rules! openh264rs_gtests {
    ($( $mod:ident : [ $( $test:ident ),+ $(,)? ] ),+ $(,)?) => {
        $(
            mod $mod {
                use super::*;
                $(
                    #[gtest(OpenH264RsTest, $test)]
                    fn $test() {
                        integration_tests::$mod::$test();
                    }
                )+
            }
        )+
    };
}

openh264rs_gtests! {
    api_lifecycle_test: [
        test_c_abi_bool_and_struct_alignment,
        test_decoder_create_and_destroy_lifecycle,
        test_encoder_create_and_destroy_lifecycle,
        test_decoder_reinit_does_not_inherit_reordering_slots,
        test_safe_core_types_are_exported,
        test_output_descriptors_validate_codec_and_bounds,
    ],
    api_param_bounds_test: [
        test_encoder_invalid_resolution_rejected,
        test_encoder_very_large_slices,
        test_encoder_screen_content_scroll_motion_vector_bounds,
        test_decoder_get_set_options_vcl_nal_framenum_idr_isref,
        test_encoder_custom_chroma_plane_strides,
        test_encoder_custom_chroma_plane_strides_invalid_src,
        test_encoder_initialize_ext_rejects_geometry_overflow,
    ],
    decoder_conformance_test: [
        test_sha1_hasher_sanity,
        test_decoder_capability_query,
        test_asset_ba_mw_d,
        test_asset_adobe_pdf_sample_a_1024x768_50frms,
        test_asset_ba1_ft_c,
        test_asset_ba1_sony_d,
        test_asset_ba2_sony_f,
        test_asset_bamq1_jvc_c,
        test_asset_bamq2_jvc_c,
        test_asset_banm_mw_d,
        test_asset_basqp1_sony_c,
        test_asset_caba2_sva_b,
        test_asset_caba3_sva_b,
        test_asset_cabast3_sony_e,
        test_asset_canl1_sony_e,
        test_asset_canl1_toshiba_g,
        test_asset_canl2_sony_e,
        test_asset_ci1_ft_b,
        test_asset_ci_mw_d,
        test_asset_cvbs3_sony_c,
        test_asset_cvfc1_sony_c,
        test_asset_ls_sva_d,
        test_asset_midr_mw_d,
        test_asset_mps_mw_a,
        test_asset_mr1_bt_a,
        test_asset_mr1_mw_a,
        test_asset_mr2_mw_a,
        test_asset_mr2_tandberg_e,
        test_asset_nl1_sony_d,
        test_asset_nl2_sony_h,
        test_asset_nlmq1_jvc_c,
        test_asset_nlmq2_jvc_c,
        test_asset_nrf_mw_e,
        test_asset_qcif_2p_i_allipcm,
        test_asset_sva_ba1_b,
        test_asset_sva_ba2_d,
        test_asset_sva_base_b,
        test_asset_sva_cl1_e,
        test_asset_sva_fm1_e,
        test_asset_sva_nl1_b,
        test_asset_sva_nl2_e,
        test_asset_sarvui,
        test_asset_static,
        test_asset_zhling_1280x720,
        test_asset_sps_subsetsps_bothvui,
        test_asset_test_cif_p_cabac_slice,
        test_asset_test_qcif_cabac,
        test_asset_test_scalinglist_jm,
        test_asset_test_vd_1d,
        test_asset_test_vd_rc,
        test_asset_cisco_men_whisper_640x320_cabac_bframe_9,
        test_asset_cisco_men_whisper_640x320_cavlc_bframe_9,
        test_asset_cisco_adobe_pdf_sample_a_1024x768_cavlc_bframe_9,
        test_asset_narrow_16x16,
        test_asset_narrow_24x18,
        test_asset_narrow_16x16_idr_lost,
        test_asset_grid_48x32,
        test_asset_ba_mw_d_idr_lost,
        test_asset_ba_mw_d_p_lost,
        test_asset_fmo_2groups_64x64,
        test_asset_cqm8x8_intra_176x144,
        test_asset_cqm8x8_inter_176x144,
        test_asset_cqm8x8_cabac_inter_176x144,
        test_asset_high_8x8_multislice_176x144,
        test_asset_multislice_weighted_176x144,
        test_asset_cacqp3_sony_d,
    ],
    decoder_high_profile_conformance_test: [
        test_hp_cabac_bpyramid_per_nal,
        test_hp_cabac_bpyramid_per_au,
        test_hp_cabac_bpyramid_no_delay,
        test_hp_cabac_temporal_mmco_per_nal,
        test_hp_cabac_temporal_mmco_per_au,
        test_hp_cabac_temporal_mmco_no_delay,
        test_hp_cavlc_cqm_bpyramid_per_nal,
        test_hp_cavlc_cqm_bpyramid_per_au,
        test_hp_cavlc_cqm_bpyramid_no_delay,
        test_hp_cabac_cqm_highqp_per_nal,
        test_hp_cabac_cqm_highqp_per_au,
        test_hp_cabac_cqm_highqp_no_delay,
        test_hp_weightp_weightb_fade_per_nal,
        test_hp_weightp_weightb_fade_per_au,
        test_hp_weightp_weightb_fade_no_delay,
        test_hp_cavlc_weight_fade_per_nal,
        test_hp_cavlc_weight_fade_per_au,
        test_hp_cavlc_weight_fade_no_delay,
        test_hp_partitions_all_per_nal,
        test_hp_partitions_all_per_au,
        test_hp_partitions_all_no_delay,
        test_hp_cavlc_slices4_partitions_per_nal,
        test_hp_cavlc_slices4_partitions_per_au,
        test_hp_cavlc_slices4_partitions_no_delay,
        test_hp_deblock_chroma_ci_per_nal,
        test_hp_deblock_chroma_ci_per_au,
        test_hp_deblock_chroma_ci_no_delay,
        test_hp_crop_nodeblock_per_nal,
        test_hp_crop_nodeblock_per_au,
        test_hp_crop_nodeblock_no_delay,
        test_pending_picture_preserves_pps_across_same_id_replacement_per_au,
        test_high_profile_poc_type_1_b_slice_reordering_and_large_cycle_offset,
        test_out_of_scope_interlaced_mbaff_rejected_cleanly,
        test_out_of_scope_high10_profile_rejected_cleanly,
        test_out_of_scope_high422_profile_rejected_cleanly,
        test_out_of_scope_high_profile_10bit_422_and_level60_sps_errors,
    ],
    encode_options_test: [
        test_encoder_set_and_get_options,
        test_set_get_option_matches_cxx_for_every_option,
        set_option_enc_param_base_roundtrip,
        parameter_set_strategy_increasing_id,
        parameter_set_strategy_sps_listing_and_pps_increasing_1,
        parameter_set_strategy_sps_listing_and_pps_increasing_2,
        parameter_set_strategy_sps_listing_and_pps_increasing_3,
        parameter_set_strategy_sps_pps_listing_1_2_3,
        simulcast_svc_roundtrip,
        simulcast_avc_and_sps_pps_listing_roundtrip,
        set_enc_option_size_sizelimited_decode,
        set_enc_option_size_multithread_fixed_slice,
        set_enc_option_size_annex_a_extreme_dimensions,
        simulcast_avc_diff_fps,
        diff_slicing_in_dlayer_and_mixed,
        thread_num_and_slice_num_and_load_balancing,
        profile_level_setting_roundtrip,
        avc_svc_extension_check,
        unsupported_video_size_input_and_screen_ltr_non_lossless,
        temporal_layer_change_during_encoding,
        encoder_option_idr_interval_schedule,
    ],
    encoder_ext_test: [
        encoder_init_test_very_large_slices,
        encoder_init_test_dynamic_adjust_slicing_extreme_aspect_ratio,
        encoder_init_test_per_frame_psnr,
        encoder_interface_test_encoder_option_set,
        encoder_interface_test_memory_check,
        encoder_interface_test_basic_initialize_and_base_param_setting,
        encoder_interface_test_basic_initialize_false,
        encoder_interface_test_basic_initialize_auto_adjustment,
        encoder_interface_test_force_intra_frame_simulcast_avc,
        encoder_interface_test_force_intra_frame_and_temporal,
        encoder_interface_test_encode_parameter_sets,
        encoder_interface_test_get_statistics,
        encoder_interface_test_frame_size_check,
        encoder_interface_test_skip_frame_check,
        encoder_interface_test_diff_resolution_check,
        encoder_interface_test_nal_size_checking,
    ],
    encoder_force_idr_ltr_test: [
        force_intra_frame_with_ltr_gives_an_idr_every_time,
        test_high_bitrate_idr_target_bits,
    ],
    encoder_output_sha1_test: [
        camera_320x192_single,
        camera_160x96_single,
        static_152x100_single,
        camera_320x192_raster,
        camera_320x192_denoise,
        camera_320x192_2layers,
        camera_1280x720_sizelimited,
        camera_1280x720_4layers,
        screen_320x192_single,
        screen_160x96_single,
        screen_152x100_single,
        screen_1280x720_sizelimited,
        screen_1280x720_lossless_ltr,
        camera_320x192_cabac_single,
        camera_1280x720_cabac_szlim,
        camera_1280x720_cabac_fixed,
        screen_320x192_scrolling,
        camera_320x192_temporal4,
        camera_320x192_rc_bitrate_skip,
        camera_320x192_rc_off_qp24,
        camera_320x192_deblock_off,
        camera_320x192_deblock_slice,
        camera_320x192_high_complexity,
        screen_320x192_high_comp_ltr,
        camera_1280x720_szlim_1t,
        camera_1280x720_szlim_3t,
        camera_1280x704_cabac_szlim_4t,
        screen_1280x704_szlim_4t,
        camera_320x192_raster_midrow_4t,
        camera_320x192_fixed_midrow_4t,
        camera_1280x720_fixed8_4t,
        static_320x192_bgd_mt4,
    ],
    encoder_preprocess_plugins_test: [
        screen_content_is_accepted_at_init,
        screen_content_with_lossless_ltr_is_accepted_at_init,
        screen_content_ltr_without_lossless_link_is_accepted_at_init,
        screen_content_encodes_a_sequence,
        the_gates_own_single_layer_configuration_is_still_accepted,
        denoise_is_accepted_and_changes_the_output,
        a_downsampled_spatial_layer_is_accepted_and_encoded,
        four_spatial_layers_at_720p_are_accepted_and_encoded,
        a_layer_rounded_up_to_a_macroblock_multiple_is_not_a_downsample,
        screen_content_scrolling_source_codes_smaller_than_camera,
        source_larger_than_max_mbs_per_frame,
    ],
    loopback_sha1_test: [
        test_loopback_encode_and_decode_pipeline,
        test_decode_encode_full_cycle_sha1_parity,
    ],
    multithread_encoder_test: [
        test_multithread_encoder,
        test_multithread_mid_row_fixed_and_raster_bit_exact,
        test_multithread_background_detection_and_parallel_deblocking,
        test_auto_threads_and_runtime_reconfig,
    ],
}
