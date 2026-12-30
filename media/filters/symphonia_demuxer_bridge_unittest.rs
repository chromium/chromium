// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

chromium::import! {
    "//media/filters:symphonia_demuxer_bridge";
}

use rust_gtest_interop::prelude::*;
use symphonia::core::checksum::Crc32;
use symphonia::core::codecs::{audio, video, CodecParameters};
use symphonia::core::formats::probe::Hint;
use symphonia::core::formats::{FormatOptions, SeekMode, SeekTo, Track};
use symphonia::core::io::{MediaSourceStream, MediaSourceStreamOptions, Monitor};
use symphonia::core::meta::MetadataOptions;
use symphonia::core::units::{Duration, Time, TimeBase};
use symphonia_demuxer_bridge::{
    convert_track_info, ffi, map_codec_params, to_demuxer_init_status, to_read_packet_status,
    to_seek_status, SourceHandle,
};

fn create_test_wav(
    sample_rate: u32,
    channels: u16,
    bits_per_sample: u16,
    num_samples: usize,
) -> Vec<u8> {
    let mut data = Vec::new();
    let bytes_per_sample = bits_per_sample / 8;
    let block_align = channels * bytes_per_sample;
    let byte_rate = sample_rate * block_align as u32;
    let data_len = (num_samples * block_align as usize) as u32;
    let riff_len = 36 + data_len;

    // RIFF header
    data.extend_from_slice(b"RIFF");
    data.extend_from_slice(&riff_len.to_le_bytes());
    data.extend_from_slice(b"WAVE");

    // fmt subchunk
    data.extend_from_slice(b"fmt ");
    data.extend_from_slice(&16u32.to_le_bytes());
    data.extend_from_slice(&1u16.to_le_bytes()); // PCM = 1
    data.extend_from_slice(&channels.to_le_bytes());
    data.extend_from_slice(&sample_rate.to_le_bytes());
    data.extend_from_slice(&byte_rate.to_le_bytes());
    data.extend_from_slice(&block_align.to_le_bytes());
    data.extend_from_slice(&bits_per_sample.to_le_bytes());

    // data subchunk
    data.extend_from_slice(b"data");
    data.extend_from_slice(&data_len.to_le_bytes());
    data.resize(data.len() + data_len as usize, 0x12);

    data
}

#[gtest(SymphoniaDemuxerBridgeTest, MapAudioCodecParamsComprehensive)]
fn test_map_audio_codec_params_comprehensive() {
    use audio::well_known::*;

    let cases = [
        (CODEC_ID_AAC, ffi::SymphoniaCodec::Aac, "aac"),
        (CODEC_ID_FLAC, ffi::SymphoniaCodec::Flac, "flac"),
        (CODEC_ID_MP3, ffi::SymphoniaCodec::Mp3, "mp3"),
        (CODEC_ID_OPUS, ffi::SymphoniaCodec::Opus, "opus"),
        (CODEC_ID_VORBIS, ffi::SymphoniaCodec::Vorbis, "vorbis"),
        (CODEC_ID_PCM_ALAW, ffi::SymphoniaCodec::PcmAlaw, "pcm_alaw"),
        (CODEC_ID_PCM_MULAW, ffi::SymphoniaCodec::PcmMulaw, "pcm_mulaw"),
        (CODEC_ID_PCM_F32LE, ffi::SymphoniaCodec::PcmF32, "pcm_f32le"),
        (CODEC_ID_PCM_F32LE_PLANAR, ffi::SymphoniaCodec::PcmF32Planar, "pcm_f32le_planar"),
        (CODEC_ID_PCM_S16LE, ffi::SymphoniaCodec::PcmS16, "pcm_s16le"),
        (CODEC_ID_PCM_S16BE, ffi::SymphoniaCodec::PcmS16be, "pcm_s16be"),
        (CODEC_ID_PCM_S16LE_PLANAR, ffi::SymphoniaCodec::PcmS16Planar, "pcm_s16le_planar"),
        (CODEC_ID_PCM_S24LE, ffi::SymphoniaCodec::PcmS24, "pcm_s24le"),
        (CODEC_ID_PCM_S24BE, ffi::SymphoniaCodec::PcmS24be, "pcm_s24be"),
        (CODEC_ID_PCM_S32LE, ffi::SymphoniaCodec::PcmS32, "pcm_s32le"),
        (CODEC_ID_PCM_S32LE_PLANAR, ffi::SymphoniaCodec::PcmS32Planar, "pcm_s32le_planar"),
        (CODEC_ID_PCM_U8, ffi::SymphoniaCodec::PcmU8, "pcm_u8"),
        (CODEC_ID_PCM_U8_PLANAR, ffi::SymphoniaCodec::PcmU8Planar, "pcm_u8_planar"),
        (audio::CODEC_ID_NULL_AUDIO, ffi::SymphoniaCodec::Unknown, "unknown_audio"),
    ];

    for (codec_id, expected_codec, expected_name) in cases {
        let params = audio::AudioCodecParameters { codec: codec_id, ..Default::default() };
        let codec_params = CodecParameters::Audio(params);

        let (track_type, codec, name) = map_codec_params(&codec_params);
        expect_eq!(track_type, ffi::SymphoniaTrackType::Audio);
        expect_eq!(codec, expected_codec);
        expect_eq!(name, expected_name);
    }
}

#[gtest(SymphoniaDemuxerBridgeTest, MapVideoCodecParamsComprehensive)]
fn test_map_video_codec_params_comprehensive() {
    use video::well_known::*;

    let cases = [
        (CODEC_ID_AV1, ffi::SymphoniaCodec::Av1, "av1"),
        (CODEC_ID_H264, ffi::SymphoniaCodec::H264, "h264"),
        (CODEC_ID_THEORA, ffi::SymphoniaCodec::Theora, "theora"),
        (CODEC_ID_VP8, ffi::SymphoniaCodec::Vp8, "vp8"),
        (CODEC_ID_VP9, ffi::SymphoniaCodec::Vp9, "vp9"),
        (video::CODEC_ID_NULL_VIDEO, ffi::SymphoniaCodec::Unknown, "unknown_video"),
    ];

    for (codec_id, expected_codec, expected_name) in cases {
        let params = video::VideoCodecParameters { codec: codec_id, ..Default::default() };
        let codec_params = CodecParameters::Video(params);

        let (track_type, codec, name) = map_codec_params(&codec_params);
        expect_eq!(track_type, ffi::SymphoniaTrackType::Video);
        expect_eq!(codec, expected_codec);
        expect_eq!(name, expected_name);
    }
}

#[gtest(SymphoniaDemuxerBridgeTest, ConvertTrackInfoAudio)]
fn test_convert_track_info_audio() {
    use symphonia::core::audio::{Channels, Position};

    let mut track = Track::new(1);
    let channels = Channels::Positioned(Position::FRONT_LEFT | Position::FRONT_RIGHT);
    let channel_mask = match channels {
        Channels::Positioned(pos) => pos.bits() as u32,
        _ => 0,
    };

    let params = audio::AudioCodecParameters {
        codec: audio::well_known::CODEC_ID_VORBIS,
        sample_rate: Some(48000),
        channels: Some(channels),
        bits_per_sample: Some(16),
        extra_data: Some(Box::new([1, 2, 3, 4])),
        ..Default::default()
    };
    track.with_codec_params(CodecParameters::Audio(params));
    track.time_base = TimeBase::try_from_recip(48000);
    track.duration = Some(Duration::from(48000u32));
    track.delay = Some(100);
    track.padding = Some(200);

    let info = convert_track_info(&track);
    expect_eq!(info.track_id, 1);
    expect_eq!(info.track_type, ffi::SymphoniaTrackType::Audio);
    expect_eq!(info.codec, ffi::SymphoniaCodec::Vorbis);
    expect_eq!(info.codec_name, "vorbis");
    expect_eq!(info.sample_rate, 48000);
    expect_eq!(info.channels, 2);
    expect_eq!(info.channel_mask, channel_mask);
    expect_eq!(info.bits_per_sample, 16);
    expect_eq!(info.extra_data, vec![1, 2, 3, 4]);
    expect_eq!(info.delay_frames, 100);
    expect_eq!(info.padding_frames, 200);
    expect_eq!(info.duration_us, 1_000_000);
}

#[gtest(SymphoniaDemuxerBridgeTest, ConvertTrackInfoVideo)]
fn test_convert_track_info_video() {
    let mut track = Track::new(2);
    let extra_data = vec![video::VideoExtraData {
        id: video::VIDEO_EXTRA_DATA_ID_NULL,
        data: Box::new([0xDE, 0xAD, 0xBE, 0xEF]),
    }];
    let params = video::VideoCodecParameters {
        codec: video::well_known::CODEC_ID_AV1,
        width: Some(1920),
        height: Some(1080),
        extra_data,
        ..Default::default()
    };
    track.with_codec_params(CodecParameters::Video(params));
    track.time_base = TimeBase::try_from_recip(60);
    track.duration = Some(Duration::from(300u32));

    let info = convert_track_info(&track);
    expect_eq!(info.track_id, 2);
    expect_eq!(info.track_type, ffi::SymphoniaTrackType::Video);
    expect_eq!(info.codec, ffi::SymphoniaCodec::Av1);
    expect_eq!(info.codec_name, "av1");
    expect_eq!(info.width, 1920);
    expect_eq!(info.height, 1080);
    expect_eq!(info.extra_data, vec![0xDE, 0xAD, 0xBE, 0xEF]);
    expect_eq!(info.duration_us, 5_000_000);
}

#[gtest(SymphoniaDemuxerBridgeTest, ConvertTrackInfoEmpty)]
fn test_convert_track_info_empty() {
    let track = Track::new(3);
    let info = convert_track_info(&track);
    expect_eq!(info.track_id, 3);
    expect_eq!(info.track_type, ffi::SymphoniaTrackType::Unknown);
    expect_eq!(info.codec, ffi::SymphoniaCodec::Unknown);
    expect_eq!(info.codec_name, "unknown");
    expect_eq!(info.duration_us, 0);
    expect_eq!(info.start_time_us, 0);
    expect_eq!(info.sample_rate, 0);
    expect_eq!(info.channels, 0);
}

#[gtest(SymphoniaDemuxerBridgeTest, TimeCalculationHelpers)]
fn test_time_calculation_helpers() {
    use symphonia::core::units::Timestamp;
    use symphonia_demuxer_bridge::{calc_duration_us, calc_timestamp_us};

    let tb = TimeBase::try_from_recip(44100);
    expect_eq!(calc_timestamp_us(tb, Timestamp::new(44100)), 1_000_000);
    expect_eq!(calc_timestamp_us(tb, Timestamp::new(0)), 0);
    expect_eq!(calc_duration_us(tb, 44100), 1_000_000);
    expect_eq!(calc_duration_us(tb, 22050), 500_000);

    // None timebase defaults safely to 0
    expect_eq!(calc_timestamp_us(None, Timestamp::new(12345)), 0);
    expect_eq!(calc_duration_us(None, 12345), 0);
}

#[gtest(SymphoniaDemuxerBridgeTest, ProbeWavContainer)]
fn test_probe_wav_container() {
    let wav_data = create_test_wav(44100, 2, 16, 4410);
    let cursor = std::io::Cursor::new(wav_data);
    let mss = MediaSourceStream::new(Box::new(cursor), MediaSourceStreamOptions::default());

    let mut hint = Hint::new();
    hint.with_extension("wav");

    let probe = symphonia::default::get_probe();
    let format_opts = FormatOptions::default();
    let meta_opts = MetadataOptions::default();

    let probed = probe.probe(&hint, mss, format_opts, meta_opts);
    expect_true!(probed.is_ok());

    let mut reader = probed.unwrap();
    expect_eq!(reader.format_info().short_name, "wave");

    let track_info = {
        let tracks = reader.tracks();
        expect_eq!(tracks.len(), 1);
        convert_track_info(&tracks[0])
    };
    let target_track_id = track_info.track_id;

    expect_eq!(track_info.track_type, ffi::SymphoniaTrackType::Audio);
    expect_eq!(track_info.codec, ffi::SymphoniaCodec::PcmS16);
    expect_eq!(track_info.sample_rate, 44100);
    expect_eq!(track_info.channels, 2);

    let packet = reader.next_packet();
    expect_true!(packet.is_ok());
    let packet_opt = packet.unwrap();
    expect_true!(packet_opt.is_some());
    let packet = packet_opt.unwrap();
    expect_eq!(packet.track_id, target_track_id);
    expect_false!(packet.data.is_empty());

    let seek_result = reader.seek(
        SeekMode::Accurate,
        SeekTo::Time { time: Time::from_micros(0), track_id: Some(target_track_id) },
    );
    expect_true!(seek_result.is_ok());
}

#[gtest(SymphoniaDemuxerBridgeTest, ProbeEmptyStream)]
fn test_probe_empty_stream() {
    let cursor = std::io::Cursor::new(Vec::<u8>::new());
    let mss = MediaSourceStream::new(Box::new(cursor), MediaSourceStreamOptions::default());

    let hint = Hint::new();
    let probe = symphonia::default::get_probe();
    let format_opts = FormatOptions::default();
    let meta_opts = MetadataOptions::default();

    let probed = probe.probe(&hint, mss, format_opts, meta_opts);
    expect_false!(probed.is_ok());
}

#[gtest(SymphoniaDemuxerBridgeTest, ErrorMapping)]
fn test_error_mapping() {
    use symphonia::core::errors::Error;

    let err = Error::Unsupported("unsupported");
    let (status, msg) = to_demuxer_init_status(&err);
    expect_eq!(status, ffi::SymphoniaDemuxerInitStatus::UnsupportedFormat);
    expect_true!(msg.contains("unsupported"));

    let err = Error::DecodeError("corrupt");
    let (status, _) = to_demuxer_init_status(&err);
    expect_eq!(status, ffi::SymphoniaDemuxerInitStatus::DecodeError);

    let err = Error::IoError(std::io::Error::from(std::io::ErrorKind::UnexpectedEof));
    let (status, _) = to_demuxer_init_status(&err);
    expect_eq!(status, ffi::SymphoniaDemuxerInitStatus::DecodeError);

    let err = Error::IoError(std::io::Error::other("read failed"));
    let (status, _) = to_demuxer_init_status(&err);
    expect_eq!(status, ffi::SymphoniaDemuxerInitStatus::ReadError);

    let err = Error::LimitError("too large");
    let (status, _) = to_demuxer_init_status(&err);
    expect_eq!(status, ffi::SymphoniaDemuxerInitStatus::LimitError);

    let err = Error::ResetRequired;
    let (status, _) = to_demuxer_init_status(&err);
    expect_eq!(status, ffi::SymphoniaDemuxerInitStatus::GenericError);

    let err = Error::SeekError(symphonia::core::errors::SeekErrorKind::OutOfRange);
    let (status, _) = to_demuxer_init_status(&err);
    expect_eq!(status, ffi::SymphoniaDemuxerInitStatus::GenericError);
}

#[gtest(SymphoniaDemuxerBridgeTest, SeekErrorMapping)]
fn test_seek_error_mapping() {
    use symphonia::core::errors::{Error, SeekErrorKind};

    // Only a target past the end is out of range.
    let (status, _) = to_seek_status(&Error::SeekError(SeekErrorKind::OutOfRange));
    expect_eq!(status, ffi::SymphoniaSeekStatus::OutOfRange);

    // A source that can't seek, or can only seek forward, is an error, so the
    // demuxer does not treat it as end of stream.
    for kind in [SeekErrorKind::Unseekable, SeekErrorKind::ForwardOnly, SeekErrorKind::InvalidTrack]
    {
        let kind_name = format!("{kind:?}");
        let (status, msg) = to_seek_status(&Error::SeekError(kind));
        expect_eq!(status, ffi::SymphoniaSeekStatus::Error);
        expect_true!(msg.contains(&kind_name));
    }

    let (status, _) = to_seek_status(&Error::DecodeError("corrupt"));
    expect_eq!(status, ffi::SymphoniaSeekStatus::ParseError);

    let (status, _) = to_seek_status(&Error::IoError(std::io::Error::other("io failed")));
    expect_eq!(status, ffi::SymphoniaSeekStatus::ReadError);

    let (status, _) =
        to_seek_status(&Error::IoError(std::io::Error::from(std::io::ErrorKind::UnexpectedEof)));
    expect_eq!(status, ffi::SymphoniaSeekStatus::ParseError);
}

#[gtest(SymphoniaDemuxerBridgeTest, ReadPacketErrorMapping)]
fn test_read_packet_error_mapping() {
    use symphonia::core::errors::Error;

    let (status, _) = to_read_packet_status(&Error::IoError(std::io::Error::other("io failed")));
    expect_eq!(status, ffi::SymphoniaReadPacketStatus::ReadError);

    let (status, _) = to_read_packet_status(&Error::IoError(std::io::Error::from(
        std::io::ErrorKind::UnexpectedEof,
    )));
    expect_eq!(status, ffi::SymphoniaReadPacketStatus::ParseError);

    let (status, _) = to_read_packet_status(&Error::DecodeError("corrupt"));
    expect_eq!(status, ffi::SymphoniaReadPacketStatus::ParseError);
}

#[gtest(SymphoniaDemuxerBridgeTest, ProbeWavMultiPacketAndSeek)]
fn test_probe_wav_multi_packet_and_seek() {
    // 2 seconds of 44.1kHz 16-bit stereo PCM audio (88,200 samples)
    let wav_data = create_test_wav(44100, 2, 16, 88200);
    let cursor = std::io::Cursor::new(wav_data);
    let mss = MediaSourceStream::new(Box::new(cursor), MediaSourceStreamOptions::default());

    let mut hint = Hint::new();
    hint.with_extension("wav");

    let probe = symphonia::default::get_probe();
    let probed = probe.probe(&hint, mss, FormatOptions::default(), MetadataOptions::default());
    expect_true!(probed.is_ok());

    let mut reader = probed.unwrap();
    let track_id = reader.tracks()[0].id;
    let timebase = reader.tracks()[0].time_base.unwrap();

    // Read the first packet
    let packet1 = reader.next_packet().expect("Read packet 1 failed").expect("Expected packet 1");
    let packet1_micros = timebase.calc_time_saturating(packet1.pts).as_micros();
    expect_eq!(packet1_micros, 0);

    // Seek to 1 second (1,000,000 microseconds)
    let seek_result = reader.seek(
        SeekMode::Accurate,
        SeekTo::Time { time: Time::from_micros(1_000_000), track_id: Some(track_id) },
    );
    expect_true!(seek_result.is_ok());
    let seeked_to = seek_result.unwrap();
    let seeked_micros = timebase.calc_time_saturating(seeked_to.actual_ts).as_micros();
    // Seek lands on the nearest preceding packet boundary <= 1,000,000 us.
    expect_le!(seeked_micros, 1_000_000);
    expect_gt!(seeked_micros, 950_000);

    // Read packet after seek and verify it begins at the seeked timestamp
    let packet_after_seek =
        reader.next_packet().expect("Read post-seek failed").expect("Expected packet");
    let post_seek_micros = timebase.calc_time_saturating(packet_after_seek.pts).as_micros();
    expect_eq!(post_seek_micros, seeked_micros);
}

#[gtest(SymphoniaDemuxerBridgeTest, SourceHandleUnconnectedAndReset)]
fn test_source_handle_unconnected_and_reset() {
    let handle = SourceHandle::new();
    let res = handle.with_bridge(|_| Ok(()));
    expect_true!(res.is_err());
    expect_eq!(res.unwrap_err().kind(), std::io::ErrorKind::NotConnected);

    handle.reset();
    let res2 = handle.with_bridge(|_| Ok(()));
    expect_true!(res2.is_err());
    expect_eq!(res2.unwrap_err().kind(), std::io::ErrorKind::NotConnected);
}

#[gtest(SymphoniaDemuxerBridgeTest, TrimmedPacketDurWorksAroundMp3Bug)]
fn test_trimmed_packet_dur_works_around_mp3_bug() {
    use symphonia::core::packet::PacketBuilder;
    use symphonia::core::units::{Duration, Timestamp};
    use symphonia_demuxer_bridge::trimmed_packet_dur;

    let partial = PacketBuilder::new()
        .track_id(0)
        .pts(Timestamp::new(-576))
        .trimmed_dur(Duration::new(1152), Some(Timestamp::new(1000)))
        .data(vec![0u8; 4])
        .build();
    // MP1/MP2/MP3 subtract `trim_start` (576) from the untrimmed `dur` (1152).
    expect_eq!(trimmed_packet_dur("mp1", &partial), 576);
    expect_eq!(trimmed_packet_dur("mp2", &partial), 576);
    expect_eq!(trimmed_packet_dur("mp3", &partial), 576);

    // Trailing MP3 padding packet past `end_pts` clamps to 0.
    let all_padding = PacketBuilder::new()
        .track_id(0)
        .pts(Timestamp::new(1500))
        .trimmed_dur(Duration::new(1152), Some(Timestamp::new(1000)))
        .data(vec![0u8; 4])
        .build();
    expect_eq!(trimmed_packet_dur("mp3", &all_padding), 0);

    // Other containers already exclude trim from `packet.dur`, so leave as-is.
    let ogg_packet = PacketBuilder::new()
        .track_id(0)
        .pts(Timestamp::new(0))
        .dur(Duration::new(384))
        .trim_end(Duration::new(576))
        .data(vec![0u8; 4])
        .build();
    expect_eq!(trimmed_packet_dur("ogg", &ogg_packet), 384);
}

#[gtest(SymphoniaDemuxerBridgeTest, ChainedResetDrainsMetadataAndShiftsSplicedTimestamps)]
fn test_chained_reset_drains_metadata_and_shifts_spliced_timestamps() {
    use std::collections::VecDeque;
    use symphonia::core::errors::{Error, Result, SeekErrorKind};
    use symphonia::core::formats::well_known::FORMAT_ID_OGG;
    use symphonia::core::formats::{FormatInfo, FormatReader, MediaInfo, SeekedTo};
    use symphonia::core::meta::well_known::METADATA_ID_VORBIS_COMMENT;
    use symphonia::core::meta::{Metadata, MetadataBuilder, MetadataInfo, MetadataLog};
    use symphonia::core::packet::Packet;
    use symphonia::core::units::Timestamp;
    use symphonia_demuxer_bridge::SymphoniaDemuxerBridge;

    const FAKE_FORMAT_INFO: FormatInfo =
        FormatInfo { format: FORMAT_ID_OGG, short_name: "ogg", long_name: "Ogg" };
    const FAKE_META_INFO: MetadataInfo = MetadataInfo {
        metadata: METADATA_ID_VORBIS_COMMENT,
        short_name: "vorbis",
        long_name: "Vorbis Comment",
    };

    enum Step {
        EmitPacket { track_id: u32, pts_us: i64, dur_us: u64, data_len: usize },
        ResetStream { new_track_id: u32 },
    }

    struct FakeChainedReader {
        media_info: MediaInfo,
        tracks: Vec<Track>,
        metadata: MetadataLog,
        steps: VecDeque<Step>,
    }

    fn make_track(id: u32) -> Track {
        let mut params = audio::AudioCodecParameters::new();
        params.for_codec(audio::well_known::CODEC_ID_VORBIS).with_sample_rate(48_000);
        let mut track = Track::new(id);
        track
            .with_codec_params(CodecParameters::Audio(params))
            .with_time_base(TimeBase::try_from_recip(1_000_000).unwrap());
        track
    }

    impl FormatReader for FakeChainedReader {
        fn format_info(&self) -> &FormatInfo {
            &FAKE_FORMAT_INFO
        }
        fn media_info(&self) -> &MediaInfo {
            &self.media_info
        }
        fn metadata(&mut self) -> Metadata<'_> {
            self.metadata.metadata()
        }
        fn seek(&mut self, _mode: SeekMode, _to: SeekTo) -> Result<SeekedTo> {
            Err(Error::SeekError(SeekErrorKind::Unseekable))
        }
        fn tracks(&self) -> &[Track] {
            &self.tracks
        }
        fn next_packet(&mut self) -> Result<Option<Packet>> {
            match self.steps.pop_front() {
                Some(Step::EmitPacket { track_id, pts_us, dur_us, data_len }) => {
                    Ok(Some(Packet::new(
                        track_id,
                        Timestamp::new(pts_us),
                        Duration::new(dur_us),
                        vec![1u8; data_len],
                    )))
                }
                Some(Step::ResetStream { new_track_id }) => {
                    self.tracks = vec![make_track(new_track_id)];
                    self.metadata.push(MetadataBuilder::new(FAKE_META_INFO).build());
                    Err(Error::ResetRequired)
                }
                None => Ok(None),
            }
        }
        fn into_inner<'s>(self: Box<Self>) -> MediaSourceStream<'s>
        where
            Self: 's,
        {
            MediaSourceStream::new(
                Box::new(std::io::Cursor::new(Vec::<u8>::new())),
                MediaSourceStreamOptions::default(),
            )
        }
    }

    let mut metadata = MetadataLog::default();
    metadata.push(MetadataBuilder::new(FAKE_META_INFO).build());

    let reader = FakeChainedReader {
        media_info: MediaInfo::default(),
        tracks: vec![make_track(1)],
        metadata,
        steps: VecDeque::from([
            // Link 1: [0, 350_000 us)
            Step::EmitPacket { track_id: 1, pts_us: 0, dur_us: 350_000, data_len: 4 },
            // Link 2: leading empty packet must not anchor `ts_offset_us`, then
            // a spliced excerpt starting at 10s (10_000_000 us > 350_000 us).
            Step::ResetStream { new_track_id: 2 },
            Step::EmitPacket { track_id: 2, pts_us: 99_000_000, dur_us: 0, data_len: 0 },
            Step::EmitPacket { track_id: 2, pts_us: 10_000_000, dur_us: 20_000, data_len: 4 },
            Step::EmitPacket { track_id: 2, pts_us: 10_020_000, dur_us: 20_000, data_len: 4 },
            // Link 3: sentinel i64::MAX timestamp must pass through unshifted,
            // then a standard stream restarting at 0 (< 390_000 us).
            Step::ResetStream { new_track_id: 3 },
            Step::EmitPacket { track_id: 3, pts_us: i64::MAX, dur_us: 20_000, data_len: 4 },
            Step::EmitPacket { track_id: 3, pts_us: 0, dur_us: 20_000, data_len: 4 },
        ]),
    };

    let mut bridge = SymphoniaDemuxerBridge::from_reader_for_testing(Box::new(reader));
    expect_true!(bridge.is_metadata_latest_for_testing());

    let pkt1 = bridge.read_packet_for_testing();
    expect_eq!(pkt1.status, ffi::SymphoniaReadPacketStatus::Ok);
    expect_eq!(pkt1.packet.pts_us, 0);
    expect_eq!(pkt1.packet.dts_us, 0);

    // Transition to Link 2: older metadata revision must be drained.
    let reset1 = bridge.read_packet_for_testing();
    expect_eq!(reset1.status, ffi::SymphoniaReadPacketStatus::ResetRequired);
    expect_true!(bridge.is_metadata_latest_for_testing());
    bridge.acknowledge_reset_required();

    // Leading empty packet does not consume `pending_chain_offset`.
    let empty_pkt = bridge.read_packet_for_testing();
    expect_eq!(empty_pkt.status, ffi::SymphoniaReadPacketStatus::Ok);
    expect_true!(empty_pkt.packet.data.is_empty());

    // Spliced 10s timestamp is shifted negatively to start seamlessly at
    // 350_000 us.
    let pkt2 = bridge.read_packet_for_testing();
    expect_eq!(pkt2.status, ffi::SymphoniaReadPacketStatus::Ok);
    expect_eq!(pkt2.packet.pts_us, 350_000);
    expect_eq!(pkt2.packet.dts_us, 350_000);
    let pkt3 = bridge.read_packet_for_testing();
    expect_eq!(pkt3.status, ffi::SymphoniaReadPacketStatus::Ok);
    expect_eq!(pkt3.packet.pts_us, 370_000);
    expect_eq!(pkt3.packet.dts_us, 370_000);

    // Transition to Link 3: metadata stays bounded, invalid sentinel timestamp
    // stays i64::MAX so C++ can reject it, and 0 shifts forward to 390_000 us.
    let reset2 = bridge.read_packet_for_testing();
    expect_eq!(reset2.status, ffi::SymphoniaReadPacketStatus::ResetRequired);
    expect_true!(bridge.is_metadata_latest_for_testing());
    bridge.acknowledge_reset_required();

    let sentinel_pkt = bridge.read_packet_for_testing();
    expect_eq!(sentinel_pkt.status, ffi::SymphoniaReadPacketStatus::Ok);
    expect_eq!(sentinel_pkt.packet.pts_us, i64::MAX);
    expect_eq!(sentinel_pkt.packet.dts_us, i64::MAX);

    let pkt4 = bridge.read_packet_for_testing();
    expect_eq!(pkt4.status, ffi::SymphoniaReadPacketStatus::Ok);
    expect_eq!(pkt4.packet.pts_us, 390_000);
    expect_eq!(pkt4.packet.dts_us, 390_000);
}

// Returns an Ogg page holding `packets`, each shorter than 255 bytes.
fn create_ogg_page(flags: u8, granule: i64, sequence: u32, packets: &[&[u8]]) -> Vec<u8> {
    let mut page = Vec::new();
    page.extend_from_slice(b"OggS");
    page.push(0); // Version.
    page.push(flags);
    page.extend_from_slice(&granule.to_le_bytes());
    page.extend_from_slice(&1u32.to_le_bytes()); // Serial.
    page.extend_from_slice(&sequence.to_le_bytes());
    page.extend_from_slice(&[0; 4]); // CRC, filled in below.
    page.push(packets.len() as u8);
    page.extend(packets.iter().map(|packet| packet.len() as u8));
    for packet in packets {
        page.extend_from_slice(packet);
    }

    let mut crc = Crc32::new(0);
    crc.process_buf_bytes(&page);
    page[22..26].copy_from_slice(&crc.crc().to_le_bytes());
    page
}

// Verify that the Ogg demuxer only trims the end of packets on the last page.
// Some old muxers wrote granule positions that lag one packet behind, so a
// packet can run past the granule position of a page in the middle of the
// stream. Trimming there would drop valid audio.
#[gtest(SymphoniaDemuxerBridgeTest, OggTrimsEndOnlyOnLastPage)]
fn test_ogg_trims_end_only_on_last_page() {
    // Stereo, 48 kHz, 256-sample short blocks.
    let ident =
        [b"\x01vorbis" as &[u8], &[0, 0, 0, 0, 2, 0x80, 0xBB, 0, 0], &[0; 12], &[0xB8, 1]].concat();
    let comment = [b"\x03vorbis" as &[u8], &[0, 0, 0, 0, 0, 0, 0, 0, 1]].concat();
    // A minimal setup header with a single short-block mode.
    let setup =
        [b"\x05vorbis" as &[u8], &[0, 0x42, 0x43, 0x56, 1, 0, 1, 0, 0], &[0; 41], &[0x04]].concat();
    // Every audio packet is a short block. The first packet decodes 128
    // samples that are discarded, and each later packet decodes 128 samples.
    let audio: &[u8] = &[0];

    let ogg_data = [
        create_ogg_page(0x02, 0, 0, &[&ident]),
        create_ogg_page(0, 0, 1, &[&comment, &setup]),
        create_ogg_page(0, 128, 2, &[audio, audio]),
        // The third packet ends at 256, past this page's granule position.
        create_ogg_page(0, 200, 3, &[audio]),
        // The last packet ends at 328, so the last 28 samples are padding.
        create_ogg_page(0x04, 300, 4, &[audio]),
    ]
    .concat();

    let mss = MediaSourceStream::new(
        Box::new(std::io::Cursor::new(ogg_data)),
        MediaSourceStreamOptions::default(),
    );
    let mut hint = Hint::new();
    hint.with_extension("ogg");
    let probed = symphonia::default::get_probe().probe(
        &hint,
        mss,
        FormatOptions::default(),
        MetadataOptions::default(),
    );
    expect_true!(probed.is_ok());
    let mut reader = probed.unwrap();

    let mut durations = Vec::new();
    let mut end_trims = Vec::new();
    while let Ok(Some(packet)) = reader.next_packet() {
        durations.push(packet.dur.get());
        end_trims.push(packet.trim_end.get());
    }
    expect_eq!(durations, vec![0, 128, 128, 100]);
    expect_eq!(end_trims, vec![0, 0, 0, 28]);
}
