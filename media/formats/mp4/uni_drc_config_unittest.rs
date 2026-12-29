// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use rust_gtest_interop::prelude::*;
use usac_parser::uni_drc_config::validate_uni_drc_config;

use crate::TestBitBuilder;

fn write_empty_v0_header(b: &mut TestBitBuilder, base_channels: u32, ext_present: bool) {
    b.write(0, 1); // sampleRatePresent = 0
    b.write(0, 7); // downmixInstructionsCountV0 = 0
    b.write(0, 1); // drcDescriptionBasicPresent = 0
    b.write(0, 3); // drcCoefficientsUniDrcCountV0 = 0
    b.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
    b.write(base_channels, 7); // baseChannelCount
    b.write(0, 1); // layoutSignalingPresent = 0
    b.write(u32::from(ext_present), 1);
}

fn write_config_extension(b: &mut TestBitBuilder, ext_type: u32, body: &TestBitBuilder) {
    let bit_size = body.bit_count();
    assert!(bit_size > 0 && bit_size <= (1 << 12));
    b.write(ext_type, 4);
    b.write(8, 4); // bitSizeLen = 8 -> 12-bit extBitSize field
    b.write((bit_size - 1) as u32, 12);
    b.write_bits_from(body);
}

fn write_sigmoid_characteristic(b: &mut TestBitBuilder) {
    b.write(0, 1); // characteristicFormat = 0 (sigmoid)
    b.write(10, 6); // bsGain
    b.write(4, 4); // bsIoRatio
    b.write(2, 4); // bsExp
    b.write(0, 1); // flipSign
}

fn build_single_v0_gain_set(band_count: u32, drc_band_type: bool) -> Vec<u8> {
    let mut b = TestBitBuilder::new();
    b.write(0, 1); // sampleRatePresent = 0
    b.write(0, 7); // downmixInstructionsCountV0 = 0
    b.write(0, 1); // drcDescriptionBasicPresent = 0
    b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    b.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
    b.write(1, 7); // baseChannelCount = 1
    b.write(0, 1); // layoutSignalingPresent = 0

    // drcCoefficientsUniDrc[0]:
    b.write(1, 4); // drcLocation = 1
    b.write(0, 1); // drcFrameSizePresent = 0
    b.write(1, 6); // gainSetCount = 1

    // gainSet[0]:
    b.write(0, 2); // gainCodingProfile = 0
    b.write(0, 3); // interpolation, fullFrame, timeAlignment
    b.write(0, 1); // timeDeltaMinPresent = 0
    b.write(band_count, 4); // bandCount
    if band_count > 1 {
        b.write(u32::from(drc_band_type), 1);
    }
    for _ in 0..band_count {
        b.write(0, 7); // drcCharacteristic (CICP)
    }
    for _ in 1..band_count {
        b.write(0, if drc_band_type { 4 } else { 10 });
    }

    b.write(0, 1); // uniDrcConfigExtPresent = 0
    b.finish()
}

#[gtest(UniDrcConfigTest, AcceptsRealNoiseMonoConfig)]
fn test_accepts_real_noise_mono_config() {
    // Real ID_EXT_ELE_UNI_DRC payload from
    // media/test/data/noise-xhe-aac-mono.mp4 (carries UNIDRCCONFEXT_V1 with 1
    // coefficient block and 4 v1 instructions).
    let noise_mono_uni_drc: &[u8] = &[
        0x00, 0x00, 0x00, 0xa4, 0xb4, 0x44, 0x88, 0x08, 0x21, 0x03, 0x00, 0x40, 0xc1, 0x10, 0x30,
        0x84, 0x0c, 0x30, 0x80, 0x90, 0x80, 0x00, 0x5f, 0xc0, 0x10, 0x02, 0x21, 0x00, 0x01, 0x3f,
        0x80, 0x40, 0x06, 0x42, 0x00, 0x04, 0x7f, 0x00, 0xc0, 0x10, 0x84, 0x00, 0x40, 0xfe, 0x02,
        0x00, 0x00,
    ];

    expect_true!(validate_uni_drc_config(noise_mono_uni_drc, false, 1024));
    expect_true!(validate_uni_drc_config(noise_mono_uni_drc, true, 2048));
}

#[gtest(UniDrcConfigTest, BandCountValidation)]
fn test_band_count_validation() {
    // Zero bands is invalid.
    expect_false!(validate_uni_drc_config(&build_single_v0_gain_set(0, false), true, 2048));

    // 4-band time-domain DRC is valid without SBR.
    expect_true!(validate_uni_drc_config(&build_single_v0_gain_set(4, true), false, 1024));

    // >4 bands without SBR is rejected regardless of drcBandType (including the
    // exact 5-band boundary).
    expect_false!(validate_uni_drc_config(&build_single_v0_gain_set(5, false), false, 1024));
    expect_false!(validate_uni_drc_config(&build_single_v0_gain_set(5, true), false, 1024));
    expect_false!(validate_uni_drc_config(&build_single_v0_gain_set(6, true), false, 1024));
    expect_false!(validate_uni_drc_config(&build_single_v0_gain_set(6, false), false, 1024));
    expect_false!(validate_uni_drc_config(&build_single_v0_gain_set(15, true), false, 1024));

    // With SBR, subband DRC (drcBandType=0) supports >4 bands, while
    // time-domain crossover DRC (drcBandType=1) still allows at most 4 bands.
    expect_true!(validate_uni_drc_config(&build_single_v0_gain_set(6, false), true, 2048));
    expect_false!(validate_uni_drc_config(&build_single_v0_gain_set(5, true), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsDuplicateV1Extensions)]
fn test_rejects_duplicate_v1_extensions() {
    let mut empty_v1 = TestBitBuilder::new();
    empty_v1.write(0, 1); // downmixInstructionsV1Present = 0
    empty_v1.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 0
    empty_v1.write(0, 1); // loudEqInstructionsPresent = 0
    empty_v1.write(0, 1); // eqPresent = 0

    // Two valid empty UNIDRCCONFEXT_V1 extensions must be rejected.
    let mut dup = TestBitBuilder::new();
    write_empty_v0_header(&mut dup, 2, true);
    write_config_extension(&mut dup, 2, &empty_v1);
    write_config_extension(&mut dup, 2, &empty_v1);
    dup.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&dup.finish(), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsShapeFilterWithoutMatchingCoefficients)]
fn test_rejects_shape_filter_without_matching_coefficients() {
    // UNIDRCCONFEXT_V1 with instructions setting shapeFilterPresent=1 but no
    // matching coefficients block.
    let mut v1 = TestBitBuilder::new();
    v1.write(0, 1); // downmixInstructionsV1Present = 0
    v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1.write(0, 3); // drcCoefficientsUniDrcCountV1 = 0
    v1.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
    v1.write(1, 6); // drcSetId = 1
    v1.write(1, 4); // drcSetComplexityLevel = 1
    v1.write(1, 4); // drcLocation = 1
    v1.write(0, 1); // downmixIdPresent = 0
    v1.write(4, 16); // drcSetEffect = limited
    v1.write(0, 1); // limiterPeakTargetPresent = 0
    v1.write(0, 1); // drcSetTargetLoudnessPresent = 0
    v1.write(0, 1); // dependsOnDrcSetPresent = 0
    v1.write(0, 1); // noIndependentUse = 0
    v1.write(0, 1); // requiresEq = 0
    v1.write(1, 6); // ch0 bsGainSetIndex = 1 (gainSet 0)
    v1.write(1, 1); // repeat = 1
    v1.write(0, 5); // repeatCount = 1 (covers ch1)
                    // gainModifiers (1 band):
    v1.write(0, 1); // targetLeftPresent = 0
    v1.write(0, 1); // targetRightPresent = 0
    v1.write(0, 1); // gainScalingPresent = 0
    v1.write(0, 1); // gainOffsetPresent = 0
    v1.write(1, 1); // shapeFilterPresent = 1
    v1.write(1, 4); // shapeFilterIndex = 1
    v1.write(0, 1); // loudEqInstructionsPresent = 0
    v1.write(0, 1); // eqPresent = 0

    let mut missing_coef = TestBitBuilder::new();
    write_empty_v0_header(&mut missing_coef, 2, true);
    write_config_extension(&mut missing_coef, 2, &v1);
    missing_coef.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&missing_coef.finish(), true, 2048));
}

#[gtest(UniDrcConfigTest, ValidatesCustomSplitCharacteristicIndices)]
fn test_validates_custom_split_characteristic_indices() {
    let build_v1_split_char_config = |src_left: u32,
                                      src_right: u32,
                                      target_left_present: bool,
                                      target_left_idx: u32,
                                      target_right_present: bool,
                                      target_right_idx: u32| {
        let mut v1 = TestBitBuilder::new();
        v1.write(0, 1); // downmixInstructionsV1Present = 0
        v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
        v1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1

        // drcCoefficientsUniDrcV1[0]: 1 left char, 1 right char, 1 gainSet.
        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // drcFrameSizePresent = 0
        v1.write(1, 1); // drcCharacteristicLeftPresent = 1
        v1.write(1, 4); // characteristicLeftCount = 1
        write_sigmoid_characteristic(&mut v1);
        v1.write(1, 1); // drcCharacteristicRightPresent = 1
        v1.write(1, 4); // characteristicRightCount = 1
        write_sigmoid_characteristic(&mut v1);
        v1.write(0, 1); // shapeFiltersPresent = 0
        v1.write(1, 6); // gainSequenceCount = 1
        v1.write(1, 6); // gainSetCount = 1

        // gainSet[0]: 1 band with custom split characteristic indices.
        v1.write(0, 2); // gainCodingProfile = 0
        v1.write(0, 3); // interpolation, fullFrame, timeAlignment
        v1.write(0, 1); // timeDeltaMinPresent = 0
        v1.write(1, 4); // bandCount = 1
        v1.write(0, 1); // indexPresent = 0
        v1.write(1, 1); // drcCharacteristicPresent = 1
        v1.write(0, 1); // drcCharacteristicFormatIsCICP = 0
        v1.write(src_left, 4);
        v1.write(src_right, 4);

        v1.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
                        // drcInstructionsUniDrcV1[0]:
        v1.write(1, 6); // drcSetId = 1
        v1.write(1, 4); // drcSetComplexityLevel = 1
        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // downmixIdPresent = 0
        v1.write(4, 16); // drcSetEffect = limited
        v1.write(0, 1); // limiterPeakTargetPresent = 0
        v1.write(0, 1); // drcSetTargetLoudnessPresent = 0
        v1.write(0, 1); // dependsOnDrcSetPresent = 0
        v1.write(0, 1); // noIndependentUse = 0
        v1.write(0, 1); // requiresEq = 0
        v1.write(1, 6); // ch0 bsGainSetIndex = 1 (gainSet 0)
        v1.write(0, 1); // repeat = 0
        v1.write(u32::from(target_left_present), 1);
        if target_left_present {
            v1.write(target_left_idx, 4);
        }
        v1.write(u32::from(target_right_present), 1);
        if target_right_present {
            v1.write(target_right_idx, 4);
        }
        v1.write(0, 1); // gainScalingPresent = 0
        v1.write(0, 1); // gainOffsetPresent = 0
        v1.write(0, 1); // shapeFilterPresent = 0
        v1.write(0, 1); // loudEqInstructionsPresent = 0
        v1.write(0, 1); // eqPresent = 0

        let mut b = TestBitBuilder::new();
        write_empty_v0_header(&mut b, 1, true);
        write_config_extension(&mut b, 2, &v1);
        b.write(0, 4); // UNIDRCCONFEXT_TERM
        b.finish()
    };

    // Valid left-only custom characteristic with left target.
    expect_true!(validate_uni_drc_config(
        &build_v1_split_char_config(1, 0, true, 1, false, 0),
        true,
        2048,
    ));

    // Invalid: source left index is 0 when left target is present.
    expect_false!(validate_uni_drc_config(
        &build_v1_split_char_config(0, 1, true, 1, false, 0),
        true,
        2048,
    ));

    // Invalid: source right index is 0 when right target is present.
    expect_false!(validate_uni_drc_config(
        &build_v1_split_char_config(1, 0, false, 0, true, 1),
        true,
        2048,
    ));

    // Invalid: target left index is 0 or out of bounds.
    expect_false!(validate_uni_drc_config(
        &build_v1_split_char_config(1, 1, true, 0, false, 0),
        true,
        2048,
    ));
    expect_false!(validate_uni_drc_config(
        &build_v1_split_char_config(1, 1, true, 2, false, 0),
        true,
        2048,
    ));

    // Invalid: source left index out of bounds or both 0.
    expect_false!(validate_uni_drc_config(
        &build_v1_split_char_config(2, 1, false, 0, false, 0),
        true,
        2048,
    ));
    expect_false!(validate_uni_drc_config(
        &build_v1_split_char_config(0, 0, false, 0, false, 0),
        true,
        2048,
    ));
}

#[gtest(UniDrcConfigTest, ValidatesShapeFilterIndicesAndSkipsUnknownExtensions)]
fn test_validates_shape_filter_indices_and_skips_unknown_extensions() {
    let build_shape_filter_config = |shape_filter_count: u32, shape_filter_index: u32| {
        let mut v1 = TestBitBuilder::new();
        v1.write(0, 1); // downmixInstructionsV1Present = 0
        v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
        v1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1

        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // drcFrameSizePresent = 0
        v1.write(0, 1); // drcCharacteristicLeftPresent = 0
        v1.write(0, 1); // drcCharacteristicRightPresent = 0
        v1.write(1, 1); // shapeFiltersPresent = 1
        v1.write(shape_filter_count, 4);
        for _ in 0..shape_filter_count {
            v1.write(1, 1); // lfCutFilterPresent = 1
            v1.write(0, 5);
            v1.write(0, 3); // lfBoost, hfCut, hfBoost = 0
        }
        v1.write(1, 6); // gainSequenceCount = 1
        v1.write(1, 6); // gainSetCount = 1

        // Constant gainCodingProfile (3) -> implicit 1 band.
        v1.write(3, 2); // gainCodingProfile = GCP_CONSTANT
        v1.write(0, 3); // interpolation, fullFrame, timeAlignment
        v1.write(0, 1); // timeDeltaMinPresent = 0

        v1.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
                        // drcInstructionsUniDrcV1[0]:
        v1.write(1, 6); // drcSetId = 1
        v1.write(1, 4); // drcSetComplexityLevel = 1
        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // downmixIdPresent = 0
        v1.write(4, 16); // drcSetEffect = limited
        v1.write(0, 1); // limiterPeakTargetPresent = 0
        v1.write(0, 1); // drcSetTargetLoudnessPresent = 0
        v1.write(0, 1); // dependsOnDrcSetPresent = 0
        v1.write(0, 1); // noIndependentUse = 0
        v1.write(0, 1); // requiresEq = 0
        v1.write(1, 6); // ch0 bsGainSetIndex = 1
        v1.write(0, 1); // repeat = 0
        v1.write(0, 4); // targetLeft, targetRight, scaling, offset = 0
        v1.write(1, 1); // shapeFilterPresent = 1
        v1.write(shape_filter_index, 4);
        v1.write(0, 1); // loudEqInstructionsPresent = 0
        v1.write(0, 1); // eqPresent = 0

        let mut unknown_ext = TestBitBuilder::new();
        unknown_ext.write(0xaa, 8);

        let mut b = TestBitBuilder::new();
        write_empty_v0_header(&mut b, 1, true);
        write_config_extension(&mut b, 1, &unknown_ext); // PARAM_DRC
        write_config_extension(&mut b, 2, &v1);
        b.write(0, 4); // UNIDRCCONFEXT_TERM
        b.finish()
    };

    expect_true!(validate_uni_drc_config(&build_shape_filter_config(2, 1), false, 1024));
    expect_true!(validate_uni_drc_config(&build_shape_filter_config(2, 2), false, 1024));
    expect_false!(validate_uni_drc_config(&build_shape_filter_config(2, 0), false, 1024));
    expect_false!(validate_uni_drc_config(&build_shape_filter_config(2, 3), false, 1024));
}

#[gtest(UniDrcConfigTest, RejectsEmptyAndTruncatedInputs)]
fn test_rejects_empty_and_truncated_inputs() {
    expect_false!(validate_uni_drc_config(&[], false, 1024));
    expect_false!(validate_uni_drc_config(&[0x00], true, 2048));
}

#[gtest(UniDrcConfigTest, ParsesV0DownmixBasicAndDuckingAndV1NodeChar)]
fn test_parses_v0_downmix_basic_and_ducking_and_v1_node_char() {
    let mut b = TestBitBuilder::new();
    b.write(1, 1); // sampleRatePresent = 1
    b.write(47000, 18); // bsSampleRate = 48000 - 1000
    b.write(1, 7); // downmixInstructionsCountV0 = 1
    b.write(1, 1); // drcDescriptionBasicPresent = 1
    b.write(1, 3); // drcCoefficientsBasicCount = 1
    b.write(1, 4); // drcInstructionsBasicCount = 1
    b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    b.write(2, 6); // drcInstructionsUniDrcCountV0 = 2

    // channelLayout: 2 channels, definedLayout = 0 + 2 * 7-bit speaker
    // positions.
    b.write(2, 7); // baseChannelCount = 2
    b.write(1, 1); // layoutSignalingPresent = 1
    b.write(0, 8); // definedLayout = 0
    b.write(0, 14); // 2 * 7 speakerPosition

    // downmixInstructions[0] (v0): downmixId=1, targetChannelCount=1, coeffs.
    b.write(1, 7); // downmixId = 1
    b.write(1, 7); // targetChannelCount = 1
    b.write(1, 8); // targetLayout = 1
    b.write(1, 1); // downmixCoefficientsPresent = 1
    b.write(0, 8); // 1 * 2 * 4 bits

    // drcCoefficientsBasic[0]: 11 bits.
    b.write(1, 4); // drcLocation = 1
    b.write(1, 7); // drcCharacteristic = 1

    // drcInstructionsBasic[0]:
    b.write(1, 6); // drcSetId = 1
    b.write(1, 4); // drcLocation = 1
    b.write(0, 7); // downmixId = 0
    b.write(1, 1); // additionalDownmixIdPresent = 1
    b.write(1, 3); // additionalDownmixIdCount = 1
    b.write(1, 7); // additionalDownmixId[0] = 1
    b.write(1, 16); // drcSetEffect = night
    b.write(1, 1); // limiterPeakTargetPresent = 1
    b.write(0, 8); // bsLimiterPeakTarget
    b.write(1, 1); // drcSetTargetLoudnessPresent = 1
    b.write(32, 6); // upper
    b.write(1, 1); // lowerPresent = 1
    b.write(16, 6); // lower

    // drcCoefficientsUniDrc[0] (v0): 1 single-band gain set.
    b.write(1, 4); // drcLocation = 1
    b.write(0, 1); // drcFrameSizePresent = 0
    b.write(1, 6); // gainSetCount = 1
    b.write(0, 2); // gainCodingProfile = 0
    b.write(0, 3); // interpolation, fullFrame, timeAlignment
    b.write(0, 1); // timeDeltaMinPresent = 0
    b.write(1, 4); // bandCount = 1
    b.write(1, 7); // drcCharacteristic = 1 (CICP)

    // drcInstructionsUniDrc[0] (v0, targeting downmixId=1 -> 1 channel).
    b.write(1, 6); // drcSetId = 1
    b.write(1, 4); // drcLocation = 1
    b.write(1, 7); // downmixId = 1
    b.write(0, 1); // additionalDownmixIdPresent = 0
    b.write(1, 16); // drcSetEffect = night
    b.write(0, 1); // limiterPeakTargetPresent = 0
    b.write(0, 1); // targetLoudnessPresent = 0
    b.write(0, 1); // dependsOnDrcSetPresent = 0
    b.write(0, 1); // noIndependentUse = 0
    b.write(1, 6); // ch0 bsGainSetIndex = 1 (gainSet 0)
    b.write(0, 1); // repeat = 0
    b.write(1, 1); // gainScalingPresent = 1
    b.write(0, 8); // atten + amp scaling
    b.write(1, 1); // gainOffsetPresent = 1
    b.write(0, 6); // sign + offset

    // drcInstructionsUniDrc[1] (v0, EB_DUCK_OTHER across 2 base channels:
    // ch0 trigger with bsGainSetIndex=1, ch1 ducked with bsGainSetIndex=0).
    b.write(2, 6); // drcSetId = 2
    b.write(1, 4); // drcLocation = 1
    b.write(0, 7); // downmixId = 0
    b.write(0, 1); // additionalDownmixIdPresent = 0
    b.write(0x0400, 16); // drcSetEffect = EB_DUCK_OTHER
    b.write(0, 1); // targetLoudnessPresent = 0
    b.write(0, 1); // dependsOnDrcSetPresent = 0
    b.write(0, 1); // noIndependentUse = 0
    b.write(1, 6); // ch0 bsGainSetIndex = 1 (trigger)
    b.write(0, 1); // duckingScalingPresent = 0
    b.write(0, 1); // repeatParameters = 0
    b.write(0, 6); // ch1 bsGainSetIndex = 0 (ducked)
    b.write(1, 1); // duckingScalingPresent = 1
    b.write(0, 4); // bsDuckingScaling
    b.write(0, 1); // repeatParameters = 0

    b.write(0, 1); // uniDrcConfigExtPresent = 0
    expect_true!(validate_uni_drc_config(&b.finish(), false, 1024));

    // V1 node-format custom characteristic in its own config.
    let mut v1 = TestBitBuilder::new();
    v1.write(0, 1); // downmixInstructionsV1Present = 0
    v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
    v1.write(1, 4); // drcLocation = 1
    v1.write(0, 1); // drcFrameSizePresent = 0
    v1.write(1, 1); // drcCharacteristicLeftPresent = 1
    v1.write(1, 4); // characteristicLeftCount = 1
    v1.write(1, 1); // characteristicFormat = 1 (nodes)
    v1.write(1, 2); // bsCharacteristicNodeCount = 1 (2 nodes -> 26 bits)
    v1.write(0, 26);
    v1.write(0, 1); // drcCharacteristicRightPresent = 0
    v1.write(0, 1); // shapeFiltersPresent = 0
    v1.write(1, 6); // gainSequenceCount = 1
    v1.write(1, 6); // gainSetCount = 1
    v1.write(0, 2); // gainCodingProfile = 0
    v1.write(0, 3); // interpolation, fullFrame, timeAlignment
    v1.write(0, 1); // timeDeltaMinPresent = 0
    v1.write(1, 4); // bandCount = 1
    v1.write(0, 1); // indexPresent = 0
    v1.write(1, 1); // drcCharacteristicPresent = 1
    v1.write(0, 1); // isCICP = 0
    v1.write(1, 4); // left = 1
    v1.write(0, 4); // right = 0
    v1.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
    v1.write(0, 1); // loudEqInstructionsPresent = 0
    v1.write(0, 1); // eqPresent = 0
    let mut b_v1 = TestBitBuilder::new();
    write_empty_v0_header(&mut b_v1, 2, true);
    write_config_extension(&mut b_v1, 2, &v1);
    b_v1.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_true!(validate_uni_drc_config(&b_v1.finish(), false, 1024));
}

#[gtest(UniDrcConfigTest, RejectsV1ExcessBandsWithoutSbr)]
fn test_rejects_v1_excess_bands_without_sbr() {
    let mut v1 = TestBitBuilder::new();
    v1.write(0, 1); // downmixInstructionsV1Present = 0
    v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
    v1.write(1, 4); // drcLocation = 1
    v1.write(0, 1); // drcFrameSizePresent = 0
    v1.write(0, 1); // drcCharacteristicLeftPresent = 0
    v1.write(0, 1); // drcCharacteristicRightPresent = 0
    v1.write(0, 1); // shapeFiltersPresent = 0
    v1.write(6, 6); // gainSequenceCount = 6
    v1.write(1, 6); // gainSetCount = 1
    v1.write(0, 2); // gainCodingProfile = 0
    v1.write(0, 3); // interpolation, fullFrame, timeAlignment
    v1.write(0, 1); // timeDeltaMinPresent = 0
    v1.write(6, 4); // bandCount = 6 (> 4 time-domain max)
    v1.write(0, 1); // drcBandType = 0 (subband, isolating !has_sbr)
    for _ in 0..6 {
        v1.write(0, 1); // indexPresent = 0
        v1.write(0, 1); // drcCharacteristicPresent = 0
    }
    for _ in 1..6 {
        v1.write(0, 10); // startSubBandIndex
    }
    v1.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
    v1.write(0, 1); // loudEqInstructionsPresent = 0
    v1.write(0, 1); // eqPresent = 0

    let mut b = TestBitBuilder::new();
    write_empty_v0_header(&mut b, 1, true);
    write_config_extension(&mut b, 2, &v1);
    b.write(0, 4); // UNIDRCCONFEXT_TERM
    let encoded = b.finish();
    // Valid with SBR (subband DRC), rejected without SBR (time-domain max 4).
    expect_true!(validate_uni_drc_config(&encoded, true, 2048));
    expect_false!(validate_uni_drc_config(&encoded, false, 1024));
}

fn write_v0_gain_set(b: &mut TestBitBuilder, band_count: u32) {
    b.write(0, 2); // gainCodingProfile = 0
    b.write(0, 3); // interpolation, fullFrame, timeAlignment
    b.write(0, 1); // timeDeltaMinPresent = 0
    b.write(band_count, 4);
    if band_count > 1 {
        b.write(0, 1); // drcBandType = 0 (subband)
    }
    for _ in 0..band_count {
        b.write(0, 7); // drcCharacteristic (CICP)
    }
    for _ in 1..band_count {
        b.write(0, 10); // subband border
    }
}

fn write_v0_instruction(
    b: &mut TestBitBuilder,
    drc_set_id: u32,
    drc_set_effect: u32,
    depends_on: Option<u32>,
    channel_gain_sets: &[u32],
) {
    b.write(drc_set_id, 6);
    b.write(1, 4); // drcLocation = 1
    b.write(0, 7); // downmixId = 0
    b.write(0, 1); // additionalDownmixIdPresent = 0
    b.write(drc_set_effect, 16);
    b.write(0, 1); // limiterPeakTargetPresent = 0
    b.write(0, 1); // targetLoudnessPresent = 0
    if let Some(dep) = depends_on {
        b.write(1, 1); // dependsOnDrcSetPresent = 1
        b.write(dep, 6);
    } else {
        b.write(0, 1); // dependsOnDrcSetPresent = 0
        b.write(0, 1); // noIndependentUse = 0
    }
    let mut unique_groups = Vec::new();
    for &bs_gain_set_idx in channel_gain_sets {
        b.write(bs_gain_set_idx, 6);
        b.write(0, 1); // repeat = 0
        if bs_gain_set_idx > 0 && !unique_groups.contains(&bs_gain_set_idx) {
            unique_groups.push(bs_gain_set_idx);
        }
    }
    for _ in unique_groups {
        b.write(0, 1); // gainScalingPresent = 0
        b.write(0, 1); // gainOffsetPresent = 0
    }
}

#[gtest(UniDrcConfigTest, ValidatesDrcFrameSizeMatchesUsacFrameLength)]
fn test_validates_drc_frame_size_matches_usac_frame_length() {
    let build_with_frame_size = |frame_size: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        b.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        b.write(1, 4); // drcLocation = 1
        b.write(1, 1); // drcFrameSizePresent = 1
        b.write(frame_size - 1, 15);
        b.write(1, 6); // gainSetCount = 1
        write_v0_gain_set(&mut b, 1);
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };

    expect_true!(validate_uni_drc_config(&build_with_frame_size(2048), true, 2048));
    expect_false!(validate_uni_drc_config(&build_with_frame_size(1024), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsExcessGainElementsPerInstruction)]
fn test_rejects_excess_gain_elements_per_instruction() {
    let build_config = |band_counts: &[u32]| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        b.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
        b.write(band_counts.len() as u32, 7); // baseChannelCount
        b.write(0, 1); // layoutSignalingPresent = 0
        b.write(1, 4); // drcLocation = 1
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(band_counts.len() as u32, 6); // gainSetCount
        for &bc in band_counts {
            write_v0_gain_set(&mut b, bc);
        }
        let indices: Vec<u32> = (1..=band_counts.len() as u32).collect();
        write_v0_instruction(&mut b, 1, 1, None, &indices);
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };

    // 3 groups * 4 bands = 12 gain elements (at limit).
    expect_true!(validate_uni_drc_config(&build_config(&[4, 4, 4]), true, 2048));
    // 4+4+4+1 = 13 gain elements (> 12 limit).
    expect_false!(validate_uni_drc_config(&build_config(&[4, 4, 4, 1]), true, 2048));
}

#[gtest(UniDrcConfigTest, ValidatesSimultaneousMultiBandDrcSets)]
fn test_validates_simultaneous_multi_band_drc_sets() {
    // Two gain sets: gainSet 0 = 1 band (bsIndex=1), gainSet 1 = 2 bands
    // (bsIndex=2).
    let build_two_instructions =
        |inst1: (u32, u32, Option<u32>, u32), inst2: (u32, u32, Option<u32>, u32)| {
            let mut b = TestBitBuilder::new();
            b.write(0, 1); // sampleRatePresent = 0
            b.write(0, 7); // downmixInstructionsCountV0 = 0
            b.write(0, 1); // drcDescriptionBasicPresent = 0
            b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
            b.write(2, 6); // drcInstructionsUniDrcCountV0 = 2
            b.write(1, 7); // baseChannelCount = 1
            b.write(0, 1); // layoutSignalingPresent = 0
            b.write(1, 4); // drcLocation = 1
            b.write(0, 1); // drcFrameSizePresent = 0
            b.write(2, 6); // gainSetCount = 2
            write_v0_gain_set(&mut b, 1);
            write_v0_gain_set(&mut b, 2);
            write_v0_instruction(&mut b, inst1.0, inst1.1, inst1.2, &[inst1.3]);
            write_v0_instruction(&mut b, inst2.0, inst2.1, inst2.2, &[inst2.3]);
            b.write(0, 1); // uniDrcConfigExtPresent = 0
            b.finish()
        };

    // Valid: two mutually-exclusive multi-band presets (night vs. noisy).
    expect_true!(validate_uni_drc_config(
        &build_two_instructions((1, 0x0001, None, 2), (2, 0x0002, None, 2)),
        true,
        2048,
    ));

    // Valid: single-band set depending on a multi-band set.
    expect_true!(validate_uni_drc_config(
        &build_two_instructions((1, 0x0001, None, 2), (2, 0x0002, Some(1), 1)),
        true,
        2048,
    ));

    // Valid: single-band fade set alongside a multi-band main set.
    expect_true!(validate_uni_drc_config(
        &build_two_instructions((1, 0x0001, None, 2), (2, 0x0200, None, 1)),
        true,
        2048,
    ));

    // Invalid: multi-band set depending on another multi-band set.
    expect_false!(validate_uni_drc_config(
        &build_two_instructions((1, 0x0001, None, 2), (2, 0x0002, Some(1), 2)),
        true,
        2048,
    ));

    // Invalid: self-dependent DRC set.
    expect_false!(validate_uni_drc_config(
        &build_two_instructions((1, 0x0001, Some(1), 2), (2, 0x0002, None, 1)),
        true,
        2048,
    ));

    // Invalid: multi-band fade set alongside another multi-band set.
    expect_false!(validate_uni_drc_config(
        &build_two_instructions((1, 0x0001, None, 2), (2, 0x0200, None, 2)),
        true,
        2048,
    ));

    // Invalid: multi-band fade set carrying an additional effect bit.
    expect_false!(validate_uni_drc_config(
        &build_two_instructions((1, 0x0001, None, 1), (2, 0x0201, None, 2)),
        true,
        2048,
    ));

    // Invalid: 2-hop dependency cycle (1 <-> 2).
    expect_false!(validate_uni_drc_config(
        &build_two_instructions((1, 0x0001, Some(2), 1), (2, 0x0002, Some(1), 1)),
        true,
        2048,
    ));

    // Invalid: 2-hop dependency chain A(2-band) -> B(1-band) -> C(2-band).
    let mut chain = TestBitBuilder::new();
    chain.write(0, 1); // sampleRatePresent = 0
    chain.write(0, 7); // downmixInstructionsCountV0 = 0
    chain.write(0, 1); // drcDescriptionBasicPresent = 0
    chain.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    chain.write(3, 6); // drcInstructionsUniDrcCountV0 = 3
    chain.write(1, 7); // baseChannelCount = 1
    chain.write(0, 1); // layoutSignalingPresent = 0
    chain.write(1, 4); // drcLocation = 1
    chain.write(0, 1); // drcFrameSizePresent = 0
    chain.write(2, 6); // gainSetCount = 2
    write_v0_gain_set(&mut chain, 1);
    write_v0_gain_set(&mut chain, 2);
    write_v0_instruction(&mut chain, 1, 0x0001, None, &[2]);
    write_v0_instruction(&mut chain, 2, 0x0002, Some(1), &[1]);
    write_v0_instruction(&mut chain, 3, 0x0004, Some(2), &[2]);
    chain.write(0, 1); // uniDrcConfigExtPresent = 0
    expect_false!(validate_uni_drc_config(&chain.finish(), true, 2048));
}

#[gtest(UniDrcConfigTest, ValidatesDuckingInstructions)]
fn test_validates_ducking_instructions() {
    let write_ducking_inst = |b: &mut TestBitBuilder,
                              drc_set_id: u32,
                              effect: u32,
                              depends_on: Option<u32>,
                              channels: &[(u32, Option<u32>)]| {
        b.write(drc_set_id, 6);
        b.write(1, 4); // drcLocation = 1
        b.write(0, 7); // downmixId = 0
        b.write(0, 1); // additionalDownmixIdPresent = 0
        b.write(effect, 16);
        b.write(0, 1); // targetLoudnessPresent = 0 (no limiter flag for
                       // ducking)
        if let Some(dep) = depends_on {
            b.write(1, 1);
            b.write(dep, 6);
        } else {
            b.write(0, 1);
            b.write(0, 1); // noIndependentUse = 0
        }
        for &(bs_gain_set_idx, scaling) in channels {
            b.write(bs_gain_set_idx, 6);
            if let Some(val) = scaling {
                b.write(1, 1);
                b.write(val, 4);
            } else {
                b.write(0, 1);
            }
            b.write(0, 1); // repeatParameters = 0
        }
    };

    let build_with_ducking = |base_channels: u32,
                              band_counts: &[u32],
                              main_gain_set: Option<u32>,
                              duck_effect: u32,
                              duck_dep: Option<u32>,
                              duck_channels: &[(u32, Option<u32>)]| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        let inst_count = 1 + u32::from(main_gain_set.is_some());
        b.write(inst_count, 6);
        b.write(base_channels, 7);
        b.write(0, 1); // layoutSignalingPresent = 0
        b.write(1, 4); // drcLocation = 1
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(band_counts.len() as u32, 6);
        for &bc in band_counts {
            write_v0_gain_set(&mut b, bc);
        }
        if let Some(main_gs) = main_gain_set {
            let main_channels = vec![main_gs; base_channels as usize];
            write_v0_instruction(&mut b, 1, 0x0001, None, &main_channels);
        }
        write_ducking_inst(&mut b, 2, duck_effect, duck_dep, duck_channels);
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };

    // Valid: single-band EB_DUCK_OTHER (ch0 trigger, ch1 ducked) alongside a
    // multi-band main set.
    expect_true!(validate_uni_drc_config(
        &build_with_ducking(2, &[1, 2], Some(2), 0x0400, None, &[(1, None), (0, None)]),
        true,
        2048,
    ));

    // Invalid: mixed ducking + non-ducking effect bits (0x0401).
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(1, &[1], None, 0x0401, None, &[(1, None)]),
        true,
        2048,
    ));

    // Invalid: both EB_DUCK_OTHER and EB_DUCK_SELF set simultaneously (0x0c00).
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(1, &[1], None, 0x0c00, None, &[(1, None)]),
        true,
        2048,
    ));

    // Invalid: self-dependent or non-self dependent ducking instruction.
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(1, &[1], None, 0x0800, Some(2), &[(1, None)]),
        true,
        2048,
    ));
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(1, &[1], Some(1), 0x0800, Some(1), &[(1, None)]),
        true,
        2048,
    ));

    // Invalid: multi-band ducking set alongside a multi-band main set.
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(2, &[1, 2], Some(2), 0x0400, None, &[(2, None), (0, None)]),
        true,
        2048,
    ));

    // Invalid: EB_DUCK_SELF with 4 distinct (gainSet, scaling) groups * 4
    // bands = 16 gain elements (> 12 limit).
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(
            4,
            &[4],
            None,
            0x0800,
            None,
            &[(1, None), (1, Some(0)), (1, Some(1)), (1, Some(2))],
        ),
        true,
        2048,
    ));

    // Invalid: EB_DUCK_OTHER with 1 trigger channel + 4 ducked channels having
    // distinct scaling values on a 4-band gain set = 16 gain elements (> 12).
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(
            5,
            &[4],
            None,
            0x0400,
            None,
            &[(1, None), (0, None), (0, Some(0)), (0, Some(1)), (0, Some(2))],
        ),
        true,
        2048,
    ));

    // Invalid: EB_DUCK_OTHER with 1 trigger channel + 13 ducked channels with
    // distinct scaling values on a 1-band gain set = 13 gain elements (> 12).
    let mut duck_other_13 = vec![(1, None), (0, None)];
    for s in 0..12 {
        duck_other_13.push((0, Some(s)));
    }
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(14, &[1], None, 0x0400, None, &duck_other_13),
        true,
        2048,
    ));

    // Invalid: EB_DUCK_OTHER with no trigger channel (all bsGainSetIndex = 0).
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(2, &[1], None, 0x0400, None, &[(0, None), (0, Some(0))]),
        true,
        2048,
    ));

    // Invalid: EB_DUCK_OTHER with conflicting trigger gain set indices.
    expect_false!(validate_uni_drc_config(
        &build_with_ducking(3, &[1, 1], None, 0x0400, None, &[(1, None), (2, None), (0, None)]),
        true,
        2048,
    ));
}

#[gtest(UniDrcConfigTest, RejectsDuplicateSameVersionCoefficientsAndDownmixes)]
fn test_rejects_duplicate_same_version_coefficients_and_downmixes() {
    // Duplicate V0 drcLocation.
    let mut dup_v0_coef = TestBitBuilder::new();
    dup_v0_coef.write(0, 1); // sampleRatePresent = 0
    dup_v0_coef.write(0, 7); // downmixInstructionsCountV0 = 0
    dup_v0_coef.write(0, 1); // drcDescriptionBasicPresent = 0
    dup_v0_coef.write(2, 3); // drcCoefficientsUniDrcCountV0 = 2
    dup_v0_coef.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
    dup_v0_coef.write(1, 7); // baseChannelCount = 1
    dup_v0_coef.write(0, 1); // layoutSignalingPresent = 0
    for _ in 0..2 {
        dup_v0_coef.write(1, 4); // drcLocation = 1 (duplicate)
        dup_v0_coef.write(0, 1); // drcFrameSizePresent = 0
        dup_v0_coef.write(0, 6); // gainSetCount = 0
    }
    dup_v0_coef.write(0, 1); // uniDrcConfigExtPresent = 0
    expect_false!(validate_uni_drc_config(&dup_v0_coef.finish(), true, 2048));

    // Duplicate V1 drcLocation.
    let mut v1_dup = TestBitBuilder::new();
    v1_dup.write(0, 1); // downmixInstructionsV1Present = 0
    v1_dup.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1_dup.write(2, 3); // drcCoefficientsUniDrcCountV1 = 2
    for _ in 0..2 {
        v1_dup.write(1, 4); // drcLocation = 1 (duplicate)
        v1_dup.write(0, 1); // drcFrameSizePresent = 0
        v1_dup.write(0, 1); // leftPresent = 0
        v1_dup.write(0, 1); // rightPresent = 0
        v1_dup.write(0, 1); // shapeFiltersPresent = 0
        v1_dup.write(0, 6); // gainSequenceCount = 0
        v1_dup.write(0, 6); // gainSetCount = 0
    }
    v1_dup.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
    v1_dup.write(0, 1); // loudEqInstructionsPresent = 0
    v1_dup.write(0, 1); // eqPresent = 0
    let mut dup_v1_coef = TestBitBuilder::new();
    write_empty_v0_header(&mut dup_v1_coef, 1, true);
    write_config_extension(&mut dup_v1_coef, 2, &v1_dup);
    dup_v1_coef.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&dup_v1_coef.finish(), true, 2048));

    // Duplicate V0 downmixId.
    let mut dup_downmix = TestBitBuilder::new();
    dup_downmix.write(0, 1); // sampleRatePresent = 0
    dup_downmix.write(2, 7); // downmixInstructionsCountV0 = 2
    dup_downmix.write(0, 1); // drcDescriptionBasicPresent = 0
    dup_downmix.write(0, 3); // drcCoefficientsUniDrcCountV0 = 0
    dup_downmix.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
    dup_downmix.write(2, 7); // baseChannelCount = 2
    dup_downmix.write(0, 1); // layoutSignalingPresent = 0
    for _ in 0..2 {
        dup_downmix.write(1, 7); // downmixId = 1 (duplicate)
        dup_downmix.write(1, 7); // targetChannelCount = 1
        dup_downmix.write(1, 8); // targetLayout = 1
        dup_downmix.write(0, 1); // downmixCoefficientsPresent = 0
    }
    dup_downmix.write(0, 1); // uniDrcConfigExtPresent = 0
    expect_false!(validate_uni_drc_config(&dup_downmix.finish(), true, 2048));

    // Downmix with targetChannelCount = 0.
    let mut zero_target = TestBitBuilder::new();
    zero_target.write(0, 1); // sampleRatePresent = 0
    zero_target.write(1, 7); // downmixInstructionsCountV0 = 1
    zero_target.write(0, 1); // drcDescriptionBasicPresent = 0
    zero_target.write(0, 3); // drcCoefficientsUniDrcCountV0 = 0
    zero_target.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
    zero_target.write(2, 7); // baseChannelCount = 2
    zero_target.write(0, 1); // layoutSignalingPresent = 0
    zero_target.write(1, 7); // downmixId = 1
    zero_target.write(0, 7); // targetChannelCount = 0 (invalid)
    zero_target.write(1, 8); // targetLayout = 1
    zero_target.write(0, 1); // downmixCoefficientsPresent = 0
    zero_target.write(0, 1); // uniDrcConfigExtPresent = 0
    expect_false!(validate_uni_drc_config(&zero_target.finish(), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsTruncatedOrOverlongV1Extension)]
fn test_rejects_truncated_or_overlong_v1_extension() {
    // Missing loudEqInstructionsPresent and eqPresent (2 bits truncated).
    let mut truncated_v1 = TestBitBuilder::new();
    truncated_v1.write(0, 1); // downmixInstructionsV1Present = 0
    truncated_v1.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 0
    let mut b_trunc = TestBitBuilder::new();
    write_empty_v0_header(&mut b_trunc, 1, true);
    write_config_extension(&mut b_trunc, 2, &truncated_v1);
    b_trunc.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_trunc.finish(), true, 2048));

    // Extra trailing slack bits when both loudEqInstructionsPresent and
    // eqPresent are 0.
    let mut slack_v1 = TestBitBuilder::new();
    slack_v1.write(0, 1); // downmixInstructionsV1Present = 0
    slack_v1.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 0
    slack_v1.write(0, 1); // loudEqInstructionsPresent = 0
    slack_v1.write(0, 1); // eqPresent = 0
    slack_v1.write(0, 4); // unexpected trailing slack
    let mut b_slack = TestBitBuilder::new();
    write_empty_v0_header(&mut b_slack, 1, true);
    write_config_extension(&mut b_slack, 2, &slack_v1);
    b_slack.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_slack.finish(), true, 2048));

    // loudEqInstructionsPresent = 1 with loudEqInstructionsCount = 0 and
    // eqPresent = 0 is valid when ending exactly at ext_end_bit, and rejected
    // if trailing slack remains.
    let mut zero_loud_eq = TestBitBuilder::new();
    zero_loud_eq.write(0, 1); // downmixInstructionsV1Present = 0
    zero_loud_eq.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 0
    zero_loud_eq.write(1, 1); // loudEqInstructionsPresent = 1
    zero_loud_eq.write(0, 4); // loudEqInstructionsCount = 0
    zero_loud_eq.write(0, 1); // eqPresent = 0
    let mut b_zero_loud_eq = TestBitBuilder::new();
    write_empty_v0_header(&mut b_zero_loud_eq, 1, true);
    write_config_extension(&mut b_zero_loud_eq, 2, &zero_loud_eq);
    b_zero_loud_eq.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_true!(validate_uni_drc_config(&b_zero_loud_eq.finish(), true, 2048));

    zero_loud_eq.write(0, 4); // unexpected trailing slack
    let mut b_zero_loud_eq_slack = TestBitBuilder::new();
    write_empty_v0_header(&mut b_zero_loud_eq_slack, 1, true);
    write_config_extension(&mut b_zero_loud_eq_slack, 2, &zero_loud_eq);
    b_zero_loud_eq_slack.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_zero_loud_eq_slack.finish(), true, 2048));

    // Truncated 1-bit loudEqInstructionsCount (missing 3 bits of count +
    // eqPresent).
    let mut trunc_loud_eq_count = TestBitBuilder::new();
    trunc_loud_eq_count.write(0, 1); // downmixInstructionsV1Present = 0
    trunc_loud_eq_count.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present
                                     // = 0
    trunc_loud_eq_count.write(1, 1); // loudEqInstructionsPresent = 1
    trunc_loud_eq_count.write(0, 1); // truncated count (only 1 bit instead of
                                     // 4)
    let mut b_trunc_count = TestBitBuilder::new();
    write_empty_v0_header(&mut b_trunc_count, 1, true);
    write_config_extension(&mut b_trunc_count, 2, &trunc_loud_eq_count);
    b_trunc_count.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_trunc_count.finish(), true, 2048));

    // Non-zero loudEqInstructionsCount with no remaining payload bits.
    let mut empty_loud_eq_body = TestBitBuilder::new();
    empty_loud_eq_body.write(0, 1); // downmixInstructionsV1Present = 0
    empty_loud_eq_body.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present =
                                    // 0
    empty_loud_eq_body.write(1, 1); // loudEqInstructionsPresent = 1
    empty_loud_eq_body.write(1, 4); // loudEqInstructionsCount = 1
    let mut b_empty_loud_eq = TestBitBuilder::new();
    write_empty_v0_header(&mut b_empty_loud_eq, 1, true);
    write_config_extension(&mut b_empty_loud_eq, 2, &empty_loud_eq_body);
    b_empty_loud_eq.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_empty_loud_eq.finish(), true, 2048));

    // eqPresent = 1 with no remaining payload bits.
    let mut empty_eq_body = TestBitBuilder::new();
    empty_eq_body.write(0, 1); // downmixInstructionsV1Present = 0
    empty_eq_body.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 0
    empty_eq_body.write(0, 1); // loudEqInstructionsPresent = 0
    empty_eq_body.write(1, 1); // eqPresent = 1
    let mut b_empty_eq = TestBitBuilder::new();
    write_empty_v0_header(&mut b_empty_eq, 1, true);
    write_config_extension(&mut b_empty_eq, 2, &empty_eq_body);
    b_empty_eq.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_empty_eq.finish(), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsOutOfBoundsGainSetIndex)]
fn test_rejects_out_of_bounds_gain_set_index() {
    // V0 instruction referencing bsGainSetIndex = 2 (index 1) when only 1
    // gain set exists.
    let build_v0 = |bs_gain_set_idx: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        b.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        b.write(1, 4); // drcLocation = 1
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(1, 6); // gainSetCount = 1
        write_v0_gain_set(&mut b, 1);
        write_v0_instruction(&mut b, 1, 0x0001, None, &[bs_gain_set_idx]);
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_v0(1), true, 2048));
    expect_false!(validate_uni_drc_config(&build_v0(2), true, 2048));

    // V1 instruction referencing bsGainSetIndex = 2 (index 1) with
    // shapeFilterPresent = 0 when V1 coefficients have only 1 gain set.
    let build_v1 = |bs_gain_set_idx: u32| {
        let mut v1 = TestBitBuilder::new();
        v1.write(0, 1); // downmixInstructionsV1Present = 0
        v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
        v1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // drcFrameSizePresent = 0
        v1.write(0, 1); // leftPresent = 0
        v1.write(0, 1); // rightPresent = 0
        v1.write(0, 1); // shapeFiltersPresent = 0
        v1.write(1, 6); // gainSequenceCount = 1
        v1.write(1, 6); // gainSetCount = 1
        v1.write(0, 2); // gainCodingProfile = 0
        v1.write(0, 3); // interpolation, fullFrame, timeAlignment
        v1.write(0, 1); // timeDeltaMinPresent = 0
        v1.write(1, 4); // bandCount = 1
        v1.write(0, 1); // indexPresent = 0
        v1.write(0, 1); // drcCharacteristicPresent = 0
        v1.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
        v1.write(1, 6); // drcSetId = 1
        v1.write(1, 4); // drcSetComplexityLevel = 1
        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // downmixIdPresent = 0
        v1.write(1, 16); // drcSetEffect = night
        v1.write(0, 1); // limiterPeakTargetPresent = 0
        v1.write(0, 1); // drcSetTargetLoudnessPresent = 0
        v1.write(0, 1); // dependsOnDrcSetPresent = 0
        v1.write(0, 1); // noIndependentUse = 0
        v1.write(0, 1); // requiresEq = 0
        v1.write(bs_gain_set_idx, 6);
        v1.write(0, 1); // repeat = 0
        v1.write(0, 5); // targetLeft, targetRight, scaling, offset, shapeFilter
                        // = 0
        v1.write(0, 1); // loudEqInstructionsPresent = 0
        v1.write(0, 1); // eqPresent = 0

        let mut b = TestBitBuilder::new();
        write_empty_v0_header(&mut b, 1, true);
        write_config_extension(&mut b, 2, &v1);
        b.write(0, 4); // UNIDRCCONFEXT_TERM
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_v1(1), true, 2048));
    expect_false!(validate_uni_drc_config(&build_v1(2), true, 2048));

    // Ducking instruction referencing out-of-bounds bsGainSetIndex = 2.
    let mut duck_oob = TestBitBuilder::new();
    duck_oob.write(0, 1); // sampleRatePresent = 0
    duck_oob.write(0, 7); // downmixInstructionsCountV0 = 0
    duck_oob.write(0, 1); // drcDescriptionBasicPresent = 0
    duck_oob.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    duck_oob.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
    duck_oob.write(1, 7); // baseChannelCount = 1
    duck_oob.write(0, 1); // layoutSignalingPresent = 0
    duck_oob.write(1, 4); // drcLocation = 1
    duck_oob.write(0, 1); // drcFrameSizePresent = 0
    duck_oob.write(1, 6); // gainSetCount = 1
    write_v0_gain_set(&mut duck_oob, 1);
    duck_oob.write(1, 6); // drcSetId = 1
    duck_oob.write(1, 4); // drcLocation = 1
    duck_oob.write(0, 7); // downmixId = 0
    duck_oob.write(0, 1); // additionalDownmixIdPresent = 0
    duck_oob.write(0x0400, 16); // EB_DUCK_OTHER
    duck_oob.write(0, 1); // targetLoudnessPresent = 0
    duck_oob.write(0, 1); // dependsOnDrcSetPresent = 0
    duck_oob.write(0, 1); // noIndependentUse = 0
    duck_oob.write(2, 6); // bsGainSetIndex = 2 (out of bounds)
    duck_oob.write(0, 1); // duckingScalingPresent = 0
    duck_oob.write(0, 1); // repeatParameters = 0
    duck_oob.write(0, 1); // uniDrcConfigExtPresent = 0
    expect_false!(validate_uni_drc_config(&duck_oob.finish(), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsCrossVersionAndSameVersionDrcDuplicates)]
fn test_rejects_cross_version_and_same_version_drc_duplicates() {
    let write_v1_instruction = |v1: &mut TestBitBuilder,
                                drc_set_id: u32,
                                effect: u32,
                                depends_on: Option<u32>,
                                bs_gain_set_idx: u32,
                                band_count: u32| {
        v1.write(drc_set_id, 6);
        v1.write(1, 4); // drcSetComplexityLevel = 1
        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // downmixIdPresent = 0
        v1.write(effect, 16);
        v1.write(0, 1); // limiterPeakTargetPresent = 0
        v1.write(0, 1); // drcSetTargetLoudnessPresent = 0
        if let Some(dep) = depends_on {
            v1.write(1, 1);
            v1.write(dep, 6);
        } else {
            v1.write(0, 1);
            v1.write(0, 1); // noIndependentUse = 0
        }
        v1.write(0, 1); // requiresEq = 0
        v1.write(bs_gain_set_idx, 6);
        v1.write(0, 1); // repeat = 0
        if bs_gain_set_idx > 0 {
            for _ in 0..band_count {
                v1.write(0, 4); // targetLeft, targetRight, scaling, offset = 0
            }
            if band_count == 1 {
                v1.write(0, 1); // shapeFilterPresent = 0
            }
        }
    };

    // Invalid: V1 instruction reusing V0's drcSetId (crbug.com/600683143).
    let mut v1_override_fade = TestBitBuilder::new();
    v1_override_fade.write(0, 1); // downmixInstructionsV1Present = 0
    v1_override_fade.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1_override_fade.write(0, 3); // drcCoefficientsUniDrcCountV1 = 0
    v1_override_fade.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
    write_v1_instruction(&mut v1_override_fade, 1, 0x0200, None, 2, 2);
    v1_override_fade.write(0, 1); // loudEqInstructionsPresent = 0
    v1_override_fade.write(0, 1); // eqPresent = 0

    let mut b_override_fade = TestBitBuilder::new();
    b_override_fade.write(0, 1); // sampleRatePresent = 0
    b_override_fade.write(0, 7); // downmixInstructionsCountV0 = 0
    b_override_fade.write(0, 1); // drcDescriptionBasicPresent = 0
    b_override_fade.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    b_override_fade.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
    b_override_fade.write(1, 7); // baseChannelCount = 1
    b_override_fade.write(0, 1); // layoutSignalingPresent = 0
    b_override_fade.write(1, 4); // drcLocation = 1
    b_override_fade.write(0, 1); // drcFrameSizePresent = 0
    b_override_fade.write(2, 6); // gainSetCount = 2
    write_v0_gain_set(&mut b_override_fade, 1);
    write_v0_gain_set(&mut b_override_fade, 2);
    write_v0_instruction(&mut b_override_fade, 1, 0x0200, None, &[2]);
    b_override_fade.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut b_override_fade, 2, &v1_override_fade);
    b_override_fade.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_override_fade.finish(), true, 2048));

    // Invalid: V0 set hidden behind same-drcSetId V1 no-op instruction paired
    // with V1 multi-band coefficients at the same drcLocation
    // (crbug.com/600683143 M1).
    let mut v1_m1 = TestBitBuilder::new();
    v1_m1.write(0, 1); // downmixInstructionsV1Present = 0
    v1_m1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1_m1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
    v1_m1.write(1, 4); // drcLocation = 1 (reuses V0 drcLocation)
    v1_m1.write(0, 1); // drcFrameSizePresent = 0
    v1_m1.write(0, 1); // leftPresent = 0
    v1_m1.write(0, 1); // rightPresent = 0
    v1_m1.write(0, 1); // shapeFiltersPresent = 0
    v1_m1.write(16, 6); // gainSequenceCount = 16
    v1_m1.write(4, 6); // gainSetCount = 4 (4x4 = 16 elements > 12)
    for _ in 0..4 {
        v1_m1.write(0, 2); // gainCodingProfile = 0
        v1_m1.write(0, 3); // interpolation, fullFrame, timeAlignment
        v1_m1.write(0, 1); // timeDeltaMinPresent = 0
        v1_m1.write(4, 4); // bandCount = 4
        v1_m1.write(0, 1); // drcBandType = 0 (subband)
        for _ in 0..4 {
            v1_m1.write(0, 1); // indexPresent = 0
            v1_m1.write(0, 1); // drcCharacteristicPresent = 0
        }
        for _ in 1..4 {
            v1_m1.write(0, 10); // startSubBandIndex
        }
    }
    v1_m1.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
    write_v1_instruction(&mut v1_m1, 1, 0x0001, None, 0, 0);
    v1_m1.write(0, 1); // loudEqInstructionsPresent = 0
    v1_m1.write(0, 1); // eqPresent = 0

    let mut b_m1 = TestBitBuilder::new();
    b_m1.write(0, 1); // sampleRatePresent = 0
    b_m1.write(0, 7); // downmixInstructionsCountV0 = 0
    b_m1.write(0, 1); // drcDescriptionBasicPresent = 0
    b_m1.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    b_m1.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
    b_m1.write(4, 7); // baseChannelCount = 4
    b_m1.write(0, 1); // layoutSignalingPresent = 0
    b_m1.write(1, 4); // drcLocation = 1
    b_m1.write(0, 1); // drcFrameSizePresent = 0
    b_m1.write(4, 6); // gainSetCount = 4 (4x1 = 4 elements in V0)
    for _ in 0..4 {
        write_v0_gain_set(&mut b_m1, 1);
    }
    write_v0_instruction(&mut b_m1, 1, 0x0001, None, &[1, 2, 3, 4]);
    b_m1.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut b_m1, 2, &v1_m1);
    b_m1.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_m1.finish(), true, 2048));

    // Invalid: V0 multi-band main set hidden behind V1 no-op alongside a
    // V1-only multi-band fade set (crbug.com/600683143 M2).
    let mut v1_m2 = TestBitBuilder::new();
    v1_m2.write(0, 1); // downmixInstructionsV1Present = 0
    v1_m2.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1_m2.write(0, 3); // drcCoefficientsUniDrcCountV1 = 0
    v1_m2.write(2, 6); // drcInstructionsUniDrcCountV1 = 2
    write_v1_instruction(&mut v1_m2, 1, 0x0001, None, 0, 0);
    write_v1_instruction(&mut v1_m2, 2, 0x0200, None, 1, 4);
    v1_m2.write(0, 1); // loudEqInstructionsPresent = 0
    v1_m2.write(0, 1); // eqPresent = 0

    let mut b_m2 = TestBitBuilder::new();
    b_m2.write(0, 1); // sampleRatePresent = 0
    b_m2.write(0, 7); // downmixInstructionsCountV0 = 0
    b_m2.write(0, 1); // drcDescriptionBasicPresent = 0
    b_m2.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    b_m2.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
    b_m2.write(1, 7); // baseChannelCount = 1
    b_m2.write(0, 1); // layoutSignalingPresent = 0
    b_m2.write(1, 4); // drcLocation = 1
    b_m2.write(0, 1); // drcFrameSizePresent = 0
    b_m2.write(1, 6); // gainSetCount = 1 (4 bands)
    write_v0_gain_set(&mut b_m2, 4);
    write_v0_instruction(&mut b_m2, 1, 0x0001, None, &[1]);
    b_m2.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut b_m2, 2, &v1_m2);
    b_m2.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_m2.finish(), true, 2048));

    // Invalid: V0 instructions combined with V1 coefficients/instructions
    // section even with 0 V1 instructions and trailing eqPresent bytes
    // (FDK-AAC reads extra V1 instructions from the tail; crbug.com/600683143).
    let mut v1_empty_with_tail = TestBitBuilder::new();
    v1_empty_with_tail.write(0, 1); // downmixInstructionsV1Present = 0
    v1_empty_with_tail.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present =
                                    // 1
    v1_empty_with_tail.write(0, 3); // drcCoefficientsUniDrcCountV1 = 0
    v1_empty_with_tail.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
    v1_empty_with_tail.write(0, 1); // loudEqInstructionsPresent = 0
    v1_empty_with_tail.write(1, 1); // eqPresent = 1
    v1_empty_with_tail.write(0, 16); // opaque tail bytes

    let mut b_mixed_v0_v1 = TestBitBuilder::new();
    b_mixed_v0_v1.write(0, 1); // sampleRatePresent = 0
    b_mixed_v0_v1.write(0, 7); // downmixInstructionsCountV0 = 0
    b_mixed_v0_v1.write(0, 1); // drcDescriptionBasicPresent = 0
    b_mixed_v0_v1.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    b_mixed_v0_v1.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
    b_mixed_v0_v1.write(1, 7); // baseChannelCount = 1
    b_mixed_v0_v1.write(0, 1); // layoutSignalingPresent = 0
    b_mixed_v0_v1.write(1, 4); // drcLocation = 1
    b_mixed_v0_v1.write(0, 1); // drcFrameSizePresent = 0
    b_mixed_v0_v1.write(1, 6); // gainSetCount = 1
    write_v0_gain_set(&mut b_mixed_v0_v1, 1);
    write_v0_instruction(&mut b_mixed_v0_v1, 1, 0x0001, None, &[1]);
    b_mixed_v0_v1.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut b_mixed_v0_v1, 2, &v1_empty_with_tail);
    b_mixed_v0_v1.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_mixed_v0_v1.finish(), true, 2048));

    // Invalid: V0 and V1 coefficient blocks sharing the same drcLocation even
    // when there are no V0 instructions (crbug.com/600683143 M3).
    let mut v1_dup_loc = TestBitBuilder::new();
    v1_dup_loc.write(0, 1); // downmixInstructionsV1Present = 0
    v1_dup_loc.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1_dup_loc.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
    v1_dup_loc.write(1, 4); // drcLocation = 1 (reuses V0 drcLocation)
    v1_dup_loc.write(0, 1); // drcFrameSizePresent = 0
    v1_dup_loc.write(0, 1); // leftPresent = 0
    v1_dup_loc.write(0, 1); // rightPresent = 0
    v1_dup_loc.write(0, 1); // shapeFiltersPresent = 0
    v1_dup_loc.write(1, 6); // gainSequenceCount = 1
    v1_dup_loc.write(1, 6); // gainSetCount = 1
    v1_dup_loc.write(0, 2); // gainCodingProfile = 0
    v1_dup_loc.write(0, 3); // interpolation, fullFrame, timeAlignment
    v1_dup_loc.write(0, 1); // timeDeltaMinPresent = 0
    v1_dup_loc.write(1, 4); // bandCount = 1
    v1_dup_loc.write(0, 1); // indexPresent = 0
    v1_dup_loc.write(0, 1); // drcCharacteristicPresent = 0
    v1_dup_loc.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
    write_v1_instruction(&mut v1_dup_loc, 1, 0x0001, None, 1, 1);
    v1_dup_loc.write(0, 1); // loudEqInstructionsPresent = 0
    v1_dup_loc.write(0, 1); // eqPresent = 0

    let mut b_dup_loc = TestBitBuilder::new();
    b_dup_loc.write(0, 1); // sampleRatePresent = 0
    b_dup_loc.write(0, 7); // downmixInstructionsCountV0 = 0
    b_dup_loc.write(0, 1); // drcDescriptionBasicPresent = 0
    b_dup_loc.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    b_dup_loc.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
    b_dup_loc.write(1, 7); // baseChannelCount = 1
    b_dup_loc.write(0, 1); // layoutSignalingPresent = 0
    b_dup_loc.write(1, 4); // drcLocation = 1
    b_dup_loc.write(0, 1); // drcFrameSizePresent = 0
    b_dup_loc.write(1, 6); // gainSetCount = 1
    write_v0_gain_set(&mut b_dup_loc, 4);
    b_dup_loc.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut b_dup_loc, 2, &v1_dup_loc);
    b_dup_loc.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_dup_loc.finish(), true, 2048));

    // Invalid: V0 and V1 downmix instructions sharing the same downmixId.
    let mut v1_dup_dmx = TestBitBuilder::new();
    v1_dup_dmx.write(1, 1); // downmixInstructionsV1Present = 1
    v1_dup_dmx.write(1, 7); // downmixInstructionsCountV1 = 1
    v1_dup_dmx.write(1, 7); // downmixId = 1 (reuses V0 downmixId)
    v1_dup_dmx.write(1, 7); // targetChannelCount = 1
    v1_dup_dmx.write(1, 8); // targetLayout = 1
    v1_dup_dmx.write(0, 1); // downmixCoefficientsPresent = 0
    v1_dup_dmx.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 0
    v1_dup_dmx.write(0, 1); // loudEqInstructionsPresent = 0
    v1_dup_dmx.write(0, 1); // eqPresent = 0

    let mut b_dup_dmx = TestBitBuilder::new();
    b_dup_dmx.write(0, 1); // sampleRatePresent = 0
    b_dup_dmx.write(1, 7); // downmixInstructionsCountV0 = 1
    b_dup_dmx.write(0, 1); // drcDescriptionBasicPresent = 0
    b_dup_dmx.write(0, 3); // drcCoefficientsUniDrcCountV0 = 0
    b_dup_dmx.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
    b_dup_dmx.write(2, 7); // baseChannelCount = 2
    b_dup_dmx.write(0, 1); // layoutSignalingPresent = 0
    b_dup_dmx.write(1, 7); // downmixId = 1
    b_dup_dmx.write(1, 7); // targetChannelCount = 1
    b_dup_dmx.write(1, 8); // targetLayout = 1
    b_dup_dmx.write(0, 1); // downmixCoefficientsPresent = 0
    b_dup_dmx.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut b_dup_dmx, 2, &v1_dup_dmx);
    b_dup_dmx.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_dup_dmx.finish(), true, 2048));

    // Invalid: self-dependent V0 instruction with a benign V1 override.
    let mut v1_benign = TestBitBuilder::new();
    v1_benign.write(0, 1); // downmixInstructionsV1Present = 0
    v1_benign.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1_benign.write(0, 3); // drcCoefficientsUniDrcCountV1 = 0
    v1_benign.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
    write_v1_instruction(&mut v1_benign, 1, 0x0001, None, 1, 1);
    v1_benign.write(0, 1); // loudEqInstructionsPresent = 0
    v1_benign.write(0, 1); // eqPresent = 0

    let mut b_hidden_v0_bug = TestBitBuilder::new();
    b_hidden_v0_bug.write(0, 1); // sampleRatePresent = 0
    b_hidden_v0_bug.write(0, 7); // downmixInstructionsCountV0 = 0
    b_hidden_v0_bug.write(0, 1); // drcDescriptionBasicPresent = 0
    b_hidden_v0_bug.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    b_hidden_v0_bug.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
    b_hidden_v0_bug.write(1, 7); // baseChannelCount = 1
    b_hidden_v0_bug.write(0, 1); // layoutSignalingPresent = 0
    b_hidden_v0_bug.write(1, 4); // drcLocation = 1
    b_hidden_v0_bug.write(0, 1); // drcFrameSizePresent = 0
    b_hidden_v0_bug.write(1, 6); // gainSetCount = 1
    write_v0_gain_set(&mut b_hidden_v0_bug, 1);
    write_v0_instruction(&mut b_hidden_v0_bug, 1, 0x0001, Some(1), &[1]);
    b_hidden_v0_bug.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut b_hidden_v0_bug, 2, &v1_benign);
    b_hidden_v0_bug.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_hidden_v0_bug.finish(), true, 2048));

    // Invalid: duplicate drcSetId within V0.
    let mut dup_v0_inst = TestBitBuilder::new();
    dup_v0_inst.write(0, 1); // sampleRatePresent = 0
    dup_v0_inst.write(0, 7); // downmixInstructionsCountV0 = 0
    dup_v0_inst.write(0, 1); // drcDescriptionBasicPresent = 0
    dup_v0_inst.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    dup_v0_inst.write(2, 6); // drcInstructionsUniDrcCountV0 = 2
    dup_v0_inst.write(1, 7); // baseChannelCount = 1
    dup_v0_inst.write(0, 1); // layoutSignalingPresent = 0
    dup_v0_inst.write(1, 4); // drcLocation = 1
    dup_v0_inst.write(0, 1); // drcFrameSizePresent = 0
    dup_v0_inst.write(1, 6); // gainSetCount = 1
    write_v0_gain_set(&mut dup_v0_inst, 1);
    write_v0_instruction(&mut dup_v0_inst, 1, 0x0001, None, &[1]);
    write_v0_instruction(&mut dup_v0_inst, 1, 0x0002, None, &[1]);
    dup_v0_inst.write(0, 1); // uniDrcConfigExtPresent = 0
    expect_false!(validate_uni_drc_config(&dup_v0_inst.finish(), true, 2048));

    // Invalid: duplicate drcSetId within V1.
    let mut dup_v1_ext = TestBitBuilder::new();
    dup_v1_ext.write(0, 1); // downmixInstructionsV1Present = 0
    dup_v1_ext.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    dup_v1_ext.write(0, 3); // drcCoefficientsUniDrcCountV1 = 0
    dup_v1_ext.write(2, 6); // drcInstructionsUniDrcCountV1 = 2
    write_v1_instruction(&mut dup_v1_ext, 1, 0x0001, None, 1, 1);
    write_v1_instruction(&mut dup_v1_ext, 1, 0x0002, None, 1, 1);
    dup_v1_ext.write(0, 1); // loudEqInstructionsPresent = 0
    dup_v1_ext.write(0, 1); // eqPresent = 0

    let mut dup_v1_inst = TestBitBuilder::new();
    dup_v1_inst.write(0, 1); // sampleRatePresent = 0
    dup_v1_inst.write(0, 7); // downmixInstructionsCountV0 = 0
    dup_v1_inst.write(0, 1); // drcDescriptionBasicPresent = 0
    dup_v1_inst.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
    dup_v1_inst.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
    dup_v1_inst.write(1, 7); // baseChannelCount = 1
    dup_v1_inst.write(0, 1); // layoutSignalingPresent = 0
    dup_v1_inst.write(1, 4); // drcLocation = 1
    dup_v1_inst.write(0, 1); // drcFrameSizePresent = 0
    dup_v1_inst.write(1, 6); // gainSetCount = 1
    write_v0_gain_set(&mut dup_v1_inst, 1);
    dup_v1_inst.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut dup_v1_inst, 2, &dup_v1_ext);
    dup_v1_inst.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&dup_v1_inst.finish(), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsOutOfBoundsV1GainSequenceIndex)]
fn test_rejects_out_of_bounds_v1_gain_sequence_index() {
    let build_v1_seq =
        |gain_seq_count: u32, coding_profile: u32, band_count: u32, explicit_idx: Option<u32>| {
            let mut v1 = TestBitBuilder::new();
            v1.write(0, 1); // downmixInstructionsV1Present = 0
            v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
            v1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
            v1.write(1, 4); // drcLocation = 1
            v1.write(0, 1); // drcFrameSizePresent = 0
            v1.write(0, 1); // leftPresent = 0
            v1.write(0, 1); // rightPresent = 0
            v1.write(0, 1); // shapeFiltersPresent = 0
            v1.write(gain_seq_count, 6);
            v1.write(1, 6); // gainSetCount = 1
            v1.write(coding_profile, 2);
            v1.write(0, 3); // interpolation, fullFrame, timeAlignment
            v1.write(0, 1); // timeDeltaMinPresent = 0
            if coding_profile != 3 {
                v1.write(band_count, 4);
                if band_count > 1 {
                    v1.write(0, 1); // drcBandType = 0 (subband)
                }
                for _ in 0..band_count {
                    if let Some(idx) = explicit_idx {
                        v1.write(1, 1); // indexPresent = 1
                        v1.write(idx, 6); // bsIndex
                    } else {
                        v1.write(0, 1); // indexPresent = 0 (auto-increment)
                    }
                    v1.write(0, 1); // drcCharacteristicPresent = 0
                }
                for _ in 1..band_count {
                    v1.write(0, 10); // startSubBandIndex
                }
            }
            v1.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
            v1.write(0, 1); // loudEqInstructionsPresent = 0
            v1.write(0, 1); // eqPresent = 0

            let mut b = TestBitBuilder::new();
            write_empty_v0_header(&mut b, 1, true);
            write_config_extension(&mut b, 2, &v1);
            b.write(0, 4); // UNIDRCCONFEXT_TERM
            b.finish()
        };

    // Explicit bsIndex == gainSequenceCount is out of bounds.
    expect_true!(validate_uni_drc_config(&build_v1_seq(1, 0, 1, Some(0)), true, 2048));
    expect_false!(validate_uni_drc_config(&build_v1_seq(1, 0, 1, Some(1)), true, 2048));

    // Auto-incrementing past gainSequenceCount on a 2-band gain set is
    // rejected.
    expect_true!(validate_uni_drc_config(&build_v1_seq(2, 0, 2, None), true, 2048));
    expect_false!(validate_uni_drc_config(&build_v1_seq(1, 0, 2, None), true, 2048));

    // Constant coding profile consumes 1 gain sequence index.
    expect_true!(validate_uni_drc_config(&build_v1_seq(1, 3, 1, None), true, 2048));
    expect_false!(validate_uni_drc_config(&build_v1_seq(0, 3, 1, None), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsUndefinedDownmixId)]
fn test_rejects_undefined_downmix_id() {
    let build = |include_downmix: bool| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(u32::from(include_downmix), 7); // downmixInstructionsCountV0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        b.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
        b.write(2, 7); // baseChannelCount = 2
        b.write(0, 1); // layoutSignalingPresent = 0
        if include_downmix {
            b.write(1, 7); // downmixId = 1
            b.write(1, 7); // targetChannelCount = 1
            b.write(1, 8); // targetLayout = 1
            b.write(0, 1); // downmixCoefficientsPresent = 0
        }
        b.write(1, 4); // drcLocation = 1
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(1, 6); // gainSetCount = 1
        write_v0_gain_set(&mut b, 1);
        // Instruction targeting downmixId = 1 (1 channel).
        b.write(1, 6); // drcSetId = 1
        b.write(1, 4); // drcLocation = 1
        b.write(1, 7); // downmixId = 1
        b.write(0, 1); // additionalDownmixIdPresent = 0
        b.write(1, 16); // drcSetEffect = night
        b.write(0, 1); // limiterPeakTargetPresent = 0
        b.write(0, 1); // targetLoudnessPresent = 0
        b.write(0, 1); // dependsOnDrcSetPresent = 0
        b.write(0, 1); // noIndependentUse = 0
        b.write(1, 6); // ch0 bsGainSetIndex = 1
        b.write(0, 1); // repeat = 0
        b.write(0, 2); // scaling, offset = 0
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };

    expect_true!(validate_uni_drc_config(&build(true), true, 2048));
    expect_false!(validate_uni_drc_config(&build(false), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsExcessCombinedGainElementsAndActiveSets)]
fn test_rejects_excess_combined_gain_elements_and_active_sets() {
    // Helper that builds a V0 config with 1-band gain sets (1..=base_channels)
    // and the given standard + optional ducking instructions.
    let build = |base_channels: u32,
                 std_insts: &[(u32, u32, Option<u32>, u32)],
                 ducking_groups: Option<u32>| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        let inst_count = std_insts.len() as u32 + u32::from(ducking_groups.is_some());
        b.write(inst_count, 6);
        b.write(base_channels, 7);
        b.write(0, 1); // layoutSignalingPresent = 0
        b.write(1, 4); // drcLocation = 1
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(base_channels, 6); // gainSetCount = base_channels (1-band each)
        for _ in 0..base_channels {
            write_v0_gain_set(&mut b, 1);
        }
        for &(id, effect, dep, active_channels) in std_insts {
            let mut ch_sets = Vec::with_capacity(base_channels as usize);
            for ch in 0..base_channels {
                ch_sets.push(if ch < active_channels { ch + 1 } else { 0 });
            }
            write_v0_instruction(&mut b, id, effect, dep, &ch_sets);
        }
        if let Some(groups) = ducking_groups {
            // EB_DUCK_SELF instruction with `groups` distinct channel groups.
            b.write(60, 6); // drcSetId = 60
            b.write(1, 4); // drcLocation = 1
            b.write(0, 7); // downmixId = 0
            b.write(0, 1); // additionalDownmixIdPresent = 0
            b.write(0x0800, 16); // EB_DUCK_SELF
            b.write(0, 1); // targetLoudnessPresent = 0
            b.write(0, 1); // dependsOnDrcSetPresent = 0
            b.write(0, 1); // noIndependentUse = 0
            for ch in 0..base_channels {
                b.write(if ch < groups { ch + 1 } else { 0 }, 6);
                b.write(0, 1); // duckingScalingPresent = 0
                b.write(0, 1); // repeatParameters = 0
            }
        }
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };

    // Valid: mutually exclusive main presets (8 + 8 are never active together).
    expect_true!(validate_uni_drc_config(
        &build(8, &[(1, 0x0001, None, 8), (2, 0x0002, None, 8)], None),
        true,
        2048,
    ));

    // Main (6) + Dependent (4) + Fade (2) = 12 (at limit) vs Fade (3) = 13.
    expect_true!(validate_uni_drc_config(
        &build(6, &[(1, 0x0001, None, 4), (2, 0x0002, Some(1), 6), (3, 0x0200, None, 2)], None),
        true,
        2048,
    ));
    expect_false!(validate_uni_drc_config(
        &build(6, &[(1, 0x0001, None, 4), (2, 0x0002, Some(1), 6), (3, 0x0200, None, 3)], None),
        true,
        2048,
    ));

    // Main (6) + Fade (4) + Ducking (2) = 12 (at limit) vs Ducking (3) = 13.
    expect_true!(validate_uni_drc_config(
        &build(6, &[(1, 0x0001, None, 6), (2, 0x0200, None, 4)], Some(2)),
        true,
        2048,
    ));
    expect_false!(validate_uni_drc_config(
        &build(6, &[(1, 0x0001, None, 6), (2, 0x0200, None, 4)], Some(3)),
        true,
        2048,
    ));

    // Pure Fade (8) + Ducking (5) = 13 (> 12 limit) even with no main set.
    expect_false!(
        validate_uni_drc_config(&build(8, &[(1, 0x0200, None, 8)], Some(5)), true, 2048,)
    );

    // Fade set with a non-fade effect bit (7 elements) can be selected as both
    // main and fade simultaneously (7 + 7 = 14 > 12).
    expect_false!(validate_uni_drc_config(&build(7, &[(1, 0x0201, None, 7)], None), true, 2048,));

    // Dependent + Fade + Ducking coexisting allows 4 simultaneous DRC sets
    // (> 3 limit), even when total gain elements are small.
    expect_false!(validate_uni_drc_config(
        &build(2, &[(1, 0x0001, None, 1), (2, 0x0002, Some(1), 1), (3, 0x0200, None, 1)], Some(1)),
        true,
        2048,
    ));

    // Fade set depending on another DRC set is rejected.
    expect_false!(validate_uni_drc_config(
        &build(2, &[(1, 0x0001, None, 1), (2, 0x0200, Some(1), 1)], None),
        true,
        2048,
    ));

    // Main set depending on a fade or ducking set is rejected.
    expect_false!(validate_uni_drc_config(
        &build(2, &[(1, 0x0200, None, 1), (2, 0x0001, Some(1), 1)], None),
        true,
        2048,
    ));
    expect_false!(validate_uni_drc_config(
        &build(2, &[(1, 0x0001, Some(60), 1)], Some(1)),
        true,
        2048,
    ));
}

#[gtest(UniDrcConfigTest, RejectsGainSetIndexAboveLimitAndMissingCoefficients)]
fn test_rejects_gain_set_index_above_limit_and_missing_coefficients() {
    // 12 gain sets declared: bsGainSetIndex = 12 (index 11) is valid, while
    // bsGainSetIndex = 13 (index 12) exceeds the 12-entry gain set limit.
    let build_12_gain_sets = |bs_gain_set_idx: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        b.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        b.write(1, 4); // drcLocation = 1
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(12, 6); // gainSetCount = 12
        for _ in 0..12 {
            write_v0_gain_set(&mut b, 1);
        }
        write_v0_instruction(&mut b, 1, 0x0001, None, &[bs_gain_set_idx]);
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_12_gain_sets(12), true, 2048));
    expect_false!(validate_uni_drc_config(&build_12_gain_sets(13), true, 2048));

    // V0 instruction referencing a gain set when no matching coefficients
    // block exists is rejected, while a no-op instruction (bsGainSetIndex = 0)
    // is still allowed.
    let build_v0_no_coef = |bs_gain_set_idx: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(0, 3); // drcCoefficientsUniDrcCountV0 = 0
        b.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        write_v0_instruction(&mut b, 1, 0x0001, None, &[bs_gain_set_idx]);
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_v0_no_coef(0), true, 2048));
    expect_false!(validate_uni_drc_config(&build_v0_no_coef(1), true, 2048));

    // V1 instruction referencing a gain set with shapeFilterPresent = 0 and no
    // matching coefficients block is also rejected.
    let mut v1_no_coef = TestBitBuilder::new();
    v1_no_coef.write(0, 1); // downmixInstructionsV1Present = 0
    v1_no_coef.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1_no_coef.write(0, 3); // drcCoefficientsUniDrcCountV1 = 0
    v1_no_coef.write(1, 6); // drcInstructionsUniDrcCountV1 = 1
    v1_no_coef.write(1, 6); // drcSetId = 1
    v1_no_coef.write(1, 4); // drcSetComplexityLevel = 1
    v1_no_coef.write(1, 4); // drcLocation = 1
    v1_no_coef.write(0, 1); // downmixIdPresent = 0
    v1_no_coef.write(1, 16); // drcSetEffect = night
    v1_no_coef.write(0, 1); // limiterPeakTargetPresent = 0
    v1_no_coef.write(0, 1); // drcSetTargetLoudnessPresent = 0
    v1_no_coef.write(0, 1); // dependsOnDrcSetPresent = 0
    v1_no_coef.write(0, 1); // noIndependentUse = 0
    v1_no_coef.write(0, 1); // requiresEq = 0
    v1_no_coef.write(1, 6); // ch0 bsGainSetIndex = 1
    v1_no_coef.write(0, 1); // repeat = 0
    v1_no_coef.write(0, 5); // targetLeft, targetRight, scaling, offset,
                            // shapeFilter = 0
    v1_no_coef.write(0, 1); // loudEqInstructionsPresent = 0
    v1_no_coef.write(0, 1); // eqPresent = 0
    let mut b_v1_no_coef = TestBitBuilder::new();
    write_empty_v0_header(&mut b_v1_no_coef, 1, true);
    write_config_extension(&mut b_v1_no_coef, 2, &v1_no_coef);
    b_v1_no_coef.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_v1_no_coef.finish(), true, 2048));

    // V0 instruction referencing a drcLocation that only has V1 coefficients
    // is rejected so V0-only decoders cannot hit missing coefficients.
    let mut v1_only_coef = TestBitBuilder::new();
    v1_only_coef.write(0, 1); // downmixInstructionsV1Present = 0
    v1_only_coef.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
    v1_only_coef.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
    v1_only_coef.write(1, 4); // drcLocation = 1
    v1_only_coef.write(0, 1); // drcFrameSizePresent = 0
    v1_only_coef.write(0, 1); // leftPresent = 0
    v1_only_coef.write(0, 1); // rightPresent = 0
    v1_only_coef.write(0, 1); // shapeFiltersPresent = 0
    v1_only_coef.write(1, 6); // gainSequenceCount = 1
    v1_only_coef.write(1, 6); // gainSetCount = 1
    v1_only_coef.write(0, 2); // gainCodingProfile = 0
    v1_only_coef.write(0, 3); // interpolation, fullFrame, timeAlignment
    v1_only_coef.write(0, 1); // timeDeltaMinPresent = 0
    v1_only_coef.write(1, 4); // bandCount = 1
    v1_only_coef.write(0, 1); // indexPresent = 0
    v1_only_coef.write(0, 1); // drcCharacteristicPresent = 0
    v1_only_coef.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
    v1_only_coef.write(0, 1); // loudEqInstructionsPresent = 0
    v1_only_coef.write(0, 1); // eqPresent = 0
    let mut b_v0_needs_v1_coef = TestBitBuilder::new();
    b_v0_needs_v1_coef.write(0, 1); // sampleRatePresent = 0
    b_v0_needs_v1_coef.write(0, 7); // downmixInstructionsCountV0 = 0
    b_v0_needs_v1_coef.write(0, 1); // drcDescriptionBasicPresent = 0
    b_v0_needs_v1_coef.write(0, 3); // drcCoefficientsUniDrcCountV0 = 0
    b_v0_needs_v1_coef.write(1, 6); // drcInstructionsUniDrcCountV0 = 1
    b_v0_needs_v1_coef.write(1, 7); // baseChannelCount = 1
    b_v0_needs_v1_coef.write(0, 1); // layoutSignalingPresent = 0
    write_v0_instruction(&mut b_v0_needs_v1_coef, 1, 0x0001, None, &[1]);
    b_v0_needs_v1_coef.write(1, 1); // uniDrcConfigExtPresent = 1
    write_config_extension(&mut b_v0_needs_v1_coef, 2, &v1_only_coef);
    b_v0_needs_v1_coef.write(0, 4); // UNIDRCCONFEXT_TERM
    expect_false!(validate_uni_drc_config(&b_v0_needs_v1_coef.finish(), true, 2048));
}

#[gtest(UniDrcConfigTest, RejectsTimeDeltaMinExceedingFrameSize)]
fn test_rejects_time_delta_min_exceeding_frame_size() {
    let build_v0 = |coding_profile: u32, bs_time_delta_min: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        b.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        b.write(1, 4); // drcLocation = 1
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(1, 6); // gainSetCount = 1
        b.write(coding_profile, 2);
        b.write(0, 3); // interpolation, fullFrame, timeAlignment
        b.write(1, 1); // timeDeltaMinPresent = 1
        b.write(bs_time_delta_min, 11);
        if coding_profile != 3 {
            b.write(1, 4); // bandCount = 1
            b.write(0, 7); // drcCharacteristic = 0
        }
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };

    // timeDeltaMin = bsTimeDeltaMin + 1 must not exceed usac_frame_size.
    expect_true!(validate_uni_drc_config(&build_v0(0, 1023), false, 1024));
    expect_false!(validate_uni_drc_config(&build_v0(0, 1024), false, 1024));
    expect_true!(validate_uni_drc_config(&build_v0(0, 767), false, 768));
    expect_false!(validate_uni_drc_config(&build_v0(0, 768), false, 768));
    expect_true!(validate_uni_drc_config(&build_v0(0, 2047), true, 2048));
    expect_false!(validate_uni_drc_config(&build_v0(3, 1024), false, 1024));

    // Same boundary in a V1 coefficient block.
    let build_v1 = |bs_time_delta_min: u32| {
        let mut v1 = TestBitBuilder::new();
        v1.write(0, 1); // downmixInstructionsV1Present = 0
        v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
        v1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // drcFrameSizePresent = 0
        v1.write(0, 1); // leftPresent = 0
        v1.write(0, 1); // rightPresent = 0
        v1.write(0, 1); // shapeFiltersPresent = 0
        v1.write(1, 6); // gainSequenceCount = 1
        v1.write(1, 6); // gainSetCount = 1
        v1.write(0, 2); // gainCodingProfile = 0
        v1.write(0, 3); // interpolation, fullFrame, timeAlignment
        v1.write(1, 1); // timeDeltaMinPresent = 1
        v1.write(bs_time_delta_min, 11);
        v1.write(1, 4); // bandCount = 1
        v1.write(0, 1); // indexPresent = 0
        v1.write(0, 1); // drcCharacteristicPresent = 0
        v1.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
        v1.write(0, 1); // loudEqInstructionsPresent = 0
        v1.write(0, 1); // eqPresent = 0

        let mut b = TestBitBuilder::new();
        write_empty_v0_header(&mut b, 1, true);
        write_config_extension(&mut b, 2, &v1);
        b.write(0, 4); // UNIDRCCONFEXT_TERM
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_v1(1023), false, 1024));
    expect_false!(validate_uni_drc_config(&build_v1(1024), false, 1024));
}

#[gtest(UniDrcConfigTest, RejectsExcessConfigTableCounts)]
fn test_rejects_excess_config_table_counts() {
    let write_empty_v0_coef = |b: &mut TestBitBuilder, location: u32| {
        b.write(location, 4); // drcLocation
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(0, 6); // gainSetCount = 0
    };
    let write_empty_v1_coef = |b: &mut TestBitBuilder, location: u32| {
        b.write(location, 4); // drcLocation
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(0, 1); // leftPresent = 0
        b.write(0, 1); // rightPresent = 0
        b.write(0, 1); // shapeFiltersPresent = 0
        b.write(0, 6); // gainSequenceCount = 0
        b.write(0, 6); // gainSetCount = 0
    };
    let write_downmix = |b: &mut TestBitBuilder, id: u32| {
        b.write(id, 7); // downmixId
        b.write(1, 7); // targetChannelCount = 1
        b.write(0, 8); // targetLayout = 0
        b.write(0, 1); // downmixCoefficientsPresent = 0
    };

    // drcCoefficientsUniDrc is capped at 2 across V0 + V1
    // (crbug.com/601565382).
    let build_coefs = |v0_count: u32, v1_count: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(v0_count, 3);
        b.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        for i in 0..v0_count {
            write_empty_v0_coef(&mut b, i + 1);
        }
        b.write(u32::from(v1_count > 0), 1);
        if v1_count > 0 {
            let mut v1 = TestBitBuilder::new();
            v1.write(0, 1); // downmixInstructionsV1Present = 0
            v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
            v1.write(v1_count, 3);
            for i in 0..v1_count {
                write_empty_v1_coef(&mut v1, v0_count + i + 1);
            }
            v1.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
            v1.write(0, 1); // loudEqInstructionsPresent = 0
            v1.write(0, 1); // eqPresent = 0
            write_config_extension(&mut b, 2, &v1);
            b.write(0, 4); // UNIDRCCONFEXT_TERM
        }
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_coefs(2, 0), false, 1024));
    expect_false!(validate_uni_drc_config(&build_coefs(3, 0), false, 1024));
    expect_true!(validate_uni_drc_config(&build_coefs(1, 1), false, 1024));
    expect_false!(validate_uni_drc_config(&build_coefs(2, 1), false, 1024));
    expect_true!(validate_uni_drc_config(&build_coefs(0, 2), false, 1024));
    expect_false!(validate_uni_drc_config(&build_coefs(0, 3), false, 1024));

    // downmixInstructions is capped at 6 across V0 + V1.
    let build_downmixes = |v0_count: u32, v1_count: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(v0_count, 7);
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(0, 3); // drcCoefficientsUniDrcCountV0 = 0
        b.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        for i in 0..v0_count {
            write_downmix(&mut b, i + 1);
        }
        b.write(u32::from(v1_count > 0), 1);
        if v1_count > 0 {
            let mut v1 = TestBitBuilder::new();
            v1.write(1, 1); // downmixInstructionsV1Present = 1
            v1.write(v1_count, 7);
            for i in 0..v1_count {
                write_downmix(&mut v1, v0_count + i + 1);
            }
            v1.write(0, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 0
            v1.write(0, 1); // loudEqInstructionsPresent = 0
            v1.write(0, 1); // eqPresent = 0
            write_config_extension(&mut b, 2, &v1);
            b.write(0, 4); // UNIDRCCONFEXT_TERM
        }
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_downmixes(6, 0), false, 1024));
    expect_false!(validate_uni_drc_config(&build_downmixes(7, 0), false, 1024));
    expect_true!(validate_uni_drc_config(&build_downmixes(4, 2), false, 1024));
    expect_false!(validate_uni_drc_config(&build_downmixes(4, 3), false, 1024));
    expect_true!(validate_uni_drc_config(&build_downmixes(0, 6), false, 1024));
    expect_false!(validate_uni_drc_config(&build_downmixes(0, 7), false, 1024));

    // drcInstructionsUniDrc is capped at 12 (both V0 and V1).
    let build_v0_insts = |count: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(0, 3); // drcCoefficientsUniDrcCountV0 = 0
        b.write(count, 6);
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        for i in 0..count {
            write_v0_instruction(&mut b, i + 1, 0x0001, None, &[0]);
        }
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_v0_insts(12), false, 1024));
    expect_false!(validate_uni_drc_config(&build_v0_insts(13), false, 1024));

    let build_v1_insts = |count: u32| {
        let mut v1 = TestBitBuilder::new();
        v1.write(0, 1); // downmixInstructionsV1Present = 0
        v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
        v1.write(0, 3); // drcCoefficientsUniDrcCountV1 = 0
        v1.write(count, 6);
        for i in 0..count {
            v1.write(i + 1, 6); // drcSetId
            v1.write(1, 4); // drcSetComplexityLevel
            v1.write(1, 4); // drcLocation
            v1.write(0, 1); // downmixIdPresent = 0
            v1.write(0x0001, 16); // drcSetEffect = night
            v1.write(0, 1); // limiterPeakTargetPresent = 0
            v1.write(0, 1); // targetLoudnessPresent = 0
            v1.write(0, 1); // dependsOnDrcSetPresent = 0
            v1.write(0, 1); // noIndependentUse = 0
            v1.write(0, 1); // requiresEq = 0
            v1.write(0, 6); // ch0 bsGainSetIndex = 0 (no gain set)
            v1.write(0, 1); // repeat = 0
        }
        v1.write(0, 1); // loudEqInstructionsPresent = 0
        v1.write(0, 1); // eqPresent = 0

        let mut b = TestBitBuilder::new();
        write_empty_v0_header(&mut b, 1, true);
        write_config_extension(&mut b, 2, &v1);
        b.write(0, 4); // UNIDRCCONFEXT_TERM
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_v1_insts(12), false, 1024));
    expect_false!(validate_uni_drc_config(&build_v1_insts(13), false, 1024));

    // gainSetCount per drcCoefficientsUniDrc is capped at 12 (both V0 and V1).
    let build_v0_gain_sets = |count: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0, 1); // sampleRatePresent = 0
        b.write(0, 7); // downmixInstructionsCountV0 = 0
        b.write(0, 1); // drcDescriptionBasicPresent = 0
        b.write(1, 3); // drcCoefficientsUniDrcCountV0 = 1
        b.write(0, 6); // drcInstructionsUniDrcCountV0 = 0
        b.write(1, 7); // baseChannelCount = 1
        b.write(0, 1); // layoutSignalingPresent = 0
        b.write(1, 4); // drcLocation = 1
        b.write(0, 1); // drcFrameSizePresent = 0
        b.write(count, 6);
        for _ in 0..count {
            write_v0_gain_set(&mut b, 1);
        }
        b.write(0, 1); // uniDrcConfigExtPresent = 0
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_v0_gain_sets(12), false, 1024));
    expect_false!(validate_uni_drc_config(&build_v0_gain_sets(13), false, 1024));

    let build_v1_gain_sets = |count: u32| {
        let mut v1 = TestBitBuilder::new();
        v1.write(0, 1); // downmixInstructionsV1Present = 0
        v1.write(1, 1); // drcCoeffsAndInstructionsUniDrcV1Present = 1
        v1.write(1, 3); // drcCoefficientsUniDrcCountV1 = 1
        v1.write(1, 4); // drcLocation = 1
        v1.write(0, 1); // drcFrameSizePresent = 0
        v1.write(0, 1); // leftPresent = 0
        v1.write(0, 1); // rightPresent = 0
        v1.write(0, 1); // shapeFiltersPresent = 0
        v1.write(count, 6); // gainSequenceCount
        v1.write(count, 6); // gainSetCount
        for _ in 0..count {
            v1.write(3, 2); // gainCodingProfile = constant
            v1.write(0, 3); // interpolation, fullFrame, timeAlignment
            v1.write(0, 1); // timeDeltaMinPresent = 0
        }
        v1.write(0, 6); // drcInstructionsUniDrcCountV1 = 0
        v1.write(0, 1); // loudEqInstructionsPresent = 0
        v1.write(0, 1); // eqPresent = 0

        let mut b = TestBitBuilder::new();
        write_empty_v0_header(&mut b, 1, true);
        write_config_extension(&mut b, 2, &v1);
        b.write(0, 4); // UNIDRCCONFEXT_TERM
        b.finish()
    };
    expect_true!(validate_uni_drc_config(&build_v1_gain_sets(12), false, 1024));
    expect_false!(validate_uni_drc_config(&build_v1_gain_sets(13), false, 1024));
}
