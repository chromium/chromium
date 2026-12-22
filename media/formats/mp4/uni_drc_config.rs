// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Validates ISO/IEC 23003-4 (MPEG-D DRC) `uniDrcConfig()` payloads carried in
//! USAC `ID_EXT_ELE_UNI_DRC` configuration blocks.
//!
//! TODO(crbug.com/597012545): Used by USAC config parsing for
//! AudioToolboxAudioDecoder, MediaFoundationAudioDecoder, and
//! MediaCodecAudioDecoder (see also crbug.com/594096100, crbug.com/594098355,
//! crbug.com/593622758, and crbug.com/595797848); remove if those workarounds
//! are no longer needed.

#![forbid(unsafe_code)]

use crate::safe_mpeg_audio_parsers::bit_reader::SimpleBitReader;

// ISO/IEC 23003-4 effect bitmasks for fading (EB_FADE) and ducking
// (EB_DUCK_OTHER | EB_DUCK_SELF).
const FADE_EFFECT_MASK: u16 = 0x0200;
const DUCK_OTHER_EFFECT_MASK: u16 = 0x0400;
const DUCK_SELF_EFFECT_MASK: u16 = 0x0800;
const DUCKING_EFFECT_MASK: u16 = DUCK_OTHER_EFFECT_MASK | DUCK_SELF_EFFECT_MASK;
const GAIN_CODING_PROFILE_CONSTANT: u8 = 3;
const MAX_TIME_DOMAIN_BANDS: u8 = 4;
const MAX_DRC_GAIN_ELEMENTS: usize = 12;
const MAX_DRC_GAIN_SETS: usize = 12;
const DOWNMIX_ID_ANY: u8 = 0x7f;
const UNI_DRC_CONF_EXT_TERM: u8 = 0;
const UNI_DRC_CONF_EXT_V1: u8 = 2;

#[derive(Clone, Copy, PartialEq, Eq)]
enum Version {
    V0,
    V1,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum DuckingMode {
    DuckOther,
    DuckSelf,
}

struct DownmixInfo {
    version: Version,
    downmix_id: u8,
    target_channel_count: u8,
}

#[derive(Default)]
struct BandCharacteristic {
    missing_custom_left: bool,
    missing_custom_right: bool,
}

struct GainSetInfo {
    band_count: u8,
    bands: Vec<BandCharacteristic>,
}

struct DrcCoefficients {
    version: Version,
    drc_location: u8,
    characteristic_left_count: u8,
    characteristic_right_count: u8,
    shape_filter_count: u8,
    gain_sets: Vec<GainSetInfo>,
}

struct DrcInstructionInfo {
    version: Version,
    drc_set_id: u8,
    drc_location: u8,
    depends_on_drc_set: Option<u8>,
    is_fade: bool,
    has_non_fade_effect: bool,
    is_ducking: bool,
    gain_set_indices: Vec<u8>,
}

struct UniDrcState {
    base_channel_count: u8,
    has_sbr: bool,
    usac_frame_size: u16,
    downmix_instructions: Vec<DownmixInfo>,
    coefficients: Vec<DrcCoefficients>,
    instructions: Vec<DrcInstructionInfo>,
}

impl UniDrcState {
    fn add_downmix_instruction(&mut self, downmix: DownmixInfo) -> Option<()> {
        if self
            .downmix_instructions
            .iter()
            .any(|d| d.version == downmix.version && d.downmix_id == downmix.downmix_id)
        {
            return None;
        }
        self.downmix_instructions.push(downmix);
        Some(())
    }

    fn add_coefficients(&mut self, coef: DrcCoefficients) -> Option<()> {
        if self
            .coefficients
            .iter()
            .any(|c| c.version == coef.version && c.drc_location == coef.drc_location)
        {
            return None;
        }
        self.coefficients.push(coef);
        Some(())
    }

    fn add_instruction(&mut self, inst: DrcInstructionInfo) -> Option<()> {
        if self.instructions.iter().any(|existing| {
            existing.version == inst.version && existing.drc_set_id == inst.drc_set_id
        }) {
            return None;
        }
        self.instructions.push(inst);
        Some(())
    }

    fn find_downmix_channel_count(&self, downmix_id: u8) -> Option<u8> {
        self.downmix_instructions
            .iter()
            .rfind(|info| info.downmix_id == downmix_id)
            .map(|info| info.target_channel_count)
    }

    fn find_coefficients(&self, drc_location: u8, version: Version) -> Option<&DrcCoefficients> {
        self.coefficients
            .iter()
            .find(|coef| coef.version == version && coef.drc_location == drc_location)
    }

    fn find_last_coefficients(&self, drc_location: u8) -> Option<&DrcCoefficients> {
        self.coefficients.iter().rfind(|coef| coef.drc_location == drc_location)
    }
}

struct DrcInstructionHeader {
    drc_set_id: u8,
    drc_location: u8,
    downmix_id0: u8,
    downmix_id_count: u8,
    drc_apply_to_downmix: bool,
    is_fade: bool,
    has_non_fade_effect: bool,
    ducking_mode: Option<DuckingMode>,
    depends_on_drc_set: Option<u8>,
}

/// Validates a byte-aligned ISO/IEC 23003-4 `uniDrcConfig()` payload.
///
/// `has_sbr` indicates whether the enclosing `UsacConfig()` enables SBR
/// (`coreSbrFrameLengthIndex >= 2`); non-SBR streams apply DRC in the time
/// domain, where gain sets support at most 4 bands. `usac_frame_size` is the
/// USAC output frame length (ISO/IEC 23003-3 Table 70) used to validate any
/// explicit `drcFrameSize` in `drcCoefficientsUniDrc()`.
pub fn validate_uni_drc_config(data: &[u8], has_sbr: bool, usac_frame_size: u16) -> bool {
    parse_uni_drc_config(data, has_sbr, usac_frame_size).is_some()
}

fn read_flag(reader: &mut SimpleBitReader<'_>) -> Option<bool> {
    Some(reader.read_bits(1)? != 0)
}

fn read_u8(reader: &mut SimpleBitReader<'_>, bits: usize) -> Option<u8> {
    debug_assert!(bits <= 8);
    Some(reader.read_bits(bits)? as u8)
}

fn parse_channel_layout(reader: &mut SimpleBitReader<'_>) -> Option<u8> {
    let base_channel_count = read_u8(reader, 7)?;
    if base_channel_count == 0 {
        return None;
    }
    if read_flag(reader)? {
        let defined_layout = read_u8(reader, 8)?;
        if defined_layout == 0 {
            reader.skip_bits(usize::from(base_channel_count) * 7)?;
        }
    }
    Some(base_channel_count)
}

fn parse_downmix_instruction(
    reader: &mut SimpleBitReader<'_>,
    version: Version,
    base_channel_count: u8,
) -> Option<DownmixInfo> {
    let downmix_id = read_u8(reader, 7)?;
    let target_channel_count = read_u8(reader, 7)?;
    if target_channel_count == 0 {
        return None;
    }
    let _target_layout = read_u8(reader, 8)?;
    if read_flag(reader)? {
        if version == Version::V1 {
            // bsDownmixOffset (4).
            reader.skip_bits(4)?;
        }
        let coeff_bits: usize = match version {
            Version::V0 => 4,
            Version::V1 => 5,
        };
        let total_bits = usize::from(target_channel_count)
            .checked_mul(usize::from(base_channel_count))?
            .checked_mul(coeff_bits)?;
        if total_bits > reader.bits_available() {
            return None;
        }
        reader.skip_bits(total_bits)?;
    }
    Some(DownmixInfo { version, downmix_id, target_channel_count })
}

fn skip_limiter_and_target_loudness(
    reader: &mut SimpleBitReader<'_>,
    is_ducking: bool,
) -> Option<()> {
    if !is_ducking && read_flag(reader)? {
        reader.skip_bits(8)?;
    }
    if read_flag(reader)? {
        reader.skip_bits(6)?;
        if read_flag(reader)? {
            reader.skip_bits(6)?;
        }
    }
    Some(())
}

fn skip_gain_scaling_and_offset(reader: &mut SimpleBitReader<'_>) -> Option<()> {
    if read_flag(reader)? {
        reader.skip_bits(8)?;
    }
    if read_flag(reader)? {
        reader.skip_bits(6)?;
    }
    Some(())
}

fn skip_drc_instructions_basic(reader: &mut SimpleBitReader<'_>) -> Option<()> {
    // drcSetId (6), drcLocation (4), downmixId (7).
    reader.skip_bits(17)?;
    if read_flag(reader)? {
        let count = reader.read_bits(3)?;
        reader.skip_bits(count * 7)?;
    }
    let drc_set_effect = reader.read_bits(16)? as u16;
    skip_limiter_and_target_loudness(reader, (drc_set_effect & DUCKING_EFFECT_MASK) != 0)
}

fn skip_custom_drc_characteristic(reader: &mut SimpleBitReader<'_>) -> Option<()> {
    if !read_flag(reader)? {
        // Sigmoid: bsGain (6), bsIoRatio (4), bsExp (4), flipSign (1).
        reader.skip_bits(15)
    } else {
        // Nodes: bsCharacteristicNodeCount (2), then (count + 1) * (5 + 8)
        // bits.
        let node_count_minus_1 = reader.read_bits(2)?;
        reader.skip_bits((node_count_minus_1 + 1) * 13)
    }
}

fn skip_custom_drc_characteristics(reader: &mut SimpleBitReader<'_>) -> Option<u8> {
    if !read_flag(reader)? {
        return Some(0);
    }
    let count = read_u8(reader, 4)?;
    for _ in 0..count {
        skip_custom_drc_characteristic(reader)?;
    }
    Some(count)
}

fn skip_shape_filters(reader: &mut SimpleBitReader<'_>) -> Option<u8> {
    if !read_flag(reader)? {
        return Some(0);
    }
    let count = read_u8(reader, 4)?;
    for _ in 0..count {
        for _ in 0..4 {
            if read_flag(reader)? {
                reader.skip_bits(5)?;
            }
        }
    }
    Some(count)
}

fn parse_band_characteristic(
    reader: &mut SimpleBitReader<'_>,
    version: Version,
    left_count: u8,
    right_count: u8,
) -> Option<BandCharacteristic> {
    if version == Version::V0 {
        reader.skip_bits(7)?;
        return Some(BandCharacteristic::default());
    }

    if !read_flag(reader)? {
        return Some(BandCharacteristic::default());
    }
    if read_flag(reader)? {
        reader.skip_bits(7)?;
        return Some(BandCharacteristic::default());
    }
    let left_index = read_u8(reader, 4)?;
    let right_index = read_u8(reader, 4)?;
    if (left_index == 0 && right_index == 0) || left_index > left_count || right_index > right_count
    {
        return None;
    }
    Some(BandCharacteristic {
        missing_custom_left: left_index == 0,
        missing_custom_right: right_index == 0,
    })
}

fn parse_gain_set(
    reader: &mut SimpleBitReader<'_>,
    version: Version,
    has_sbr: bool,
    left_count: u8,
    right_count: u8,
    gain_sequence_count: u8,
    gain_sequence_index: &mut i16,
) -> Option<GainSetInfo> {
    // gainCodingProfile (2), gainInterpolationType (1), fullFrame (1),
    // timeAlignment (1), timeDeltaMinPresent (1).
    let gain_coding_profile = read_u8(reader, 2)?;
    reader.skip_bits(3)?;
    if read_flag(reader)? {
        reader.skip_bits(11)?;
    }

    if gain_coding_profile == GAIN_CODING_PROFILE_CONSTANT {
        *gain_sequence_index += 1;
        if version == Version::V1 && *gain_sequence_index >= i16::from(gain_sequence_count) {
            return None;
        }
        return Some(GainSetInfo { band_count: 1, bands: Vec::new() });
    }

    let band_count = read_u8(reader, 4)?;
    if band_count == 0 {
        return None;
    }
    let drc_band_type = if band_count > 1 { read_flag(reader)? } else { false };

    // Time-domain DRC (non-SBR streams or crossover-frequency band splitting)
    // supports at most 4 bands.
    if (!has_sbr || drc_band_type) && band_count > MAX_TIME_DOMAIN_BANDS {
        return None;
    }

    let mut bands = Vec::with_capacity(usize::from(band_count));
    for _ in 0..band_count {
        if version == Version::V1 && read_flag(reader)? {
            *gain_sequence_index = i16::from(read_u8(reader, 6)?);
        } else {
            *gain_sequence_index += 1;
        }
        if version == Version::V1 && *gain_sequence_index >= i16::from(gain_sequence_count) {
            return None;
        }
        bands.push(parse_band_characteristic(reader, version, left_count, right_count)?);
    }

    let border_bits: usize = if drc_band_type { 4 } else { 10 };
    reader.skip_bits(usize::from(band_count - 1) * border_bits)?;
    Some(GainSetInfo { band_count, bands })
}

fn parse_drc_coefficients(
    reader: &mut SimpleBitReader<'_>,
    version: Version,
    has_sbr: bool,
    usac_frame_size: u16,
) -> Option<DrcCoefficients> {
    let drc_location = read_u8(reader, 4)?;
    if read_flag(reader)? {
        let drc_frame_size = (reader.read_bits(15)? as u16) + 1;
        if drc_frame_size != usac_frame_size {
            return None;
        }
    }

    let (
        characteristic_left_count,
        characteristic_right_count,
        shape_filter_count,
        gain_sequence_count,
    ) = match version {
        Version::V1 => {
            let left = skip_custom_drc_characteristics(reader)?;
            let right = skip_custom_drc_characteristics(reader)?;
            let shape = skip_shape_filters(reader)?;
            let seq_count = read_u8(reader, 6)?;
            (left, right, shape, seq_count)
        }
        Version::V0 => (0, 0, 0, 0),
    };

    let gain_set_count = read_u8(reader, 6)?;
    let mut gain_sets = Vec::with_capacity(usize::from(gain_set_count));
    let mut gain_sequence_index: i16 = -1;
    for _ in 0..gain_set_count {
        gain_sets.push(parse_gain_set(
            reader,
            version,
            has_sbr,
            characteristic_left_count,
            characteristic_right_count,
            gain_sequence_count,
            &mut gain_sequence_index,
        )?);
    }
    Some(DrcCoefficients {
        version,
        drc_location,
        characteristic_left_count,
        characteristic_right_count,
        shape_filter_count,
        gain_sets,
    })
}

fn parse_ducking_channels(
    reader: &mut SimpleBitReader<'_>,
    channel_count: usize,
    ducking_mode: DuckingMode,
) -> Option<Vec<u8>> {
    let mut duck_other_seq: Option<u8> = None;
    let mut duck_other_scalings: Vec<Option<u8>> = Vec::new();
    let mut duck_self_groups: Vec<(u8, Option<u8>)> = Vec::new();
    let mut c = 0usize;
    while c < channel_count {
        let bs_gain_set_index = read_u8(reader, 6)?;
        let ducking_scaling = if read_flag(reader)? { Some(read_u8(reader, 4)?) } else { None };
        match ducking_mode {
            DuckingMode::DuckOther => {
                if bs_gain_set_index > 0 {
                    let seq = bs_gain_set_index - 1;
                    if let Some(prev) = duck_other_seq
                        && prev != seq
                    {
                        return None;
                    }
                    duck_other_seq = Some(seq);
                } else if !duck_other_scalings.contains(&ducking_scaling) {
                    duck_other_scalings.push(ducking_scaling);
                }
            }
            DuckingMode::DuckSelf => {
                if bs_gain_set_index > 0 {
                    let group = (bs_gain_set_index - 1, ducking_scaling);
                    if !duck_self_groups.contains(&group) {
                        duck_self_groups.push(group);
                    }
                }
            }
        }
        c += 1;
        if read_flag(reader)? {
            let repeat_count_minus_1 = reader.read_bits(5)?;
            c += repeat_count_minus_1 + 1;
        }
    }
    if c != channel_count {
        return None;
    }
    match ducking_mode {
        DuckingMode::DuckOther => {
            let seq = duck_other_seq?;
            Some(vec![seq; duck_other_scalings.len().max(1)])
        }
        DuckingMode::DuckSelf => {
            Some(duck_self_groups.into_iter().map(|(gain_set_index, _)| gain_set_index).collect())
        }
    }
}

fn parse_gain_set_channel_groups(
    reader: &mut SimpleBitReader<'_>,
    channel_count: usize,
) -> Option<Vec<u8>> {
    let mut unique_gain_set_indices = Vec::new();
    let mut c = 0usize;
    while c < channel_count {
        let bs_gain_set_index = read_u8(reader, 6)?;
        if bs_gain_set_index > 0 {
            let gain_set_index = bs_gain_set_index - 1;
            if !unique_gain_set_indices.contains(&gain_set_index) {
                unique_gain_set_indices.push(gain_set_index);
            }
        }
        c += 1;
        if read_flag(reader)? {
            let repeat_count = reader.read_bits(5)? + 1;
            c += repeat_count;
        }
    }
    (c == channel_count).then_some(unique_gain_set_indices)
}

fn validate_v1_gain_modifiers(
    reader: &mut SimpleBitReader<'_>,
    coef: &DrcCoefficients,
    gain_set: &GainSetInfo,
) -> Option<()> {
    for b in 0..gain_set.band_count {
        let target_left = if read_flag(reader)? { Some(read_u8(reader, 4)?) } else { None };
        let target_right = if read_flag(reader)? { Some(read_u8(reader, 4)?) } else { None };
        skip_gain_scaling_and_offset(reader)?;

        let src = gain_set.bands.get(usize::from(b));
        if let Some(target_left_index) = target_left
            && (target_left_index == 0
                || target_left_index > coef.characteristic_left_count
                || src.is_some_and(|s| s.missing_custom_left))
        {
            return None;
        }
        if let Some(target_right_index) = target_right
            && (target_right_index == 0
                || target_right_index > coef.characteristic_right_count
                || src.is_some_and(|s| s.missing_custom_right))
        {
            return None;
        }
    }

    if gain_set.band_count == 1 && read_flag(reader)? {
        let shape_filter_index = read_u8(reader, 4)?;
        if shape_filter_index == 0 || shape_filter_index > coef.shape_filter_count {
            return None;
        }
    }
    Some(())
}

fn parse_drc_instruction_header(
    reader: &mut SimpleBitReader<'_>,
    version: Version,
) -> Option<DrcInstructionHeader> {
    let drc_set_id = read_u8(reader, 6)?;
    if version == Version::V1 {
        // drcSetComplexityLevel (4).
        reader.skip_bits(4)?;
    }
    let drc_location = read_u8(reader, 4)?;

    let downmix_id_present = match version {
        Version::V0 => true,
        Version::V1 => read_flag(reader)?,
    };
    let mut downmix_id0 = 0u8;
    let mut drc_apply_to_downmix = false;
    let mut downmix_id_count = 1u8;
    if downmix_id_present {
        downmix_id0 = read_u8(reader, 7)?;
        drc_apply_to_downmix = match version {
            Version::V0 => downmix_id0 != 0,
            Version::V1 => read_flag(reader)?,
        };
        if read_flag(reader)? {
            let additional_count = read_u8(reader, 3)?;
            reader.skip_bits(usize::from(additional_count) * 7)?;
            downmix_id_count = 1 + additional_count;
        }
    }

    let drc_set_effect = reader.read_bits(16)? as u16;
    let is_fade = (drc_set_effect & FADE_EFFECT_MASK) != 0;
    let has_non_fade_effect = (drc_set_effect & !FADE_EFFECT_MASK) != 0;
    let ducking_bits = drc_set_effect & DUCKING_EFFECT_MASK;
    let ducking_mode = match ducking_bits {
        0 => None,
        DUCK_OTHER_EFFECT_MASK if (drc_set_effect & !DUCKING_EFFECT_MASK) == 0 => {
            Some(DuckingMode::DuckOther)
        }
        DUCK_SELF_EFFECT_MASK if (drc_set_effect & !DUCKING_EFFECT_MASK) == 0 => {
            Some(DuckingMode::DuckSelf)
        }
        _ => {
            // Per ISO/IEC 23003-4 Table 50, ducking DRC sets must use either
            // EB_DUCK_OTHER or EB_DUCK_SELF exclusively without other effect
            // bits.
            return None;
        }
    };
    skip_limiter_and_target_loudness(reader, ducking_mode.is_some())?;

    let depends_on_drc_set = if read_flag(reader)? {
        Some(read_u8(reader, 6)?)
    } else {
        // noIndependentUse (1).
        reader.skip_bits(1)?;
        None
    };
    if version == Version::V1 {
        // requiresEq (1).
        reader.skip_bits(1)?;
    }

    Some(DrcInstructionHeader {
        drc_set_id,
        drc_location,
        downmix_id0,
        downmix_id_count,
        drc_apply_to_downmix,
        is_fade,
        has_non_fade_effect,
        ducking_mode,
        depends_on_drc_set,
    })
}

fn resolve_instruction_channel_count(
    header: &DrcInstructionHeader,
    version: Version,
    state: &UniDrcState,
) -> Option<usize> {
    if version == Version::V1 && !header.drc_apply_to_downmix {
        return Some(usize::from(state.base_channel_count));
    }
    if header.downmix_id0 != 0
        && header.downmix_id0 != DOWNMIX_ID_ANY
        && header.downmix_id_count == 1
    {
        return state.find_downmix_channel_count(header.downmix_id0).map(usize::from);
    }
    if header.downmix_id0 == DOWNMIX_ID_ANY || header.downmix_id_count > 1 {
        return Some(1);
    }
    Some(usize::from(state.base_channel_count))
}

fn parse_drc_instruction(
    reader: &mut SimpleBitReader<'_>,
    version: Version,
    state: &mut UniDrcState,
) -> Option<()> {
    let header = parse_drc_instruction_header(reader, version)?;
    let groups = if let Some(ducking_mode) = header.ducking_mode {
        parse_ducking_channels(reader, usize::from(state.base_channel_count), ducking_mode)?
    } else {
        let channel_count = resolve_instruction_channel_count(&header, version, state)?;
        let groups = parse_gain_set_channel_groups(reader, channel_count)?;

        let coef = state.find_last_coefficients(header.drc_location);
        for &gain_set_index in &groups {
            match version {
                Version::V0 => skip_gain_scaling_and_offset(reader)?,
                Version::V1 => {
                    let c = coef?;
                    let gain_set = c.gain_sets.get(usize::from(gain_set_index))?;
                    validate_v1_gain_modifiers(reader, c, gain_set)?;
                }
            }
        }
        groups
    };

    state.add_instruction(DrcInstructionInfo {
        version,
        drc_set_id: header.drc_set_id,
        drc_location: header.drc_location,
        depends_on_drc_set: header.depends_on_drc_set,
        is_fade: header.is_fade,
        has_non_fade_effect: header.has_non_fade_effect,
        is_ducking: header.ducking_mode.is_some(),
        gain_set_indices: groups,
    })
}

fn validate_instruction_set<'a>(
    instructions: &[&'a DrcInstructionInfo],
    find_coefficients: impl Fn(u8) -> Option<&'a DrcCoefficients>,
) -> Option<()> {
    // Per ISO/IEC 23003-4 Section 6.3.5, at most 3 DRC sets may be applied
    // simultaneously. Coexisting dependent, fade, and ducking sets allow a
    // decoder to select 4 sets (main + dependent + fade + ducking).
    let has_dependent = instructions.iter().any(|inst| inst.depends_on_drc_set.is_some());
    let has_fade = instructions.iter().any(|inst| inst.is_fade);
    let has_ducking = instructions.iter().any(|inst| inst.is_ducking);
    if has_dependent && has_fade && has_ducking {
        return None;
    }

    let mut is_multiband = Vec::with_capacity(instructions.len());
    let mut gain_element_counts = Vec::with_capacity(instructions.len());
    for inst in instructions {
        // Per ISO/IEC 23003-4 Section 6.3.5, fade and ducking sets are
        // auxiliary overlays rather than dependent sets, and a depended-on DRC
        // set cannot itself depend on another DRC set (or be a fade/ducking
        // set). This prevents dependency cycles, multi-hop chains, and
        // bypassing the simultaneous-set, gain-element, and multi-band limits.
        if (inst.is_fade || inst.is_ducking) && inst.depends_on_drc_set.is_some() {
            return None;
        }
        if let Some(dep_id) = inst.depends_on_drc_set
            && instructions.iter().any(|dep| {
                dep.drc_set_id == dep_id
                    && (dep.depends_on_drc_set.is_some() || dep.is_fade || dep.is_ducking)
            })
        {
            return None;
        }
        let coef = find_coefficients(inst.drc_location);
        let mut multiband = false;
        let mut gain_element_count = 0usize;
        for &gain_set_index in &inst.gain_set_indices {
            let index = usize::from(gain_set_index);
            if index >= MAX_DRC_GAIN_SETS {
                return None;
            }
            let band_count = coef?.gain_sets.get(index)?.band_count;
            if band_count > 1 {
                multiband = true;
            }
            gain_element_count += usize::from(band_count);
        }
        if gain_element_count > MAX_DRC_GAIN_ELEMENTS {
            return None;
        }
        is_multiband.push(multiband);
        gain_element_counts.push(gain_element_count);
    }

    // Active DRC sets share a fixed 12-slot linear node buffer; ensure no
    // simultaneously selectable combination (main + dependent + fade/ducking)
    // exceeds MAX_DRC_GAIN_ELEMENTS.
    let max_fade_elements = instructions
        .iter()
        .zip(&gain_element_counts)
        .filter(|(inst, _)| inst.is_fade)
        .map(|(_, &count)| count)
        .max()
        .unwrap_or(0);
    let max_ducking_elements = instructions
        .iter()
        .zip(&gain_element_counts)
        .filter(|(inst, _)| inst.is_ducking)
        .map(|(_, &count)| count)
        .max()
        .unwrap_or(0);
    if max_fade_elements + max_ducking_elements > MAX_DRC_GAIN_ELEMENTS {
        return None;
    }
    for (inst, &count) in instructions.iter().zip(&gain_element_counts) {
        if inst.is_ducking || (inst.is_fade && !inst.has_non_fade_effect) {
            continue;
        }
        let dep_elements = inst
            .depends_on_drc_set
            .and_then(|dep_id| {
                instructions
                    .iter()
                    .zip(&gain_element_counts)
                    .find(|(dep, _)| dep.drc_set_id == dep_id)
                    .map(|(_, &dep_count)| dep_count)
            })
            .unwrap_or(0);
        if count + dep_elements + max_fade_elements + max_ducking_elements > MAX_DRC_GAIN_ELEMENTS {
            return None;
        }
    }

    // Per ISO/IEC 23003-4 Section 6.3.5, at most one multi-band DRC set may be
    // applied simultaneously. Mutually exclusive multi-band presets are valid,
    // but a multi-band set cannot depend on another multi-band set, nor can a
    // multi-band fade or ducking set coexist with another multi-band set (or
    // carry other effect bits that allow selecting a fade set as both main and
    // fade).
    let multiband_count = is_multiband.iter().filter(|&&mb| mb).count();
    for (inst, &mb) in instructions.iter().zip(&is_multiband) {
        if !mb {
            continue;
        }
        if (inst.is_fade && (inst.has_non_fade_effect || multiband_count > 1))
            || (inst.is_ducking && multiband_count > 1)
        {
            return None;
        }
        if let Some(dep_id) = inst.depends_on_drc_set
            && instructions
                .iter()
                .zip(&is_multiband)
                .any(|(dep, &dep_mb)| dep.drc_set_id == dep_id && dep_mb)
        {
            return None;
        }
    }

    Some(())
}

/// Validates cross-instruction DRC constraints after both v0 and v1 coefficient
/// blocks have been parsed (since v1 coefficients and instructions override v0
/// entries for the same `drcLocation` / `drcSetId`).
fn validate_drc_instructions(state: &UniDrcState) -> Option<()> {
    let mut active_instructions = Vec::with_capacity(state.instructions.len());
    let mut has_v1_instruction_override = false;
    for inst in &state.instructions {
        if inst.version == Version::V0
            && state
                .instructions
                .iter()
                .any(|v1| v1.version == Version::V1 && v1.drc_set_id == inst.drc_set_id)
        {
            has_v1_instruction_override = true;
            continue;
        }
        active_instructions.push(inst);
    }
    validate_instruction_set(&active_instructions, |loc| state.find_last_coefficients(loc))?;

    // Also validate the V0-only set when V1 overrides a V0 instruction or
    // introduces any V1 coefficient block, since first-match or V0-only
    // decoders (e.g. FDK-AAC) may still select the V0 entries without V1
    // coefficients.
    let has_v0_instructions = state.instructions.iter().any(|i| i.version == Version::V0);
    let has_v1_coefficients = state.coefficients.iter().any(|c| c.version == Version::V1);
    if has_v0_instructions && (has_v1_instruction_override || has_v1_coefficients) {
        let v0_instructions: Vec<&DrcInstructionInfo> =
            state.instructions.iter().filter(|inst| inst.version == Version::V0).collect();
        validate_instruction_set(&v0_instructions, |loc| {
            state.find_coefficients(loc, Version::V0)
        })?;
    }

    Some(())
}

fn parse_drc_extension_v1(
    reader: &mut SimpleBitReader<'_>,
    ext_end_bit: usize,
    state: &mut UniDrcState,
) -> Option<()> {
    if read_flag(reader)? {
        let count = read_u8(reader, 7)?;
        for _ in 0..count {
            let downmix = parse_downmix_instruction(reader, Version::V1, state.base_channel_count)?;
            if reader.bits_read() > ext_end_bit {
                return None;
            }
            state.add_downmix_instruction(downmix)?;
        }
    }

    if read_flag(reader)? {
        let coef_count = read_u8(reader, 3)?;
        for _ in 0..coef_count {
            let coef =
                parse_drc_coefficients(reader, Version::V1, state.has_sbr, state.usac_frame_size)?;
            if reader.bits_read() > ext_end_bit {
                return None;
            }
            state.add_coefficients(coef)?;
        }

        let inst_count = read_u8(reader, 6)?;
        for _ in 0..inst_count {
            parse_drc_instruction(reader, Version::V1, state)?;
            if reader.bits_read() > ext_end_bit {
                return None;
            }
        }
    }

    let loud_eq_count = if read_flag(reader)? { read_u8(reader, 4)? } else { 0 };
    if loud_eq_count == 0 {
        let eq_present = read_flag(reader)?;
        if !eq_present {
            return (reader.bits_read() == ext_end_bit).then_some(());
        }
    }
    (reader.bits_read() < ext_end_bit).then_some(())
}

fn parse_uni_drc_config_extension(
    reader: &mut SimpleBitReader<'_>,
    state: &mut UniDrcState,
) -> Option<()> {
    let mut seen_v1_extension = false;
    loop {
        let ext_type = read_u8(reader, 4)?;
        if ext_type == UNI_DRC_CONF_EXT_TERM {
            return Some(());
        }

        let bit_size_len = reader.read_bits(4)?;
        let ext_bit_size = reader.read_bits(bit_size_len + 4)?.checked_add(1)?;
        if ext_bit_size > reader.bits_available() {
            return None;
        }
        let ext_end_bit = reader.bits_read().checked_add(ext_bit_size)?;

        if ext_type == UNI_DRC_CONF_EXT_V1 {
            if seen_v1_extension {
                return None;
            }
            seen_v1_extension = true;
            parse_drc_extension_v1(reader, ext_end_bit, state)?;
        }

        let remaining = ext_end_bit.checked_sub(reader.bits_read())?;
        reader.skip_bits(remaining)?;
    }
}

fn parse_uni_drc_config(data: &[u8], has_sbr: bool, usac_frame_size: u16) -> Option<()> {
    if data.len() > usize::MAX / 8 {
        return None;
    }
    let mut reader = SimpleBitReader::new(data);

    if read_flag(&mut reader)? {
        reader.skip_bits(18)?;
    }
    let downmix_count_v0 = read_u8(&mut reader, 7)?;
    let (coef_basic_count, inst_basic_count) = if read_flag(&mut reader)? {
        (read_u8(&mut reader, 3)?, read_u8(&mut reader, 4)?)
    } else {
        (0, 0)
    };
    let coef_v0_count = read_u8(&mut reader, 3)?;
    let inst_v0_count = read_u8(&mut reader, 6)?;
    let base_channel_count = parse_channel_layout(&mut reader)?;

    let mut state = UniDrcState {
        base_channel_count,
        has_sbr,
        usac_frame_size,
        downmix_instructions: Vec::new(),
        coefficients: Vec::new(),
        instructions: Vec::new(),
    };

    for _ in 0..downmix_count_v0 {
        let downmix =
            parse_downmix_instruction(&mut reader, Version::V0, state.base_channel_count)?;
        state.add_downmix_instruction(downmix)?;
    }

    // drcCoefficientsBasic(): drcLocation (4) + drcCharacteristic (7) = 11
    // bits.
    reader.skip_bits(usize::from(coef_basic_count) * 11)?;
    for _ in 0..inst_basic_count {
        skip_drc_instructions_basic(&mut reader)?;
    }

    for _ in 0..coef_v0_count {
        let coef =
            parse_drc_coefficients(&mut reader, Version::V0, state.has_sbr, state.usac_frame_size)?;
        state.add_coefficients(coef)?;
    }
    for _ in 0..inst_v0_count {
        parse_drc_instruction(&mut reader, Version::V0, &mut state)?;
    }

    if read_flag(&mut reader)? {
        parse_uni_drc_config_extension(&mut reader, &mut state)?;
    }

    validate_drc_instructions(&state)
}
