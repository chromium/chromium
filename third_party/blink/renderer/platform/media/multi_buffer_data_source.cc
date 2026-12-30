// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/media/multi_buffer_data_source.h"

#include <algorithm>
#include <memory>
#include <ranges>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_span.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "media/base/media_log.h"
#include "media/base/media_switches.h"
#include "net/base/net_errors.h"
#include "third_party/blink/renderer/platform/media/buffered_data_source_host_impl.h"
#include "third_party/blink/renderer/platform/media/multi_buffer_reader.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace blink {

namespace {

// Minimum preload buffer.
const int64_t kMinBufferPreload = 2 << 20;  // 2 Mb
// Maxmimum preload buffer.
const int64_t kMaxBufferPreload = 50 << 20;  // 50 Mb

// If preload_ == METADATA, preloading size will be
// shifted down this many bits. This shift turns
// one Mb into one 32k block.
// This seems to be the smallest amount of preload we can do without
// ending up repeatedly closing and re-opening the connection
// due to read calls after StopPreloading() have been called.
const int64_t kMetadataShift = 6;

// Preload this much extra, then stop preloading until we fall below the
// preload_seconds_.value().
const int64_t kPreloadHighExtra = 1 << 20;  // 1 Mb

// Default pin region size.
// Note that we go over this if preload is calculated high enough.
const int64_t kDefaultPinSize = 25 << 20;  // 25 Mb

// If bitrate is not known, use this.
const int64_t kDefaultBitrate = 200 * 8 << 10;  // 200 Kbps.

// Maximum bitrate for buffer calculations.
const int64_t kMaxBitrate = 20 * 8 << 20;  // 20 Mbps.

// Maximum playback rate for buffer calculations.
const double kMaxPlaybackRate = 25.0;

// Extra buffer accumulation speed, in terms of download buffer.
const int kSlowPreloadPercentage = 10;

// Update buffer sizes every 32 progress updates.
const int kUpdateBufferSizeFrequency = 32;

// How long to we delay a seek after a read?
constexpr base::TimeDelta kSeekDelay = base::Milliseconds(20);

enum class SharedEntryCategory {
  kSameOrigin = 0,
  kDirectCors = 1,
  kBlob = 2,
  kServiceWorker = 3,
  kOther = 4,
  kRedirected = 5,
};

SharedEntryCategory ClassifySharedEntry(const UrlData& url_data) {
  // Check Service Worker before redirects so non-opaque Service Worker
  // synthetic redirects (which keep `ServiceWorkerMode::kAllow`) stay distinct
  // from non-Service-Worker redirects (which use `ServiceWorkerMode::kSkip`).
  if (url_data.was_fetched_via_service_worker()) {
    return SharedEntryCategory::kServiceWorker;
  }
  if (url_data.had_redirect()) {
    return SharedEntryCategory::kRedirected;
  }
  if (url_data.is_cors_cross_origin()) {
    return SharedEntryCategory::kOther;
  }
  const KURL& url = url_data.url();
  if (url.ProtocolIs("blob")) {
    return SharedEntryCategory::kBlob;
  }
  if (!url.ProtocolIsInHttpFamily()) {
    return SharedEntryCategory::kOther;
  }
  if (url_data.security_origin()->IsSameOriginWith(
          SecurityOrigin::Create(url).get())) {
    return SharedEntryCategory::kSameOrigin;
  }
  return url_data.cors_mode() != UrlData::CORS_UNSPECIFIED
             ? SharedEntryCategory::kDirectCors
             : SharedEntryCategory::kOther;
}

bool IsSimpleCategory(SharedEntryCategory category) {
  return category == SharedEntryCategory::kSameOrigin ||
         category == SharedEntryCategory::kDirectCors ||
         category == SharedEntryCategory::kBlob;
}

constexpr bool HasContiguousCategoryLayout(
    MultiBufferDataSource::SharingOutcome same_origin,
    MultiBufferDataSource::SharingOutcome direct_cors,
    MultiBufferDataSource::SharingOutcome blob,
    MultiBufferDataSource::SharingOutcome service_worker,
    MultiBufferDataSource::SharingOutcome other) {
  const int base = std::to_underlying(same_origin);
  return std::to_underlying(direct_cors) == base + 1 &&
         std::to_underlying(blob) == base + 2 &&
         std::to_underlying(service_worker) == base + 3 &&
         std::to_underlying(other) == base + 4;
}

MultiBufferDataSource::SharingOutcome OutcomeForCategory(
    MultiBufferDataSource::SharingOutcome same_origin_base,
    SharedEntryCategory category) {
  using Outcome = MultiBufferDataSource::SharingOutcome;
  static_assert(HasContiguousCategoryLayout(
      Outcome::kHitFullyCachedSameOrigin, Outcome::kHitFullyCachedDirectCors,
      Outcome::kHitFullyCachedBlob, Outcome::kHitFullyCachedServiceWorker,
      Outcome::kHitFullyCachedOther));
  static_assert(HasContiguousCategoryLayout(
      Outcome::kHitPartialSameOrigin, Outcome::kHitPartialDirectCors,
      Outcome::kHitPartialBlob, Outcome::kHitPartialServiceWorker,
      Outcome::kHitPartialOther));
  static_assert(HasContiguousCategoryLayout(
      Outcome::kJoinedOnResponseSameOrigin,
      Outcome::kJoinedOnResponseDirectCors, Outcome::kJoinedOnResponseBlob,
      Outcome::kJoinedOnResponseServiceWorker,
      Outcome::kJoinedOnResponseOther));
  if (category == SharedEntryCategory::kRedirected) {
    if (same_origin_base == Outcome::kJoinedOnResponseSameOrigin) {
      return Outcome::kJoinedOnResponseRedirected;
    }
    // Non-Service-Worker redirects use `ServiceWorkerMode::kSkip` while direct
    // lookups use `kAllow`; a redirected lookup hit is only reachable if
    // `kDisallowMixedOpaqueMediaResponses` is disabled.
    category = SharedEntryCategory::kOther;
  }
  return static_cast<Outcome>(std::to_underlying(same_origin_base) +
                              std::to_underlying(category));
}

}  // namespace

class MultiBufferDataSource::ReadOperation {
 public:
  ReadOperation() = delete;
  ReadOperation(int64_t position,
                base::span<uint8_t> data,
                media::DataSource::ReadCB callback);
  ReadOperation(const ReadOperation&) = delete;
  ReadOperation& operator=(const ReadOperation&) = delete;
  ~ReadOperation();

  // Runs |callback_| with the given |result|, deleting the operation
  // afterwards.
  static void Run(std::unique_ptr<ReadOperation> read_op, int result);

  int64_t position() { return position_; }
  base::span<uint8_t> data() { return data_; }

 private:
  const int64_t position_;
  base::raw_span<uint8_t, DanglingUntriaged> data_;
  media::DataSource::ReadCB callback_;
};

MultiBufferDataSource::ReadOperation::ReadOperation(
    int64_t position,
    base::span<uint8_t> data,
    media::DataSource::ReadCB callback)
    : position_(position), data_(data), callback_(std::move(callback)) {
  DCHECK(callback_);
}

MultiBufferDataSource::ReadOperation::~ReadOperation() {
  DCHECK(!callback_);
}

// static
void MultiBufferDataSource::ReadOperation::Run(
    std::unique_ptr<ReadOperation> read_op,
    int result) {
  std::move(read_op->callback_).Run(result);
}

MultiBufferDataSource::MultiBufferDataSource(
    const scoped_refptr<base::SingleThreadTaskRunner>& task_runner,
    scoped_refptr<UrlData> url_data_arg,
    media::MediaLog* media_log,
    BufferedDataSourceHost* host,
    DownloadingCB downloading_cb,
    LoadType load_type)
    : load_type_(load_type),
      render_task_runner_(task_runner),
      url_data_(std::move(url_data_arg)),
      media_log_(media_log->Clone()),
      host_(host),
      downloading_cb_(std::move(downloading_cb)) {
  weak_ptr_ = weak_factory_.GetWeakPtr();
  DCHECK(host_);
  DCHECK(downloading_cb_);
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  CHECK(url_data_);
  url_data_->Use();
  // Snapshot lookup-hit, full-cache, and cache-disabled state here rather than
  // in `StartCallback()`: `StartCallback()` runs asynchronously (so a partial
  // hit can finish downloading first), opaque redirects swap `url_data_` to a
  // `kCacheDisabled` destination, and a `kNormal` lookup can hit an entry that
  // an earlier `kCacheDisabled` load inserted into an empty index slot.
  if (url_data_->AttachConsumer()) {
    sharing_mode_ = url_data_->FullyCached() ? SharingMode::kHitFullyCached
                                             : SharingMode::kHitPartial;
  } else if (url_data_->cache_lookup_mode() == UrlData::kCacheDisabled) {
    sharing_mode_ = SharingMode::kCacheDisabled;
  }
  url_data_->OnRedirect(
      blink::BindOnce(&MultiBufferDataSource::OnRedirected, weak_ptr_));
}

MultiBufferDataSource::~MultiBufferDataSource() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  url_data_->DetachConsumer();
}

bool MultiBufferDataSource::media_has_played() const {
  return media_has_played_;
}

bool MultiBufferDataSource::AssumeFullyBuffered() const {
  DCHECK(url_data_);
  if (url_data_->url().ProtocolIsInHttpFamily()) {
    return false;
  }
  // A non-HTTP(S) `url()` does not guarantee a local resource: a Service Worker
  // can redirect an HTTP(S) load onto a non-HTTP(S) scheme (e.g. `wss:`), or an
  // extension Service Worker can answer a `chrome-extension:` URL with an
  // HTTP(S) or opaque cross-origin response. Treating such responses as fully
  // buffered forces `streaming_ = false` (allowing seek probes despite
  // `range_supported() == false`) and fails unknown-length streams
  // (crbug.com/599756713). Keep `file:` (including cross-file opaque origins)
  // and non-opaque local `chrome-extension:` Service Worker responses as fully
  // buffered.
  const bool is_http_or_opaque_sw =
      url_data_->request_url().ProtocolIsInHttpFamily() ||
      url_data_->HasOpaqueServiceWorkerResponse() ||
      (url_data_->data_origin().has_value() &&
       url_data_->data_origin()->ProtocolIsInHttpFamily());
  if (is_http_or_opaque_sw &&
      base::FeatureList::IsEnabled(media::kDisallowMixedOpaqueMediaResponses)) {
    return false;
  }
  return true;
}

void MultiBufferDataSource::SetReader(
    std::unique_ptr<MultiBufferReader> reader) {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  base::AutoLock auto_lock(lock_);
  reader_ = std::move(reader);
}

void MultiBufferDataSource::CreateResourceLoader_Locked(
    int64_t first_byte_position,
    int64_t last_byte_position) {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  lock_.AssertAcquired();

  reader_ = std::make_unique<MultiBufferReader>(
      url_data_->multibuffer(), first_byte_position, last_byte_position,
      is_client_audio_element_,
      blink::BindRepeating(&MultiBufferDataSource::ProgressCallback, weak_ptr_),
      render_task_runner_);
  UpdateBufferSizes();
}

const std::string& MultiBufferDataSource::GetMimeType() const {
  return url_data_->mime_type();
}

bool MultiBufferDataSource::HasNoSniff() const {
  return url_data_->has_nosniff();
}

void MultiBufferDataSource::Initialize(InitializeCB init_cb) {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  DCHECK(init_cb);
  DCHECK(!reader_);

  init_cb_ = std::move(init_cb);

  base::AutoLock auto_lock(lock_);
  CreateResourceLoader_Locked(0, kPositionNotSpecified);

  // We're not allowed to call Wait() if data is already available.
  if (reader_->Available()) {
    PostCrossThreadTask(
        *render_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&MultiBufferDataSource::StartCallback, weak_ptr_));

    // When the entire file is already in the cache, we won't get any more
    // progress callbacks, which breaks some expectations. Post a task to
    // make sure that the client gets at least one call each for the progress
    // and loading callbacks.
    PostCrossThreadTask(
        *render_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&MultiBufferDataSource::UpdateProgress,
                            weak_factory_.GetWeakPtr()));
  } else {
    reader_->Wait(
        1, blink::BindOnce(&MultiBufferDataSource::StartCallback, weak_ptr_));
  }
}

void MultiBufferDataSource::OnRedirected(
    const scoped_refptr<UrlData>& new_destination) {
  did_redirect_ = true;

  if (!new_destination) {
    // A failure occurred.
    failed_ = true;
    if (init_cb_) {
      PostCrossThreadTask(
          *render_task_runner_, FROM_HERE,
          CrossThreadBindOnce(&MultiBufferDataSource::StartCallback,
                              weak_ptr_));
    } else {
      base::AutoLock auto_lock(lock_);
      StopInternal_Locked();
    }
    StopLoader();
    if (notify_tainted_cb_ && WouldTaintOrigin()) {
      std::move(notify_tainted_cb_).Run(this);
    }
    return;
  }
  SetReader(nullptr);
  if (new_destination != url_data_) {
    url_data_->DetachConsumer();
    url_data_ = new_destination;
    // `TryInsert()` runs before `RedirectTo()`, so check whether the
    // destination already had a consumer rather than whether it is indexed.
    if (url_data_->AttachConsumer() &&
        sharing_mode_ == SharingMode::kNotShared) {
      sharing_mode_ = SharingMode::kJoinedOnResponse;
    }
  }

  url_data_->OnRedirect(
      blink::BindOnce(&MultiBufferDataSource::OnRedirected, weak_ptr_));

  {
    base::AutoLock auto_lock(lock_);
    if (init_cb_) {
      CreateResourceLoader_Locked(0, kPositionNotSpecified);
      if (reader_->Available()) {
        PostCrossThreadTask(
            *render_task_runner_, FROM_HERE,
            CrossThreadBindOnce(&MultiBufferDataSource::StartCallback,
                                weak_ptr_));
      } else {
        reader_->Wait(1, blink::BindOnce(&MultiBufferDataSource::StartCallback,
                                         weak_ptr_));
      }
    } else if (read_op_) {
      CreateResourceLoader_Locked(read_op_->position(), kPositionNotSpecified);
      if (reader_->Available()) {
        PostCrossThreadTask(
            *render_task_runner_, FROM_HERE,
            CrossThreadBindOnce(&MultiBufferDataSource::ReadTask, weak_ptr_));
      } else {
        reader_->Wait(
            1, blink::BindOnce(&MultiBufferDataSource::ReadTask, weak_ptr_));
      }
    }
  }

  // The "redirect" may just be `reader_` being merged into an existing UrlData,
  // in this case we need to ensure we report the buffered byte ranges from the
  // existing UrlData instance.
  UpdateProgress();

  if (notify_tainted_cb_ && WouldTaintOrigin()) {
    std::move(notify_tainted_cb_).Run(this);
  }
}

void MultiBufferDataSource::SetPreload(media::DataSource::Preload preload) {
  DVLOG(1) << __func__ << "(" << preload << ")";
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  preload_ = preload;
  UpdateBufferSizes();
}

void MultiBufferDataSource::SetTaintedCallback(
    media::DataSource::EventCb callback) {
  notify_tainted_cb_ = std::move(callback);
  if (notify_tainted_cb_ && WouldTaintOrigin()) {
    std::move(notify_tainted_cb_).Run(this);
  }
}

bool MultiBufferDataSource::PassedTimingAllowOriginCheck() {
  return url_data_->passed_timing_allow_origin_check();
}

bool MultiBufferDataSource::WouldTaintOrigin() const {
  return url_data_->is_cors_cross_origin();
}

UrlData::CorsMode MultiBufferDataSource::cors_mode() const {
  return url_data_->cors_mode();
}

void MultiBufferDataSource::OnMediaPlaybackRateChanged(double playback_rate) {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  if (playback_rate < 0 || playback_rate == playback_rate_)
    return;

  playback_rate_ = playback_rate;
  cancel_on_defer_ = false;
  UpdateBufferSizes();
}

void MultiBufferDataSource::OnMediaIsPlaying() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());

  // Always clear this since it can be set by StopPreloading() calls at
  // any point in time.
  cancel_on_defer_ = false;

  if (media_has_played_)
    return;

  media_has_played_ = true;

  // Once we start playing, we need preloading.
  preload_ = AUTO;
  UpdateBufferSizes();
}

/////////////////////////////////////////////////////////////////////////////
// DataSource implementation.
void MultiBufferDataSource::Stop() {
  {
    base::AutoLock auto_lock(lock_);
    StopInternal_Locked();
  }

  PostCrossThreadTask(*render_task_runner_, FROM_HERE,
                      CrossThreadBindOnce(&MultiBufferDataSource::StopLoader,
                                          weak_factory_.GetWeakPtr()));
}

void MultiBufferDataSource::Abort() {
  base::AutoLock auto_lock(lock_);
  DCHECK(!init_cb_);
  if (read_op_)
    ReadOperation::Run(std::move(read_op_), kAborted);

  // Abort does not call StopLoader() since it is typically called prior to a
  // seek or suspend. Let the loader logic make the decision about whether a new
  // loader is necessary upon the seek or resume.
}

void MultiBufferDataSource::SetBitrate(int bitrate) {
  PostCrossThreadTask(
      *render_task_runner_, FROM_HERE,
      CrossThreadBindOnce(&MultiBufferDataSource::SetBitrateTask,
                          weak_factory_.GetWeakPtr(), bitrate));
}

void MultiBufferDataSource::StopPreloading() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  if (!reader_) {
    return;
  }

  cancel_on_defer_ = true;
  if (!loading_) {
    base::AutoLock auto_lock(lock_);
    if (read_op_) {
      // We can't destroy the reader if a read operation is pending.
      // UpdateLoadingState_Locked will take care of it after the
      // operation is done.
      return;
    }
    // Already locked, no need to use SetReader().
    reader_.reset();
  }
}

int64_t MultiBufferDataSource::GetMemoryUsage() {
  // TODO(hubbe): Make more accurate when url_data_ is shared.
  return base::checked_cast<int64_t>(url_data_->CachedSize())
         << url_data_->multibuffer()->block_size_shift();
}

GURL MultiBufferDataSource::GetUrlAfterRedirects() const {
  return GURL(url_data_->url());
}

GURL MultiBufferDataSource::GetUrlDataOrigin() const {
  if (url_data_->data_origin().has_value()) {
    if (url_data_->data_origin()->IsNull() &&
        !url_data_->is_cors_cross_origin()) {
      // A null `data_origin_` represents a non-opaque synthetic service worker
      // response (authored by `security_origin_`), including a `kBasic` or
      // `kDefault` response whose cross-origin URL list was cleared. Preserve
      // the requested path when it is same-origin so relative URLs (such as in
      // HLS playlists) still resolve against it; otherwise return the bare
      // `security_origin_` URL (empty if opaque).
      if (url_data_->security_origin()->IsSameOriginWith(
              SecurityOrigin::Create(url_data_->url()).get())) {
        return GetUrlAfterRedirects();
      }
      return url_data_->security_origin()->ToUrlOrigin().GetURL();
    }
    return GURL(*url_data_->data_origin());
  }
  return GetUrlAfterRedirects();
}

bool MultiBufferDataSource::HasOpaqueServiceWorkerSubstitution() const {
  return url_data_->HasOpaqueServiceWorkerSubstitution();
}

void MultiBufferDataSource::Read(int64_t position,
                                 base::span<uint8_t> data,
                                 media::DataSource::ReadCB read_cb) {
  DVLOG(1) << "Read: " << position << " offset, " << data.size() << " bytes";
  // Reading is not allowed until after initialization.
  DCHECK(!init_cb_);
  DCHECK(read_cb);

  {
    base::AutoLock auto_lock(lock_);
    DCHECK(!read_op_);

    if (stop_signal_received_) {
      std::move(read_cb).Run(kReadError);
      return;
    }

    // Optimization: Try reading from the cache here to get back to
    // muxing as soon as possible. This works because TryReadAt is
    // thread-safe.
    if (reader_) {
      int64_t bytes_read = reader_->TryReadAt(position, data);
      if (bytes_read > 0) {
        bytes_read_ += bytes_read;
        seek_positions_.push_back(position + bytes_read);
        if (seek_positions_.size() == 1) {
          PostDelayedCrossThreadTask(
              *render_task_runner_, FROM_HERE,
              CrossThreadBindOnce(&MultiBufferDataSource::SeekTask,
                                  weak_factory_.GetWeakPtr()),
              kSeekDelay);
        }

        std::move(read_cb).Run(static_cast<int>(bytes_read));
        return;
      }
    }
    read_op_ =
        std::make_unique<ReadOperation>(position, data, std::move(read_cb));
  }

  PostCrossThreadTask(*render_task_runner_, FROM_HERE,
                      CrossThreadBindOnce(&MultiBufferDataSource::ReadTask,
                                          weak_factory_.GetWeakPtr()));
}

bool MultiBufferDataSource::GetSize(int64_t* size_out) {
  base::AutoLock auto_lock(lock_);
  if (total_bytes_ != kPositionNotSpecified) {
    *size_out = total_bytes_;
    return true;
  }
  *size_out = 0;
  return false;
}

bool MultiBufferDataSource::IsStreaming() const {
  return streaming_;
}

/////////////////////////////////////////////////////////////////////////////
// This method is the place where actual read happens,
void MultiBufferDataSource::ReadTask() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());

  base::AutoLock auto_lock(lock_);
  if (stop_signal_received_ || !read_op_)
    return;
  DCHECK(!read_op_->data().empty());

  if (!reader_)
    CreateResourceLoader_Locked(read_op_->position(), kPositionNotSpecified);

  int64_t available = reader_->AvailableAt(read_op_->position());
  if (available < 0) {
    // A failure has occured.
    ReadOperation::Run(std::move(read_op_), kReadError);
    return;
  }
  if (available) {
    auto read_buffer = read_op_->data();
    const size_t to_read =
        std::min(base::checked_cast<size_t>(available), read_buffer.size());
    const int64_t bytes_read =
        reader_->TryReadAt(read_op_->position(), read_buffer.first(to_read));

    bytes_read_ += bytes_read;
    seek_positions_.push_back(read_op_->position() + bytes_read);

    if (bytes_read == 0 && total_bytes_ == kPositionNotSpecified) {
      // We've reached the end of the file and we didn't know the total size
      // before. Update the total size so Read()s past the end of the file will
      // fail like they would if we had known the file size at the beginning.
      total_bytes_ = read_op_->position() + bytes_read;
      if (total_bytes_ != kPositionNotSpecified)
        host_->SetTotalBytes(total_bytes_);
    }

    ReadOperation::Run(std::move(read_op_), static_cast<int>(bytes_read));

    SeekTask_Locked();
  } else {
    reader_->Seek(read_op_->position());
    reader_->Wait(1, blink::BindOnce(&MultiBufferDataSource::ReadTask,
                                     weak_factory_.GetWeakPtr()));
    UpdateLoadingState_Locked(false);
  }
}

void MultiBufferDataSource::SeekTask() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  base::AutoLock auto_lock(lock_);
  SeekTask_Locked();
}

void MultiBufferDataSource::SeekTask_Locked() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  lock_.AssertAcquired();

  if (stop_signal_received_)
    return;

  // A read operation is pending, which will call SeekTask_Locked when
  // it's done. We'll defer any seeking until the read op is done.
  if (read_op_)
    return;

  url_data_->AddBytesRead(bytes_read_);
  bytes_read_ = 0;

  if (reader_) {
    // If we're seeking to a new location, (not just slightly further
    // in the file) and we have more data buffered in that new location
    // than in our current location, then we don't actually seek anywhere.
    // Instead we keep preloading at the old location a while longer.

    int64_t pos = reader_->Tell();
    int64_t available = reader_->Available();

    // Iterate backwards, because if two positions have the same
    // amount of buffered data, we probably want to prefer the latest
    // one in the array.
    for (const auto& new_pos : std::views::reverse(seek_positions_)) {
      int64_t available_at_new_pos = reader_->AvailableAt(new_pos);

      if (total_bytes_ != kPositionNotSpecified) {
        if (new_pos + available_at_new_pos >= total_bytes_) {
          // Buffer reaches end of file, no need to seek here.
          continue;
        }
      }
      if (available_at_new_pos < available) {
        pos = new_pos;
        available = available_at_new_pos;
      }
    }
    reader_->Seek(pos);
  }
  seek_positions_.clear();

  UpdateLoadingState_Locked(false);
}

void MultiBufferDataSource::StopInternal_Locked() {
  lock_.AssertAcquired();
  if (stop_signal_received_)
    return;

  stop_signal_received_ = true;

  // Initialize() isn't part of the DataSource interface so don't call it in
  // response to Stop().
  init_cb_.Reset();

  if (read_op_)
    ReadOperation::Run(std::move(read_op_), kReadError);
}

void MultiBufferDataSource::StopLoader() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  SetReader(nullptr);
}

void MultiBufferDataSource::SetBitrateTask(int bitrate) {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  {
    base::AutoLock auto_lock(lock_);
    if (stop_signal_received_) {
      return;
    }
  }

  bitrate_ = bitrate;
  UpdateBufferSizes();
}

void MultiBufferDataSource::RecordSharingMetrics() const {
  const char* outcome_histogram = load_type_ == LoadType::kHls
                                      ? "Media.UrlIndex.SharingOutcome.HLS"
                                      : "Media.UrlIndex.SharingOutcome.SRC";
  if (sharing_mode_ == SharingMode::kCacheDisabled) {
    base::UmaHistogramEnumeration(outcome_histogram,
                                  SharingOutcome::kCacheDisabled);
    return;
  }
  if (sharing_mode_ == SharingMode::kNotShared) {
    base::UmaHistogramEnumeration(outcome_histogram,
                                  SharingOutcome::kNotShared);
    return;
  }

  const SharedEntryCategory category = ClassifySharedEntry(*url_data_);
  SharingOutcome same_origin_base;
  switch (sharing_mode_) {
    case SharingMode::kHitFullyCached:
      same_origin_base = SharingOutcome::kHitFullyCachedSameOrigin;
      break;
    case SharingMode::kHitPartial:
      same_origin_base = SharingOutcome::kHitPartialSameOrigin;
      break;
    case SharingMode::kJoinedOnResponse:
      same_origin_base = SharingOutcome::kJoinedOnResponseSameOrigin;
      break;
    case SharingMode::kCacheDisabled:
    case SharingMode::kNotShared:
      NOTREACHED();
  }
  base::UmaHistogramEnumeration(outcome_histogram,
                                OutcomeForCategory(same_origin_base, category));

  if (load_type_ == LoadType::kSrc) {
    base::UmaHistogramCounts1000(
        IsSimpleCategory(category)
            ? "Media.UrlIndex.SharedLoadConcurrency.Simple"
            : "Media.UrlIndex.SharedLoadConcurrency.Other",
        url_data_->active_consumer_count());
  }
}

/////////////////////////////////////////////////////////////////////////////
// BufferedResourceLoader callback methods.
void MultiBufferDataSource::StartCallback() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());

  // TODO(crbug.com/40724615): we shouldn't have to lock to signal host().
  base::AutoLock auto_lock(lock_);
  if (stop_signal_received_) {
    return;
  }

  if (!init_cb_) {
    // Can't call SetReader(nullptr) since we are holding the lock.
    reader_.reset();
    return;
  }

  // All responses must be successful. Resources that are assumed to be fully
  // buffered must have a known content length.
  bool success =
      reader_ && reader_->Available() > 0 && url_data_ &&
      (!AssumeFullyBuffered() || url_data_->length() != kPositionNotSpecified);

  if (success) {
    total_bytes_ = url_data_->length();
    streaming_ =
        !AssumeFullyBuffered() && (total_bytes_ == kPositionNotSpecified ||
                                   !url_data_->range_supported());

    media_log_->SetProperty<media::MediaLogProperty::kTotalBytes>(total_bytes_);
    media_log_->SetProperty<media::MediaLogProperty::kIsStreaming>(streaming_);
  } else {
    // Can't call SetReader(nullptr) since we are holding the lock.
    reader_.reset();
  }

  if (success) {
    if (total_bytes_ != kPositionNotSpecified) {
      host_->SetTotalBytes(total_bytes_);
      if (AssumeFullyBuffered())
        host_->AddBufferedByteRange(0, total_bytes_);
    }

    media_log_->SetProperty<media::MediaLogProperty::kIsRangeHeaderSupported>(
        url_data_->range_supported());
    RecordSharingMetrics();
  }

  if (notify_tainted_cb_ && WouldTaintOrigin()) {
    std::move(notify_tainted_cb_).Run(this);
  }

  PostCrossThreadTask(*render_task_runner_, FROM_HERE,
                      CrossThreadBindOnce(std::move(init_cb_), success));

  UpdateBufferSizes();

  // Even if data is cached, say that we're loading at this point for
  // compatibility.
  UpdateLoadingState_Locked(true);
}

void MultiBufferDataSource::ProgressCallback(int64_t begin, int64_t end) {
  DVLOG(1) << __func__ << "(" << begin << ", " << end << ")";
  DCHECK(render_task_runner_->BelongsToCurrentThread());

  base::AutoLock auto_lock(lock_);
  if (stop_signal_received_)
    return;

  if (AssumeFullyBuffered())
    return;

  if (end > begin)
    host_->AddBufferedByteRange(begin, end);

  if (buffer_size_update_counter_ > 0)
    buffer_size_update_counter_--;
  else
    UpdateBufferSizes();

  UpdateLoadingState_Locked(false);
}

void MultiBufferDataSource::UpdateLoadingState_Locked(bool force_loading) {
  DVLOG(1) << __func__;
  lock_.AssertAcquired();
  if (AssumeFullyBuffered())
    return;
  // Update loading state.
  bool is_loading = !!reader_ && reader_->IsLoading();
  if (force_loading || is_loading != loading_) {
    bool loading = is_loading || force_loading;

    if (!loading && cancel_on_defer_) {
      if (read_op_) {
        // We can't destroy the reader if a read operation is pending.
        // UpdateLoadingState_Locked will be called again when the read
        // operation is done.
        return;
      }
      // Already locked, no need to use SetReader().
      reader_.reset();
    }

    loading_ = loading;
    downloading_cb_.Run(loading_);
  }
}

void MultiBufferDataSource::UpdateProgress() {
  DCHECK(render_task_runner_->BelongsToCurrentThread());
  if (reader_) {
    uint64_t available = reader_->Available();
    uint64_t pos = reader_->Tell();
    ProgressCallback(pos, pos + available);
  }
}

void MultiBufferDataSource::UpdateBufferSizes() {
  DVLOG(1) << __func__;
  if (!reader_)
    return;

  buffer_size_update_counter_ = kUpdateBufferSizeFrequency;

  // Use a default bit rate if unknown and clamp to prevent overflow.
  int64_t bitrate = std::clamp<int64_t>(bitrate_, 0, kMaxBitrate);
  if (bitrate == 0)
    bitrate = kDefaultBitrate;

  // Only scale the buffer window for playback rates greater than 1.0 in
  // magnitude and clamp to prevent overflow.
  double playback_rate = playback_rate_;

  playback_rate = std::max(playback_rate, 1.0);
  playback_rate = std::min(playback_rate, kMaxPlaybackRate);

  int64_t bytes_per_second = (bitrate / 8.0) * playback_rate;

  // Preload 10 seconds of data, clamped to some min/max value.
  int64_t preload = std::clamp(preload_seconds_.value() * bytes_per_second,
                               kMinBufferPreload, kMaxBufferPreload);

  // Increase buffering slowly at a rate of 10% of data downloaded so
  // far, maxing out at the preload size.
  int64_t extra_buffer = std::min(
      preload, url_data_->BytesReadFromCache() * kSlowPreloadPercentage / 100);

  // Add extra buffer to preload.
  preload += extra_buffer;

  // We preload this much, then we stop unil we read |preload| before resuming.
  int64_t preload_high = preload + kPreloadHighExtra;

  // We pin a few seconds of data behind the current reading position.
  int64_t pin_backward =
      std::clamp(keep_after_playback_seconds_.value() * bytes_per_second,
                 kMinBufferPreload, kMaxBufferPreload);

  // We always pin at least kDefaultPinSize ahead of the read position.
  // Normally, the extra space between preload_high and kDefaultPinSize will
  // not actually have any data in it, but if it does, we don't want to throw it
  // away right before we need it.
  int64_t pin_forward = std::max(preload_high, kDefaultPinSize);

  // Note that the buffer size is advisory as only non-pinned data is allowed
  // to be thrown away. Most of the time we pin a region that is larger than
  // |buffer_size|, which only makes sense because most of the time, some of
  // the data in pinned region is not present in the cache.
  int64_t buffer_size = std::min(
      (preload_seconds_.value() + keep_after_playback_seconds_.value()) *
              bytes_per_second +
          extra_buffer * 3,
      preload_high + pin_backward + extra_buffer);

  if (url_data_->FullyCached() ||
      (url_data_->length() != kPositionNotSpecified &&
       url_data_->length() < kDefaultPinSize)) {
    // We just make pin_forwards/backwards big enough to encompass the
    // whole file regardless of where we are, with some extra margins.
    pin_forward = std::max(pin_forward, url_data_->length() * 2);
    pin_backward = std::max(pin_backward, url_data_->length() * 2);
    buffer_size = url_data_->length();
  }

  reader_->SetMaxBuffer(buffer_size);
  reader_->SetPinRange(pin_backward, pin_forward);

  if (preload_ == METADATA) {
    preload_high >>= kMetadataShift;
    preload >>= kMetadataShift;
  }
  reader_->SetPreload(preload_high, preload);
}

MultiBufferDataSource::Factory::~Factory() = default;

MultiBufferDataSource::Factory::Factory(
    std::unique_ptr<media::MediaLog> media_log,
    UrlDataCb get_url_data,
    bool is_audio_element,
    Preload preload,
    EventCb data_source_tainted_cb,
    const base::TickClock* tick_clock,
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner)
    : is_audio_element_(is_audio_element),
      preload_(preload),
      media_log_(std::move(media_log)),
      tainted_source_cb_(std::move(data_source_tainted_cb)),
      get_url_data_(get_url_data),
      main_task_runner_(std::move(main_task_runner)) {
  buffered_data_source_host_ = std::make_unique<BufferedDataSourceHostImpl>(
      base::DoNothing(), tick_clock);
}

void MultiBufferDataSource::Factory::Create(
    const GURL& uri,
    media::DataSource::CacheMode cache_mode,
    media::DataSource::EncodingMode encoding_mode,
    media::DataSource::CorsMode cors_mode,
    media::DataSource::FrameOriginPolicy frame_origin_policy,
    base::OnceCallback<void(std::unique_ptr<media::CrossOriginDataSource>)>
        cb) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  auto download_cb =
#if DCHECK_IS_ON()
      BindRepeating(
          [](const std::string url, bool is_downloading) {
            DVLOG(1) << __func__ << "(" << url << ", " << is_downloading << ")";
          },
          uri.spec());
#else
      base::DoNothing();
#endif

  get_url_data_.Run(
      uri, cache_mode, encoding_mode, cors_mode, frame_origin_policy,
      blink::BindOnce(&Factory::OnUrlData, weak_factory_.GetWeakPtr(),
                      std::move(cb), std::move(download_cb)));
}

void MultiBufferDataSource::Factory::OnUrlData(
    base::OnceCallback<void(std::unique_ptr<media::CrossOriginDataSource>)> cb,
    base::RepeatingCallback<void(bool)> download_cb,
    scoped_refptr<UrlData> data) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  CHECK(media_log_);
  // `Factory` is only instantiated by `WebMediaPlayerImpl` for HLS.
  auto data_source = std::make_unique<MultiBufferDataSource>(
      main_task_runner_, std::move(data), media_log_.get(),
      buffered_data_source_host_.get(), std::move(download_cb), LoadType::kHls);
  data_source->SetIsClientAudioElement(is_audio_element_);
  data_source->SetPreload(preload_);
  data_source->SetTaintedCallback(tainted_source_cb_);

  std::move(cb).Run(std::move(data_source));
}

}  // namespace blink
