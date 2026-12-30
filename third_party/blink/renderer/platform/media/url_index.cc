// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/media/url_index.h"

#include <algorithm>
#include <set>
#include <utility>

#include "base/feature_list.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "media/base/media_switches.h"
#include "third_party/blink/renderer/platform/media/resource_multi_buffer_data_provider.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

// Prevents UrlIndex from sharing opaque cross-origin responses across separate
// loads so pages cannot probe response properties or redirect targets through
// cached entries (crbug.com/598900931, crbug.com/598920557).
// TODO(crbug.com/598900931): Remove this kill switch after the new behavior has
// shipped to stable without regressions.
BASE_FEATURE(kDisallowOpaqueMediaUrlIndexing, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

// Returns true when an opaque UrlData must not be shared across separate loads
// in UrlIndex. Opaque service worker responses are always excluded because a
// worker may substitute another URL or alter request parameters such as
// credentials. Direct opaque responses are also excluded while
// kDisallowOpaqueMediaUrlIndexing is enabled.
bool ShouldSkipOpaqueSharing(const UrlData& url_data) {
  return url_data.HasOpaqueServiceWorkerResponse() ||
         (url_data.is_cors_cross_origin() &&
          base::FeatureList::IsEnabled(kDisallowOpaqueMediaUrlIndexing));
}

}  // namespace

const int kBlockSizeShift = 15;  // 1<<15 == 32kb
const int kUrlMappingTimeoutSeconds = 300;

ResourceMultiBuffer::ResourceMultiBuffer(
    UrlData* url_data,
    int block_shift,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner)
    : MultiBuffer(block_shift, url_data->url_index_->lru_),
      url_data_(url_data),
      task_runner_(std::move(task_runner)) {}

ResourceMultiBuffer::~ResourceMultiBuffer() = default;

std::unique_ptr<MultiBuffer::DataProvider> ResourceMultiBuffer::CreateWriter(
    const MultiBufferBlockId& pos,
    bool is_client_audio_element) {
  auto writer = std::make_unique<ResourceMultiBufferDataProvider>(
      url_data_, pos, is_client_audio_element, task_runner_);
  writer->Start();
  return writer;
}

bool ResourceMultiBuffer::RangeSupported() const {
  return url_data_->range_supported_;
}

void ResourceMultiBuffer::OnEmpty() {
  url_data_->OnEmpty();
}

UrlData::Key::Key() = default;

UrlData::Key::Key(const KURL& url,
                  scoped_refptr<const SecurityOrigin> security_origin,
                  CorsMode cors_mode,
                  media::DataSource::EncodingMode encoding_mode,
                  ServiceWorkerMode service_worker_mode,
                  media::DataSource::FrameOriginPolicy frame_origin_policy)
    : url(url),
      security_origin(std::move(security_origin)),
      cors_mode(cors_mode),
      encoding_mode(encoding_mode),
      service_worker_mode(service_worker_mode),
      frame_origin_policy(frame_origin_policy) {
  CHECK(this->security_origin);
}

UrlData::Key::Key(const Key&) = default;
UrlData::Key::Key(Key&&) = default;
UrlData::Key& UrlData::Key::operator=(const Key&) = default;
UrlData::Key& UrlData::Key::operator=(Key&&) = default;
UrlData::Key::~Key() = default;

UrlData::UrlData(base::PassKey<UrlIndex>,
                 const KURL& url,
                 CorsMode cors_mode,
                 CacheMode cache_lookup_mode,
                 scoped_refptr<const SecurityOrigin> security_origin,
                 media::DataSource::EncodingMode encoding_mode,
                 ServiceWorkerMode service_worker_mode,
                 const KURL& original_request_url,
                 media::DataSource::FrameOriginPolicy frame_origin_policy,
                 base::WeakPtr<UrlIndex> url_index,
                 scoped_refptr<base::SingleThreadTaskRunner> task_runner)
    : UrlData(url,
              cors_mode,
              cache_lookup_mode,
              std::move(security_origin),
              encoding_mode,
              service_worker_mode,
              original_request_url,
              frame_origin_policy,
              url_index,
              std::move(task_runner)) {}

UrlData::UrlData(const KURL& url,
                 CorsMode cors_mode,
                 CacheMode cache_lookup_mode,
                 scoped_refptr<const SecurityOrigin> security_origin,
                 media::DataSource::EncodingMode encoding_mode,
                 ServiceWorkerMode service_worker_mode,
                 const KURL& original_request_url,
                 media::DataSource::FrameOriginPolicy frame_origin_policy,
                 base::WeakPtr<UrlIndex> url_index,
                 scoped_refptr<base::SingleThreadTaskRunner> task_runner)
    : url_(url),
      original_request_url_(original_request_url),
      security_origin_(std::move(security_origin)),
      cors_mode_(cors_mode),
      has_access_control_(false),
      url_index_(url_index),
      length_(kPositionNotSpecified),
      range_supported_(false),
      cacheable_(false),
      cache_lookup_mode_(cache_lookup_mode),
      encoding_mode_(encoding_mode),
      service_worker_mode_(service_worker_mode),
      frame_origin_policy_(frame_origin_policy),
      multibuffer_(this, url_index_->block_shift(), std::move(task_runner)) {
  CHECK(security_origin_);
}

UrlData::~UrlData() = default;

UrlData::Key UrlData::key() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return Key(url(), security_origin(), cors_mode(), encoding_mode(),
             service_worker_mode(), frame_origin_policy());
}

void UrlData::set_valid_until(base::Time valid_until) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  valid_until_ = valid_until;
}

bool UrlData::MergeFrom(const scoped_refptr<UrlData>& other) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (HasFailed() || other->HasFailed()) {
    return false;
  }
  // Unindexed UrlData instances replay `original_request_url_` on follow-up
  // range requests to preserve redirect-chain provenance and response tainting
  // (e.g., cross-origin bounce-backs or no-cors cross-origin redirects under
  // universal/extension access). Merging them with an indexed entry (which
  // requests `url()` directly) or another unindexed load would lose or mix
  // that redirect chain.
  if (has_original_request_url() || other->has_original_request_url()) {
    return false;
  }

  // We're merging from another UrlData that refers to the *same*
  // resource, so when we merge the metadata, we can use the most
  // optimistic values.
  CHECK(security_origin_->IsSameOriginWith(other->security_origin_.get()));
  if (ShouldSkipOpaqueSharing(*this) || ShouldSkipOpaqueSharing(*other)) {
    return false;
  }
  // HasOpaqueServiceWorkerSubstitution() is a subset of
  // HasOpaqueServiceWorkerResponse - so these should both always be false.
  CHECK(!HasOpaqueServiceWorkerSubstitution());
  CHECK(!other->HasOpaqueServiceWorkerSubstitution());

  // Do not merge when the other UrlData has an incompatible origin, or if the
  // other UrlData is missing an origin while this UrlData has one already
  // configured.
  if (data_origin_.has_value() && !other->data_origin_.has_value()) {
    return false;
  }
  const DataOriginInfo other_info{
      .origin = other->data_origin_.value_or(KURL()),
      .is_cors_cross_origin = other->is_cors_cross_origin_,
      .has_cross_origin_redirect = other->has_cross_origin_redirect_,
      .was_fetched_via_service_worker =
          other->has_opaque_service_worker_response_,
      .is_unverified_opaque_service_worker_response =
          other->has_unverified_opaque_service_worker_response_,
      .request_include_credentials =
          other->opaque_request_include_credentials_.value_or(true),
  };
  if (!CanAcceptDataFrom(other_info)) {
    return false;
  }
  // Do not merge if either UrlData already has a known length and the other
  // does not report the same length, to prevent splicing responses from
  // resources of different sizes onto the same UrlData.
  if (!HasCompatibleLength(other->length_) ||
      !other->HasCompatibleLength(length_) ||
      encoded_content_length_ != other->encoded_content_length_) {
    return false;
  }
  if (other->data_origin_.has_value()) {
    SetDataOrigin(other_info);
  } else {
    set_is_cors_cross_origin(other->is_cors_cross_origin_);
    has_cross_origin_redirect_ |= other->has_cross_origin_redirect_;
    has_opaque_service_worker_response_ |=
        other->has_opaque_service_worker_response_;
  }
  has_unverified_opaque_service_worker_response_ |=
      other->has_unverified_opaque_service_worker_response_;
  was_fetched_via_service_worker_ |= other->was_fetched_via_service_worker_;
  had_redirect_ |= other->had_redirect_;
  if (!opaque_request_include_credentials_.has_value()) {
    opaque_request_include_credentials_ =
        other->opaque_request_include_credentials_;
  }

  valid_until_ = std::max(valid_until_, other->valid_until_);
  // set_length() will not override the length if already known.
  set_length(other->length_);
  cacheable_ |= other->cacheable_;
  cache_lookup_mode_ = other->cache_lookup_mode_;
  range_supported_ |= other->range_supported_;
  if (last_modified_.is_null()) {
    last_modified_ = other->last_modified_;
  }
  bytes_read_from_cache_ += other->bytes_read_from_cache_;
  has_access_control_ |= other->has_access_control_;
  if (mime_type_.empty() && !other->mime_type_.empty()) {
    mime_type_ = other->mime_type_;
  }
  has_nosniff_ |= other->has_nosniff_;
  if (other->passed_timing_allow_origin_check_.has_value()) {
    set_passed_timing_allow_origin_check(
        *other->passed_timing_allow_origin_check_);
  }
  multibuffer()->MergeFrom(other->multibuffer());
  return true;
}

void UrlData::set_cacheable(bool cacheable) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  cacheable_ = cacheable;
}

void UrlData::set_length(int64_t length) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (length != kPositionNotSpecified) {
    length_ = length;
  }
}

void UrlData::set_encoded_content_length(int64_t length) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (length != kPositionNotSpecified) {
    encoded_content_length_ = length;
  }
}

bool UrlData::HasCompatibleLength(int64_t length) const {
  return length_ == kPositionNotSpecified || length_ == length;
}

void UrlData::set_is_cors_cross_origin(bool is_cors_cross_origin) {
  if (is_cors_cross_origin_)
    return;
  is_cors_cross_origin_ = is_cors_cross_origin;
}

void UrlData::set_has_access_control() {
  has_access_control_ = true;
}

void UrlData::set_mime_type(std::string mime_type) {
  mime_type_ = std::move(mime_type);
}

void UrlData::set_has_nosniff(bool has_nosniff) {
  has_nosniff_ = has_nosniff;
}

void UrlData::set_passed_timing_allow_origin_check(
    bool passed_timing_allow_origin_check) {
  // Latch Timing-Allow-Origin failure across redirect hops and subsequent
  // range requests: once any response fails the TAO check (e.g. an initial
  // redirect hop that lacked TAO before retargeting onto a CDN URL that sends
  // `Timing-Allow-Origin: *`), subsequent range responses must not upgrade the
  // resource back to TAO-passing.
  passed_timing_allow_origin_check_ =
      passed_timing_allow_origin_check_.value_or(true) &&
      passed_timing_allow_origin_check;
}

void UrlData::RedirectTo(const scoped_refptr<UrlData>& url_data) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  CHECK(length_ == kPositionNotSpecified ||
        url_data->HasCompatibleLength(length_));
  // Copy any cached data over to the new location.
  url_data->multibuffer()->MergeFrom(multibuffer());
  if (encoded_content_length_ != kPositionNotSpecified &&
      url_data->encoded_content_length_ == kPositionNotSpecified &&
      url_data->length_ == kPositionNotSpecified) {
    url_data->set_encoded_content_length(encoded_content_length_);
  }
  url_data->set_length(length_);
  // Keep propagated origin flags in sync with
  // `DataOriginInfo::MergeRedirectFlagsFrom()`.
  url_data->set_is_cors_cross_origin(is_cors_cross_origin());
  if (has_cross_origin_redirect()) {
    url_data->has_cross_origin_redirect_ = true;
  }
  if (has_opaque_service_worker_response_) {
    url_data->has_opaque_service_worker_response_ = true;
  }
  if (was_fetched_via_service_worker_) {
    url_data->was_fetched_via_service_worker_ = true;
  }
  if (had_redirect_) {
    url_data->had_redirect_ = true;
  }
  if (has_opaque_service_worker_substitution_) {
    url_data->has_opaque_service_worker_substitution_ = true;
  }
  if (has_unverified_opaque_service_worker_response_) {
    url_data->has_unverified_opaque_service_worker_response_ = true;
  }
  if (!url_data->opaque_request_include_credentials_.has_value()) {
    url_data->opaque_request_include_credentials_ =
        opaque_request_include_credentials_;
  }
  if (passed_timing_allow_origin_check_.has_value()) {
    url_data->set_passed_timing_allow_origin_check(
        *passed_timing_allow_origin_check_);
  }

  Vector<RedirectCB> redirect_callbacks;
  redirect_callbacks.swap(redirect_callbacks_);
  for (RedirectCB& cb : redirect_callbacks) {
    std::move(cb).Run(url_data);
  }
}

void UrlData::Fail() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  scoped_refptr<UrlData> self(this);
  has_failed_ = true;
  if (multibuffer()->map().empty()) {
    OnEmpty();
  }
  // Handled similar to a redirect.
  Vector<RedirectCB> redirect_callbacks;
  redirect_callbacks.swap(redirect_callbacks_);
  for (RedirectCB& cb : redirect_callbacks) {
    std::move(cb).Run(nullptr);
  }
}

void UrlData::CrossOriginFail() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (!data_origin_) {
    set_is_cors_cross_origin(true);
  }
  Fail();
}

void UrlData::OnRedirect(RedirectCB cb) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  redirect_callbacks_.push_back(std::move(cb));
}

void UrlData::set_had_redirect() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  had_redirect_ = true;
}

bool UrlData::AttachConsumer() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  ++active_consumer_count_;
  const bool had_prior_consumer = has_had_consumer_;
  has_had_consumer_ = true;
  return had_prior_consumer;
}

void UrlData::DetachConsumer() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  DCHECK_GT(active_consumer_count_, 0);
  --active_consumer_count_;
}

int UrlData::active_consumer_count() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return active_consumer_count_;
}

void UrlData::Use() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  last_used_ = base::Time::Now();
}

bool UrlData::CanAcceptDataFrom(const DataOriginInfo& info) const {
  // An invalid or empty `info.origin` (for example, a URL exceeding
  // `url::kMaxURLChars` that Mojo replaced with an empty, non-null `KURL`) has
  // no verifiable URL or origin identity and must not be accepted. Only a null
  // `KURL()` representing a synthetic service worker `new Response()` (which
  // has no URL list — either non-opaque or tainted solely by a cross-origin
  // redirect) is permitted.
  const bool cross_origin_invalid =
      info.is_cors_cross_origin && !info.origin.IsValid();
  const bool invalid_non_sw =
      cross_origin_invalid && !info.was_fetched_via_service_worker;
  const bool invalid_direct =
      cross_origin_invalid && !info.has_cross_origin_redirect;
  const bool is_valid_or_null = info.origin.IsValid() || info.origin.IsNull();
  if (!is_valid_or_null || invalid_non_sw || invalid_direct) {
    return false;
  }

  const bool incoming_opaque_service_worker_response =
      info.is_cors_cross_origin && info.was_fetched_via_service_worker;
  const bool incoming_unverified_opaque_service_worker_response =
      incoming_opaque_service_worker_response &&
      info.is_unverified_opaque_service_worker_response;
  // Mixing non-opaque and opaque responses on a resource that has already
  // received a response or failed a cross-origin check is not allowed, as
  // consumers may have already checked origin tainting based on the earlier
  // state. Likewise, once a response has established `data_origin_`, an
  // opaque response fetched via a service worker cannot be mixed with a
  // direct network response (even for the same URL, as the service worker
  // may have altered request parameters such as credentials), nor can opaque
  // responses fetched with different credential modes or verification states be
  // mixed onto the same UrlData.
  const bool has_mixed_opaque_violation =
      (is_cors_cross_origin_ && !info.is_cors_cross_origin) ||
      opaque_request_include_credentials_ ==
          !info.request_include_credentials ||
      (data_origin_.has_value() &&
       ((!is_cors_cross_origin_ && info.is_cors_cross_origin) ||
        has_opaque_service_worker_response_ !=
            incoming_opaque_service_worker_response ||
        has_unverified_opaque_service_worker_response_ !=
            incoming_unverified_opaque_service_worker_response));
  if (has_mixed_opaque_violation &&
      base::FeatureList::IsEnabled(media::kDisallowMixedOpaqueMediaResponses)) {
    return false;
  }

  if (cors_mode_ == UrlData::CORS_UNSPECIFIED) {
    if (has_cross_origin_redirect_ && !info.has_cross_origin_redirect) {
      return false;
    }
    if (data_origin_.has_value() && !has_cross_origin_redirect_ &&
        info.has_cross_origin_redirect) {
      return false;
    }
  }

  if (!data_origin_) {
    return true;
  }

  // When an opaque response came from a service worker (either on the existing
  // UrlData or on the incoming response, so this holds even when
  // `kDisallowMixedOpaqueMediaResponses` is disabled), require exact response
  // URL consistency (`*data_origin_ == info.origin`) rather than just
  // same-origin matching. Otherwise a service worker can mix different opaque
  // URLs on the same origin on the same UrlData to probe cross-origin resource
  // sizes via length compatibility checks.
  if ((has_opaque_service_worker_response_ ||
       incoming_opaque_service_worker_response) &&
      *data_origin_ != info.origin) {
    return false;
  }

  if (cors_mode_ == UrlData::CORS_UNSPECIFIED && *data_origin_ != info.origin) {
    // Once a no-cors load has followed a cross-origin redirect (e.g. a
    // cross-site bounce-back where follow-up requests replay an untrusted
    // cross-origin redirector), require exact response URL consistency so that
    // redirector cannot splice two distinct resources on the same destination
    // origin (crbug.com/592649364). Gated on
    // `kDisallowMixedOpaqueMediaResponses` so Finch can roll back if needed.
    if ((has_cross_origin_redirect_ || info.has_cross_origin_redirect) &&
        base::FeatureList::IsEnabled(
            media::kDisallowMixedOpaqueMediaResponses)) {
      return false;
    }
    // Compare URLs directly first so identical URLs whose origins serialize as
    // unique opaque nonces (e.g. `KURL()`, `data:` URLs from extension
    // `declarativeNetRequest` or Service Worker redirects, or `blob:null/...`
    // URLs after `URL.revokeObjectURL()`) always match themselves instead of
    // minting distinct nonces in `SecurityOrigin::AreSameOrigin`.
    if (data_origin_->IsNull() || info.origin.IsNull() ||
        !SecurityOrigin::AreSameOrigin(*data_origin_, info.origin)) {
      return false;
    }
  }

  return true;
}

void UrlData::SetDataOrigin(const DataOriginInfo& info) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  CHECK(CanAcceptDataFrom(info));
  if (!data_origin_) {
    data_origin_ = info.origin;
  }
  // The actual cors checks are done in the net layer.
  // `SetDataOrigin()` is called on each range response as well as during
  // `MergeFrom()`. Latch these flags monotonically so that once any range
  // response is opaque, crossed origins (e.g. in CORS mode where
  // `CanAcceptDataFrom()` permits mixing direct and redirected range
  // responses), or was an opaque service worker response, a subsequent
  // response cannot clear the latched state.
  set_is_cors_cross_origin(info.is_cors_cross_origin);
  has_cross_origin_redirect_ |= info.has_cross_origin_redirect;
  was_fetched_via_service_worker_ |= info.was_fetched_via_service_worker;
  has_opaque_service_worker_response_ |=
      info.is_cors_cross_origin && info.was_fetched_via_service_worker;
  has_unverified_opaque_service_worker_response_ |=
      info.is_cors_cross_origin && info.was_fetched_via_service_worker &&
      info.is_unverified_opaque_service_worker_response;
  if (info.is_cors_cross_origin &&
      !opaque_request_include_credentials_.has_value()) {
    opaque_request_include_credentials_ = info.request_include_credentials;
  }
}

void UrlData::DataOriginInfo::MergeRedirectFlagsFrom(const UrlData& source) {
  DCHECK_CALLED_ON_VALID_THREAD(source.thread_checker_);
  // Keep in sync with the origin flags propagated in `RedirectTo()`.
  is_cors_cross_origin |= source.is_cors_cross_origin_;
  has_cross_origin_redirect |= source.has_cross_origin_redirect_;
  was_fetched_via_service_worker |= source.has_opaque_service_worker_response_;
  is_unverified_opaque_service_worker_response |=
      source.has_unverified_opaque_service_worker_response_;
}

void UrlData::OnEmpty() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (url_index_) {
    url_index_->RemoveUrlData(this);
  }
}

bool UrlData::FullyCached() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (length_ == kPositionNotSpecified)
    return false;
  // Check that the first unavailable block in the cache is after the
  // end of the file.
  return (multibuffer()->FindNextUnavailable(0) << kBlockSizeShift) >= length_;
}

bool UrlData::Valid() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (HasFailed()) {
    return false;
  }
  base::Time now = base::Time::Now();
  if (!range_supported_ && !FullyCached())
    return false;
  // When ranges are not supported, we cannot re-use cached data.
  if (valid_until_ > now)
    return true;
  if (now - last_used_ < base::Seconds(kUrlMappingTimeoutSeconds))
    return true;
  return false;
}

bool UrlData::HasFailed() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return has_failed_ || !url_index_;
}

void UrlData::set_last_modified(base::Time last_modified) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  last_modified_ = last_modified;
}

void UrlData::set_etag(const std::string& etag) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  etag_ = etag;
}

void UrlData::set_range_supported() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  range_supported_ = true;
}

ResourceMultiBuffer* UrlData::multibuffer() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return &multibuffer_;
}

size_t UrlData::CachedSize() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return multibuffer()->map().size();
}

UrlIndex::UrlIndex(ResourceFetchContext* fetch_context,
                   scoped_refptr<base::SingleThreadTaskRunner> task_runner)
    : UrlIndex(fetch_context, kBlockSizeShift, std::move(task_runner)) {}

UrlIndex::UrlIndex(ResourceFetchContext* fetch_context,
                   int block_shift,
                   scoped_refptr<base::SingleThreadTaskRunner> task_runner)
    : fetch_context_(fetch_context),
      lru_(base::MakeRefCounted<MultiBuffer::GlobalLRU>(task_runner)),
      block_shift_(block_shift),
      task_runner_(std::move(task_runner)) {}

UrlIndex::~UrlIndex() = default;

void UrlIndex::RemoveUrlData(const scoped_refptr<UrlData>& url_data) {
  DCHECK(url_data->multibuffer()->map().empty());
  if (url_data->has_original_request_url()) {
    return;
  }

  auto i = indexed_data_.find(url_data->key());
  if (i != indexed_data_.end() && i->value == url_data) {
    indexed_data_.erase(i);
  }
}

scoped_refptr<UrlData> UrlIndex::GetByUrl(
    const KURL& url,
    UrlData::CorsMode cors_mode,
    UrlData::CacheMode cache_mode,
    scoped_refptr<const SecurityOrigin> security_origin,
    media::DataSource::EncodingMode encoding_mode,
    UrlData::ServiceWorkerMode service_worker_mode,
    media::DataSource::FrameOriginPolicy frame_origin_policy) {
  if (cache_mode == UrlData::kNormal) {
    auto i = indexed_data_.find(UrlData::Key(url, security_origin, cors_mode,
                                             encoding_mode, service_worker_mode,
                                             frame_origin_policy));
    if (i != indexed_data_.end() && i->value->Valid() &&
        !ShouldSkipOpaqueSharing(*i->value)) {
      return i->value;
    }
  }

  return NewUrlData(url, cors_mode, cache_mode, std::move(security_origin),
                    encoding_mode, service_worker_mode,
                    /*original_request_url=*/KURL(), frame_origin_policy);
}

scoped_refptr<UrlData> UrlIndex::NewUnindexedUrlData(
    const KURL& url,
    UrlData::CorsMode cors_mode,
    UrlData::CacheMode cache_mode,
    scoped_refptr<const SecurityOrigin> security_origin,
    media::DataSource::EncodingMode encoding_mode,
    UrlData::ServiceWorkerMode service_worker_mode,
    const KURL& original_request_url,
    media::DataSource::FrameOriginPolicy frame_origin_policy) {
  CHECK(!original_request_url.IsEmpty());
  return NewUrlData(url, cors_mode, cache_mode, std::move(security_origin),
                    encoding_mode, service_worker_mode, original_request_url,
                    frame_origin_policy);
}

scoped_refptr<UrlData> UrlIndex::NewUrlData(
    const KURL& url,
    UrlData::CorsMode cors_mode,
    UrlData::CacheMode cache_lookup_mode,
    scoped_refptr<const SecurityOrigin> security_origin,
    media::DataSource::EncodingMode encoding_mode,
    UrlData::ServiceWorkerMode service_worker_mode,
    const KURL& original_request_url,
    media::DataSource::FrameOriginPolicy frame_origin_policy) {
  return base::MakeRefCounted<UrlData>(
      base::PassKey<UrlIndex>(), url, cors_mode, cache_lookup_mode,
      std::move(security_origin), encoding_mode, service_worker_mode,
      original_request_url, frame_origin_policy, weak_factory_.GetWeakPtr(),
      task_runner_);
}

namespace {
bool IsStrongEtag(const std::string& etag) {
  return etag.size() > 2 && etag[0] == '"';
}

bool IsNewDataForSameResource(const scoped_refptr<UrlData>& new_entry,
                              const scoped_refptr<UrlData>& old_entry) {
  if (IsStrongEtag(new_entry->etag()) && IsStrongEtag(old_entry->etag())) {
    if (new_entry->etag() != old_entry->etag())
      return true;
  }
  if (!new_entry->last_modified().is_null()) {
    if (new_entry->last_modified() != old_entry->last_modified())
      return true;
  }
  return false;
}
}  // namespace

scoped_refptr<UrlData> UrlIndex::TryInsert(
    const scoped_refptr<UrlData>& url_data) {
  if (url_data->has_original_request_url() ||
      ShouldSkipOpaqueSharing(*url_data)) {
    return url_data;
  }

  auto iter = indexed_data_.find(url_data->key());
  if (iter == indexed_data_.end()) {
    // If valid and not already indexed, index it.
    if (url_data->Valid()) {
      indexed_data_.insert(url_data->key(), url_data);
    }
    return url_data;
  }

  // A UrlData instance for the same key is already indexed.

  // If the indexed instance is the same as |url_data|,
  // nothing needs to be done.
  if (iter->value == url_data) {
    return url_data;
  }

  // The indexed instance is different.
  // Check if it should be replaced with |url_data|.
  if (IsNewDataForSameResource(url_data, iter->value)) {
    if (url_data->Valid()) {
      iter->value = url_data;
    }
    return url_data;
  }

  // If the url data should bypass the cache lookup, we want to not merge it.
  if (url_data->cache_lookup_mode() == UrlData::kCacheDisabled) {
    return url_data;
  }

  if (!url_data->Valid()) {
    return url_data;
  }

  if (!iter->value->Valid() ||
      url_data->CachedSize() > iter->value->CachedSize()) {
    iter->value = url_data;
  } else if (!iter->value->MergeFrom(url_data)) {
    return url_data;
  }
  return iter->value;
}

}  // namespace blink
