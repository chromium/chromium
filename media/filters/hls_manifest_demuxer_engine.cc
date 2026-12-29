// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/hls_manifest_demuxer_engine.h"

#include <optional>
#include <vector>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "crypto/aes_cbc.h"
#include "media/base/audio_codecs.h"
#include "media/base/media_log.h"
#include "media/base/media_track.h"
#include "media/base/media_util.h"
#include "media/base/pipeline_status.h"
#include "media/base/supported_types.h"
#include "media/base/video_codec_string_parsers.h"
#include "media/base/video_codecs.h"
#include "media/filters/hls_network_access_impl.h"
#include "media/filters/manifest_demuxer.h"
#include "media/formats/hls/media_playlist.h"
#include "media/formats/hls/multivariant_playlist.h"
#include "media/formats/hls/parse_status.h"
#include "media/formats/hls/types.h"
#include "media/formats/hls/variant_stream.h"
#include "media/formats/mp4/box_reader.h"

namespace media {

namespace {

constexpr const char* kPrimary = "primary";
constexpr const char* kAudioOverride = "audio-override";

bool ParseAudioCodec(const std::string& codec, AudioType* audio_type) {
  audio_type->codec = StringToAudioCodec(codec);
  audio_type->profile = AudioCodecProfile::kUnknown;
  audio_type->spatial_rendering = false;
  return audio_type->codec != AudioCodec::kUnknown;
}

// These functions are intended to test that there are {audio/video} codecs
// present in the types, and that each codec present is supported. An empty
// list of audioo codecs should not be considered "supported audio" for example.
bool AreAllAudioCodecsSupported(const std::vector<AudioType>& audio_types) {
  if (audio_types.empty()) {
    return false;
  }
  for (const auto& type : audio_types) {
    if (!IsDecoderSupportedAudioType(type)) {
      return false;
    }
  }
  return true;
}

bool AreAllVideoCodecsSupported(const std::vector<VideoType>& video_types) {
  if (video_types.empty()) {
    return false;
  }
  for (const auto& type : video_types) {
    if (!IsDecoderSupportedVideoType(type)) {
      return false;
    }
  }
  return true;
}

hls::RenditionManager::CodecSupportType GetSupportedTypes(
    std::string_view container,
    base::span<const std::string> codecs) {
  std::vector<VideoType> video_formats;
  std::vector<AudioType> audio_formats;
  for (const std::string& codec : codecs) {
    // Try parsing it as a video codec first, which will set `video.codec`
    // to unknown if it fails.
    if (auto result = ParseCodec(codec)) {
      video_formats.push_back({result->codec, result->profile, result->level,
                               result->color_space,
                               gfx::HdrMetadataType::kNone});

      continue;
    }

    AudioType audio;
    if (ParseAudioCodec(codec, &audio)) {
      audio_formats.push_back(audio);
    }
  }

  const bool audio_support = AreAllAudioCodecsSupported(audio_formats);
  const bool video_support = AreAllVideoCodecsSupported(video_formats);

  if (audio_support && video_support) {
    return hls::RenditionManager::CodecSupportType::kSupportedAudioVideo;
  }
  if (audio_support && video_formats.empty()) {
    return hls::RenditionManager::CodecSupportType::kSupportedAudioOnly;
  }
  if (video_support && audio_formats.empty()) {
    return hls::RenditionManager::CodecSupportType::kSupportedVideoOnly;
  }
  return hls::RenditionManager::CodecSupportType::kUnsupported;
}

base::expected<RelaxedParserSupportedType, HlsDemuxerStatus> CheckMP4Bytes(
    base::span<const uint8_t> data) {
  NullMediaLog null;
  std::unique_ptr<mp4::BoxReader> reader;
  auto result = mp4::BoxReader::ReadTopLevelBox(data, &null, &reader);
  if (result == mp4::ParseResult::kOk) {
    return RelaxedParserSupportedType::kMP4;
  }
  return base::unexpected(HlsDemuxerStatus::Codes::kUnsupportedContainer);
}

base::expected<RelaxedParserSupportedType, HlsDemuxerStatus>
CheckBitstreamForContainerMagic(base::span<const uint8_t> data,
                                std::string_view path) {
  if (!data.empty()) {
    constexpr uint8_t kMP4FirstByte = 0x66;
    constexpr uint8_t kMPEGTSFirstByte = 0x47;
    constexpr uint8_t kFMP4FirstByte = 0x00;
    constexpr uint8_t kAACFirstByte = 0xFF;
    constexpr uint8_t kID3FirstByte = 0x49;

    switch (data[0]) {
      case kMP4FirstByte:
      case kFMP4FirstByte: {
        return CheckMP4Bytes(data);
      }
      case kID3FirstByte:
      case kAACFirstByte: {
        // TODO(crbug.com/40253609): Check further bytes in the header.
        return RelaxedParserSupportedType::kAAC;
      }
      case kMPEGTSFirstByte: {
        return RelaxedParserSupportedType::kMP2T;
      }
      default: {
        // Fallback to file extension.
        break;
      }
    }
  }

  // As a fallback, we can try to guess based on the file extension. There's
  // a good possibility that we're missing other magic bytes, or multi-byte
  // headers. We can always try to demux it and parse the data, and fail
  // if that doesn't work.
  if (path.ends_with(".ts")) {
    return RelaxedParserSupportedType::kMP2T;
  } else if (path.ends_with(".mp4")) {
    return RelaxedParserSupportedType::kMP4;
  } else if (path.ends_with(".m4v")) {
    return RelaxedParserSupportedType::kMP4;
  } else if (path.ends_with(".m4s")) {
    return RelaxedParserSupportedType::kMP4;
  } else if (path.ends_with(".m4a")) {
    return RelaxedParserSupportedType::kMP4;
  } else if (path.ends_with(".aac")) {
    return RelaxedParserSupportedType::kAAC;
  }

  return base::unexpected(HlsDemuxerStatus::Codes::kUnsupportedContainer);
}

PipelineStatus ConvertToPiplineStatus(HlsDemuxerStatus&& status) {
  if (status.is_ok()) {
    return OkStatus();
  }
  return {DEMUXER_ERROR_COULD_NOT_PARSE, std::move(status)};
}

using HlsDemuxerStatusCallback = base::OnceCallback<void(HlsDemuxerStatus)>;

HlsDemuxerStatusCallback BindOkContinuation(
    HlsDemuxerStatusCallback err,
    base::OnceCallback<void(HlsDemuxerStatusCallback)> ok) {
  return base::BindOnce(
      [](HlsDemuxerStatusCallback err,
         base::OnceCallback<void(HlsDemuxerStatusCallback)> ok,
         HlsDemuxerStatus status) {
        if (status.is_ok()) {
          std::move(ok).Run(std::move(err));
        } else {
          std::move(err).Run(std::move(status));
        }
      },
      std::move(err), std::move(ok));
}

// Takes two sorted vector<T> and removes the shared elements. This is the
// similar to discarding the intersection in a venn diagram:
//       ╭─────────╮      ╭─────────╮
//    ╭──╯░░░░░░░░░╰──╮╭──╯░░░░░░░░░╰──╮
//  ╭─╯░░░░░░░░░░░░░░╭╰╯╮░░░░░░░░░░░░░░╰─╮
// ╭╯░░░░░░░░░░░░░░░╭╯  ╰╮░░░░░░░░░░░░░░░╰╮
// │░░░░░░░░░░░░░░░░│    │░░░░░░░░░░░░░░░░│
// │░░░░░░░░░░░░░░░░│    │░░░░░░░░░░░░░░░░│
// │░░░░░░░░░░░░░░░░│    │░░░░░░░░░░░░░░░░│
// ╰╮░░░░░░░░░░░░░░░╰╮  ╭╯░░░░░░░░░░░░░░░╭╯
//  ╰─╮░░░░░░░░░░░░░░╰╭╮╯░░░░░░░░░░░░░░╭─╯
//    ╰──╮░░░░░░░░░╭──╯╰──╮░░░░░░░░░╭──╯
//       ╰─────────╯      ╰─────────╯
template <typename T>
std::tuple<std::vector<T>, std::vector<T>> DisjointSets(
    const std::vector<T>& left,
    const std::vector<T>& right) {
  std::vector<T> left_comp;
  std::vector<T> right_comp;
  auto comp = [](const T& A, const T& B) {
    return A.stream_id() < B.stream_id();
  };
  std::set_difference(left.begin(), left.end(), right.begin(), right.end(),
                      std::back_inserter(left_comp), comp);
  std::set_difference(right.begin(), right.end(), left.begin(), left.end(),
                      std::back_inserter(right_comp), comp);
  return std::make_tuple(std::move(left_comp), std::move(right_comp));
}

}  // namespace

HlsManifestDemuxerEngine::~HlsManifestDemuxerEngine() = default;

HlsManifestDemuxerEngine::HlsManifestDemuxerEngine(
    base::SequenceBound<HlsDataSourceProvider> dsp,
    scoped_refptr<base::SequencedTaskRunner> media_task_runner,
    std::unique_ptr<TrackManager> track_manager,
    bool was_already_tainted,
    url::Origin security_origin,
    GURL root_playlist_uri,
    MediaLog* media_log)
    : media_task_runner_(std::move(media_task_runner)),
      track_manager_(std::move(track_manager)),
      security_origin_(std::move(security_origin)),
      root_playlist_uri_(std::move(root_playlist_uri)),
      media_log_(media_log->Clone()),
      network_access_(std::make_unique<HlsNetworkAccessImpl>(std::move(dsp),
                                                             security_origin_)),
      origin_tainted_(was_already_tainted) {
  // This is always created on the main sequence, but used on the media sequence
  DETACH_FROM_SEQUENCE(media_sequence_checker_);
}

void HlsManifestDemuxerEngine::ProcessActionQueue() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);

  if (action_in_progress_ || pending_action_queue_.empty()) {
    return;
  }

  action_in_progress_ = true;
  auto action = std::move(pending_action_queue_.front());
  pending_action_queue_.pop();
  std::move(action).Run(base::BindOnce(
      &HlsManifestDemuxerEngine::OnActionComplete, weak_factory_.GetWeakPtr()));
}

void HlsManifestDemuxerEngine::OnActionComplete() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  CHECK(action_in_progress_);
  action_in_progress_ = false;
  ProcessActionQueue();
}

HlsManifestDemuxerEngine::PlaylistParseInfo::PlaylistParseInfo(
    GURL uri,
    std::vector<std::string> codecs,
    std::string role,
    bool allow_multivariant_playlist)
    : uri(std::move(uri)),
      codecs(std::move(codecs)),
      role(std::move(role)),
      allow_multivariant_playlist(allow_multivariant_playlist) {}

HlsManifestDemuxerEngine::PlaylistParseInfo::~PlaylistParseInfo() {}

HlsManifestDemuxerEngine::PlaylistParseInfo::PlaylistParseInfo(
    const PlaylistParseInfo& copy) = default;

int64_t HlsManifestDemuxerEngine::GetMemoryUsage() {
  return total_stream_memory_;
}

bool HlsManifestDemuxerEngine::WouldTaintOrigin() const {
  return origin_tainted_;
}

bool HlsManifestDemuxerEngine::IsStreaming() const {
  return !is_seekable_;
}

std::string HlsManifestDemuxerEngine::GetName() const {
  return "HlsManifestDemuxer";
}

void HlsManifestDemuxerEngine::StartWaitingForSeek() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  for (auto& [_, rendition] : renditions_) {
    rendition->StartWaitingForSeek();
  }
}

void HlsManifestDemuxerEngine::AbortPendingReads(base::OnceClosure cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
}

bool HlsManifestDemuxerEngine::IsSeekable() const {
  // `IsSeekable()` is only called after the pipeline has completed successfully
  // or the initialization step fails. If init fails, we should report that the
  // player is seekable to keep consistent behavior with other players.
  return is_seekable_.value_or(true);
}

int64_t HlsManifestDemuxerEngine::GetMemoryUsage() const {
  // TODO(crbug.com/40057824): Sum the memory of the renditions and data source
  // providers.
  return 0;
}

void HlsManifestDemuxerEngine::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  pending_action_queue_ = {};

  for (auto& [_, rendition] : renditions_) {
    rendition->Stop();
  }

  network_access_.reset();
  weak_factory_.InvalidateWeakPtrs();

  multivariant_root_.reset();
  rendition_manager_.reset();
  renditions_.clear();
  host_ = nullptr;
}

void HlsManifestDemuxerEngine::SelectVideoTrack(const MediaTrack::Id& track) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (rendition_manager_) {
    rendition_manager_->SetPreferredVideoRendition(track);
  }
}

void HlsManifestDemuxerEngine::SelectAudioTrack(const MediaTrack::Id& track) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (rendition_manager_) {
    rendition_manager_->SetPreferredAudioRendition(track);
  }
}

std::vector<raw_ptr<DemuxerStream>>
HlsManifestDemuxerEngine::FilterDemuxerStreams(
    std::vector<raw_ptr<DemuxerStream>>&& all_streams) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (rendition_manager_) {
    switch (rendition_manager_->GetSupportedStreamTypes()) {
      case hls::RenditionManager::CodecSupportType::kSupportedAudioOnly: {
        std::erase_if(all_streams, [](raw_ptr<DemuxerStream> stream) {
          return stream->type() != DemuxerStream::AUDIO;
        });
        break;
      }
      case hls::RenditionManager::CodecSupportType::kSupportedVideoOnly: {
        std::erase_if(all_streams, [](raw_ptr<DemuxerStream> stream) {
          return stream->type() != DemuxerStream::VIDEO;
        });
        break;
      }
      default:
        break;
    }
  }
  return all_streams;
}

void HlsManifestDemuxerEngine::Seek(base::TimeDelta time,
                                    ManifestDemuxer::SeekCallback cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!network_access_) {
    // The pipeline can call Seek just after an error was surfaced. The error
    // handler resets |network_access_|, so we should just reply with
    // another error here.
    std::move(cb).Run(base::unexpected(PIPELINE_ERROR_ABORT));
    return;
  }

  ProcessAsyncAction<ManifestDemuxer::SeekResponse>(
      std::move(cb), base::BindOnce(&HlsManifestDemuxerEngine::SeekAction,
                                    weak_factory_.GetWeakPtr(), time));
}

void HlsManifestDemuxerEngine::SeekAction(base::TimeDelta time,
                                          ManifestDemuxer::SeekCallback cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  network_access_->AbortPendingReads(base::BindPostTaskToCurrentDefault(
      base::BindOnce(&HlsManifestDemuxerEngine::ContinueSeekInternal,
                     weak_factory_.GetWeakPtr(), time, std::move(cb))));
}

void HlsManifestDemuxerEngine::ContinueSeekInternal(
    base::TimeDelta time,
    ManifestDemuxer::SeekCallback cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  bool buffers_needed = false;
  for (auto& [_, rendition] : renditions_) {
    auto response = rendition->Seek(time);
    if (!response.has_value()) {
      std::move(cb).Run(
          base::unexpected(std::move(response).error().AddHere()));
      return;
    }
    buffers_needed |=
        (ManifestDemuxer::SeekState::kNeedsData == std::move(response).value());
  }
  std::move(cb).Run(buffers_needed ? ManifestDemuxer::SeekState::kNeedsData
                                   : ManifestDemuxer::SeekState::kIsReady);
}

void HlsManifestDemuxerEngine::Initialize(ManifestDemuxerEngineHost* host,
                                          HlsDemuxerStatusCallback status_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);

  host_ = host;
  ProcessAsyncAction<HlsDemuxerStatus>(
      std::move(status_cb),
      base::BindOnce(&HlsManifestDemuxerEngine::InitAction,
                     weak_factory_.GetWeakPtr()));
}

void HlsManifestDemuxerEngine::InitAction(HlsDemuxerStatusCallback status_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  PlaylistParseInfo parse_info(root_playlist_uri_, {}, kPrimary,
                               /*allow_multivariant_playlist=*/true);
  LoadPlaylist(
      parse_info,
      base::BindOnce(&HlsManifestDemuxerEngine::FinishInitialization,
                     weak_factory_.GetWeakPtr(), std::move(status_cb)));
}

void HlsManifestDemuxerEngine::FinishInitialization(HlsDemuxerStatusCallback cb,
                                                    HlsDemuxerStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!status.is_ok()) {
    base::UmaHistogramEnumeration("Media.HLS.InitializationError",
                                  status.code());
  }
  std::move(cb).Run(std::move(status));
}

void HlsManifestDemuxerEngine::RecordMidStreamError(HlsDemuxerStatus::Codes c) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  base::UmaHistogramEnumeration("Media.HLS.PlaybackError", c);
}

void HlsManifestDemuxerEngine::RecordParserFailure(hls::ParseStatus::Codes c) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  base::UmaHistogramSparse("Media.HLS.ParserError", static_cast<int>(c));
}

void HlsManifestDemuxerEngine::ForwardErrorToHost(PipelineStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  CHECK(!status.is_ok());
  if (host_) {
    host_->OnError(std::move(status).AddHere());
  }
}

void HlsManifestDemuxerEngine::Quit(HlsDemuxerStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  CHECK(!status.is_ok());
  RecordMidStreamError(status.code());
  ForwardErrorToHost(ConvertToPiplineStatus(std::move(status)));
}

void HlsManifestDemuxerEngine::CheckActionState(HlsDemuxerStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!status.is_ok()) {
    Quit(std::move(status));
  }
}

void HlsManifestDemuxerEngine::OnTimeUpdate(base::TimeDelta time,
                                            double playback_rate,
                                            ManifestDemuxer::DelayCallback cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  CHECK_LE(renditions_.size(), 3lu);
  ProcessAsyncAction<base::TimeDelta>(
      std::move(cb),
      base::BindOnce(&HlsManifestDemuxerEngine::OnTimeUpdateAction,
                     weak_factory_.GetWeakPtr(), time, playback_rate));
}

void HlsManifestDemuxerEngine::OnTimeUpdateAction(
    base::TimeDelta time,
    double playback_rate,
    ManifestDemuxer::DelayCallback cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  cb = base::BindOnce(&HlsManifestDemuxerEngine::FinishTimeUpdate,
                      weak_factory_.GetWeakPtr(), std::move(cb));
  for (const auto& [role, _] : renditions_) {
    cb = base::BindOnce(&HlsManifestDemuxerEngine::CheckState,
                        weak_factory_.GetWeakPtr(), time, playback_rate, role,
                        std::move(cb));
  }
  std::move(cb).Run(kNoTimestamp);
}

void HlsManifestDemuxerEngine::FinishTimeUpdate(
    ManifestDemuxer::DelayCallback cb,
    base::TimeDelta delay_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  std::move(cb).Run(std::move(delay_time));
}

void HlsManifestDemuxerEngine::CheckState(base::TimeDelta time,
                                          double playback_rate,
                                          std::string role,
                                          ManifestDemuxer::DelayCallback cb,
                                          base::TimeDelta delay_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  DCHECK(renditions_.contains(role));
  renditions_[role]->CheckState(
      time, playback_rate,
      base::BindOnce(&HlsManifestDemuxerEngine::OnStateChecked,
                     weak_factory_.GetWeakPtr(), base::TimeTicks::Now(),
                     delay_time, std::move(cb)));
}

void HlsManifestDemuxerEngine::OnStateChecked(base::TimeTicks start_time,
                                              base::TimeDelta prior_delay,
                                              ManifestDemuxer::DelayCallback cb,
                                              base::TimeDelta new_delay) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (prior_delay == kNoTimestamp) {
    std::move(cb).Run(new_delay);
    return;
  }

  if (new_delay == kNoTimestamp) {
    std::move(cb).Run(prior_delay);
    return;
  }

  base::TimeDelta spent_duration = base::TimeTicks::Now() - start_time;
  if (prior_delay <= spent_duration) {
    std::move(cb).Run(base::Seconds(0));
    return;
  }

  prior_delay -= spent_duration;
  if (prior_delay < new_delay) {
    std::move(cb).Run(prior_delay);
    return;
  }

  std::move(cb).Run(new_delay);
}

void HlsManifestDemuxerEngine::UpdateRenditionManifestUri(
    std::string role,
    GURL uri,
    HlsDemuxerStatusCallback cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  ReadManifest(std::move(uri),
               base::BindOnce(
                   &HlsManifestDemuxerEngine::UpdateMediaPlaylistForRole,
                   weak_factory_.GetWeakPtr(), std::move(role), std::move(cb)));
}

void HlsManifestDemuxerEngine::UpdateMediaPlaylistForRole(
    std::string role,
    HlsDemuxerStatusCallback cb,
    HlsDataSourceProvider::ReadResult maybe_stream) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!maybe_stream.has_value()) {
    std::move(cb).Run(std::move(maybe_stream).error());
    return;
  }
  auto stream = std::move(maybe_stream).value();
  std::optional<url::Origin> manifest_origin = std::nullopt;

  switch (stream->SecurityInfo().response_origins.size()) {
    // A single security origin is the norm, and acceptable.
    case 1: {
      manifest_origin = *stream->SecurityInfo().response_origins.begin();
      break;
    }
    case 0: {
      if (stream->uri().has_value() && stream->uri()->SchemeIs("data")) {
        // Data URIs have no security origin. Any other url should have one.
        break;
      }
      [[fallthrough]];
    }
    default: {
      std::move(cb).Run({HlsDemuxerStatus::Codes::kInvalidManifest,
                         "Manifest origin was insecurely indeterminate"});
      return;
    }
  }

  auto maybe_info = hls::Playlist::IdentifyPlaylist(stream->AsString());
  if (!maybe_info.has_value()) {
    auto error = std::move(maybe_info).error();
    RecordParserFailure(error.code());
    std::move(cb).Run({HlsDemuxerStatus::Codes::kInvalidManifest,
                       std::move(error).AddHere()});
    return;
  }

  if ((*maybe_info).kind != hls::Playlist::Kind::kMediaPlaylist) {
    std::move(cb).Run(HlsDemuxerStatus::Codes::kUpdateRequiresMediaPlaylist);
    return;
  }

  if (!manifest_origin && multivariant_root_) {
    // Media playlists can be loaded from data urls - in which case we just
    // use the multivariant origin.
    manifest_origin = multivariant_root_->SecurityOrigin();
  }

  auto maybe_playlist = ParseMediaPlaylistFromStringSource(
      stream->AsString(), stream->uri().value(),
      manifest_origin.value_or(security_origin_), (*maybe_info).version);
  if (!maybe_playlist.has_value()) {
    auto error = std::move(maybe_playlist).error();
    RecordParserFailure(error.code());
    std::move(cb).Run({HlsDemuxerStatus::Codes::kInvalidManifest,
                       std::move(error).AddHere()});
    return;
  }

  renditions_[role]->UpdatePlaylist(std::move(maybe_playlist).value());
  std::move(cb).Run(OkStatus());
}

void HlsManifestDemuxerEngine::OnRenditionsReselected(
    hls::AdaptationReason reason,
    const hls::VariantStream* variant,
    std::optional<hls::RenditionGroup::RenditionTrack> primary,
    std::optional<hls::RenditionGroup::RenditionTrack> extra) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  ProcessAsyncAction<HlsDemuxerStatus>(
      base::BindOnce(&HlsManifestDemuxerEngine::CheckActionState,
                     weak_factory_.GetWeakPtr()),
      base::BindOnce(&HlsManifestDemuxerEngine::AdaptationAction,
                     weak_factory_.GetWeakPtr(), variant, std::move(primary),
                     std::move(extra)));
}

void HlsManifestDemuxerEngine::AdaptationAction(
    const hls::VariantStream* variant,
    std::optional<hls::RenditionGroup::RenditionTrack> primary,
    std::optional<hls::RenditionGroup::RenditionTrack> extra,
    HlsDemuxerStatusCallback cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);

  OnRenditionsSelected(std::move(cb), variant, std::move(primary),
                       std::move(extra));
}

void HlsManifestDemuxerEngine::UpdateHlsDataSourceStats(
    HlsDataSourceProvider::ReadCb cb,
    HlsDataSourceProvider::ReadResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!result.has_value()) {
    std::move(cb).Run(base::unexpected(std::move(result).error().AddHere()));
    return;
  }
  auto stream = std::move(result).value();
  origin_tainted_ |= stream->SecurityInfo().would_taint_origin;
  total_stream_memory_ = stream->memory_usage();
  std::move(cb).Run(std::move(stream));
}

HlsDataSourceProvider::ReadCb HlsManifestDemuxerEngine::BindStatsUpdate(
    HlsDataSourceProvider::ReadCb cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  return base::BindOnce(&HlsManifestDemuxerEngine::UpdateHlsDataSourceStats,
                        weak_factory_.GetWeakPtr(), std::move(cb));
}

DataSource::FrameOriginPolicy
HlsManifestDemuxerEngine::GetManifestFrameOriginPolicy() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (multivariant_root_ &&
      multivariant_root_->SecurityOrigin() != security_origin_) {
    return DataSource::FrameOriginPolicy::kBlock;
  }
  return DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects;
}

void HlsManifestDemuxerEngine::ReadManifest(const GURL& uri,
                                            HlsDataSourceProvider::ReadCb cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  network_access_->ReadManifest(std::move(uri), BindStatsUpdate(std::move(cb)),
                                GetManifestFrameOriginPolicy());
}

void HlsManifestDemuxerEngine::ReadMediaSegment(
    const hls::MediaSegment& segment,
    bool read_chunked,
    bool include_init,
    HlsDataSourceProvider::ReadCb cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  network_access_->ReadMediaSegment(segment, read_chunked, include_init,
                                    BindStatsUpdate(std::move(cb)));
}

void HlsManifestDemuxerEngine::UpdateNetworkSpeed(uint64_t bps) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (rendition_manager_) {
    rendition_manager_->UpdateNetworkSpeed(bps);
  }
}

void HlsManifestDemuxerEngine::ParsePlaylist(
    HlsDemuxerStatusCallback parse_complete_cb,
    PlaylistParseInfo parse_info,
    HlsDataSourceProvider::ReadResult m_stream) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!m_stream.has_value()) {
    std::move(parse_complete_cb).Run(std::move(m_stream).error().AddHere());
    return;
  }
  auto stream = std::move(m_stream).value();
  std::optional<url::Origin> manifest_origin = std::nullopt;

  switch (stream->SecurityInfo().response_origins.size()) {
    // A single security origin is the norm, and acceptable.
    case 1: {
      manifest_origin = *stream->SecurityInfo().response_origins.begin();
      break;
    }
    case 0: {
      if (stream->uri().has_value() && stream->uri()->SchemeIs("data")) {
        // Data URIs have no security origin. Any other url should have one.
        break;
      }
      [[fallthrough]];
    }
    default: {
      std::move(parse_complete_cb)
          .Run({HlsDemuxerStatus::Codes::kInvalidManifest,
                "Manifest origin was insecurely indeterminate"});
      return;
    }
  }

  // A four hour movie manifest is ~100Kb.
  if (stream->buffer_size() > 102400) {
    MEDIA_LOG(WARNING, media_log_)
        << "Large Manifest detected: " << stream->buffer_size();
  }

  auto m_info = hls::Playlist::IdentifyPlaylist(stream->AsString());
  if (!m_info.has_value()) {
    auto error = std::move(m_info).error();
    RecordParserFailure(error.code());
    std::move(parse_complete_cb)
        .Run({HlsDemuxerStatus::Codes::kInvalidManifest,
              std::move(error).AddHere()});
    return;
  }

  switch ((*m_info).kind) {
    case hls::Playlist::Kind::kMultivariantPlaylist: {
      if (!parse_info.allow_multivariant_playlist) {
        std::move(parse_complete_cb)
            .Run(HlsDemuxerStatus::Codes::kRecursiveMultivariantPlaylists);
        return;
      }
      auto playlist = hls::MultivariantPlaylist::Parse(
          stream->AsString(), stream->uri().value(),
          manifest_origin.value_or(security_origin_), (*m_info).version);
      if (!playlist.has_value()) {
        auto error = std::move(playlist).error();
        RecordParserFailure(error.code());
        std::move(parse_complete_cb)
            .Run({HlsDemuxerStatus::Codes::kInvalidManifest,
                  std::move(error).AddHere()});
        return;
      }
      return OnMultivariantPlaylist(std::move(parse_complete_cb),
                                    std::move(playlist).value());
    }
    case hls::Playlist::Kind::kMediaPlaylist: {
      if (!manifest_origin && multivariant_root_) {
        // Media playlists can be loaded from data urls - in which case we just
        // use the multivariant origin.
        manifest_origin = multivariant_root_->SecurityOrigin();
      }

      auto playlist = ParseMediaPlaylistFromStringSource(
          stream->AsString(), stream->uri().value(),
          manifest_origin.value_or(security_origin_), (*m_info).version);
      if (!playlist.has_value()) {
        auto error = std::move(playlist).error();
        RecordParserFailure(error.code());
        std::move(parse_complete_cb)
            .Run({HlsDemuxerStatus::Codes::kInvalidManifest,
                  std::move(error).AddHere()});
        return;
      }
      return OnMediaPlaylist(std::move(parse_complete_cb),
                             std::move(parse_info),
                             std::move(playlist).value());
    }
  }
}

base::expected<scoped_refptr<hls::MediaPlaylist>, hls::ParseStatus>
HlsManifestDemuxerEngine::ParseMediaPlaylistFromStringSource(
    std::string_view source,
    GURL uri,
    const url::Origin& manifest_origin,
    hls::types::DecimalInteger version) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  return hls::MediaPlaylist::Parse(source, uri, manifest_origin, version,
                                   multivariant_root_.get());
}

void HlsManifestDemuxerEngine::SetEndOfStream(bool ended) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  // If we receive a notice that the stream is no longer ended, assert that
  // the ended stream count is at least greater than zero for sanity checking.
  CHECK(ended || ended_stream_count_);
  if (ended && (++ended_stream_count_ == renditions_.size())) {
    host_->SetEndOfStream();
  }
  if (!ended && (--ended_stream_count_ == renditions_.size() - 1)) {
    host_->UnsetEndOfStream();
  }
}

void HlsManifestDemuxerEngine::AddRenditionForTesting(
    std::string role,
    std::unique_ptr<HlsRendition> test_rendition) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  bool is_seekable = test_rendition->GetDuration().has_value();
  CHECK_EQ(is_seekable_.value_or(is_seekable), is_seekable);
  is_seekable_ = is_seekable;
  renditions_[role] = std::move(test_rendition);
}

void HlsManifestDemuxerEngine::OnMultivariantPlaylist(
    HlsDemuxerStatusCallback parse_complete_cb,
    scoped_refptr<hls::MultivariantPlaylist> playlist) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  CHECK(!rendition_manager_);
  multivariant_root_ = std::move(playlist);
  rendition_manager_ = std::make_unique<hls::RenditionManager>(
      multivariant_root_,
      base::BindRepeating(&HlsManifestDemuxerEngine::OnRenditionsReselected,
                          weak_factory_.GetWeakPtr()),
      base::BindRepeating(&GetSupportedTypes));

  if (!rendition_manager_->HasSelectableVariants()) {
    // This will abort the pending init, and `parse_complete_cb` will not need
    // to be called.
    std::move(parse_complete_cb).Run(HlsDemuxerStatus::Codes::kNoRenditions);
    return;
  }
  rendition_manager_->Reselect(
      base::BindOnce(&HlsManifestDemuxerEngine::OnRenditionsSelected,
                     weak_factory_.GetWeakPtr(), std::move(parse_complete_cb)));
}

HlsDemuxerStatusCallback HlsManifestDemuxerEngine::BindPlaylistLoader(
    hls::RenditionGroup::RenditionTrack rendition,
    const hls::VariantStream& variant,
    std::string rendition_role,
    HlsDemuxerStatusCallback do_next) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  const GURL& rendition_uri = std::get<1>(rendition)->GetUri().value_or(
      variant.GetPrimaryRenditionUri());
  auto existing = renditions_.find(rendition_role);
  if (existing != renditions_.end() &&
      existing->second->MediaPlaylistUri() == rendition_uri) {
    return do_next;
  }

  PlaylistParseInfo parse_info = {rendition_uri, selected_variant_codecs_,
                                  rendition_role};
  return BindOkContinuation(
      std::move(do_next),
      base::BindOnce(&HlsManifestDemuxerEngine::LoadPlaylist,
                     weak_factory_.GetWeakPtr(), std::move(parse_info)));
}

void HlsManifestDemuxerEngine::OnRenditionsSelected(
    HlsDemuxerStatusCallback on_complete,
    const hls::VariantStream* variant,
    std::optional<hls::RenditionGroup::RenditionTrack> primary,
    std::optional<hls::RenditionGroup::RenditionTrack> extra) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!variant || !(primary.has_value() || extra.has_value())) {
    DCHECK(!variant && !primary.has_value() && !extra.has_value());
    std::move(on_complete).Run(HlsDemuxerStatus::Codes::kNoRenditions);
    return;
  }

  // after rebinding the playlists to our internal map, update the set of tracks
  // that we expose to the front end.
  UpdateSelectableTrackLists();

  // Update the codecs list
  std::vector<std::string> no_codecs;
  selected_variant_codecs_ = variant->GetCodecs().value_or(no_codecs);

  if (extra.has_value()) {
    on_complete = BindPlaylistLoader(extra.value(), *variant, kAudioOverride,
                                     std::move(on_complete));
    track_manager_->SetTrackState(std::get<0>(extra.value()),
                                  MediaTrack::State::kActive);
  }
  if (primary.has_value()) {
    on_complete = BindPlaylistLoader(primary.value(), *variant, kPrimary,
                                     std::move(on_complete));
    track_manager_->SetTrackState(std::get<0>(primary.value()),
                                  MediaTrack::State::kActive);
  }
  std::move(on_complete).Run(OkStatus());
}

void HlsManifestDemuxerEngine::UpdateSelectableTrackLists() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  auto audio_seq = rendition_manager_->GetSelectableAudioRenditions();
  auto video_seq = rendition_manager_->GetSelectableVideoRenditions();

  std::vector<MediaTrack> audio_tracks{audio_seq.begin(), audio_seq.end()};
  std::vector<MediaTrack> video_tracks{video_seq.begin(), video_seq.end()};

  auto track_sort = [](const MediaTrack& l, const MediaTrack& r) {
    return l.stream_id() < r.stream_id();
  };

  std::sort(audio_tracks.begin(), audio_tracks.end(), track_sort);
  std::sort(video_tracks.begin(), video_tracks.end(), track_sort);

  auto [old_video, new_video] = DisjointSets(video_tracks_, video_tracks);
  auto [old_audio, new_audio] = DisjointSets(audio_tracks_, audio_tracks);

  for (const auto& track : old_video) {
    track_manager_->RemoveTrack(track);
  }
  for (const auto& track : old_audio) {
    track_manager_->RemoveTrack(track);
  }
  for (const auto& track : new_video) {
    track_manager_->AddTrack(track);
  }
  for (const auto& track : new_audio) {
    track_manager_->AddTrack(track);
  }

  audio_tracks_ = std::move(audio_tracks);
  video_tracks_ = std::move(video_tracks);
}

void HlsManifestDemuxerEngine::LoadPlaylist(
    PlaylistParseInfo parse_info,
    HlsDemuxerStatusCallback on_complete) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  auto uri = parse_info.uri;
  ReadManifest(std::move(uri),
               base::BindOnce(&HlsManifestDemuxerEngine::ParsePlaylist,
                              weak_factory_.GetWeakPtr(),
                              std::move(on_complete), std::move(parse_info)));
}

void HlsManifestDemuxerEngine::OnMediaPlaylist(
    HlsDemuxerStatusCallback parse_complete_cb,
    PlaylistParseInfo parse_info,
    scoped_refptr<hls::MediaPlaylist> playlist) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);

  // TODO(crbug.com/40057824) On stream adaptation, if the codecs are not the
  // same, we'll have to re-create the chunk demuxer role. For now, just
  // assume the codecs are the same.
  auto maybe_exists = renditions_.find(parse_info.role);
  if (maybe_exists != renditions_.end()) {
    maybe_exists->second->UpdatePlaylistURI(parse_info.uri);
    maybe_exists->second->UpdatePlaylist(std::move(playlist));
    std::move(parse_complete_cb).Run(OkStatus());
    return;
  }

  hls::MediaPlaylist* playlist_ptr = playlist.get();
  DetermineStreamContainer(
      playlist_ptr,
      base::BindOnce(&HlsManifestDemuxerEngine::OnStreamContainerDetermined,
                     weak_factory_.GetWeakPtr(), std::move(parse_complete_cb),
                     std::move(parse_info), std::move(playlist)));
}

void HlsManifestDemuxerEngine::OnStreamContainerDetermined(
    HlsDemuxerStatusCallback parse_complete_cb,
    PlaylistParseInfo parse_info,
    scoped_refptr<hls::MediaPlaylist> playlist,
    base::expected<RelaxedParserSupportedType, HlsDemuxerStatus> maybe_mime) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  CHECK(!renditions_.contains(parse_info.role));
  if (!maybe_mime.has_value()) {
    std::move(parse_complete_cb).Run(std::move(maybe_mime).error().AddHere());
    return;
  }

  if (!host_->AddRole(parse_info.role, std::move(maybe_mime).value())) {
    std::move(parse_complete_cb).Run(HlsDemuxerStatus::Codes::kInvalidMimeType);
    return;
  }

  host_->SetSequenceMode(parse_info.role, true);

  auto rendition = HlsRendition::CreateRendition(
      host_, this, parse_info.role, std::move(playlist), parse_info.uri,
      media_log_.get());

  if (parse_info.role == kPrimary) {
    auto duration_or_live = rendition->GetDuration();
    if (duration_or_live.has_value()) {
      host_->SetDuration(duration_or_live->InSecondsF());
    }
  }

  bool seekable = rendition->GetDuration().has_value();
  if (is_seekable_.value_or(seekable) != seekable) {
    std::move(parse_complete_cb)
        .Run(HlsDemuxerStatus::Codes::kMixedVodLiveRenditions);
    return;
  }

  is_seekable_ = seekable;
  renditions_[parse_info.role] = std::move(rendition);
  std::move(parse_complete_cb).Run(OkStatus());
}

void HlsManifestDemuxerEngine::DetermineStreamContainer(
    hls::MediaPlaylist* playlist,
    HlsDemuxerStatusCb<RelaxedParserSupportedType> container_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  const auto& segments = playlist->GetSegments();
  if (segments.empty()) {
    std::move(container_cb)
        .Run(base::unexpected(HlsDemuxerStatus::Codes::kUnsupportedContainer));
    return;
  }

  bool read_chunked = true;
  if (auto enc_data = segments[0]->GetEncryptionData()) {
    switch (enc_data->GetMethod()) {
      case hls::XKeyTagMethod::kAES128:
      case hls::XKeyTagMethod::kAES256: {
        read_chunked = false;
        break;
      }
      default:
        break;
    }
  }

  ReadMediaSegment(
      *segments[0], read_chunked, /*include_init=*/true,
      base::BindOnce(&HlsManifestDemuxerEngine::DetermineBitstreamContainer,
                     weak_factory_.GetWeakPtr(), segments[0],
                     std::move(container_cb)));
}

void HlsManifestDemuxerEngine::DetermineBitstreamContainer(
    scoped_refptr<hls::MediaSegment> segment,
    HlsDemuxerStatusCb<RelaxedParserSupportedType> cb,
    HlsDataSourceProvider::ReadResult maybe_stream) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);

  if (!maybe_stream.has_value()) {
    std::move(cb).Run(base::unexpected(std::move(maybe_stream).error()));
    return;
  }

  auto stream = std::move(maybe_stream).value();
  if (!stream->buffer_size()) {
    std::move(cb).Run(
        base::unexpected(HlsDemuxerStatus::Codes::kNoSegmentData));
    return;
  }

  std::vector<uint8_t> mem;
  base::span<const uint8_t> plaintext;
  if (!segment->GetPlaintextStreamSource(stream->data(), &plaintext, &mem)) {
    std::move(cb).Run(
        base::unexpected(HlsDemuxerStatus::Codes::kUnsupportedCryptoMethod));
    return;
  }

  const auto& path = segment->GetUri().path();
  std::move(cb).Run(CheckBitstreamForContainerMagic(plaintext, path));
}

void HlsManifestDemuxerEngine::OnChunkDemuxerParseWarning(
    std::string role,
    SourceBufferParseWarning warning) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  MEDIA_LOG(WARNING, media_log_)
      << "ParseWarning (" << role << "): " << static_cast<int>(warning);
}

void HlsManifestDemuxerEngine::OnChunkDemuxerTracksChanged(
    std::string role,
    std::unique_ptr<MediaTracks> tracks) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  MEDIA_LOG(WARNING, media_log_) << "TracksChanged for role: " << role;
}

}  // namespace media
