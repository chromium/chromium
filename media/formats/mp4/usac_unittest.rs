// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

chromium::import! {
    "//media/formats:usac_parser";
}

mod uni_drc_config_unittest;

use rust_gtest_interop::prelude::*;
use usac_parser::ffi::{UsacConfig, UsacPreRollStatus};
use usac_parser::{check_usac_config_change, parse_usac_config};

// AudioSpecificConfig from media/test/data/noise-xhe-aac.mp4 (48 kHz, stereo,
// csfli=3, AudioPreRoll + CPE + FILL).
const NOISE_48KHZ_ASC: &[u8] = &[
    0xf9, 0x46, 0x43, 0x62, 0x2c, 0xc0, 0x41, 0xf9, 0x3c, 0xc0, 0x08, 0x5a, 0x00, 0x11, 0x38, 0x40,
    0x02, 0x00, 0x00, 0x27, 0xe4, 0x11, 0x9b, 0x2c, 0x00,
];

// AudioSpecificConfig from media/test/data/noise-xhe-aac-44kHz.mp4 (44.1 kHz,
// stereo, csfli=1, AudioPreRoll + CPE + FILL).
const NOISE_44KHZ_ASC: &[u8] = &[
    0xf9, 0x48, 0x44, 0x22, 0x2c, 0xc0, 0x4c, 0x00, 0xae, 0x40, 0x00, 0x25, 0xa0, 0x01, 0x13, 0x84,
    0x00, 0x20, 0x00, 0x02, 0x81, 0x21, 0x19, 0xb2, 0xc0, 0x00,
];

// AudioSpecificConfig from media/test/data/noise-xhe-aac-mono.mp4 (explicit
// 29400 Hz, mono, csfli=1, AudioPreRoll + UNI_DRC + SCE + FILL).
const NOISE_MONO_ASC: &[u8] = &[
    0xf9, 0x5e, 0x00, 0xe5, 0xb0, 0x3f, 0x00, 0x72, 0xd8, 0x21, 0x3c, 0xc0, 0xd3, 0xc8, 0x00, 0x00,
    0x00, 0x0a, 0x4b, 0x44, 0x48, 0x80, 0x82, 0x10, 0x30, 0x04, 0x0c, 0x11, 0x03, 0x08, 0x40, 0xc3,
    0x08, 0x09, 0x08, 0x00, 0x05, 0xfc, 0x01, 0x00, 0x22, 0x10, 0x00, 0x13, 0xf8, 0x04, 0x00, 0x64,
    0x20, 0x00, 0x47, 0xf0, 0x0c, 0x01, 0x08, 0x40, 0x04, 0x0f, 0xe0, 0x20, 0x00, 0x00, 0xc0, 0x0a,
    0xe4, 0x00, 0x02, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00, 0x00, 0x27, 0x58, 0x11, 0x9b, 0x2c,
    0x00,
];

// In-band AudioPreRoll UsacConfig() from noise-xhe-aac-44kHz.mp4 sample 12
// (44.1 kHz, stereo, csfli=3, CPE with MPS212 sci=1).
const NOISE_44KHZ_SAMPLE12_USAC_CONFIG: &[u8] = &[
    0x23, 0x11, 0x66, 0x02, 0x8a, 0xa1, 0x43, 0x36, 0x00, 0x57, 0x20, 0x00, 0x22, 0xd0, 0x00, 0x89,
    0xc2, 0x00, 0x10, 0x00, 0x01, 0x40, 0x90, 0x8c, 0xd9, 0x60, 0x00,
];

// In-band AudioPreRoll UsacConfig() from noise-xhe-aac-44kHz.mp4 sample 18
// (44.1 kHz, stereo, csfli=4, CPE with MPS212 sci=3).
const NOISE_44KHZ_SAMPLE18_USAC_CONFIG: &[u8] = &[
    0x24, 0x11, 0x66, 0x02, 0x0b, 0xfb, 0xd9, 0x81, 0x9c, 0xc0, 0x0a, 0xe4, 0x00, 0x0e, 0x5a, 0x00,
    0x11, 0x38, 0x40, 0x02, 0x00, 0x00, 0x28, 0x12, 0x11, 0x9b, 0x2c, 0x00,
];

struct TestBitBuilder {
    data: Vec<u8>,
    cur: u8,
    bits: usize,
}

impl TestBitBuilder {
    fn new() -> Self {
        Self { data: Vec::new(), cur: 0, bits: 0 }
    }

    fn write(&mut self, value: u32, nbits: usize) {
        for i in (0..nbits).rev() {
            self.cur = (self.cur << 1) | (((value >> i) & 1) as u8);
            self.bits += 1;
            if self.bits == 8 {
                self.data.push(self.cur);
                self.cur = 0;
                self.bits = 0;
            }
        }
    }

    fn write_bytes(&mut self, bytes: &[u8]) {
        for &b in bytes {
            self.write(u32::from(b), 8);
        }
    }

    fn write_bits_from(&mut self, other: &Self) {
        self.write_bytes(&other.data);
        if other.bits > 0 {
            self.write(u32::from(other.cur), other.bits);
        }
    }

    fn bit_count(&self) -> usize {
        self.data.len() * 8 + self.bits
    }

    fn finish(mut self) -> Vec<u8> {
        if self.bits > 0 {
            self.data.push(self.cur << (8 - self.bits));
        }
        self.data
    }
}

/// Builds a USAC access unit carrying `usac_config` inside a leading
/// AudioPreRoll extension payload.
fn build_preroll_au(usac_config: &[u8]) -> Vec<u8> {
    let mut payload = TestBitBuilder::new();
    // configLength as escapedValue(4, 4, 8).
    if usac_config.len() < 15 {
        payload.write(usac_config.len() as u32, 4);
    } else if usac_config.len() < 30 {
        payload.write(15, 4);
        payload.write((usac_config.len() - 15) as u32, 4);
    } else {
        payload.write(15, 4);
        payload.write(15, 4);
        payload.write((usac_config.len() - 30) as u32, 8);
    }
    payload.write_bytes(usac_config);
    payload.write(1, 1); // applyCrossfade = 1
    payload.write(0, 15);
    let payload_bytes = payload.finish();
    assert!(payload_bytes.len() < 255);

    let mut b = TestBitBuilder::new();
    b.write(1, 1); // independencyFlag
    b.write(1, 1); // extPayloadPresent
    b.write(0, 1); // useDefaultLength
    b.write(payload_bytes.len() as u32, 8);
    b.write_bytes(&payload_bytes);
    b.finish()
}

/// Wraps a byte-aligned `UsacConfig()` in a minimal 48 kHz stereo USAC
/// AudioSpecificConfig() (AOT 42) for testing tracker initialization.
fn wrap_usac_config_as_asc(usac_config: &[u8]) -> Vec<u8> {
    let mut b = TestBitBuilder::new();
    b.write(31, 5); // escape
    b.write(10, 6); // AOT 42 (USAC)
    b.write(3, 4); // 48 kHz
    b.write(2, 4); // stereo
    b.write_bytes(usac_config);
    b.finish()
}

fn parse_opt(asc: &[u8]) -> Option<UsacConfig> {
    let mut cfg = UsacConfig::default();
    parse_usac_config(asc, &mut cfg).then_some(cfg)
}

fn check(cfg: &UsacConfig, au: &[u8]) -> (UsacPreRollStatus, UsacConfig) {
    let mut new_cfg = UsacConfig::default();
    let status = check_usac_config_change(cfg, au, &mut new_cfg);
    (status, new_cfg)
}

#[gtest(UsacTest, ParseRealAudioSpecificConfigsAndRoundTrip)]
fn test_parse_real_audio_specific_configs_and_round_trip() {
    let cfg48 = parse_opt(NOISE_48KHZ_ASC).unwrap();
    expect_eq!(cfg48.sample_rate, 48000);
    expect_true!(cfg48.has_audio_preroll);
    expect_eq!(
        check(&cfg48, &build_preroll_au(&cfg48.usac_config_bytes)).0,
        UsacPreRollStatus::Unchanged
    );

    let cfg44 = parse_opt(NOISE_44KHZ_ASC).unwrap();
    expect_eq!(cfg44.sample_rate, 44100);
    expect_true!(cfg44.has_audio_preroll);
    expect_eq!(
        check(&cfg44, &build_preroll_au(&cfg44.usac_config_bytes)).0,
        UsacPreRollStatus::Unchanged
    );

    let cfg_mono = parse_opt(NOISE_MONO_ASC).unwrap();
    expect_eq!(cfg_mono.sample_rate, 29400);
    expect_true!(cfg_mono.has_audio_preroll);
    expect_eq!(
        check(&cfg_mono, &build_preroll_au(&cfg_mono.usac_config_bytes)).0,
        UsacPreRollStatus::Unchanged
    );
}

#[gtest(UsacTest, DetectsInBandConfigSwitches)]
fn test_detects_in_band_config_switches() {
    let initial = parse_opt(NOISE_44KHZ_ASC).unwrap();

    // Sample 12 switches csfli from 1 to 3 at 44.1 kHz.
    let s12_au = build_preroll_au(NOISE_44KHZ_SAMPLE12_USAC_CONFIG);
    let (status12, s12) = check(&initial, &s12_au);
    expect_eq!(status12, UsacPreRollStatus::ConfigChanged);
    expect_false!(s12.asc.is_empty());
    expect_eq!(check(&s12, &s12_au).0, UsacPreRollStatus::Unchanged);
    // Re-wrapped ASC must itself be valid and treat sample 12 as Unchanged.
    let reparsed12 = parse_opt(&s12.asc).unwrap();
    expect_eq!(check(&reparsed12, &s12_au).0, UsacPreRollStatus::Unchanged);

    // Sample 18 switches csfli from 3 to 4.
    let s18_au = build_preroll_au(NOISE_44KHZ_SAMPLE18_USAC_CONFIG);
    let (status18, s18) = check(&s12, &s18_au);
    expect_eq!(status18, UsacPreRollStatus::ConfigChanged);
    expect_true!(parse_opt(&s18.asc).is_some());
    expect_eq!(check(&s18, &s18_au).0, UsacPreRollStatus::Unchanged);

    // In-band AudioPreRoll UsacConfig() from noise-xhe-aac-mono.mp4 sample 12
    // (explicit 29400 Hz, mono, csfli=3, AudioPreRoll + UNI_DRC + SCE + FILL).
    let mono_s12_usac_config: &[u8] = &[
        0xf8, 0x03, 0x96, 0xc3, 0x09, 0xe6, 0x06, 0x9e, 0x40, 0x00, 0x00, 0x00, 0x52, 0x5a, 0x22,
        0x44, 0x04, 0x10, 0x81, 0x80, 0x20, 0x60, 0x88, 0x18, 0x42, 0x06, 0x18, 0x40, 0x48, 0x40,
        0x00, 0x2f, 0xe0, 0x08, 0x01, 0x10, 0x80, 0x00, 0x9f, 0xc0, 0x20, 0x03, 0x21, 0x00, 0x02,
        0x3f, 0x80, 0x60, 0x08, 0x42, 0x00, 0x20, 0x7f, 0x01, 0x00, 0x00, 0x08, 0xbc, 0x30, 0x02,
        0xb9, 0x00, 0x01, 0x16, 0x80, 0x04, 0x4e, 0x10, 0x00, 0x80, 0x00, 0x09, 0xd6, 0x04, 0x66,
        0xcb, 0x00, 0x00,
    ];
    let mono = parse_opt(NOISE_MONO_ASC).unwrap();
    let (mono_status, mono_cfg) = check(&mono, &build_preroll_au(mono_s12_usac_config));
    expect_eq!(mono_status, UsacPreRollStatus::ConfigChanged);
    expect_true!(parse_opt(&mono_cfg.asc).is_some());
}

#[gtest(UsacTest, ConfigEqualityHandlesOneTrailingZeroPaddingByte)]
fn test_config_equality_handles_padding() {
    // Switch from NOISE_44KHZ_ASC to sample 12 (27 bytes, ending in 0x00).
    let initial = parse_opt(NOISE_44KHZ_ASC).unwrap();
    let (status, s12) = check(&initial, &build_preroll_au(NOISE_44KHZ_SAMPLE12_USAC_CONFIG));
    expect_eq!(status, UsacPreRollStatus::ConfigChanged);
    let s12 = parse_opt(&s12.asc).unwrap();

    // Same config minus its 1 trailing 0x00 byte -> Unchanged.
    let s12_trimmed =
        &NOISE_44KHZ_SAMPLE12_USAC_CONFIG[..NOISE_44KHZ_SAMPLE12_USAC_CONFIG.len() - 1];
    expect_eq!(check(&s12, &build_preroll_au(s12_trimmed)).0, UsacPreRollStatus::Unchanged);

    // Same config plus 1 trailing 0x00 byte -> Unchanged.
    let mut s12_plus_one = NOISE_44KHZ_SAMPLE12_USAC_CONFIG.to_vec();
    s12_plus_one.push(0x00);
    expect_eq!(check(&s12, &build_preroll_au(&s12_plus_one)).0, UsacPreRollStatus::Unchanged);

    // Same config plus 2 trailing 0x00 bytes -> ConfigChanged (diff > 1 byte).
    let mut s12_plus_two = s12_plus_one;
    s12_plus_two.push(0x00);
    expect_eq!(check(&s12, &build_preroll_au(&s12_plus_two)).0, UsacPreRollStatus::ConfigChanged);

    // Same config plus 1 trailing non-zero byte -> ConfigChanged.
    let mut s12_plus_nonzero = NOISE_44KHZ_SAMPLE12_USAC_CONFIG.to_vec();
    s12_plus_nonzero.push(0x01);
    expect_eq!(
        check(&s12, &build_preroll_au(&s12_plus_nonzero)).0,
        UsacPreRollStatus::ConfigChanged
    );
}

#[gtest(UsacTest, RejectsInvalidUsacConfigs)]
fn test_rejects_invalid_usac_configs() {
    // Empty and non-USAC (AAC-LC AOT 2).
    expect_true!(parse_opt(&[]).is_none());
    expect_true!(parse_opt(&[0x12, 0x10]).is_none());

    // ID_EXT_ELE_AUDIOPREROLL placed at element index 1 (must be index 0).
    let preroll_at_index_1: &[u8] = &[
        0xf9, 0x46, 0x43, 0x62, 0x24, 0x1f, 0x93, 0xcc, 0xc0, 0xc0, 0x08, 0x5a, 0x00, 0x11, 0x38,
        0x40, 0x02, 0x00, 0x00, 0x27, 0xe4, 0x11, 0x9b, 0x2c, 0x00,
    ];
    expect_true!(parse_opt(preroll_at_index_1).is_none());

    // ID_EXT_ELE_AUDIOPREROLL with payloadFrag = 1.
    let mut bad_preroll_frag = TestBitBuilder::new();
    bad_preroll_frag.write(3, 5); // 48 kHz
    bad_preroll_frag.write(1, 3); // csfli=1
    bad_preroll_frag.write(1, 5); // mono
    bad_preroll_frag.write(1, 4); // 2 elements
    bad_preroll_frag.write(3, 2); // element[0]: EXT
    bad_preroll_frag.write(3, 4); // ID_EXT_ELE_AUDIOPREROLL
    bad_preroll_frag.write(0, 4); // extConfigLength = 0
    bad_preroll_frag.write(0, 1); // defaultLengthPresent = 0
    bad_preroll_frag.write(1, 1); // payloadFrag = 1 (invalid)
    expect_true!(parse_opt(&wrap_usac_config_as_asc(&bad_preroll_frag.finish())).is_none());

    // ID_EXT_ELE_AUDIOPREROLL with defaultLengthPresent = 1.
    let mut bad_preroll_default_len = TestBitBuilder::new();
    bad_preroll_default_len.write(3, 5); // 48 kHz
    bad_preroll_default_len.write(1, 3); // csfli=1
    bad_preroll_default_len.write(1, 5); // mono
    bad_preroll_default_len.write(1, 4); // 2 elements
    bad_preroll_default_len.write(3, 2); // element[0]: EXT
    bad_preroll_default_len.write(3, 4); // ID_EXT_ELE_AUDIOPREROLL
    bad_preroll_default_len.write(0, 4); // extConfigLength = 0
    bad_preroll_default_len.write(1, 1); // defaultLengthPresent = 1 (invalid)
    bad_preroll_default_len.write(0, 8); // defaultLength - 1 = 0
    bad_preroll_default_len.write(0, 1); // payloadFrag = 0
    expect_true!(parse_opt(&wrap_usac_config_as_asc(&bad_preroll_default_len.finish())).is_none());

    // ID_EXT_ELE_AUDIOPREROLL and ID_EXT_ELE_FILL with non-zero extConfigLength
    // must be rejected (ISO/IEC 23003-3 Table 15).
    for ext_type in [0u32, 3u32] {
        let mut bad_ext_cfg_len = TestBitBuilder::new();
        bad_ext_cfg_len.write(3, 5); // 48 kHz
        bad_ext_cfg_len.write(1, 3); // csfli=1
        bad_ext_cfg_len.write(1, 5); // mono
        bad_ext_cfg_len.write(1, 4); // 2 elements
        bad_ext_cfg_len.write(3, 2); // element[0]: EXT
        bad_ext_cfg_len.write(ext_type, 4);
        bad_ext_cfg_len.write(1, 4); // extConfigLength = 1 (invalid)
        bad_ext_cfg_len.write(0, 1); // defaultLengthPresent = 0
        bad_ext_cfg_len.write(0, 1); // payloadFrag = 0
        bad_ext_cfg_len.write(0, 8); // 1 config byte
        bad_ext_cfg_len.write(0, 2); // element[1]: SCE
        bad_ext_cfg_len.write(0, 2); // UsacCoreConfig
        expect_true!(parse_opt(&wrap_usac_config_as_asc(&bad_ext_cfg_len.finish())).is_none());
    }

    // Non-SBR USAC ASC carrying an invalid 6-band ID_EXT_ELE_UNI_DRC payload.
    let invalid_uni_drc_asc: &[u8] = &[
        0xf9, 0x46, 0x43, 0x22, 0x2c, 0xc0, 0xd3, 0x80, 0x01, 0x00, 0x10, 0x40, 0x80, 0xd0, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
    ];
    expect_true!(parse_opt(invalid_uni_drc_asc).is_none());

    // Zero-length ID_EXT_ELE_UNI_DRC must be rejected (crbug.com/601329910).
    let mut zero_len_uni_drc = TestBitBuilder::new();
    zero_len_uni_drc.write(3, 5); // 48 kHz
    zero_len_uni_drc.write(1, 3); // csfli = 1 (1024, no SBR)
    zero_len_uni_drc.write(1, 5); // channel_config_index = 1 (mono)
    zero_len_uni_drc.write(1, 4); // numElements = 2 (SCE + UNI_DRC)
    zero_len_uni_drc.write(0, 2); // element[0]: SCE
    zero_len_uni_drc.write(0, 2); // UsacCoreConfig
    zero_len_uni_drc.write(3, 2); // element[1]: EXT
    zero_len_uni_drc.write(4, 4); // EXT_ELEMENT_UNI_DRC
    zero_len_uni_drc.write(0, 4); // extConfigLength = 0 (invalid)
    zero_len_uni_drc.write(0, 1); // defaultLengthPresent = 0
    zero_len_uni_drc.write(0, 1); // payloadFrag = 0
    expect_true!(parse_opt(&wrap_usac_config_as_asc(&zero_len_uni_drc.finish())).is_none());

    // Duplicate ID_EXT_ELE_UNI_DRC elements (even with valid payloads) must be
    // rejected.
    let mut minimal_uni_drc = TestBitBuilder::new();
    minimal_uni_drc.write(0, 1); // sampleRatePresent = 0
    minimal_uni_drc.write(0, 7); // downmixInstructionsCount = 0
    minimal_uni_drc.write(0, 1); // drcDescriptionBasicPresent = 0
    minimal_uni_drc.write(0, 3); // drcCoefficientsUniDrcCount = 0
    minimal_uni_drc.write(0, 6); // drcInstructionsUniDrcCount = 0
    minimal_uni_drc.write(1, 7); // baseChannelCount = 1
    minimal_uni_drc.write(0, 1); // layoutSignalingPresent = 0
    minimal_uni_drc.write(0, 1); // uniDrcConfigExtPresent = 0
    let minimal_uni_drc_bytes = minimal_uni_drc.finish();

    let build_with_uni_drc_count = |count: usize| {
        let mut b = TestBitBuilder::new();
        b.write(3, 5); // 48 kHz
        b.write(1, 3); // csfli = 1 (1024, no SBR)
        b.write(1, 5); // channel_config_index = 1 (mono)
        b.write(count as u32, 4); // numElements = 1 (SCE) + count
        b.write(0, 2); // element[0]: SCE
        b.write(0, 2); // UsacCoreConfig
        for _ in 0..count {
            b.write(3, 2); // EXT
            b.write(4, 4); // EXT_ELEMENT_UNI_DRC
            b.write(minimal_uni_drc_bytes.len() as u32, 4);
            b.write(0, 1); // defaultLengthPresent = 0
            b.write(0, 1); // payloadFrag = 0
            b.write_bytes(&minimal_uni_drc_bytes);
        }
        wrap_usac_config_as_asc(&b.finish())
    };
    expect_true!(parse_opt(&build_with_uni_drc_count(1)).is_some());
    expect_true!(parse_opt(&build_with_uni_drc_count(2)).is_none());

    // Explicit 24-bit sample rate outside [1000, 768000] must be rejected.
    let build_explicit_rate = |rate: u32| {
        let mut b = TestBitBuilder::new();
        b.write(0x1f, 5); // explicit 24-bit sample rate
        b.write(rate, 24);
        b.write(1, 3); // csfli = 1 (1024, no SBR)
        b.write(1, 5); // mono
        b.write(0, 4); // 1 element
        b.write(0, 2); // SCE
        b.write(0, 2); // UsacCoreConfig
        wrap_usac_config_as_asc(&b.finish())
    };
    expect_true!(parse_opt(&build_explicit_rate(999)).is_none());
    expect_true!(parse_opt(&build_explicit_rate(1000)).is_some());
    expect_true!(parse_opt(&build_explicit_rate(768_000)).is_some());
    expect_true!(parse_opt(&build_explicit_rate(768_001)).is_none());
}

#[gtest(UsacTest, ParseAudioPreRollFrames)]
fn test_parse_audio_preroll_frames() {
    let config = parse_opt(NOISE_48KHZ_ASC).unwrap();

    // Non-preroll frame (independency=0, extPayloadPresent=0).
    expect_eq!(check(&config, &[0x00, 0x00]).0, UsacPreRollStatus::Unchanged);

    // AudioPreRoll present with configLength = 0.
    let mut empty_cfg = TestBitBuilder::new();
    empty_cfg.write(1, 1); // independencyFlag
    empty_cfg.write(1, 1); // extPayloadPresent
    empty_cfg.write(0, 1); // useDefaultLength
    empty_cfg.write(1, 8); // extPayloadLength = 1 byte
    empty_cfg.write(0, 4); // configLength = 0
    empty_cfg.write(0, 4); // remainder of payload byte
    expect_eq!(check(&config, &empty_cfg.finish()).0, UsacPreRollStatus::Unchanged);

    // Malformed: useDefaultLength = 1.
    expect_eq!(check(&config, &[0xe0, 0x00]).0, UsacPreRollStatus::Invalid);

    // Malformed: configLength exceeds extPayloadLength.
    let mut overlong_cfg = TestBitBuilder::new();
    overlong_cfg.write(1, 1); // independencyFlag
    overlong_cfg.write(1, 1); // extPayloadPresent
    overlong_cfg.write(0, 1); // useDefaultLength
    overlong_cfg.write(2, 8); // extPayloadLength = 2 bytes
    overlong_cfg.write(8, 4); // configLength = 8 bytes (> 2 bytes)
    overlong_cfg.write(0, 12);
    expect_eq!(check(&config, &overlong_cfg.finish()).0, UsacPreRollStatus::Invalid);

    // Empty buffer.
    expect_eq!(check(&config, &[]).0, UsacPreRollStatus::Invalid);

    // In-band AudioPreRoll switching sample rate (48 kHz -> 44.1 kHz) ->
    // Invalid.
    let rate_44khz_switch_au: &[u8] = &[
        0xc3, 0xbf, 0x84, 0x62, 0x2c, 0xc0, 0x51, 0x54, 0x28, 0x66, 0xc0, 0x0a, 0xe4, 0x00, 0x04,
        0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00, 0x00, 0x28, 0x12, 0x11, 0x9b, 0x2c, 0x00, 0x00,
        0x00,
    ];
    expect_eq!(check(&config, rate_44khz_switch_au).0, UsacPreRollStatus::Invalid);

    // In-band AudioPreRoll carrying an invalid 6-band non-SBR uniDrcConfig()
    // -> Invalid.
    let invalid_uni_drc_switch_au: &[u8] = &[
        0xc2, 0xfe, 0xc3, 0x22, 0x2c, 0xc0, 0xd3, 0x80, 0x01, 0x00, 0x10, 0x40, 0x80, 0xd0, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
    ];
    expect_eq!(check(&config, invalid_uni_drc_switch_au).0, UsacPreRollStatus::Invalid);

    // In-band AudioPreRoll omitting ID_EXT_ELE_AUDIOPREROLL -> Invalid.
    let no_preroll_switch_au: &[u8] = &[0xc0, 0x86, 0x32, 0x20, 0x40, 0x00];
    expect_eq!(check(&config, no_preroll_switch_au).0, UsacPreRollStatus::Invalid);

    // In-band AudioPreRoll switching channel count (48 kHz stereo -> mono) ->
    // Invalid.
    let mono_48khz_switch_au: &[u8] = &[0xc0, 0xca, 0x32, 0x11, 0xcc, 0x00, 0x00, 0x00];
    expect_eq!(check(&config, mono_48khz_switch_au).0, UsacPreRollStatus::Invalid);

    // extPayloadLength == 0 -> Invalid (crbug.com/601329910), both standalone
    // and when followed by an embedded config payload.
    let mut zero_len = TestBitBuilder::new();
    zero_len.write(1, 1); // independencyFlag
    zero_len.write(1, 1); // extPayloadPresent
    zero_len.write(0, 1); // useDefaultLength
    zero_len.write(0, 8); // extPayloadLength = 0
    zero_len.write(0, 5);
    expect_eq!(check(&config, &zero_len.finish()).0, UsacPreRollStatus::Invalid);

    let mut zero_len_with_embedded_cfg = TestBitBuilder::new();
    zero_len_with_embedded_cfg.write(1, 1); // independencyFlag
    zero_len_with_embedded_cfg.write(1, 1); // extPayloadPresent
    zero_len_with_embedded_cfg.write(0, 1); // useDefaultLength
    zero_len_with_embedded_cfg.write(0, 8); // extPayloadLength = 0 (invalid)

    // Follow with a non-zero configLength + UsacConfig() payload.
    zero_len_with_embedded_cfg.write(15, 4);
    zero_len_with_embedded_cfg.write((NOISE_44KHZ_SAMPLE12_USAC_CONFIG.len() - 15) as u32, 4);
    zero_len_with_embedded_cfg.write_bytes(NOISE_44KHZ_SAMPLE12_USAC_CONFIG);
    zero_len_with_embedded_cfg.write(0, 5);
    expect_eq!(check(&config, &zero_len_with_embedded_cfg.finish()).0, UsacPreRollStatus::Invalid);

    // extPayloadLength exceeding available buffer -> Invalid.
    let mut overrun = TestBitBuilder::new();
    overrun.write(1, 1); // independencyFlag
    overrun.write(1, 1); // extPayloadPresent
    overrun.write(0, 1); // useDefaultLength
    overrun.write(10, 8); // extPayloadLength = 10 bytes (only 1 byte follows)
    overrun.write(0, 8);
    expect_eq!(check(&config, &overrun.finish()).0, UsacPreRollStatus::Invalid);

    // Extended extPayloadLength == 255 (encoded as 255 + (valueAdd=2) - 2 per
    // ISO/IEC 23003-3 Table 20) with exact payload bytes and 0 trailing bytes.
    let mut extended_len = TestBitBuilder::new();
    extended_len.write(1, 1); // independencyFlag
    extended_len.write(1, 1); // extPayloadPresent
    extended_len.write(0, 1); // useDefaultLength
    extended_len.write(255, 8); // escape
    extended_len.write(2, 16); // valueAdd = 2 -> extPayloadLength = 255
    extended_len.write(0, 4); // configLength = 0
    extended_len.write(0, 4); // remainder of first payload byte
    for _ in 0..254 {
        extended_len.write(0, 8);
    }
    expect_eq!(check(&config, &extended_len.finish()).0, UsacPreRollStatus::Unchanged);

    // Active config without AudioPreRoll skips access-unit inspection.
    let mut no_preroll_usac = TestBitBuilder::new();
    no_preroll_usac.write(3, 5); // 48 kHz
    no_preroll_usac.write(1, 3); // csfli = 1
    no_preroll_usac.write(2, 5); // stereo
    no_preroll_usac.write(0, 4); // 1 element
    no_preroll_usac.write(1, 2); // CPE
    no_preroll_usac.write(0, 2); // UsacCoreConfig
    let no_preroll_cfg = parse_opt(&wrap_usac_config_as_asc(&no_preroll_usac.finish())).unwrap();
    expect_false!(no_preroll_cfg.has_audio_preroll);
    expect_eq!(check(&no_preroll_cfg, &[0xe0, 0x00]).0, UsacPreRollStatus::Unchanged);
}

#[gtest(UsacTest, ChannelLayoutValidationAndExplicitPositions)]
fn test_channel_layout_validation_and_explicit_positions() {
    let build_minimal_preroll_usac = |ch_idx: u32, explicit_positions: &[u32]| {
        let mut b = TestBitBuilder::new();
        b.write(3, 5); // 48 kHz
        b.write(1, 3); // csfli = 1 (non-SBR)
        b.write(ch_idx, 5);
        if ch_idx == 0 {
            b.write(explicit_positions.len() as u32, 5);
            for &pos in explicit_positions {
                b.write(pos, 5);
            }
        }
        b.write(1, 4); // 2 elements
        b.write(3, 2); // element[0]: EXT
        b.write(3, 4); // ID_EXT_ELE_AUDIOPREROLL
        b.write(0, 4); // extConfigLength = 0
        b.write(0, 1); // defaultLengthPresent = 0
        b.write(0, 1); // payloadFrag = 0
        b.write(1, 2); // element[1]: CPE
        b.write(0, 2); // UsacCoreConfig
        b.finish()
    };

    // Same channel count (8ch) but different layout (7.1 index 7 vs 7.1_WIDE
    // index 12) must be rejected on in-band switch; same layout is Unchanged.
    let usac_7_1 = build_minimal_preroll_usac(7, &[]);
    let cfg_7_1 = parse_opt(&wrap_usac_config_as_asc(&usac_7_1)).unwrap();
    expect_eq!(check(&cfg_7_1, &build_preroll_au(&usac_7_1)).0, UsacPreRollStatus::Unchanged);
    let usac_7_1_wide = build_minimal_preroll_usac(12, &[]);
    expect_eq!(check(&cfg_7_1, &build_preroll_au(&usac_7_1_wide)).0, UsacPreRollStatus::Invalid);

    // Explicit channel_config_index == 0 with speaker positions parses and
    // rejects speaker position changes.
    let explicit_lr = build_minimal_preroll_usac(0, &[0, 1]);
    let cfg_explicit = parse_opt(&wrap_usac_config_as_asc(&explicit_lr)).unwrap();
    expect_eq!(
        check(&cfg_explicit, &build_preroll_au(&explicit_lr)).0,
        UsacPreRollStatus::Unchanged
    );

    let explicit_different = build_minimal_preroll_usac(0, &[2, 3]);
    expect_eq!(
        check(&cfg_explicit, &build_preroll_au(&explicit_different)).0,
        UsacPreRollStatus::Invalid
    );
}
