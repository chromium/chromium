// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! ISO/IEC 23003-3 (MPEG-D USAC / xHE-AAC) configuration and AudioPreRoll
//! inspection for validating xHE-AAC bitstreams and tracking in-band
//! configuration updates.
//!
//! TODO(crbug.com/594097835): Used by AudioToolboxAudioDecoder,
//! MediaFoundationAudioDecoder, and MediaCodecAudioDecoder for USAC
//! configuration validation and in-band AudioPreRoll updates (see also
//! crbug.com/596877252, crbug.com/593622758, crbug.com/595797848, and
//! crbug.com/601329910); remove if those workarounds are no longer needed.

chromium::import! {
    "//media/formats:safe_mpeg_audio_parsers";
}

pub mod uni_drc_config;

use safe_mpeg_audio_parsers::bit_reader::SimpleBitReader;

const AUDIO_OBJECT_TYPE_ESCAPE: u8 = 31;
const AUDIO_OBJECT_TYPE_USAC: u8 = 42;
const MAX_USAC_CHANNELS: usize = 64;
const MAX_USAC_ELEMENTS: usize = 64;
const MPEG4_SAMPLING_RATE_COUNT: usize = 13;
// ISO/IEC 23003-4 derives default deltaTmin from sample_rate (powers of two
// around 0.5 ms); requiring sample_rate in [1000, 768000] (matching FDK-AAC's
// minimum and Chromium's limits::kMaxSampleRate) guarantees default deltaTmin
// never exceeds the smallest USAC frame size (768) (crbug.com/600519311).
const MIN_USAC_SAMPLE_RATE: u32 = 1000;
const MAX_USAC_SAMPLE_RATE: u32 = 768_000;

// ISO/IEC 23003-3 Table 70: output frame length indexed by
// `coreSbrFrameLengthIndex`.
const USAC_OUTPUT_FRAME_LENGTHS: [u16; 5] = [768, 1024, 2048, 2048, 4096];

// ISO/IEC 23003-3 Table 69: usacSamplingFrequencyTable.
// Entries 0..13 also correspond to the 4-bit MPEG-4 samplingFrequencyIndex.
const USAC_SAMPLING_RATES: [u32; 31] = [
    96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350, 0, 0,
    57600, 51200, 40000, 38400, 34150, 28800, 25600, 20000, 19200, 17075, 14400, 12800, 9600, 0, 0,
    0,
];

#[cxx::bridge(namespace = "media::mp4")]
pub mod ffi {
    /// Result status from inspecting a USAC access unit's leading AudioPreRoll
    /// header.
    #[derive(Debug, Clone, Copy, PartialEq, Eq)]
    enum UsacPreRollStatus {
        /// No config update (absent, empty, or identical to the active config).
        Unchanged = 0,
        /// A new valid UsacConfig() was found and written to `out_config`.
        ConfigChanged = 1,
        /// The AudioPreRoll header or embedded UsacConfig() is malformed or
        /// incompatible with the active stream.
        Invalid = 2,
    }

    /// Parsed USAC configuration used to detect in-band AudioPreRoll
    /// configuration changes and construct esds magic cookies.
    #[derive(Default)]
    struct UsacConfig {
        sample_rate: u32,
        has_audio_preroll: bool,
        /// Channel layout signature: `[channel_config_index]` when non-zero,
        /// or `[0, pos_0, ..., pos_{n-1}]` for explicit speaker positions.
        channel_config: Vec<u8>,
        usac_config_bytes: Vec<u8>,
        /// AudioSpecificConfig() bytes ready for ESDescriptor::CreateEsds().
        asc: Vec<u8>,
    }

    extern "Rust" {
        /// Parses and validates an ISO/IEC 14496-3 AudioSpecificConfig() for
        /// USAC (AOT 42), populating `out` on success.
        fn parse_usac_config(asc: &[u8], out: &mut UsacConfig) -> bool;

        /// Inspects the start of a USAC access unit for an in-band
        /// AudioPreRoll config update relative to `active`. On
        /// `ConfigChanged`, populates `out_config` with the validated new
        /// configuration and its wrapped AudioSpecificConfig().
        fn check_usac_config_change(
            active: &UsacConfig,
            access_unit: &[u8],
            out_config: &mut UsacConfig,
        ) -> UsacPreRollStatus;
    }
}

enum AudioPreRollPayload {
    None,
    ConfigPresent(Vec<u8>),
    Invalid,
}

pub fn parse_usac_config(asc: &[u8], out: &mut ffi::UsacConfig) -> bool {
    let Some(config) = parse_usac_audio_specific_config(asc) else {
        return false;
    };
    *out = config;
    true
}

pub fn check_usac_config_change(
    active: &ffi::UsacConfig,
    access_unit: &[u8],
    out_config: &mut ffi::UsacConfig,
) -> ffi::UsacPreRollStatus {
    if !active.has_audio_preroll {
        return ffi::UsacPreRollStatus::Unchanged;
    }

    match parse_usac_audio_preroll(access_unit) {
        AudioPreRollPayload::None => ffi::UsacPreRollStatus::Unchanged,
        AudioPreRollPayload::Invalid => ffi::UsacPreRollStatus::Invalid,
        AudioPreRollPayload::ConfigPresent(raw_config) => {
            if usac_configs_equal(&raw_config, &active.usac_config_bytes) {
                return ffi::UsacPreRollStatus::Unchanged;
            }
            let Some(new_config) = parse_in_band_usac_config(&raw_config) else {
                return ffi::UsacPreRollStatus::Invalid;
            };
            if !new_config.has_audio_preroll
                || new_config.sample_rate != active.sample_rate
                || new_config.channel_config != active.channel_config
            {
                return ffi::UsacPreRollStatus::Invalid;
            }
            *out_config = new_config;
            ffi::UsacPreRollStatus::ConfigChanged
        }
    }
}

fn make_reader(data: &[u8]) -> Option<SimpleBitReader<'_>> {
    if data.len() > usize::MAX / 8 {
        return None;
    }
    Some(SimpleBitReader::new(data))
}

fn read_flag(reader: &mut SimpleBitReader<'_>) -> Option<bool> {
    Some(reader.read_bits(1)? != 0)
}

fn read_bytes(reader: &mut SimpleBitReader<'_>, count: usize) -> Option<Vec<u8>> {
    if count > reader.bits_available() / 8 {
        return None;
    }
    let mut out = Vec::with_capacity(count);
    for _ in 0..count {
        out.push(reader.read_bits(8)? as u8);
    }
    Some(out)
}

/// Reads ISO/IEC 23003-3 `escapedValue(nBits1, nBits2, nBits3)`.
fn read_escaped_value(
    reader: &mut SimpleBitReader<'_>,
    nbits1: usize,
    nbits2: usize,
    nbits3: usize,
) -> Option<u32> {
    let mut value = reader.read_bits(nbits1)? as u32;
    let max1 = (1u32 << nbits1) - 1;
    if value == max1 {
        let add = reader.read_bits(nbits2)? as u32;
        value = value.checked_add(add)?;
        let max2 = (1u32 << nbits2) - 1;
        if nbits3 > 0 && add == max2 {
            let add2 = reader.read_bits(nbits3)? as u32;
            value = value.checked_add(add2)?;
        }
    }
    Some(value)
}

/// Skips `SbrConfig()` (ISO/IEC 23003-3 Table 11 + Table 12).
fn skip_sbr_config(reader: &mut SimpleBitReader<'_>) -> Option<()> {
    // harmonicSBR (1), bs_interTes (1), bs_pvc (1),
    // dflt_start_freq (4), dflt_stop_freq (4).
    reader.skip_bits(11)?;
    let header_extra1 = read_flag(reader)?;
    let header_extra2 = read_flag(reader)?;
    if header_extra1 {
        reader.skip_bits(5)?;
    }
    if header_extra2 {
        reader.skip_bits(6)?;
    }
    Some(())
}

/// Skips `Mps212Config()` (ISO/IEC 23003-3 Table 13).
fn skip_mps212_config(reader: &mut SimpleBitReader<'_>, stereo_config_index: usize) -> Option<()> {
    let bs_freq_res = reader.read_bits(3)?;
    if bs_freq_res == 0 {
        return None;
    }
    // bsFixedGainDMX (3).
    reader.skip_bits(3)?;
    // bsTempShapeConfig (2), bsDecorrConfig (2), bsHighRateMode (1),
    // bsPhaseCoding (1).
    let bs_temp_shape_config = reader.read_bits(2)?;
    reader.skip_bits(4)?;
    if read_flag(reader)? {
        // bsOttBandsPhase (5).
        reader.skip_bits(5)?;
    }
    if stereo_config_index >= 2 {
        // bsResidualBands (5), bsPseudoLr (1).
        reader.skip_bits(6)?;
    }
    if bs_temp_shape_config == 2 {
        // bsEnvQuantMode (1).
        reader.skip_bits(1)?;
    }
    Some(())
}

/// Skips one `UsacDecoderConfig()` element and returns `Some(true)` if it is a
/// valid `ID_EXT_ELE_AUDIOPREROLL` at element 0.
fn parse_usac_element(
    reader: &mut SimpleBitReader<'_>,
    element_index: usize,
    has_sbr: bool,
    usac_frame_size: u16,
    seen_uni_drc: &mut bool,
) -> Option<bool> {
    const USAC_ELEMENT_SCE: usize = 0;
    const USAC_ELEMENT_CPE: usize = 1;
    const USAC_ELEMENT_LFE: usize = 2;
    const USAC_ELEMENT_EXT: usize = 3;
    const EXT_ELEMENT_FILL: u32 = 0;
    const EXT_ELEMENT_AUDIO_PREROLL: u32 = 3;
    const EXT_ELEMENT_UNI_DRC: u32 = 4;

    match reader.read_bits(2)? {
        USAC_ELEMENT_SCE => {
            // UsacCoreConfig() (2 bits).
            reader.skip_bits(2)?;
            if has_sbr {
                skip_sbr_config(reader)?;
            }
            Some(false)
        }
        USAC_ELEMENT_CPE => {
            // UsacCoreConfig() (2 bits).
            reader.skip_bits(2)?;
            let stereo_config_index = if has_sbr {
                skip_sbr_config(reader)?;
                reader.read_bits(2)?
            } else {
                0
            };
            if stereo_config_index > 0 {
                skip_mps212_config(reader, stereo_config_index)?;
            }
            Some(false)
        }
        USAC_ELEMENT_LFE => Some(false),
        USAC_ELEMENT_EXT => {
            let ext_type = read_escaped_value(reader, 4, 8, 16)?;
            let ext_config_length = usize::try_from(read_escaped_value(reader, 4, 8, 16)?).ok()?;
            let default_length_present = read_flag(reader)?;
            if default_length_present {
                read_escaped_value(reader, 8, 16, 0)?;
            }
            let payload_frag = read_flag(reader)?;
            let is_audio_preroll = ext_type == EXT_ELEMENT_AUDIO_PREROLL;
            if is_audio_preroll && (element_index != 0 || default_length_present || payload_frag) {
                // Per ISO/IEC 23003-3 Section 7.18.3, ID_EXT_ELE_AUDIOPREROLL
                // must appear only at element 0 without default length or
                // fragmentation.
                return None;
            }
            if (ext_type == EXT_ELEMENT_FILL || is_audio_preroll) && ext_config_length != 0 {
                // Per ISO/IEC 23003-3 Table 15, neither ID_EXT_ELE_FILL nor
                // ID_EXT_ELE_AUDIOPREROLL carries a config payload.
                return None;
            }
            if ext_config_length > reader.bits_available() / 8 {
                return None;
            }
            if ext_type == EXT_ELEMENT_UNI_DRC {
                if *seen_uni_drc || ext_config_length == 0 {
                    // Reject duplicate or zero-length ID_EXT_ELE_UNI_DRC
                    // payloads: a valid uniDrcConfig() is non-empty, and
                    // platform decoders ignore a zero length and parse
                    // trailing bits (crbug.com/601329910).
                    return None;
                }
                *seen_uni_drc = true;
                let drc_config = read_bytes(reader, ext_config_length)?;
                if !uni_drc_config::validate_uni_drc_config(&drc_config, has_sbr, usac_frame_size) {
                    return None;
                }
            } else {
                reader.skip_bits(ext_config_length.checked_mul(8)?)?;
            }
            Some(is_audio_preroll)
        }
        _ => None,
    }
}

/// Parses the `UsacConfig()` header and `UsacDecoderConfig()` elements,
/// returning `(config, channel_config_index)` with empty byte vectors.
fn parse_usac_config_prefix(reader: &mut SimpleBitReader<'_>) -> Option<(ffi::UsacConfig, u8)> {
    let freq_index = reader.read_bits(5)?;
    let sample_rate = if freq_index == 0x1f {
        reader.read_bits(24)? as u32
    } else {
        *USAC_SAMPLING_RATES.get(freq_index)?
    };
    if !(MIN_USAC_SAMPLE_RATE..=MAX_USAC_SAMPLE_RATE).contains(&sample_rate) {
        return None;
    }

    let core_sbr_frame_length_index = reader.read_bits(3)?;
    let &usac_frame_size = USAC_OUTPUT_FRAME_LENGTHS.get(core_sbr_frame_length_index)?;
    let has_sbr = core_sbr_frame_length_index >= 2;

    let channel_config_index = reader.read_bits(5)? as u8;
    let mut channel_config = vec![channel_config_index];
    if channel_config_index == 0 {
        let num_out_channels = usize::try_from(read_escaped_value(reader, 5, 8, 16)?).ok()?;
        if num_out_channels == 0 || num_out_channels > MAX_USAC_CHANNELS {
            return None;
        }
        channel_config.reserve(num_out_channels);
        for _ in 0..num_out_channels {
            channel_config.push(reader.read_bits(5)? as u8);
        }
    }

    // UsacDecoderConfig() (ISO/IEC 23003-3 Table 6). Walk all elements to
    // ensure ID_EXT_ELE_AUDIOPREROLL never appears outside element 0.
    let num_elements_minus_1 = usize::try_from(read_escaped_value(reader, 4, 8, 16)?).ok()?;
    if num_elements_minus_1 >= MAX_USAC_ELEMENTS {
        return None;
    }
    let mut has_audio_preroll = false;
    let mut seen_uni_drc = false;
    for i in 0..=num_elements_minus_1 {
        if parse_usac_element(reader, i, has_sbr, usac_frame_size, &mut seen_uni_drc)? {
            has_audio_preroll = true;
        }
    }

    Some((
        ffi::UsacConfig {
            sample_rate,
            has_audio_preroll,
            channel_config,
            usac_config_bytes: Vec::new(),
            asc: Vec::new(),
        },
        channel_config_index,
    ))
}

fn parse_usac_audio_specific_config(asc: &[u8]) -> Option<ffi::UsacConfig> {
    let mut reader = make_reader(asc)?;

    let mut aot = reader.read_bits(5)? as u8;
    if aot == AUDIO_OBJECT_TYPE_ESCAPE {
        aot = 32 + reader.read_bits(6)? as u8;
    }
    if aot != AUDIO_OBJECT_TYPE_USAC {
        return None;
    }

    let freq_index = reader.read_bits(4)?;
    if freq_index == 0x0f {
        reader.skip_bits(24)?;
    }
    // channelConfiguration (4 bits).
    reader.skip_bits(4)?;

    let usac_start_bit = reader.bits_read();
    let (mut config, _channel_config_index) = parse_usac_config_prefix(&mut reader)?;

    // Extract the trailing UsacConfig() bits into a byte-aligned buffer.
    let mut extractor = make_reader(asc)?;
    extractor.skip_bits(usac_start_bit)?;
    let remaining_bits = extractor.bits_available();
    let full_bytes = remaining_bits / 8;
    let rem_bits = remaining_bits % 8;
    let mut bytes = read_bytes(&mut extractor, full_bytes)?;
    if rem_bits > 0 {
        let tail = extractor.read_bits(rem_bits)? as u8;
        if tail != 0 {
            bytes.push(tail << (8 - rem_bits));
        }
    }
    config.usac_config_bytes = bytes;
    config.asc = asc.to_vec();
    Some(config)
}

fn parse_in_band_usac_config(usac_config: &[u8]) -> Option<ffi::UsacConfig> {
    let mut reader = make_reader(usac_config)?;
    let (mut config, channel_config_index) = parse_usac_config_prefix(&mut reader)?;
    config.usac_config_bytes = usac_config.to_vec();
    config.asc = create_usac_audio_specific_config(
        config.sample_rate,
        channel_config_index,
        &config.usac_config_bytes,
    );
    Some(config)
}

fn usac_configs_equal(a: &[u8], b: &[u8]) -> bool {
    let (short, long) = if a.len() <= b.len() { (a, b) } else { (b, a) };
    long.len() - short.len() <= 1
        && &long[..short.len()] == short
        && (long.len() == short.len() || long.last() == Some(&0))
}

struct BitWriter {
    bytes: Vec<u8>,
    current_byte: u8,
    bits_in_byte: usize,
}

impl BitWriter {
    fn new() -> Self {
        Self { bytes: Vec::new(), current_byte: 0, bits_in_byte: 0 }
    }

    fn write_bits(&mut self, value: u32, num_bits: usize) {
        debug_assert!(num_bits <= 32);
        for i in (0..num_bits).rev() {
            self.current_byte = (self.current_byte << 1) | (((value >> i) & 1) as u8);
            self.bits_in_byte += 1;
            if self.bits_in_byte == 8 {
                self.bytes.push(self.current_byte);
                self.current_byte = 0;
                self.bits_in_byte = 0;
            }
        }
    }

    fn finish(mut self) -> Vec<u8> {
        if self.bits_in_byte > 0 {
            self.bytes.push(self.current_byte << (8 - self.bits_in_byte));
        }
        self.bytes
    }
}

fn create_usac_audio_specific_config(
    sample_rate: u32,
    channel_config_index: u8,
    usac_config_bytes: &[u8],
) -> Vec<u8> {
    let mut writer = BitWriter::new();

    // audioObjectType = 42 (escape 31 + ext 10).
    writer.write_bits(u32::from(AUDIO_OBJECT_TYPE_ESCAPE), 5);
    writer.write_bits(u32::from(AUDIO_OBJECT_TYPE_USAC - 32), 6);

    // samplingFrequencyIndex (4 bits, or 0xf + 24-bit explicit frequency).
    let freq_index = USAC_SAMPLING_RATES[..MPEG4_SAMPLING_RATE_COUNT]
        .iter()
        .position(|&rate| rate == sample_rate)
        .map_or(0x0fu32, |idx| idx as u32);
    writer.write_bits(freq_index, 4);
    if freq_index == 0x0f {
        writer.write_bits(sample_rate, 24);
    }

    // channelConfiguration (4 bits; values > 7 signal explicit config).
    let asc_channel_config = if channel_config_index <= 7 { channel_config_index } else { 0 };
    writer.write_bits(u32::from(asc_channel_config), 4);

    for &byte in usac_config_bytes {
        writer.write_bits(u32::from(byte), 8);
    }
    writer.finish()
}

fn parse_usac_audio_preroll(access_unit: &[u8]) -> AudioPreRollPayload {
    parse_usac_audio_preroll_inner(access_unit).unwrap_or(AudioPreRollPayload::Invalid)
}

fn parse_usac_audio_preroll_inner(access_unit: &[u8]) -> Option<AudioPreRollPayload> {
    let mut reader = make_reader(access_unit)?;
    let _independency_flag = read_flag(&mut reader)?;
    if !read_flag(&mut reader)? {
        return Some(AudioPreRollPayload::None);
    }
    if read_flag(&mut reader)? {
        // useDefaultLength must be 0.
        return None;
    }

    let mut ext_payload_length = reader.read_bits(8)?;
    if ext_payload_length == 255 {
        // ISO/IEC 23003-3 Table 20: UsacExtElement() adds `valueAdd - 2`.
        ext_payload_length = ext_payload_length + reader.read_bits(16)? - 2;
    }
    if ext_payload_length == 0 || ext_payload_length > reader.bits_available() / 8 {
        // Per ISO/IEC 23003-3 Table 22, a present AudioPreRoll() payload is at
        // least 1 byte (configLen + applyCrossfade + reserved +
        // numPreRollFrames). Platform decoders ignore a zero extPayloadLength
        // and still parse an embedded configLength (crbug.com/601329910).
        return None;
    }

    let payload_end_bit = reader.bits_read().checked_add(ext_payload_length.checked_mul(8)?)?;
    let config_length = usize::try_from(read_escaped_value(&mut reader, 4, 4, 8)?).ok()?;
    let remaining_payload_bits = payload_end_bit.checked_sub(reader.bits_read())?;
    if config_length == 0 {
        return Some(AudioPreRollPayload::None);
    }
    if config_length > remaining_payload_bits / 8 {
        return None;
    }

    Some(AudioPreRollPayload::ConfigPresent(read_bytes(&mut reader, config_length)?))
}
