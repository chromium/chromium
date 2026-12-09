// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/demuxer_manager.h"

#include <string_view>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_runner.h"
#include "media/base/cross_origin_data_source.h"
#include "media/base/data_source.h"
#include "media/base/media_switches.h"
#include "media/filters/chunk_demuxer.h"
#include "media/filters/ffmpeg_demuxer.h"
#if BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
#include "media/filters/symphonia_demuxer.h"
#endif  // BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
#include "net/storage_access_api/status.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_HLS_DEMUXER)
#include "base/time/time.h"
#include "media/filters/hls_manifest_demuxer_engine.h"
#include "media/filters/manifest_demuxer.h"
#endif  // BUILDFLAG(ENABLE_HLS_DEMUXER)

namespace media {

namespace {

#if BUILDFLAG(ENABLE_HLS_DEMUXER)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class MimeType {
  kOtherMimeType = 0,
  kApplicationDashXml = 1,
  kApplicationOgg = 2,
  kApplicationMpegUrl = 3,
  kApplicationVndAppleMpegUrl = 4,
  kApplicationXMpegUrl = 5,
  kAudioMpegUrl = 6,
  kAudioXMpegUrl = 7,
  kNonspecificAudio = 8,
  kNonspecificImage = 9,
  kNonspecificVideo = 10,
  kTextVtt = 11,
  kMaxValue = kTextVtt,  // For UMA histograms.
};

#endif  // BUILDFLAG(ENABLE_HLS_DEMUXER)

#if BUILDFLAG(ENABLE_FFMPEG) || BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
// Returns true if `url` represents (or is likely to) a local file.
bool IsLocalFile(const GURL& url) {
  return url.SchemeIsFile() || url.SchemeIsFileSystem() ||
         url.SchemeIs(url::kContentScheme) ||
         url.SchemeIs(url::kContentIDScheme) ||
         url.SchemeIs("chrome-extension");
}
#endif

}  // namespace

DemuxerManager::DemuxerManager(
    Client* client,
    url::Origin security_origin,
    scoped_refptr<base::SequencedTaskRunner> media_task_runner,
    MediaLog* log,
    std::unique_ptr<Demuxer> demuxer_override)
    : client_(client),
      media_task_runner_(std::move(media_task_runner)),
      media_log_(log->Clone()),
      security_origin_(std::move(security_origin)),
      demuxer_override_(std::move(demuxer_override)) {
  DCHECK(client_);
}

DemuxerManager::~DemuxerManager() {
  if (demuxer_override_) {
    DemuxerType type = demuxer_override_->GetDemuxerType();
    if (type == DemuxerType::kStreamProviderDemuxer ||
        type == DemuxerType::kFrameInjectingDemuxer) {
      media_task_runner_->DeleteSoon(FROM_HERE, std::move(demuxer_override_));
    }
  }
  // ManifestDemuxer, FrameInjectingDemuxer and StreamProvider have multiple
  // outstanding weak pointers bound to the media thread, and need to be deleted
  // there.
  if (GetDemuxerType() == DemuxerType::kManifestDemuxer ||
      GetDemuxerType() == DemuxerType::kFrameInjectingDemuxer ||
      GetDemuxerType() == DemuxerType::kStreamProviderDemuxer) {
    // For HLS, `data_source_info_` points into the demuxer, which the media
    // thread may delete before this object is gone.
    data_source_info_ = nullptr;
    media_task_runner_->DeleteSoon(FROM_HERE, std::move(demuxer_));
  }
}

void DemuxerManager::RestartForDemuxerChange(bool is_hls) {
  if (client_ && fallback_allowed_) {
    client_->RestartForDemuxerChange(is_hls);
  }
}

void DemuxerManager::OnPipelineError(PipelineStatus error) {
  DCHECK(client_);

#if BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
  if (error == DEMUXER_ERROR_SYMPHONIA_UNSUPPORTED) {
#if BUILDFLAG(ENABLE_FFMPEG)
    if (fallback_allowed_) {
      return FallBackFromSymphoniaDemuxer(std::move(error));
    }
#endif  // BUILDFLAG(ENABLE_FFMPEG)
    // SymphoniaDemuxer released the data source without stopping it, so stop
    // it here since nothing will take it over.
    if (data_source_) {
      data_source_->Stop();
    }
    return client_->OnError(std::move(error));
  }
#endif  // BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)

  if (!fallback_allowed_) {
    return client_->OnError(std::move(error));
  }

#if BUILDFLAG(ENABLE_HLS_DEMUXER)
  if (error == DEMUXER_ERROR_DETECTED_HLS) {
    hls_fallback_ = true;

    // If we've gotten a request to start HLS fallback and logging, we can
    // assert that data source has been set.
    CHECK(data_source_);
    hls_fallback_tainted_ = data_source_->WouldTaintOrigin();

    // Keep `loaded_url_` at the pre-redirect URL rather than promoting
    // `GetDataSourceUrlAfterRedirects()`, so the HLS manifest fetch follows
    // any redirects opaquely inside the network stack instead of exposing a
    // cross-origin redirect target as a fresh subresource request.
    // The data source must be stopped after the client, after which the
    // old demuxer and data source can be freed.
    client_->StopForDemuxerReset();
    data_source_->Stop();
    FreeResourcesAfterMediaThreadWait(
        /*free_data_source=*/true,
        base::BindOnce(&DemuxerManager::RestartForDemuxerChange,
                       weak_factory_.GetWeakPtr(), /*is_hls=*/true));

    return;
  }
#endif  // BUILDFLAG(ENABLE_HLS_DEMUXER)

  client_->OnError(std::move(error));
}

void DemuxerManager::FreeResourcesAfterMediaThreadWait(bool free_data_source,
                                                       base::OnceClosure cb) {
  // The demuxer and data source must be freed on the main thread, but we have
  // to make sure nothing is using them on the media thread first. So we post a
  // task to the media thread that only bounces back to the main thread, where
  // they are freed.
  std::unique_ptr<DataSource> data_source;
  if (free_data_source) {
    data_source_info_ = nullptr;
    data_source = std::move(data_source_);
  }
  media_task_runner_->PostTask(
      FROM_HERE,
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          [](std::unique_ptr<Demuxer> demuxer,
             std::unique_ptr<DataSource> data_source,
             base::OnceClosure done_cb) {
            demuxer.reset();
            data_source.reset();
            std::move(done_cb).Run();
          },
          std::move(demuxer_), std::move(data_source), std::move(cb))));
}

#if BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER) && BUILDFLAG(ENABLE_FFMPEG)
void DemuxerManager::FallBackFromSymphoniaDemuxer(PipelineStatus error) {
  CHECK(GetDemuxerType() == DemuxerType::kSymphoniaDemuxer);
  CHECK(data_source_);
  symphonia_fallback_ = true;
  MEDIA_LOG(INFO, media_log_.get())
      << "Falling back to FFmpegDemuxer: " << error.message();

  // Stopping the client stops the pipeline and the demuxer. SymphoniaDemuxer
  // released the data source without stopping it before reporting `error`,
  // so only the demuxer is freed and FFmpegDemuxer reads the same data source.
  client_->StopForDemuxerReset();
  FreeResourcesAfterMediaThreadWait(
      /*free_data_source=*/false,
      base::BindOnce(&DemuxerManager::RestartForDemuxerChange,
                     weak_factory_.GetWeakPtr(), /*is_hls=*/false));
}
#endif  // BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER) && BUILDFLAG(ENABLE_FFMPEG)

void DemuxerManager::DisallowFallback() {
  fallback_allowed_ = false;
}

void DemuxerManager::SetLoadedUrl(GURL url) {
  // The URL might be a rather large data:// url, so move it to prevent a
  // copy.
  loaded_url_ = std::move(url);
}

const GURL& DemuxerManager::LoadedUrl() const {
  return loaded_url_;
}

std::optional<double> DemuxerManager::GetDemuxerDuration() {
  if (!demuxer_) {
    return std::nullopt;
  }
  if (demuxer_->GetDemuxerType() != DemuxerType::kChunkDemuxer) {
    return std::nullopt;
  }

  // Use duration from ChunkDemuxer when present. MSE allows users to specify
  // duration as a double. This propagates to the rest of the pipeline as a
  // TimeDelta with potentially reduced precision (limited to Microseconds).
  // ChunkDemuxer returns the full-precision user-specified double. This ensures
  // users can "get" the exact duration they "set".
  // TODO(crbug.com/40243452) Get rid of this static cast.
  return static_cast<ChunkDemuxer*>(demuxer_.get())->GetDuration();
}

std::optional<DemuxerType> DemuxerManager::GetDemuxerType() const {
  if (!demuxer_) {
    return std::nullopt;
  }
  return demuxer_->GetDemuxerType();
}

std::optional<container_names::MediaContainerName>
DemuxerManager::GetContainerForMetrics() {
  if (!demuxer_) {
    return std::nullopt;
  }
  return demuxer_->GetContainerForMetrics();
}

void DemuxerManager::RespondToDemuxerMemoryUsageReport(
    base::OnceCallback<void(int64_t)> cb) {
  if (!demuxer_) {
    return std::move(cb).Run(0);
  }
  switch (demuxer_->GetDemuxerType()) {
    case DemuxerType::kChunkDemuxer:
      // ChunkDemuxer locks while getting the memory size, so we don't have
      // to post cross thread.
      return std::move(cb).Run(demuxer_->GetMemoryUsage());
    default:
      // FFmpegDemuxer is single threaded and only runs on the media thread,
      // so we have to post there and wait for the reply. We can't be sure what
      // other demuxers do.
      // base::Unretained is safe here because |this| is posted for destruction
      // and |this| strongly owns |demuxer_|. See WMPI::ReportMemoryUsage() for
      // more information about destruction order.
      media_task_runner_->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(&Demuxer::GetMemoryUsage,
                         base::Unretained(demuxer_.get())),
          std::move(cb));
      break;
  }
}

void DemuxerManager::DisableDemuxerCanChangeType() {
  demuxer_->DisableCanChangeType();
}

PipelineStatus DemuxerManager::CreateDemuxer(
    bool load_media_source,
    DataSource::Preload preload,
    bool needs_first_frame,
    DemuxerManager::DemuxerCreatedCB on_demuxer_created) {
  // TODO(crbug.com/40243452) return a better error
  if (!client_) {
    return DEMUXER_ERROR_COULD_NOT_OPEN;
  }

  // We can only do a universal suspend for posters, unless the flag is enabled.
  auto suspended_mode = Pipeline::StartType::kSuspendAfterMetadataForAudioOnly;
  if (!needs_first_frame) {
    suspended_mode = Pipeline::StartType::kSuspendAfterMetadata;
  }

#if BUILDFLAG(ENABLE_HLS_DEMUXER)
  if (hls_fallback_ || IsManifestDemuxerURL()) {
    CHECK(!load_media_source);
    std::unique_ptr<Demuxer> demuxer;
    std::tie(data_source_info_, demuxer) = CreateHlsDemuxer();
    SetDemuxer(std::move(demuxer));
    return std::move(on_demuxer_created)
        .Run(demuxer_.get(), suspended_mode, /*is_streaming=*/false,
             /*is_static=*/false);
  }
#endif  // BUILDFLAG(ENABLE_HLS_DEMUXER)

  // TODO(sandersd): FileSystem objects may also be non-static, but due to our
  // caching layer such situations are broken already. http://crbug.com/593159
  bool is_static = true;

  if (demuxer_override_) {
    // TODO(crbug.com/40128583): Should everything else after this block
    // run in the demuxer override case?
    SetDemuxer(std::move(demuxer_override_));
  } else if (!load_media_source) {
#if BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
    // If SymphoniaDemuxer reports `DEMUXER_ERROR_SYMPHONIA_UNSUPPORTED`,
    // `OnPipelineError()` restarts with FFmpegDemuxer.
    if (!symphonia_fallback_ &&
        base::FeatureList::IsEnabled(kSymphoniaDemuxing)) {
      SetDemuxer(CreateSymphoniaDemuxer());
    }
#endif  // BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
    if (!demuxer_) {
#if BUILDFLAG(ENABLE_FFMPEG)
      SetDemuxer(CreateFFmpegDemuxer());
#else
      return DEMUXER_ERROR_PROGRESSIVE_DISABLED;
#endif
    }
  } else {
    DCHECK(!HasDataSource());
    SetDemuxer(CreateChunkDemuxer());
    is_static = false;
  }

  if (!demuxer_) {
    return DEMUXER_ERROR_COULD_NOT_OPEN;
  }

  // A myriad of reasons exists that prevent us from entering a suspended state
  // after metadata is reached - in this case we'll have to do a normal startup.
  if (demuxer_->GetDemuxerType() == DemuxerType::kChunkDemuxer ||
      preload != DataSource::METADATA || client_->CouldPlayIfEnoughData() ||
      IsStreaming()) {
    return std::move(on_demuxer_created)
        .Run(demuxer_.get(), Pipeline::StartType::kNormal, IsStreaming(),
             is_static);
  }

  return std::move(on_demuxer_created)
      .Run(demuxer_.get(), suspended_mode, IsStreaming(), is_static);
}

DataSource* DemuxerManager::GetDataSourceForTesting() const {
  return data_source_.get();
}

void DemuxerManager::SetDataSource(std::unique_ptr<DataSource> data_source) {
  data_source_ = std::move(data_source);
  data_source_info_ = data_source_.get();
}

void DemuxerManager::StopPreloading() {
  CHECK(data_source_);
  data_source_->StopPreloading();
}

void DemuxerManager::SetPreload(DataSource::Preload preload) {
  if (data_source_) {
    data_source_->SetPreload(preload);
  }
}

void DemuxerManager::StopAndResetClient() {
  if (data_source_) {
    data_source_->Stop();
  }
  client_ = nullptr;
  weak_factory_.InvalidateWeakPtrsAndDoom();
}

int64_t DemuxerManager::GetDataSourceMemoryUsage() {
  return data_source_info_ ? data_source_info_->GetMemoryUsage() : 0;
}

void DemuxerManager::OnDataSourcePlaybackRateChange(double rate, bool paused) {
  if (!data_source_) {
    return;
  }
  data_source_->OnMediaPlaybackRateChanged(rate);
  if (!paused) {
    data_source_->OnMediaIsPlaying();
  }
}

void DemuxerManager::DurationChanged() {
}

bool DemuxerManager::WouldTaintOrigin() const {
#if BUILDFLAG(ENABLE_HLS_DEMUXER)
  if (hls_fallback_tainted_) {
    return true;
  }
#endif  // BUILDFLAG(ENABLE_HLS_DEMUXER)
  return data_source_info_ && data_source_info_->WouldTaintOrigin();
}

bool DemuxerManager::HasDataSource() const {
  return data_source_ != nullptr;
}

bool DemuxerManager::HasDemuxer() const {
  return !!demuxer_;
}

bool DemuxerManager::HasDemuxerOverride() const {
  return !!demuxer_override_;
}

std::optional<GURL> DemuxerManager::GetDataSourceUrlAfterRedirects() const {
  if (data_source_) {
    return data_source_->GetUrlAfterRedirects();
  }
  return std::nullopt;
}

bool DemuxerManager::DataSourceFullyBuffered() const {
  return data_source_ && data_source_->AssumeFullyBuffered();
}

bool DemuxerManager::IsStreaming() const {
  return (data_source_info_ && data_source_info_->IsStreaming()) ||
         (demuxer_ && !demuxer_->IsSeekable());
}

bool DemuxerManager::IsLiveContent() const {
  // Manifest demuxer reports true live content accurately, while all other
  // demuxers do not. TODO(crbug.com/40057824): Consider making IsSeekable
  // return an enum class with vod/semi-live/true-live states.
  if (GetDemuxerType() == DemuxerType::kManifestDemuxer) {
    return !demuxer_->IsSeekable();
  }
  return false;
}

bool DemuxerManager::IsManifestDemuxerURL() const {
#if BUILDFLAG(ENABLE_HLS_DEMUXER)
  return loaded_url_.path().ends_with(".m3u8");
#else
  return false;
#endif
}

std::unique_ptr<Demuxer> DemuxerManager::CreateChunkDemuxer() {
  return std::make_unique<ChunkDemuxer>(
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          &DemuxerManager::OnChunkDemuxerOpened, weak_factory_.GetWeakPtr())),
      base::BindPostTaskToCurrentDefault(base::BindRepeating(
          &DemuxerManager::OnProgress, weak_factory_.GetWeakPtr())),
      base::BindPostTaskToCurrentDefault(
          base::BindRepeating(&DemuxerManager::OnEncryptedMediaInitData,
                              weak_factory_.GetWeakPtr())),
      media_log_.get());
}

#if BUILDFLAG(ENABLE_FFMPEG)
std::unique_ptr<Demuxer> DemuxerManager::CreateFFmpegDemuxer() {
  DCHECK(data_source_);
  return std::make_unique<FFmpegDemuxer>(
      media_task_runner_, data_source_.get(),
      base::BindPostTaskToCurrentDefault(
          base::BindRepeating(&DemuxerManager::OnEncryptedMediaInitData,
                              weak_factory_.GetWeakPtr())),
      base::BindPostTaskToCurrentDefault(base::BindRepeating(
          &DemuxerManager::OnMediaTracksUpdated, weak_factory_.GetWeakPtr())),
      media_log_.get(), IsLocalFile(loaded_url_));
}
#endif  // BUILDFLAG(ENABLE_FFMPEG)

#if BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
std::unique_ptr<Demuxer> DemuxerManager::CreateSymphoniaDemuxer() {
  CHECK(data_source_);
  return std::make_unique<SymphoniaDemuxer>(
      media_task_runner_, data_source_.get(),
      base::BindPostTaskToCurrentDefault(
          base::BindRepeating(&DemuxerManager::OnEncryptedMediaInitData,
                              weak_factory_.GetWeakPtr())),
      base::BindPostTaskToCurrentDefault(base::BindRepeating(
          &DemuxerManager::OnMediaTracksUpdated, weak_factory_.GetWeakPtr())),
      media_log_->Clone(),
      // Without FFmpegDemuxer there is nothing to fall back to.
      /*allow_fallback=*/BUILDFLAG(ENABLE_FFMPEG), IsLocalFile(loaded_url_));
}
#endif  // BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)

#if BUILDFLAG(ENABLE_FFMPEG) || BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
void DemuxerManager::OnMediaTracksUpdated(std::unique_ptr<MediaTracks> tracks) {
  DCHECK(demuxer_);

  // For MSE/chunk_demuxer case the media track updates are handled by
  // WebSourceBufferImpl.
  DCHECK(GetDemuxerType() != DemuxerType::kChunkDemuxer);

  // we might be in the process of being destroyed when this happens.
  if (!client_) {
    return;
  }

  for (const auto& track : tracks->tracks()) {
    switch (track->type()) {
      case MediaTrack::Type::kAudio:
      case MediaTrack::Type::kVideo:
        client_->AddTrack(*track);
        break;
      default:
        // Text tracks are not supported through this code path.
        break;
    }
  }
}
#endif  // BUILDFLAG(ENABLE_FFMPEG) || BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)

#if BUILDFLAG(ENABLE_HLS_DEMUXER)
std::tuple<raw_ptr<DataSourceInfo>, std::unique_ptr<Demuxer>>
DemuxerManager::CreateHlsDemuxer() {
  bool would_taint_origin =
      hls_fallback_tainted_ ||
      (data_source_info_ && data_source_info_->WouldTaintOrigin());
  std::unique_ptr<TrackManager> m = std::make_unique<ForwardingTrackManager>(
      BindPostTaskToCurrentDefault(base::BindRepeating(
          &DemuxerManager::AddTrack, weak_factory_.GetWeakPtr())),
      BindPostTaskToCurrentDefault(base::BindRepeating(
          &DemuxerManager::RemoveTrack, weak_factory_.GetWeakPtr())),
      BindPostTaskToCurrentDefault(base::BindRepeating(
          &DemuxerManager::SetTrackState, weak_factory_.GetWeakPtr())));
  auto engine = std::make_unique<HlsManifestDemuxerEngine>(
      client_->GetHlsDataSourceProvider(), media_task_runner_, std::move(m),
      would_taint_origin, security_origin_, loaded_url_, media_log_.get());

  raw_ptr<DataSourceInfo> datasource_info = engine.get();
  return std::make_tuple(
      datasource_info,
      std::make_unique<ManifestDemuxer>(
          media_task_runner_,
          base::BindPostTaskToCurrentDefault(
              base::BindRepeating(&DemuxerManager::DemuxerRequestsSeek,
                                  weak_factory_.GetWeakPtr())),
          std::move(engine), media_log_.get()));
}

void DemuxerManager::AddTrack(const MediaTrack& track) {
  client_->AddTrack(track);
}

void DemuxerManager::RemoveTrack(const MediaTrack& track) {
  client_->RemoveTrack(track);
}

void DemuxerManager::SetTrackState(const MediaTrack& t, MediaTrack::State s) {
  client_->SetTrackState(t, s);
}

#endif

void DemuxerManager::SetDemuxer(std::unique_ptr<Demuxer> demuxer) {
  DCHECK(!demuxer_);
  CHECK(demuxer);

  demuxer_ = std::move(demuxer);
  if (client_) {
    client_->MakeDemuxerThreadDumper(demuxer_.get());
  }
}

void DemuxerManager::OnEncryptedMediaInitData(
    EmeInitDataType init_data_type,
    const std::vector<uint8_t>& init_data) {
  if (client_) {
    client_->OnEncryptedMediaInitData(init_data_type, init_data);
  }
}

void DemuxerManager::OnChunkDemuxerOpened() {
  CHECK(demuxer_);
  CHECK(demuxer_->GetDemuxerType() == DemuxerType::kChunkDemuxer);
  // TODO(crbug.com/40243452) Get rid of this static cast.
  if (client_) {
    client_->OnChunkDemuxerOpened(static_cast<ChunkDemuxer*>(demuxer_.get()));
  }
}

void DemuxerManager::OnProgress() {
  if (client_) {
    client_->OnProgress();
  }
}

void DemuxerManager::DemuxerRequestsSeek(base::TimeDelta time) {
  if (!client_) {
    return;
  }
  client_->DemuxerRequestsSeek(time);
}

}  // namespace media
